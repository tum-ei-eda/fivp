#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Bounded native EOS comparisons against an explicitly captured reference EOS."""

import argparse
import importlib.util
import json
from pathlib import Path
import shutil
import struct

import h5py

from checkpoint import CHECKPOINT, fault_xml
from run import mscratch_target, require, run_command, save, sha

SOURCE = Path(__file__).resolve().parents[2]
MASK64 = (1 << 64) - 1
EOS_MAGIC = 0x31534F4555514946
FIELDS = ("version", "kind", "status", "phase", "final_cc", "reference_cc", "final_pc",
          "reference_pc", "reference_id", "rtl_diff_count", "system_diff_count")


def capture(path):
    with h5py.File(path) as handle:
        group = handle["run"]
        require(len(group["res"]) == 1, "capture must have one terminal result")
        row = group["res"][0]
        final = {name: int(row[name]) for name in row.dtype.names}
        final["sim_flags"] &= MASK64
        require("eos" in group and len(group["eos"]) == 1, "missing unique explicit EOS comparison")
        eos_rows = group["eos"]
        require(set(FIELDS) <= set(eos_rows.dtype.names or ()), "EOS record fields differ")
        require(all(eos_rows.dtype.fields[name][0].kind == "u" and
                    eos_rows.dtype.fields[name][0].itemsize == 8 for name in FIELDS),
                "EOS fields must be unsigned 64-bit integers")
        eos = {name: int(eos_rows[0][name]) for name in FIELDS}
        registers = {f"{chr(int(row['type']))}{int(row['id'])}": int(row["faulty_val"])
                     for row in group["march"][...].reshape(-1)}
        memory = [tuple(int(row[name]) for name in ("start", "end", "hash"))
                  for row in group["mem_hash"][...].reshape(-1)]
        reads = [{name: int(row[name]) for name in row.dtype.names}
                 for row in group["tlm"][...].reshape(-1) if int(row["command"]) == 0]
        writes = [tuple(int(row[name]) for name in ("clock_cycle", "address", "data"))
                  for row in group["tlm"][...].reshape(-1) if int(row["command"]) == 1]
    return {"terminal": final, "eos": eos, "registers": registers,
            "memory_hashes": memory, "reads": reads, "writes": writes}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True, help="crb_cdif_feec fivp-uquintus")
    parser.add_argument("--model-api", type=Path, required=True)
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--sources", type=Path, default=SOURCE)
    parser.add_argument("--output", type=Path, required=True, help="new output directory")
    args = parser.parse_args()
    binary, sources, output = args.binary.resolve(), args.sources.resolve(), args.output.resolve()
    launcher_spec = importlib.util.spec_from_file_location("eos_fixture_launcher", sources / "scripts/simulate.py")
    launcher = importlib.util.module_from_spec(launcher_spec)
    launcher_spec.loader.exec_module(launcher)
    output.mkdir(parents=True, exist_ok=False)
    limits = {"wall_seconds": 45, "cpu_seconds": 35, "file_bytes": 128 * 1024 * 1024}
    (output / "fault.xml").write_text(fault_xml(mscratch_target(args.model_api.resolve())))
    report = {"passed": False, "binary": str(binary), "binary_sha256": sha(binary),
              "model_api_sha256": sha(args.model_api), "cases": [],
              "launcher_sha256": sha(sources / "scripts/simulate.py"),
              "source_sha256": {name: sha(sources / "tests/uquintus" / name)
                                for name in ("eos.py", "eos.S", "fixture.ld")}}
    save(output / "results.json", report)
    vp = output / "vp.ini"
    vp.write_text("[etiss_sc]\nterm.name=uart0\nterm.mode=stdout\ndram.delay_ps=0\n")
    plugins = output / "plugins.ini"
    plugins.write_text("[plugins]\nruntime.mode=instruction_data\nruntime.break=0x00100073\n"
                       "runtime.max_cycles=10000\nruntime.logger=stdout\n"
                       "tlmtrace.trace_ranges=0x80001000:0x80001007\n"
                       "tlmtrace.dump_ranges=0x80001000:0x80001007\n")

    def run(name, elf, options, *, kind=2, status=1, vp_config=vp):
        directory = output / name
        directory.mkdir()
        result_path = directory / "result.h5"
        with h5py.File(result_path, "w") as handle:
            handle.create_group("run")
        command = [binary, "--mode", "RTL", "--etiss", sources / "ini/uquintus/etiss.ini",
                   "--vp", vp_config, "--pf", plugins, "--elfs", elf, "--out", directory,
                   "--h5_out_file", result_path, "--h5_out_group", "run",
                   "--dump_macro_arch", "--hash_memory", "0x80000000:0x800fffff", *options]
        process = run_command(command, directory, limits)
        entry = {"name": name, "expected_status": status, **process}
        report["cases"].append(entry)
        save(output / "results.json", report)
        if status == 4:
            require(process["returncode"] is not None and process["returncode"] > 0,
                    name + ": invalid EOS reference did not fail cleanly")
        else:
            require(process["returncode"] == 0, name + ": process failed; inspect run.log")
        result = capture(result_path)
        entry["result"] = result
        save(output / "results.json", report)
        terminal, eos = result["terminal"], result["eos"]
        require((eos["version"], eos["kind"], eos["status"], eos["phase"]) == (1, kind, status, 1),
                name + ": wrong EOS record version/kind/status/phase")
        require(eos["final_cc"] == terminal["final_cc"] and eos["final_pc"] == terminal["final_pc_faulty"],
                name + ": EOS comparison advanced or misidentified the terminal endpoint")
        require(result["registers"].get("x10") == 1, name + ": architectural answer changed")
        require(any(row["address"] == 0x80001000 and row["data"] == 1 and row["response"] == 1
                    and row["clock_cycle"] == terminal["final_cc"] for row in result["reads"]),
                name + ": EOS comparison changed the application output or dump cycle")
        if status == 4:
            require(terminal["sim_flags"] & (1 << 63), name + ": comparison failure omitted error flag")
        else:
            require(terminal["main_ret"] == 0 and not terminal["sim_flags"] & (1 << 63),
                    name + ": unexpected simulator error")
        return result

    def same_endpoint(reference, result):
        baseline, observed = reference["terminal"], result["eos"]
        require(observed["reference_cc"] == baseline["final_cc"], "comparison selected a nonterminal reference cycle")
        require(observed["reference_pc"] == baseline["final_pc_faulty"], "comparison selected a nonterminal reference PC")
        require(observed["reference_id"] == reference["eos"]["reference_id"], "reference identity changed")

    def clean_match(reference, result):
        same_endpoint(reference, result)
        require(result["eos"]["rtl_diff_count"] == result["eos"]["system_diff_count"] == 0,
                "clean run did not produce explicit empty EOS differences")
        for field in ("final_cc", "final_pc_faulty"):
            require(result["terminal"][field] == reference["terminal"][field], "clean terminal changed: " + field)
        for field in ("registers", "memory_hashes", "writes"):
            require(result[field] == reference[field], "EOS comparison changed clean raw evidence: " + field)

    first_reference = None
    for variant, label in enumerate(("rtl", "ram", "late", "early")):
        build = output / (label + "_input")
        build.mkdir()
        elf = build / "fixture.elf"
        command = [args.clang, "--target=riscv32-unknown-elf", "-march=rv32im_zicsr", "-mabi=ilp32",
                   "-nostdlib", "-fuse-ld=lld", "-Wl,--no-relax", "-DVARIANT=" + str(variant),
                   "-Wl,-T," + str(sources / "tests/uquintus/fixture.ld"),
                   sources / "tests/uquintus/eos.S", "-o", elf]
        compiled = run_command(command, build, limits, "compile.log")
        require(compiled["returncode"] == 0, "fixture compilation failed: " + label)
        cro = build / "checkpoints"
        baseline = run(label + "_reference", elf,
                       ["--reference", "--boot", "CHECKPOINT", "--converge", "NONE", "--cro", cro,
                        "--checkpoint_interval", "16"], kind=1)
        marker = cro / "eos/eos.meta"
        require(marker.is_file() and marker.stat().st_size == 48, "missing complete reference EOS marker")
        words = struct.unpack("<6Q", marker.read_bytes())
        require(words[:3] == (EOS_MAGIC, 1, 1) and words[3:] == (
            baseline["terminal"]["final_cc"], baseline["terminal"]["final_pc_faulty"],
            baseline["eos"]["reference_id"]), "reference EOS marker is not bound to terminal capture")
        snapshot_hashes = {str(path.relative_to(cro)): sha(path) for path in cro.rglob("*") if path.is_file()}
        if first_reference is None:
            first_reference = (elf, cro, baseline)
            clean = run("clean_force_rtl", elf,
                        ["--boot", "NONE", "--converge", "NONE", "--force_rtl", "--cro", cro])
            clean_match(baseline, clean)
            for checkpoint in (0, CHECKPOINT):
                dummy = output / f"dummy_{checkpoint}.xml"
                dummy.write_text(launcher.get_fi_cfg_str(0, 0, checkpoint + 1, dummy=True))
                probe = run(f"clean_checkpoint_{checkpoint}", elf,
                            ["--boot", "CHECKPOINT", "--converge", "NONE", "--force_rtl",
                             "--cro", cro, "--faults", dummy])
                clean_match(baseline, probe)
                require(bool(probe["terminal"]["sim_flags"] & 0x100) == bool(checkpoint),
                        "clean checkpoint probe restored the wrong starting state")
        direct = run(label + "_direct", elf,
                     ["--boot", "NONE", "--converge", "NONE", "--force_rtl", "--cro", cro,
                      "--faults", output / "fault.xml", "--experiment_uid", "11"])
        accelerated = run(label + "_checkpoint", elf,
                          ["--boot", "CHECKPOINT", "--cro", cro / str(CHECKPOINT),
                           "--converge", "TEST_MASK", "--faults", output / "fault.xml",
                           "--experiment_uid", "12"])
        for result in (direct, accelerated):
            same_endpoint(baseline, result)
            require(result["terminal"]["sim_flags"] & 0x10, "fault was not confirmed injected")
            if label == "rtl":
                require(result["eos"]["rtl_diff_count"] > 0, "persistent CSR was absent from EOS RTL difference")
            elif label == "ram":
                require(result["eos"]["system_diff_count"] > 0, "retained RAM corruption was absent from EOS system difference")
            else:
                delta = result["terminal"]["final_cc"] - baseline["terminal"]["final_cc"]
                require(delta > 0 if label == "late" else delta < 0, "fault did not produce intended timing deviation")
        for field in ("final_cc", "final_pc_faulty"):
            require(accelerated["terminal"][field] == direct["terminal"][field], "checkpoint EOS changed terminal: " + field)
        for field in ("registers", "memory_hashes"):
            require(accelerated[field] == direct[field], "checkpoint EOS changed raw evidence: " + field)
        require({str(path.relative_to(cro)): sha(path) for path in cro.rglob("*") if path.is_file()} == snapshot_hashes,
                "comparison modified clean reference checkpoints")

    elf, cro, baseline = first_reference
    delayed_vp = output / "delayed_vp.ini"
    delayed_vp.write_text("[etiss_sc]\nterm.name=uart0\nterm.mode=stdout\ndram.delay_ps=25000\n")
    delayed_cro = output / "delayed_checkpoints"
    delayed_reference = run("delayed_reference", elf,
                            ["--reference", "--boot", "CHECKPOINT", "--converge", "NONE",
                             "--cro", delayed_cro, "--checkpoint_interval", "16"],
                            kind=1, vp_config=delayed_vp)
    delayed_clean = run("delayed_clean_force_rtl", elf,
                        ["--boot", "NONE", "--converge", "NONE", "--force_rtl", "--cro", delayed_cro],
                        vp_config=delayed_vp)
    clean_match(delayed_reference, delayed_clean)

    for mutation, status in (("missing_marker", 3), ("stale_cycle", 4), ("stale_pc", 4), ("stale_phase", 4)):
        altered = output / (mutation + "_reference")
        shutil.copytree(cro, altered)
        marker = altered / "eos/eos.meta"
        if mutation == "missing_marker":
            marker.unlink()
        else:
            words = list(struct.unpack("<6Q", marker.read_bytes()))
            words[{"stale_cycle": 3, "stale_pc": 4, "stale_phase": 2}[mutation]] += 1
            marker.write_bytes(struct.pack("<6Q", *words))
        run(mutation, elf, ["--boot", "NONE", "--converge", "NONE", "--force_rtl", "--cro", altered], status=status)
    report["passed"] = True
    save(output / "results.json", report)
    print(json.dumps({"passed": True, "cases": len(report["cases"]), "report": str(output / "results.json")}))


if __name__ == "__main__":
    main()
