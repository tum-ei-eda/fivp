#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Native checkpoint-chain controls, including delayed transactions and rejection."""
import argparse
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import sys

import h5py


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=Path, required=True)
    parser.add_argument('--clang', required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    script = root / 'scripts/verify_checkpoints.py'
    spec = importlib.util.spec_from_file_location('checkpoint_chain', script)
    verifier = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(verifier)
    elf = output / 'fixture.elf'
    subprocess.run([args.clang, '--target=riscv32-unknown-elf', '-march=rv32im_zicsr', '-mabi=ilp32',
                    '-nostdlib', '-fuse-ld=lld', '-Wl,--no-relax', '-DVARIANT=0',
                    '-Wl,-T,' + str(root / 'tests/uquintus/fixture.ld'),
                    str(root / 'tests/uquintus/eos.S'), '-o', str(elf)], check=True)
    results = []
    for delay in (0, 5000):
        base = output / str(delay)
        base.mkdir()
        vp = base / 'vp.ini'
        vp.write_text(f'[etiss_sc]\nterm.name=uart0\nterm.mode=stdout\ndram.delay_ps={delay}\n')
        pf = base / 'plugins.ini'
        pf.write_text('[plugins]\nruntime.mode=instruction_data\nruntime.break=0x00100073\nruntime.max_cycles=10000\n')
        (base / 'reference').mkdir()
        cro = base / 'cro'
        capture = base / 'reference.h5'
        with h5py.File(capture, 'x') as h5:
            h5.create_group('run')
        command = [str(args.binary.resolve()), '--mode=RTL', '--boot=CHECKPOINT', '--converge=NONE', '--reference',
                   '--checkpoint_interval=16', '--cro=' + str(cro), '--elfs=' + str(elf),
                   '--etiss=' + str(root / 'ini/uquintus/etiss.ini'), '--vp=' + str(vp), '--pf=' + str(pf),
                   '--out=' + str(base / 'reference'), '--h5_out_file=' + str(capture), '--h5_out_group=run']
        with (base / 'reference.log').open('w') as log:
            subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=30)
        def run(name, checkpoint_root=cro, cycles=(0, 16, 32, 96, 128), expect=True):
            target = base / name
            cmd = [sys.executable, str(script), '--binary', str(args.binary.resolve()), '--elf', str(elf),
                   '--cro', str(checkpoint_root), '--vp', str(vp), '--pf', str(pf),
                   '--etiss', str(root / 'ini/uquintus/etiss.ini'), '--output', str(target),
                   '--jobs', '2', '--timeout', '15', '--checkpoints', *map(str, cycles)]
            with (base / (name + '.log')).open('a') as log:
                result = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, timeout=90)
            report = json.loads((target / 'verification.json').read_text())
            require((result.returncode == 0) == expect and (report['status'] == 'passed') == expect,
                    f'{name}: unexpected result; see {target}')
            if expect:
                verifier.validate(target, list(cycles))
            else:
                require(report['certified_checkpoints'] == [], 'Rejected set was partially certified')
            results.append(dict(delay=delay, test=name, expected_pass=expect, seconds=report['seconds']))
            return target
        successful = run('clean')
        timestamps = {p: p.stat().st_mtime_ns for p in successful.glob('*/capture/result.h5')}
        run('clean')  # Resume must retain all passed captures.
        require(timestamps == {p: p.stat().st_mtime_ns for p in timestamps}, 'Resume reran successful probes')
        if delay == 0:
            last = max(int(p.name) for p in cro.iterdir() if p.name.isdigit())
            run('termination_boundary_rejected', cycles=(0, last), expect=False)
        damaged = base / 'damaged'
        shutil.copytree(cro, damaged)
        path = damaged / '96/referenceRTL_if.bin'
        path.write_bytes(path.read_bytes()[:-1])
        run('truncated_bridge', damaged, expect=False)
        eos_bad = base / 'eos_bad'
        shutil.copytree(cro, eos_bad)
        path = eos_bad / 'eos/memory.bin'
        data = bytearray(path.read_bytes()); data[0] ^= 1; path.write_bytes(data)
        run('wrong_eos_memory', eos_bad, expect=False)
    (output / 'results.json').write_text(json.dumps(dict(passed=True, tests=results), indent=2)+'\n')
    print(json.dumps(dict(passed=True, controls=len(results), output=str(output))))


if __name__ == '__main__':
    main()
