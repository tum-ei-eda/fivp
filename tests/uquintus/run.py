#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Prepare or execute bounded Uquintus RV32IM+Zicsr regressions, with optional SACC."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import resource
import struct
import subprocess
import time

import h5py

SOURCE_ROOT = Path(__file__).resolve().parents[2]
RAM_BASE = 0x80000000
RAM_SIZE = 0x100000
ENTRY = RAM_BASE + 0x80
DATA_BASE = RAM_BASE + 0x1000
VALUE = 0x12345678
BIT = 5
FAULT_VALUE = VALUE ^ (1 << BIT)
BASE_CASES = (
    ("smoke", "smoke", False, False, False),
    ("smoke_reference", "smoke", True, False, False),
    ("branch_break", "branch_break", False, False, False),
    ("csr_reference", "fault_csr", True, False, False),
    ("csr_bit5", "fault_csr", False, True, False),
    ("late_trigger", "fault_csr", False, True, True),
    ("prearm_timeout", "fault_csr", False, True, True),
)
COMMON_CASES = (
    ("rv32m", "rv32m", False, False, False),
    ("sacc_unsupported", "sacc_unsupported", False, False, False),
)
PROFILE_CASES = {
    "off": (("sacc_disabled", "sacc_disabled", False, False, False),),
    "on": (("sacc_mixed", "sacc_mixed", False, False, False),),
}
CASES = BASE_CASES + COMMON_CASES + PROFILE_CASES["off"] + PROFILE_CASES["on"]

# Literal architectural answers, independent of the RTL implementation. Rows
# match rv32m.S operands; columns are MUL, MULH, MULHSU, MULHU, DIV, DIVU, REM,
# REMU. Signed division truncates toward zero; zero divisors and INT_MIN/-1
# follow the RISC-V M rules, with 32-bit results throughout.
M_RESULTS = (
    # 0, 0
    0x00000000, 0x00000000, 0x00000000, 0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000,
    # 1, 0
    0x00000000, 0x00000000, 0x00000000, 0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000001, 0x00000001,
    # -1, 3
    0xFFFFFFFD, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000002, 0x00000000, 0x55555555, 0xFFFFFFFF, 0x00000000,
    # INT_MIN, -1
    0x80000000, 0x00000000, 0x80000000, 0x7FFFFFFF, 0x80000000, 0x00000000, 0x00000000, 0x80000000,
    # INT_MIN, 2
    0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000001, 0xC0000000, 0x40000000, 0x00000000, 0x00000000,
    # INT_MAX, -1
    0x80000001, 0xFFFFFFFF, 0x7FFFFFFE, 0x7FFFFFFE, 0x80000001, 0x00000000, 0x00000000, 0x7FFFFFFF,
    # -7, 3
    0xFFFFFFEB, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000002, 0xFFFFFFFE, 0x55555553, 0xFFFFFFFF, 0x00000000,
    # 21, -3
    0xFFFFFFC1, 0xFFFFFFFF, 0x00000014, 0x00000014, 0xFFFFFFF9, 0x00000000, 0x00000000, 0x00000015,
    # 21, 3
    0x0000003F, 0x00000000, 0x00000000, 0x00000000, 0x00000007, 0x00000007, 0x00000000, 0x00000000,
)

