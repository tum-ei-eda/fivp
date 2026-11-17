#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Bounded native Uquintus CRB/CMSK/CDIF+FEEC regression, not a campaign."""

import argparse
from contextlib import contextmanager
import json
from pathlib import Path
import signal
import shutil
import socket
import struct
import subprocess
import sys
import time

import h5py

from run import mscratch_target, require, run_command, save, sha

SOURCE = Path(__file__).resolve().parents[2]
MASK64 = (1 << 64) - 1
VALUE = 0x12345678
FAULT_VALUE = VALUE ^ (1 << 5)
FAULT_CYCLE = 120
CHECKPOINT = 96


def fault_xml(target, bit=5):
    return (
        '<faults><definitions><fault name="csr_bit5"><triggers>'
        '<trigger type="META_COUNTER"><count>1</count>'
        '<trigger type="VARIABLEVALUE"><injector>rtl</injector>'
        f'<field>fivp::clock</field><value>{FAULT_CYCLE:x}</value>'
        '</trigger></trigger></triggers><actions>'
        '<action type="BITFLIP"><injector>rtl</injector>'
        f'<field>{target}</field><bit>{bit}</bit></action></actions>'
        '</fault></definitions><initial><fault_ref name="csr_bit5"/>'
        '</initial></faults>\n'
    )


@contextmanager
def server(binary, directory):
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    command = [str(binary), str(port), str(directory / "dhash.h5")]
    with (directory / "dhash.log").open("w") as log:
        process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 10
            while True:
                require(process.poll() is None, "Dhash server exited before becoming ready")
                try:
                    with socket.create_connection(("127.0.0.1", port), timeout=.1):
                        break
                except OSError:
                    require(time.monotonic() < deadline, "Dhash startup timed out")
                    time.sleep(.05)
            yield port
        finally:
            if process.poll() is None:
                process.send_signal(signal.SIGINT)
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


def read_result(path):
    with h5py.File(path) as handle:
        group = handle["run"]
        terminal = group["res"][...].reshape(-1)[-1]
        result = {name: int(terminal[name]) for name in terminal.dtype.names}
        result["sim_flags"] &= MASK64
        converged = bool(result["sim_flags"] & 0x44)
        if not converged:
            require(all(name in group for name in ("march", "mem_hash", "tlm")),
                    "completed simulation is missing architectural or memory output")
        result["registers"] = {
            f"{chr(int(row['type']))}{int(row['id'])}": int(row["faulty_val"])
            for row in (group["march"][...].reshape(-1) if "march" in group else ())
        }
        result["memory_hashes"] = [tuple(int(row[name]) for name in ("start", "end", "hash"))
                                   for row in (group["mem_hash"][...].reshape(-1) if "mem_hash" in group else ())]
        result["stores"] = [tuple(int(row[name]) for name in
                                  ("clock_cycle", "address", "data", "data_length", "byte_enable", "byte_enable_len"))
                            for row in (group["tlm"][...].reshape(-1) if "tlm" in group else ())
                            if int(row["command"]) == 1 and int(row["response"]) == 1]
        if "dhash" in group:
            result["dhash"] = [{name: int(row[name]) for name in row.dtype.names}
                               for row in group["dhash"][...].reshape(-1)]
    require(result["main_ret"] == 0 and not result["sim_flags"] & (1 << 63), "simulator reported failure")
    require(result["final_pc_iss_valid"] == 0, "dormant ISS final PC marked valid")
    return result


def same_completion(direct, restored):
    require(direct["final_cc"] == restored["final_cc"], "restored completion cycle differs from direct RTL")
    require(direct["registers"] == restored["registers"], "restored architectural state differs from direct RTL")
    require(direct["memory_hashes"] == restored["memory_hashes"], "restored full RAM differs from direct RTL")
    require([row for row in direct["stores"] if row[0] > CHECKPOINT] ==
            [row for row in restored["stores"] if row[0] > CHECKPOINT],
            "ordered committed stores differ after checkpoint")
    require(restored["sim_flags"] & 0x100 and restored["sim_flags"] & 0x10,
            "checkpoint restoration or actual fault injection was not successful")


