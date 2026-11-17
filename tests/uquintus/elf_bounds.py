#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

"""Prepare or run ELF loader bounds cases against a unified-SoC Uquintus build.

Use a freshly linked tests/uquintus/smoke.elf at 0x80000080. Generated inputs,
commands and logs stay under --output; this does not change repository tests.
"""

import argparse
import json
from pathlib import Path
import resource
import signal
import struct
import subprocess

RAM_BASE = 0x80000000
RAM_SIZE = 0x100000


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--elf", type=Path, required=True)
    parser.add_argument("--sources", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--execute", action="store_true")
    args = parser.parse_args()
    binary, source, output = (path.resolve() for path in (args.binary, args.sources, args.output))
    output.mkdir(parents=True, exist_ok=False)
    original = args.elf.read_bytes()
    if original[:4] != b"\x7fELF" or original[5] != 1:
        parser.error("--elf must be a little-endian ELF")
    elf64 = original[4] == 2
    if original[4] not in (1, 2):
        parser.error("unsupported ELF class")
    word = "Q" if elf64 else "I"
    phoff = struct.unpack_from("<" + word, original, 32 if elf64 else 28)[0]
    phentsize, phnum = struct.unpack_from("<HH", original, 54 if elf64 else 42)
    offsets = {"address": 24 if elf64 else 12, "file_size": 32 if elf64 else 16,
               "memory_size": 40 if elf64 else 20}
    headers = [phoff + index * phentsize for index in range(phnum)]

    def read(data, header, field):
        return struct.unpack_from("<" + word, data, header + offsets[field])[0]

    loads = [header for header in headers if struct.unpack_from("<I", original, header)[0] == 1]
    populated = [header for header in loads if read(original, header, "file_size") > 4]
    if not populated:
        parser.error("--elf needs a PT_LOAD segment with more than four file bytes")
    for header in loads:
        address, size = read(original, header, "address"), read(original, header, "memory_size")
        if size and not (RAM_BASE <= address and address - RAM_BASE < RAM_SIZE
                         and size <= RAM_SIZE - (address - RAM_BASE)):
            parser.error("--elf is not linked entirely into the new RAM map; regenerate the fixture")
    header = populated[0]

    def mutated(**changes):
        data = bytearray(original)
        for field, value in changes.items():
            struct.pack_into("<" + word, data, header + offsets[field], value)
        return data

    outside = "is outside configured RAM/ROM"
    cases = [
        ("valid", original, None),
        ("old_zero", mutated(address=0), outside),
        ("cross_end", mutated(address=RAM_BASE + RAM_SIZE - 4), outside),
        ("bss_cross_end", mutated(memory_size=RAM_SIZE + 1), outside),
        ("file_gt_mem", mutated(memory_size=read(original, header, "file_size") - 1),
         "has file size greater than memory size"),
        ("address_near_max", mutated(address=(1 << (64 if elf64 else 32)) - 16), outside),
        ("invalid_file", b"not an ELF\n", "Could not load ELF file:"),
        ("missing_file", None, "Could not load ELF file:"),
    ]
    spare = next((entry for entry in headers if entry not in loads
                  and read(original, entry, "file_size") > 1), None)
    if spare is not None:
        data = bytearray(original)
        # Retain the metadata's non-PT_LOAD type and payload; only move its physical address.
        struct.pack_into("<" + word, data, spare + offsets["address"], RAM_BASE + RAM_SIZE - 1)
        cases.append(("nonload_cross_end", data, "has file data beyond configured RAM/ROM"))
        for name, address in (("empty_unmapped", 0), ("empty_at_end", RAM_BASE + RAM_SIZE)):
            data = bytearray(original)
            struct.pack_into("<I", data, spare, 1)
            for field, value in (("address", address), ("file_size", 0), ("memory_size", 0)):
                struct.pack_into("<" + word, data, spare + offsets[field], value)
            cases.append((name, data, None))
    else:
        parser.error("--elf needs non-PT_LOAD metadata with more than one file byte")

    plugin = output / "plugins.ini"
    plugin.write_text("[plugins]\nruntime.mode=instruction_data\nruntime.break=0x00100073\n"
                      "runtime.max_cycles=2000\nruntime.logger=stdout\n")
    results = []

    def limits():
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
        resource.setrlimit(resource.RLIMIT_CPU, (15, 15))

    for name, data, diagnostic in cases:
        directory = output / name
        directory.mkdir(exist_ok=True)
        elf = directory / "input.elf"
        if data is not None:
            elf.write_bytes(data)
        elif elf.exists():
            elf.unlink()
        result_file = directory / "result.h5"
        command = [str(part) for part in (
            binary, "--mode", "RTL", "--boot", "NONE", "--converge", "NONE",
            "--etiss", source / "ini/uquintus/etiss.ini", "--vp", source / "ini/uquintus/vp.ini",
            "--pf", plugin, "--elfs", elf, "--out", directory, "--h5_out_file", result_file,
            "--h5_out_group", "run")]
        (directory / "command.json").write_text(json.dumps(command, indent=2) + "\n")
        result = {"name": name, "expected_diagnostic": diagnostic, "command": command}
        if args.execute:
            import h5py
            with h5py.File(result_file, "w") as handle:
                handle.create_group("run")
            try:
                process = subprocess.run(command, cwd=directory, stdout=subprocess.PIPE,
                                         stderr=subprocess.STDOUT, text=True, timeout=20,
                                         preexec_fn=limits)
                log = process.stdout
                result["returncode"] = process.returncode
                if diagnostic is None:
                    with h5py.File(result_file) as handle:
                        terminal = handle["run/res"][...].reshape(-1)[-1]
                        flags = int(terminal["sim_flags"]) & ((1 << 64) - 1)
                        result["passed"] = (process.returncode == 0 and int(terminal["main_ret"]) == 0
                                            and bool(flags & 0x10000)
                                            and not flags & ((1 << 63) | 0x40000))
                else:
                    result["passed"] = (process.returncode > 0 or process.returncode == -signal.SIGABRT) and diagnostic in log
            except subprocess.TimeoutExpired as error:
                log = error.stdout or b""
                if isinstance(log, bytes):
                    log = log.decode(errors="replace")
                result.update(passed=False, timeout=True)
            (directory / "run.log").write_text(log)
            print(f"{name}: {'PASS' if result['passed'] else 'FAIL'}")
        results.append(result)
    report = {"execute": args.execute, "cases": results,
              "passed": all(case.get("passed", False) for case in results) if args.execute else None}
    (output / "results.json").write_text(json.dumps(report, indent=2) + "\n")
    print(output / "results.json")
    return 1 if args.execute and not report["passed"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