# Each M row checks M -> SACC old rd, condition, aliased rd/condition, then
# SACC -> M rs1 and rs2. Remaining literals check the assembly's load/alias/
# immediate/x0/wraparound cases. No instruction interpreter supplies answers.
SACC_RESULTS = (
    0xFFFFFFCB, 0x00000018, 0xFFFFFFE4, 0x00000048, 0xFFFFFF12,  # MUL
    0xFFFFFFDF, 0x00000018, 0xFFFFFFF8, 0x00000000, 0xFFFFFFFF,  # MULH
    0xFFFFFFDF, 0x00000018, 0xFFFFFFF8, 0x00000000, 0xFFFFFFFF,  # MULHSU
    0xFFFFFFE2, 0x00000018, 0xFFFFFFFB, 0x00000000, 0x00000021,  # MULHU
    0xFFFFFFDE, 0x00000018, 0xFFFFFFF7, 0x00000008, 0x00000000,  # DIV
    0x55555533, 0x00000018, 0x5555554C, 0x00000008, 0x07878787,  # DIVU
    0xFFFFFFDF, 0x00000018, 0xFFFFFFF8, 0x00000000, 0xFFFFFFF9,  # REM
    0xFFFFFFE0, 0xFFFFFFD9, 0x0000000B, 0x00000000, 0x0000000B,  # REMU
    0x0000001E, 0xFFFFFFFE, 0x8000001E, 0xFFFFFFE0, 0x00000000,
    0xFFFFFFE0, 0x00000000, 0x00000000, 0xFFFFFFE7, 0x00000007,
    0x00000044, 0x0000001E, 0x7FFFFFE0, 0x00000106,
)
ILLEGAL_WORDS = {
    "sacc_disabled": (0x7E02832B, 0x7E00032B),
    "sacc_unsupported": (0x7E02932B, 0x7E02A32B, 0x7E02B32B, 0x7E02C32B,
                         0x7E02D32B, 0x7E02E32B, 0x7E02F32B),
}


