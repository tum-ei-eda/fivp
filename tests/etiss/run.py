#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

"""Exercise unmodified RV32IMACFD instruction decoding and guest traps."""
import argparse
import json
from pathlib import Path
import subprocess

CASES = [
    ("float", [0x40400000]),
    ("compressed_float", [0x3FC00000]),
    ("double", [0, 0x40080000]),
    ("compressed_double", [0, 0x3FF80000]),
    ("atomic", [5, 12]),
    ("reserved_8002", [2, 0]),
    ("compressed_ebreak", [3, 0]),
    ("ebreak", [3, 0]),
]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", required=True, type=Path)
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--jit", choices=["TCCJIT", "GCCJIT"], default="TCCJIT")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    source = Path(__file__).resolve().parent
    args.binary = args.binary.resolve()
    args.output = args.output.resolve()
    results = []
    for index, (name, expected) in enumerate(CASES):
        work = args.output / name
        work.mkdir(parents=True, exist_ok=True)
        elf = work / "program.elf"
        command = [args.clang, "--target=riscv32-unknown-elf", "-march=rv32imafdc_zicsr",
                   "-mabi=ilp32d", "-nostdlib", "-fuse-ld=lld", "-Wl,--no-relax",
                   "-Wl,-T," + str(source / "memory.ld"), "-DCASE=" + str(index),
                   str(source / "isa.S"), "-o", str(elf)]
        compiled = subprocess.run(command, capture_output=True, text=True, timeout=30)
        (work / "compile.log").write_text(compiled.stdout + compiled.stderr)
        if compiled.returncode:
            raise RuntimeError(f"Assembly failed; see {work / 'compile.log'}")
        report = work / "result.json"
        report.unlink(missing_ok=True)
        ini = work / "etiss.ini"
        ini.write_text(f"""[StringConfigurations]
arch.cpu=RV32IMACFD
jit.type={args.jit}
vp.elf_file={elf}
etiss_wd={work / 'jit'}/
fivp.test_result={report}
simple_mem_system.memseg_mode_00=RWX
simple_mem_system.memseg_initelement_00=0x00
[BoolConfigurations]
etiss.load_integrated_libraries=true
etiss.exit_on_loop=false
jit.gcc.cleanup=true
jit.verify=false
simple_mem_system.error_on_seg_mismatch=true
[IntConfigurations]
etiss.loglevel=3
etiss.max_block_size=32
simple_mem_system.memseg_origin_00=0x80000000
simple_mem_system.memseg_length_00=0x10000
""")
        command = [str(args.binary), "-i" + str(ini)]
        try:
            run = subprocess.run(command, cwd=work, capture_output=True, text=True, timeout=10)
            (work / "run.log").write_text(run.stdout + run.stderr)
            observed = json.loads(report.read_text()) if report.exists() else {}
            passed = (run.returncode == 0 and observed.get("completed") is True
                      and observed.get("bound_exceeded") is False
                      and observed.get("observations") == expected)
            result = dict(case=name, passed=passed, expected=expected, observed=observed,
                          process_returncode=run.returncode)
        except subprocess.TimeoutExpired as error:
            (work / "run.log").write_bytes((error.stdout or b"") + (error.stderr or b""))
            result = dict(case=name, passed=False, timeout=True, expected=expected)
        results.append(result)
        print(f"{name}: {'PASS' if result['passed'] else 'FAIL'}", flush=True)
    (args.output / "results.json").write_text(json.dumps(results, indent=2) + "\n")
    return 0 if all(result["passed"] for result in results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
