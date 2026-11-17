#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich
"""Bounded CV32E40S checkpoint continuity regression against direct RTL execution."""
import argparse
import hashlib
import json
from pathlib import Path
import resource
import shutil
import subprocess
import time

import h5py
import numpy as np

HERE = Path(__file__).resolve().parent
LIMITS = {"file_bytes": 4 * 1024 * 1024, "cpu_seconds": 3, "wall_seconds": 6}
# Reset is deasserted at 110 ns (cycle 11). Validate execution after startup:
# the external reset generator's transition is not part of a checkpoint.
CHECKPOINTS = range(13, 36)
STORE_CHECKPOINT = 27


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def save(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n")


def limit_child():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    resource.setrlimit(resource.RLIMIT_FSIZE, (LIMITS["file_bytes"], LIMITS["file_bytes"]))
    resource.setrlimit(resource.RLIMIT_CPU, (LIMITS["cpu_seconds"], LIMITS["cpu_seconds"]))


def execute(command, directory):
    start = time.monotonic()
    save(directory / "command.json", command)
    try:
        with (directory / "run.log").open("w") as log:
            proc = subprocess.run(command, cwd=directory, stdout=log, stderr=subprocess.STDOUT,
                                  timeout=LIMITS["wall_seconds"], preexec_fn=limit_child)
        result = {"returncode": proc.returncode}
    except subprocess.TimeoutExpired:
        result = {"returncode": None, "timeout": LIMITS["wall_seconds"]}
    result["seconds"] = time.monotonic() - start
    return result


def read_result(path):
    with h5py.File(path) as handle:
        return {name: handle["run/" + name][...] for name in ("res", "march", "mem_hash", "tlm")}


def check_completion(result, data, checkpoint=False, baseline=False):
    terminal = data["res"][-1]
    flags = int(terminal["sim_flags"])
    assert result["returncode"] == 0 and int(terminal["main_ret"]) == 0, "simulator failed"
    assert flags >= 0 and flags & 0x80, "missing expected tohost termination"
    if checkpoint:
        assert flags & 0x100, "checkpoint was not restored"
    registers = {(chr(int(row["type"])), int(row["id"])): int(row["faulty_val"]) for row in data["march"]}
    assert registers[("x", 10)] == 1, "fixture did not complete successfully"
    assert registers[("x", 18)] == 0x123, "fixture's independent register result changed"
    assert registers[("x", 7)] == 0x23456789 and registers[("x", 29)] == 0x23456789, "store/load result changed"
    assert {(int(row["start"]), int(row["end"])) for row in data["mem_hash"]} == {(0x80000800, 0x80000803), (0x80001000, 0x80001007)}, "missing RAM hash range"
    if baseline:
        writes = data["tlm"][data["tlm"]["command"] == 1]
        assert [(int(row["address"]), int(row["data"]), int(row["data_length"]), int(row["response"])) for row in writes] == [
            (0x80000800, 0x23456789, 4, 1), (0x80001000, 1, 4, 1)], "missing or incorrect baseline stores"
        reads = data["tlm"][(data["tlm"]["command"] == 0) & (data["tlm"]["address"] == 0x80000800)]
        assert len(reads) == 1 and int(reads[0]["data"]) == 0x23456789 and int(reads[0]["response"]) == 1, "missing baseline loadback"


def compare_restoration(before, after, tick):
    assert np.array_equal(before["march"][["type", "id", "faulty_val"]],
                          after["march"][["type", "id", "faulty_val"]]), "architectural state changed"
    assert np.array_equal(before["mem_hash"], after["mem_hash"]), "RAM contents changed"
    for field in ("final_cc", "final_pc_faulty"):
        assert int(before["res"][-1][field]) == int(after["res"][-1][field]), field + " changed"
    suffix = before["tlm"][before["tlm"]["clock_cycle"] >= tick]
    actual = after["tlm"]
    counts = {}
    # The fixture/linker reserve <0x80000800 for instructions and >=0x80000800 for data.
    # TLM records do not carry a core or port ID. Compare each known port in
    # order: same-delta interleaving of independent ports is not architectural.
    # No sorting or deduplication: dropped/repeated/reordered data effects fail.
    for port in ("instruction", "data"):
        expected_port = suffix[suffix["address"] < 0x80000800] if port == "instruction" else suffix[suffix["address"] >= 0x80000800]
        actual_port = actual[actual["address"] < 0x80000800] if port == "instruction" else actual[actual["address"] >= 0x80000800]
        assert np.array_equal(expected_port, actual_port), port + " transaction suffix changed"
        counts[port] = len(actual_port)
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--memory-delay-ps", type=int, default=0)
    parser.add_argument("--execute", action="store_true", help="run prepared inputs and all assertions")
    args = parser.parse_args()
    args.binary = args.binary.resolve()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    (out / "vp.ini").write_text("[etiss_sc]\ncpu.boot_addr=0x80000080\nrom.enabled=false\n"
                                "dram.start=0x80000000\ndram.size=0x100000\n"
                                "term.mode=stdout\nvp.freq_ps=10000\ndram.delay_ps=" + str(args.memory_delay_ps) + "\n")
    (out / "pf.ini").write_text("[plugins]\nruntime.max_cycles=200\nruntime.logger=stdout\n"
                                "tlmtrace.logger=tlm.csv\ntlmtrace.trace_ranges=0x80000000:0x800fffff\n"
                                "tlmtrace.terminate_ranges=0x80001000:0x80001007\npipelinetrace0.trace_ranges=\n"
                                "pipelinetrace0.logger=pipeline.csv\npipelinetrace1.logger=reference.csv\n")
    (out / "etiss.ini").write_text("[StringConfigurations]\narch.cpu=RV32IMACFD\njit.type=TCCJIT\n"
                                   "[BoolConfigurations]\netiss.load_integrated_libraries=true\n"
                                   "[IntConfigurations]\netiss.loglevel=3\narch.cpu_cycle_time_ps=10000\n"
                                   "etiss.cpu_quantum_ps=1000000\nvp.entry_point=0x80000080\n")
    build = [args.clang, "--target=riscv32-unknown-elf", "-march=rv32i_zicsr", "-mabi=ilp32", "-nostdlib",
             "-fuse-ld=lld", "-Wl,--no-relax", "-Wl,-T," + str(HERE / "checkpoint.ld"),
             str(HERE / "checkpoint.S"), "-o", str(out / "checkpoint.elf")]
    subprocess.run(build, check=True, timeout=30, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    save(out / "build-command.json", build)
    common = [str(args.binary), "--vp", str(out / "vp.ini"), "--pf", str(out / "pf.ini"),
              "--etiss", str(out / "etiss.ini"), "--elfs", str(out / "checkpoint.elf"), "--mode", "RTL",
              "--converge", "NONE", "--dump_macro_arch", "--h5_out_group", "run", "--experiment_uid", "0",
              "--hash_memory", "0x80000800:0x80000803;0x80001000:0x80001007"]
    report = {"binary": str(args.binary), "binary_sha256": sha(args.binary), "elf_sha256": sha(out / "checkpoint.elf"),
              "sources_sha256": {p.name: sha(p) for p in (HERE / "checkpoint.S", HERE / "checkpoint.ld", Path(__file__))},
              "limits": LIMITS, "memory_delay_ps": args.memory_delay_ps, "restores": [], "negative_controls": [],
              "scope": "Fixture-level no-mutation checkpoint continuity; dummy target does not test fault efficacy."}
    save(out / "report.json", report)
    if not args.execute:
        print("Inputs prepared. Add --execute with a fresh output directory to run.")
        return 0

    def run(name, options):
        directory = out / name
        directory.mkdir()
        result_file = directory / "result.h5"
        with h5py.File(result_file, "w") as handle:
            handle.create_group("run")
        command = common + ["--out", str(directory), "--h5_out_file", str(result_file)] + options
        result = execute(command, directory)
        result.update({"name": name, "result_file": str(result_file), "result_sha256": sha(result_file)})
        try:
            data = read_result(result_file)
            check_completion(result, data, "--cro" in options and "--reference" not in options,
                             baseline=options == ["--boot", "NONE"])
            result["functional_passed"] = True
        except Exception as error:
            result["functional_passed"] = False
            result["error"] = repr(error)
            data = None
        save(directory / "result.json", result)
        return result, data

    baseline, expected = run("uninterrupted", ["--boot", "NONE"])
    report["uninterrupted"] = baseline
    save(out / "report.json", report)
    assert baseline["functional_passed"], "uninterrupted execution fails; this configuration cannot validate checkpoints"
    creation, _ = run("create", ["--boot", "CHECKPOINT", "--reference", "--cro", str(out / "create/cro"),
                                   "--checkpoint_interval", "1", "--start_checkpoint", str(CHECKPOINTS.start),
                                   "--end_checkpoint", str(CHECKPOINTS.stop - 1)])
    report["creation"] = creation
    save(out / "report.json", report)
    assert creation["functional_passed"], "checkpoint creation failed"
    snapshots = out / "create/cro"
    assert {int(p.name) for p in snapshots.iterdir() if p.is_dir()} == set(CHECKPOINTS), "missing checkpoint(s)"
    for tick in CHECKPOINTS:
        for name in ("referenceRTL_cpu.bin", "referenceRTL_if.bin", "memory.bin"):
            assert (snapshots / str(tick) / name).stat().st_size > 0, "empty snapshot component"
        assert (snapshots / str(tick) / "referenceRTL_if.bin").stat().st_size == 55, "unexpected S interface format"

    def restore(name, snapshot, tick):
        fault = out / (name + ".xml")
        # ETISS XML variable values are hexadecimal, including fivp::clock.
        fault.write_text('<faults><definitions><fault name="no_mutation"><triggers><trigger type="META_COUNTER">'
                         '<count>1</count><trigger type="VARIABLEVALUE"><injector>rtl</injector><field>fivp::clock</field>'
                         f'<value>{tick + 1:x}</value></trigger></trigger></triggers><actions><action type="BITFLIP">'
                         '<injector>rtl</injector><field>__FIVP_DUMMY_TARGET__</field><bit>0</bit></action></actions>'
                         '</fault></definitions><initial><fault_ref name="no_mutation"/></initial></faults>')
        return run(name, ["--boot", "CHECKPOINT", "--cro", str(snapshot), "--force_rtl", "--faults", str(fault)])

    for tick in CHECKPOINTS:
        result, data = restore("restore" + str(tick), snapshots / str(tick), tick)
        try:
            assert result["functional_passed"], result.get("error")
            result["transaction_counts"] = compare_restoration(expected, data, tick)
            result["passed"] = True
        except Exception as error:
            result["passed"] = False
            result["error"] = repr(error)
        report["restores"].append(result)
        save(out / "report.json", report)

    for name in ("legacy_record", "missing_sidebands"):
        directory = out / name
        directory.mkdir()
        shutil.copyfile(snapshots / "pc.bin", directory / "pc.bin")
        shutil.copytree(snapshots / str(STORE_CHECKPOINT), directory / str(STORE_CHECKPOINT))
        interface_file = directory / str(STORE_CHECKPOINT) / "referenceRTL_if.bin"
        contents = interface_file.read_bytes()
        interface_file.write_bytes(contents[4:35] if name == "legacy_record" else contents[:35] + bytes(20))
        result, _ = restore("reject_" + name, directory / str(STORE_CHECKPOINT), STORE_CHECKPOINT)
        log = (out / ("reject_" + name) / "run.log").read_text()
        if name == "legacy_record":
            result["passed"] = result["returncode"] is not None and result["returncode"] > 0 and "incomplete or incompatible OBI interface record" in log
        else:
            # A rejected snapshot may stop before producing any TLM records.
            try:
                with h5py.File(result["result_file"]) as handle:
                    flags = int(handle["run/res"][-1]["sim_flags"])
                result["sim_flags"] = flags
                result["passed"] = (result["returncode"] is not None and result["returncode"] >= 0
                                    and not result["functional_passed"] and bool(flags & 0x200000))
            except Exception as error:
                result["passed"] = False
                result["error"] = repr(error)
        report["negative_controls"].append(result)
    report["passed"] = (len(report["restores"]) == len(CHECKPOINTS) and all(x["passed"] for x in report["restores"])
                         and all(x["passed"] for x in report["negative_controls"]))
    save(out / "report.json", report)
    print(json.dumps({"passed": report["passed"], "restores": sum(x["passed"] for x in report["restores"]),
                      "negative_controls": sum(x["passed"] for x in report["negative_controls"])}))
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