def profile_cases(sacc, only=None):
    cases = BASE_CASES + COMMON_CASES + PROFILE_CASES[sacc]
    unavailable = set(only or ()) - {case[0] for case in cases}
    if unavailable:
        raise ValueError(f"cases unavailable with --sacc {sacc}: {', '.join(sorted(unavailable))}")
    return tuple(case for case in cases if not only or case[0] in only)


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def save(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n")


def run_command(command, directory, limits, log_name="run.log"):
    command = [str(part) for part in command]

    def limit_child():
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
        for limit, key in ((resource.RLIMIT_CPU, "cpu_seconds"),
                           (resource.RLIMIT_FSIZE, "file_bytes")):
            resource.setrlimit(limit, (limits[key], limits[key]))

    start = time.monotonic()
    result = {"command": command}
    try:
        with (directory / log_name).open("w") as log:
            process = subprocess.run(command, cwd=directory, stdout=log, stderr=subprocess.STDOUT,
                                     timeout=limits["wall_seconds"], preexec_fn=limit_child)
        result["returncode"] = process.returncode
    except subprocess.TimeoutExpired:
        result.update(returncode=None, timeout=limits["wall_seconds"])
    result["seconds"] = time.monotonic() - start
    return result


def elf_symbols(path):
    """Read ELF32 symbols without requiring an additional cross-toolchain utility."""
    data = path.read_bytes()
    require(data[:6] == b"\x7fELF\x01\x01", "fixture must be a little-endian ELF32")
    header = struct.unpack_from("<16sHHIIIIIHHHHHH", data)
    require(header[2] == 243 and header[4] == ENTRY, f"expected RISC-V entry point {ENTRY:#x}")
    require(not header[7] & 1, "compressed instructions are outside this profile")
    sections = [struct.unpack_from("<10I", data, header[6] + i * header[11])
                for i in range(header[12])]
    symbols = {}
    for section in sections:
        if section[1] != 2:  # SHT_SYMTAB
            continue
        strings = sections[section[6]]
        names = data[strings[4]:strings[4] + strings[5]]
        for offset in range(section[4], section[4] + section[5], section[9]):
            name, value, _, _, _, index = struct.unpack_from("<IIIBBH", data, offset)
            if name and index:
                symbols[names[name:names.index(b"\0", name)].decode()] = value
    require(symbols.get("_start") == ENTRY, "missing fixture entry symbol")
    return symbols


def mscratch_target(path):
    targets = re.findall(
        r'\{\s*"([^"]*__DOT__core_i__DOT__u_wb__DOT__u_csregfile__DOT__mscratch_q)"'
        r'\s*,[^\n]+,\s*32\s*,\s*32\s*\}', path.read_text())
    require(len(targets) == 1, "expected one scalar 32-bit Uquintus MSCRATCH target in model API")
    return targets[0]


def write_fault(path, target, late):
    field, value = ("fivp::clock", 0xFFFFFF) if late else (target, VALUE)
    path.write_text(
        '<faults><definitions><fault name="mscratch_bit5"><triggers>'
        '<trigger type="META_COUNTER"><count>1</count>'
        '<trigger type="VARIABLEVALUE"><injector>rtl</injector>'
        f'<field>{field}</field><value>{value:x}</value></trigger></trigger>'
        '</triggers><actions><action type="BITFLIP"><injector>rtl</injector>'
        f'<field>{target}</field><bit>{BIT}</bit></action></actions></fault></definitions>'
        '<initial><fault_ref name="mscratch_bit5"/></initial></faults>\n')


def read_state(path):
    with h5py.File(path) as handle:
        group = handle["run"]
        terminal = group["res"][...].reshape(-1)[-1]
        result = {name: int(terminal[name]) for name in terminal.dtype.names}
        result["sim_flags"] &= (1 << 64) - 1
        march, tlm, pipeline = (group[name][...].reshape(-1) for name in ("march", "tlm", "rtl"))
    for field in ("faulty_val", "ref_val", "abstr_val"):
        require(march.dtype.fields[field][0].itemsize == 4, "architectural values must be 32-bit")
    for field in ("address", "data"):
        require(tlm.dtype.fields[field][0].itemsize == 4, "TLM " + field + " must be 32-bit")
    require(len(pipeline) > 0, "configured pipeline trace is empty")
    for stage in ("if", "id", "ex", "mem", "wb"):
        for field in (stage + "_pc", stage + "_data"):
            require(pipeline.dtype.fields[field][0].itemsize == 4, "pipeline " + field + " must be 32-bit")
    for field in ("trap_pc", "trap_cause", "trap_tval"):
        require(pipeline.dtype.fields[field][0].itemsize == 4, field + " must be 32-bit")
    require(pipeline.dtype.fields["clock_cycle"][0].itemsize == 8, "cycle counter must be 64-bit")
    registers = {
        (chr(int(row["type"])), int(row["id"])):
        {field: int(row[field]) for field in ("faulty_val", "ref_val", "abstr_val", "abstr_valid")}
        for row in march
    }
    stores = []
    for row in tlm:
        if int(row["command"]) != 1 or int(row["response"]) != 1:
            continue
        address, data = int(row["address"]), int(row["data"])
        enables, enable_length = int(row["byte_enable"]), int(row["byte_enable_len"])
        written = {address + i: (data >> (8 * i)) & 255
                   for i in range(int(row["data_length"]))
                   if not enable_length or (enables >> (8 * (i % enable_length))) & 255}
        stores.append(written)
    return result, registers, stores, pipeline


def store_bytes(address, value, size=4):
    return {address + i: (value >> (8 * i)) & 255 for i in range(size)}


def check_state(path, fixture, symbols, injected, late, early_timeout):
    result, registers, stores, pipeline = read_state(path)
    flags = result["sim_flags"]
    require(result["final_pc_iss_valid"] == 0, "dormant ISS final PC marked valid")
    require(all(row["abstr_valid"] == 0 for row in registers.values()), "dormant ISS state marked valid")
    if late:
        error = 0x8000400000000000 if early_timeout else 0x8000100000000000
        require(result["main_ret"] != 0 and flags & error == error, "unreached trigger did not report failure")
        require(not flags & 0x10, "unreached trigger incorrectly reported successful injection")
        require(bool(flags & 0x40000) == early_timeout, "incorrect timeout exit reason")
        if not early_timeout:
            require(flags & 0x10000, "late trigger lost application EBREAK exit reason")
        return {"result": result, "unreached_trigger_failed_cleanly": True}

    require(result["main_ret"] == 0 and not flags & (1 << 63), "simulation reported failure")
    require(flags & 0x8 and flags & 0x10000 and not flags & 0x40000, "expected RTL EBREAK completion")
    require(bool(flags & 0x10) == injected, "incorrect injection-success flag")
    require({index for kind, index in registers if kind == "x"} == set(range(32)), "incomplete GPR dump")
    require(not any(kind == "f" for kind, _ in registers), "RV32IM profile must not report floating-point state")
    require(("i", 0) in registers and ("p", 0) in registers, "missing PC or privilege state")
    expected = {("x", 0): 0, ("p", 0): 3, ("c", 0x301): 0x40101100}
    expected_traps = []
    if fixture == "smoke":
        value = 0x89ABCDF7
        expected.update({("x", 10): 1, ("x", 11): value, ("x", 12): value,
                         ("x", 18): 0x89ABCDF6, ("x", 21): 1, ("x", 22): 1, ("x", 23): 0xCDF7})
        wanted_stores = [(DATA_BASE, value, 4), (DATA_BASE + 4, 1, 1), (DATA_BASE + 6, 0xCDF7, 2),
                         (DATA_BASE + 8, value, 4), (DATA_BASE + 12, 1, 4)]
        done = symbols["smoke_done"]
    elif fixture == "branch_break":
        expected.update({("x", 10): 2, ("x", 11): 0x4252414E})
        wanted_stores = [(DATA_BASE, 2, 4), (DATA_BASE + 4, 0x4252414E, 4)]
        done = symbols["branch_done"]
    elif fixture == "fault_csr":
        value = FAULT_VALUE if injected else VALUE
        expected.update({("x", 10): 1, ("x", 11): value, ("c", 0x340): value})
        wanted_stores = [(DATA_BASE, value, 4), (DATA_BASE + 4, 1, 4)]
        done = symbols["csr_done"]
    elif fixture in ("rv32m", "sacc_mixed"):
        signature = 0x4D504153 if fixture == "rv32m" else 0x53414343
        values = M_RESULTS if fixture == "rv32m" else SACC_RESULTS
        expected.update({("x", 10): 1, ("x", 11): signature})
        wanted_stores = [(DATA_BASE + 4 * index, value, 4)
                         for index, value in enumerate(values + (signature,))]
        done = symbols["m_done" if fixture == "rv32m" else "sacc_done"]
    elif fixture in ILLEGAL_WORDS:
        words = ILLEGAL_WORDS[fixture]
        signature = 0x494C4C32 if fixture == "sacc_disabled" else 0x494C4C37
        values = []
        for index, word in enumerate(words):
            pc = symbols[f"illegal_word{index}"]
            # Capture these CSRs in the trap handler before EBREAK overwrites
            # architectural mcause/mepc. Preserve the illegal word's old rd.
            values.extend((VALUE, 2, pc, word))
            expected_traps.append((pc, 2, word))
        values.append(signature)
        expected.update({("x", 6): VALUE, ("x", 10): 1, ("x", 11): signature,
                         ("x", 12): 2, ("x", 13): expected_traps[-1][0], ("x", 14): words[-1]})
        wanted_stores = [(DATA_BASE + 4 * index, value, 4) for index, value in enumerate(values)]
        done = symbols["illegal_done"]
    else:
        raise ValueError("unknown fixture: " + fixture)
    expected.update({("c", 0x341): done, ("c", 0x342): 3})
    for key, value in expected.items():
        require(registers[key]["faulty_val"] == value,
                f"{key}: expected {value:#x}, got {registers[key]['faulty_val']:#x}")
        if not injected:
            require(registers[key]["ref_val"] == value, f"incorrect reference state for {key}")
    if injected:
        # The common direct-RTL runtime stops the reference after injection.
        # Its CSR value must be intact; its final GPRs need not match the faulty
        # program's later readback and completion instructions.
        require(registers[("c", 0x340)]["ref_val"] == VALUE, "fault modified the reference CSR")
    require(stores == [store_bytes(*store) for store in wanted_stores],
            f"committed data-store sequence differs: {stores}")
    require(any(int(row["event_flags"]) & (1 << 6) for row in pipeline), "no retired instruction in trace")
    illegal_traps = {(int(row["trap_pc"]), int(row["trap_cause"]), int(row["trap_tval"]))
                     for row in pipeline if int(row["event_flags"]) & (1 << 8)
                     and int(row["trap_cause"]) == 2}
    require(illegal_traps == set(expected_traps),
            f"illegal trap PC/cause/value differs: expected {expected_traps}, got {sorted(illegal_traps)}")
    stops = [int(row["wb_pc"]) for row in pipeline
             if int(row["event_flags"]) & (1 << 5)
             and int(row["event_flags"]) & ((1 << 6) | (1 << 7))
             and int(row["wb_data"]) == 0x00100073]
    require(all(pc == done for pc in stops), "wrong-path EBREAK reached architectural writeback")
    return {
        "result": result,
        "checked_registers": {f"{kind}{index}": hex(value) for (kind, index), value in expected.items()},
        "checked_stores": [[hex(address), hex(value), size] for address, value, size in wanted_stores],
        "pipeline_samples": len(pipeline), "writeback_ebreak_pcs": [hex(pc) for pc in stops],
        "checked_illegal_traps": [[hex(pc), cause, hex(word)] for pc, cause, word in expected_traps],
        "reference_mscratch": hex(registers[("c", 0x340)]["ref_val"]),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True, help="built fivp-uquintus executable")
    parser.add_argument("--model-api", type=Path, required=True, help="matching Vuquintus_vrtlmodapi.cpp")
    parser.add_argument("--sources", type=Path, default=SOURCE_ROOT)
    parser.add_argument("--clang", default="clang", help="Clang with RISC-V and LLD support")
    parser.add_argument("--output", type=Path, required=True, help="new directory for generated inputs/results")
    parser.add_argument("--execute", action="store_true", help="execute the prepared simulator commands")
    parser.add_argument("--timeout", type=int, default=30, help="wall seconds per simulator/compiler process")
    parser.add_argument("--cpu-seconds", type=int, default=20, help="CPU seconds per simulator/compiler process")
    parser.add_argument("--max-file-mib", type=int, default=32, help="maximum bytes per output file, in MiB")
    parser.add_argument("--sacc", choices=("off", "on"), default="off",
                        help="SACC setting of the matching FIVP build (default: off)")
    parser.add_argument("--only", nargs="+", choices=[case[0] for case in CASES])
    args = parser.parse_args()
    try:
        cases = profile_cases(args.sacc, args.only)
    except ValueError as error:
        parser.error(str(error))
    require(min(args.timeout, args.cpu_seconds, args.max_file_mib) > 0, "resource limits must be positive")
    binary, sources, api, output = (path.resolve() for path in
                                     (args.binary, args.sources, args.model_api, args.output))
    target = mscratch_target(api)
    output.mkdir(parents=True, exist_ok=False)
    limits = {"wall_seconds": args.timeout, "cpu_seconds": args.cpu_seconds,
              "file_bytes": args.max_file_mib * 1024 * 1024}
    fixture_dir = sources / "tests/uquintus"
    fixtures = tuple(dict.fromkeys(case[1] for case in cases))
    profile = "rv32im_zicsr_sacc_" + args.sacc
    report = {"execute": args.execute, "binary": str(binary), "model_api": str(api),
              "profile": profile,
              "requested_configuration": {"assembler_arch": "rv32im_zicsr", "isa_m": True,
                                "isa_sacc": args.sacc == "on", "sacc_third_source": args.sacc == "on",
                                "isa_f": False, "isa_zfinx": False, "isa_c": False, "xif": False,
                                "cmake_sacc": "FIVP_UQUINTUS_SACC=" + args.sacc.upper()},
              "model_api_sha256": sha(api), "target": target, "target_bit": BIT,
              "limits": limits, "builds": [], "cases": [], "source_sha256": {
                  name: sha(fixture_dir / name) for name in
                  tuple(fixture + ".S" for fixture in fixtures) + ("fixture.ld", "run.py")}}
    dictionary = api.with_name("targetdictionary.hpp")
    if dictionary.is_file():
        report["targetdictionary_sha256"] = sha(dictionary)
    if args.execute:
        report["binary_sha256"] = sha(binary)
    save(output / "results.json", report)
    elfs, symbols = {}, {}
    for fixture in fixtures:
        elf = output / (fixture + ".elf")
        command = [args.clang, "--target=riscv32-unknown-elf", "-march=rv32im_zicsr", "-mabi=ilp32",
                   "-nostdlib", "-fuse-ld=lld", "-Wl,--no-relax", "-Wl,-T," + str(fixture_dir / "fixture.ld"),
                   fixture_dir / (fixture + ".S"), "-o", elf]
        build = run_command(command, output, limits, fixture + ".compile.log")
        report["builds"].append(build)
        save(output / "results.json", report)
        require(build.get("returncode") == 0, "fixture compilation failed; inspect " + fixture + ".compile.log")
        elfs[fixture], symbols[fixture] = elf, elf_symbols(elf)
    for name in ("etiss.ini", "vp.ini"):
        (output / name).write_text((sources / "ini/uquintus" / name).read_text())
    plugins = ("[plugins]\nruntime.mode=instruction_data\nruntime.break=0x00100073\n"
               "runtime.max_cycles=2000\nruntime.logger=stdout\n"
               "pipelinetrace0.trace_ranges=0:2000\n"
               f"tlmtrace.trace_ranges={RAM_BASE + RAM_SIZE - 1:#x}:{RAM_BASE:#x}\n"
               f"tlmtrace.dump_ranges={DATA_BASE + 0x3FF:#x}:{DATA_BASE:#x}\n")
    (output / "plugins.ini").write_text(plugins)
    for name, fixture, reference, injected, late in cases:
        directory = output / name
        directory.mkdir()
        result_file = directory / "result.h5"
        plugin_file = output / "plugins.ini"
        if name == "prearm_timeout":
            plugin_file = directory / "plugins.ini"
            plugin_file.write_text(plugins.replace("runtime.max_cycles=2000", "runtime.max_cycles=10"))
        elif fixture not in ("smoke", "branch_break", "fault_csr"):
            plugin_file = directory / "plugins.ini"
            plugin_file.write_text(plugins.replace("2000", "10000"))
        command = [binary, "--mode", "RTL", "--boot", "NONE", "--converge", "NONE",
                   "--etiss", output / "etiss.ini", "--vp", output / "vp.ini", "--pf", plugin_file,
                   "--elfs", elfs[fixture], "--out", directory, "--h5_out_file", result_file,
                   "--h5_out_group", "run", "--dump_macro_arch"]
        if reference:
            command.append("--reference")
        if injected:
            faults = directory / "fault.xml"
            write_fault(faults, target, late)
            command += ["--faults", faults]
        info = {"name": name, "profile": profile, "command": [str(part) for part in command],
                "elf_sha256": sha(elfs[fixture]), "symbols": symbols[fixture]}
        save(directory / "command.json", info["command"])
        if args.execute:
            with h5py.File(result_file, "w") as handle:
                handle.create_group("run")
            info.update(run_command(command, directory, limits))
            try:
                code = info.get("returncode")
                require(code is not None and (code > 0 if late else code == 0),
                        "expected clean nonzero exit" if late else "simulator failed, signalled or timed out")
                info.update(check_state(result_file, fixture, symbols[fixture], injected, late,
                                        name == "prearm_timeout"))
                info["passed"] = True
            except Exception as error:
                info.update(passed=False, error=str(error))
            info["result_sha256"] = sha(result_file)
        save(directory / "result.json", info)
        report["cases"].append(info)
        save(output / "results.json", report)
    report["passed"] = all(case.get("passed", False) for case in report["cases"]) if args.execute else None
    save(output / "results.json", report)
    print(json.dumps({"cases": len(report["cases"]), "execute": args.execute,
                      "profile": profile, "passed": report["passed"], "results": str(output / "results.json")}))
    return 1 if args.execute and not report["passed"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