def require_ram_only_difference(path):
    rows = {"rtl": {}, "sys": {}}
    with h5py.File(path) as handle:
        def collect(name, obj):
            kind = name.rsplit("/", 1)[-1]
            if isinstance(obj, h5py.Dataset) and kind in rows:
                rows[kind].update({int(row["time"]): row["diff"] for row in obj[...]})
        handle.visititems(collect)
    ram_only_cycles = []
    for cycle in rows["sys"].keys() - rows["rtl"].keys():
        addresses = [int(row["target_id"]) | int(row["word_id"]) << 16
                     for row in rows["sys"][cycle]]
        if 0x80001000 in addresses:
            ram_only_cycles.append(cycle)
    require(ram_only_cycles, "no checkpoint demonstrated a retained RAM difference after RTL reconverged")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True, help="crb_cdif_feec fivp-uquintus")
    parser.add_argument("--dhash-server", type=Path, required=True)
    parser.add_argument("--model-api", type=Path, required=True)
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--sacc", choices=("off", "on"), default="off",
                        help="matching build setting; ON executes native SACC in the checkpointed prefix")
    parser.add_argument("--output", type=Path, required=True, help="new directory")
    parser.add_argument("--sources", type=Path, default=SOURCE)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    sources = args.sources.resolve()
    limits = {"wall_seconds": 45, "cpu_seconds": 35, "file_bytes": 128 * 1024 * 1024}
    target = mscratch_target(args.model_api.resolve())
    (output / "fault.xml").write_text(fault_xml(target))
    (output / "fault6.xml").write_text(fault_xml(target, 6))
    report = {"binary": str(args.binary.resolve()), "binary_sha256": sha(args.binary), "sacc": args.sacc,
              "model_api_sha256": sha(args.model_api), "target": target,
              "checkpoint_cycle": CHECKPOINT, "fault_cycle": FAULT_CYCLE, "cases": [],
              "source_sha256": {name: sha(sources / "tests/uquintus" / name)
                                for name in ("checkpoint.py", "checkpoint.S", "fixture.ld")},
              "elf_sha256": {}}
    save(output / "results.json", report)

    def run(name, common, options):
        directory = output / name
        directory.mkdir()
        result_path = directory / "result.h5"
        with h5py.File(result_path, "w") as handle:
            handle.create_group("run")
        if "--mro" in options:
            # FIVP's campaign preparation normally creates the shared HDF5
            # container before individual experiments append their differences.
            with h5py.File(options[options.index("--mro") + 1], "w"):
                pass
        command = [args.binary.resolve(), *common, "--out", directory,
                   "--h5_out_file", result_path, "--h5_out_group", "run",
                   "--dump_macro_arch", "--hash_memory", "0x80000000:0x800fffff", *options]
        process = run_command(command, directory, limits)
        info = {"name": name, **process}
        report["cases"].append(info)
        save(output / "results.json", report)
        require(process["returncode"] == 0, name + ": process failed, inspect run.log")
        result = read_result(result_path)
        info["result"] = result
        info["passed"] = True
        save(output / "results.json", report)
        return result

    def reject_checkpoint(name, common, checkpoint, corruption):
        directory = output / name
        directory.mkdir()
        broken = directory / "checkpoints"
        shutil.copytree(checkpoint, broken / str(CHECKPOINT))
        shutil.copyfile(checkpoint.parent / "pc.bin", broken / "pc.bin")
        image = broken / str(CHECKPOINT)
        if corruption == "missing_replay":
            (image / "referenceRTL_replay_cpu.bin").unlink()
        elif corruption == "missing_core":
            (image / "referenceRTL_cpu.bin").unlink()
        elif corruption == "missing_metadata":
            (image / "checkpoint.meta").unlink()
        elif corruption == "truncated_memory":
            (image / "memory.bin").write_bytes(b"\0")
        elif corruption == "trailing_interface":
            with (image / "referenceRTL_if.bin").open("ab") as stream:
                stream.write(b"\0")
        elif corruption == "wrong_platform":
            data = bytearray((image / "checkpoint.meta").read_bytes())
            data[24] ^= 1  # RAM size, after magic/version/base.
            (image / "checkpoint.meta").write_bytes(data)
        else:
            raise ValueError(corruption)
        result_path = directory / "result.h5"
        with h5py.File(result_path, "w") as handle:
            handle.create_group("run")
        command = [args.binary.resolve(), *common, "--out", directory,
                   "--h5_out_file", result_path, "--h5_out_group", "run",
                   "--boot", "CHECKPOINT", "--cro", image, "--converge", "NONE", "--force_rtl",
                   "--faults", output / "fault.xml"]
        process = run_command(command, directory, limits)
        info = {"name": name, "expected_rejection": corruption, **process}
        report["cases"].append(info)
        save(output / "results.json", report)
        require(process["returncode"] is not None and process["returncode"] > 0,
                "malformed checkpoint did not fail cleanly: " + corruption)
        with h5py.File(result_path) as handle:
            row = handle["run/res"][...].reshape(-1)[-1]
            flags = int(row["sim_flags"]) & MASK64
            require(flags & (1 << 63) and not flags & 0x100,
                    "malformed checkpoint reported a successful restoration")
        info["passed"] = True
        save(output / "results.json", report)

    for delay in (0, 25000):
        for variant in ((0, 1, 2) if delay == 0 else (0, 1)):
            masked, ram_only = variant == 1, variant == 2
            tag = f"delay{delay}_" + ("ram_only" if ram_only else "masked" if masked else "persistent")
            directory = output / tag
            directory.mkdir()
            elf = directory / "fixture.elf"
            command = [args.clang, "--target=riscv32-unknown-elf", "-march=rv32im_zicsr", "-mabi=ilp32",
                       "-nostdlib", "-fuse-ld=lld", "-Wl,--no-relax", "-DMASKED=" + str(variant),
                       "-DSACC=" + str(int(args.sacc == "on")),
                       "-Wl,-T," + str(sources / "tests/uquintus/fixture.ld"),
                       sources / "tests/uquintus/checkpoint.S", "-o", elf]
            build = run_command(command, directory, limits, "compile.log")
            require(build["returncode"] == 0, "fixture compilation failed")
            report["elf_sha256"][tag] = sha(elf)
            vp = directory / "vp.ini"
            vp.write_text("[etiss_sc]\nterm.name=uart0\nterm.mode=stdout\n" + f"dram.delay_ps={delay}\n")
            plugins = directory / "plugins.ini"
            plugins.write_text(
                "[plugins]\nruntime.mode=instruction_data\nruntime.break=0x00100073\n"
                "runtime.max_cycles=10000\nruntime.logger=stdout\n"
                "pipelinetrace0.trace_ranges=0:10000\n"
                "tlmtrace.trace_ranges=0x800fffff:0x80000000\n"
                "tlmtrace.dump_ranges=0x8000100b:0x80001000\n")
            common = ["--mode", "RTL", "--etiss", sources / "ini/uquintus/etiss.ini",
                      "--vp", vp, "--pf", plugins, "--elfs", elf]
            cro = directory / "checkpoints"
            with server(args.dhash_server.resolve(), directory) as port:
                dhash = ["--dhash_host_address", "127.0.0.1", "--dhash_host_port", str(port)]
                reference = run(tag + "_reference", common,
                                ["--reference", "--boot", "CHECKPOINT", "--converge", "NONE",
                                 "--cro", cro, "--checkpoint_interval", "16", *dhash])
                require(reference["sim_flags"] & 0x200, "reference did not construct checkpoints")
                require((cro / str(CHECKPOINT) / "referenceRTL_if.bin").is_file(), "missing chosen checkpoint")
                snapshot = (cro / str(CHECKPOINT) / "referenceRTL_if.bin").read_bytes()
                words = struct.unpack("<" + "Q" * (len(snapshot) // 8), snapshot)
                require(words[1] == 1, "unexpected checkpoint interface version")
                require(words[2] == (1 if delay else 2),
                        "chosen checkpoint did not capture the intended pending instruction response phase")
                if delay:
                    require(words[5] > 0, "delayed checkpoint omitted the remaining response latency")
                direct = run(tag + "_direct", common,
                             ["--boot", "NONE", "--converge", "NONE", "--force_rtl",
                              "--faults", output / "fault.xml", "--experiment_uid", "1"])
                restored_options = ["--boot", "CHECKPOINT", "--cro", cro / str(CHECKPOINT),
                                    "--faults", output / "fault.xml"]
                restored = run(tag + "_restored", common,
                               [*restored_options, "--converge", "NONE", "--force_rtl", "--experiment_uid", "2"])
                same_completion(direct, restored)
                if delay == 0 and variant == 0:
                    for corruption in ("missing_core", "missing_replay", "missing_metadata", "truncated_memory",
                                       "trailing_interface", "wrong_platform"):
                        reject_checkpoint("reject_" + corruption, common, cro / str(CHECKPOINT), corruption)
                expected = 0 if ram_only else VALUE if masked else FAULT_VALUE
                require(direct["registers"]["x11"] == expected, "wrong injected result")
                if args.sacc == "on":
                    require(reference["registers"]["x12"] == 128 and direct["registers"]["x12"] == 128,
                            "native SACC prefix did not accumulate exactly 128 increments")
                if masked:
                    require(direct["memory_hashes"] == reference["memory_hashes"], "masked fault changed memory")
                first = run(tag + "_feec_first", common,
                            [*restored_options, "--converge", "TEST_MASK", "--experiment_uid", "11",
                             "--mro", directory / "diff-first.h5", *dhash])
                if masked:
                    require(first["sim_flags"] & 4, "overwritten CSR fault was not checkpoint-masked")
                else:
                    same_completion(direct, first)
                    require(not first["sim_flags"] & 0x44, "first persistent fault incorrectly reused another run")
                    if ram_only:
                        require_ram_only_difference(directory / "diff-first.h5")
                    repeated = run(tag + "_feec_repeat", common,
                                   [*restored_options, "--converge", "TEST_MASK", "--experiment_uid", "12",
                                    "--mro", directory / "diff-repeat.h5", *dhash])
                    require(repeated["sim_flags"] & 0x40, "repeated persistent fault did not hit Dhash")
                    require(repeated.get("dhash") and repeated["dhash"][-1]["match_exp_id"] == 11,
                            "Dhash hit did not resolve to the validated same-fault run")
                    require((directory / "diff-first.h5").stat().st_size > 0, "checkpoint differences were not retained")
                    different = run(tag + "_feec_different", common,
                                    ["--boot", "CHECKPOINT", "--cro", cro / str(CHECKPOINT),
                                     "--faults", output / "fault6.xml", "--converge", "TEST_MASK",
                                     "--experiment_uid", "13", "--mro", directory / "diff-different.h5", *dhash])
                    require(not different["sim_flags"] & 0x44,
                            "different persistent fault incorrectly reused an inequivalent run")
                    require(different["registers"]["x11"] == (0 if ram_only else VALUE ^ (1 << 6)),
                            "wrong different-fault result")
                    require(different["memory_hashes"] != direct["memory_hashes"],
                            "different faults unexpectedly produced equal final RAM")
    report["passed"] = True
    save(output / "results.json", report)
    print(json.dumps({"passed": True, "cases": len(report["cases"]), "report": str(output / "results.json")}))


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"checkpoint regression failed: {error}", file=sys.stderr)
        raise
