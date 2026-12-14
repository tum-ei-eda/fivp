#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich
"""Validate Uquintus checkpoint continuations by exact adjacent-state comparison.

This never injects faults or uses Dhash. Any rejected link rejects the set.
Run against immutable, fault-free checkpoints made by the same simulator build.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor, wait, FIRST_COMPLETED
import hashlib
import json
import os
from pathlib import Path
import signal
import struct
import subprocess
import sys
import threading
import time

FILES = ('referenceRTL_cpu.bin', 'referenceRTL_replay_cpu.bin', 'memory.bin',
         'referenceRTL_if.bin', 'checkpoint.meta', 'syshashes.bin')
MAGIC = 0x3150435155494646  # checked against the native metadata below
EOS_STOP = (1 << 64) - 1
HDF5_LOCK_RETRY_DELAYS = (0.25, 0.5, 1.0)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def save(path, data):
    path = Path(path)
    temp = path.with_suffix(path.suffix + '.tmp')
    temp.write_text(json.dumps(data, indent=2) + '\n')
    temp.replace(path)


def jobs(value):
    if str(value) == 'auto':
        try:
            return max(1, len(os.sched_getaffinity(0)))
        except (AttributeError, OSError):
            return os.cpu_count() or 1
    result = int(value)
    if result < 1:
        raise argparse.ArgumentTypeError('jobs must be positive or auto')
    return result


def image_files(path):
    result = list(FILES)
    if (path / 'dyn_syshash.bin').exists():
        result.append('dyn_syshash.bin')
    require(all((path / name).is_file() for name in result), 'Incomplete checkpoint: ' + str(path))
    return result


def image_cycle(path):
    raw = (path / 'checkpoint.meta').read_bytes()
    require(len(raw) == 72, 'Invalid checkpoint metadata: ' + str(path))
    words = struct.unpack('<9Q', raw)
    require(words[:2] == (MAGIC, 1), 'Unsupported checkpoint format')
    return words[5]


def plan(checkpoints, terminal_cycle):
    require(all(type(c) is int and 0 <= c < terminal_cycle for c in checkpoints), 'Invalid checkpoint cycles')
    require(len(set(checkpoints)) == len(checkpoints), 'Duplicate checkpoint cycle')
    cycles = sorted(set([0, *checkpoints]))
    # Anchor first so failures at termination are discovered early, not only
    # after all the inexpensive links. Acceptance still requires every probe.
    result = [dict(id=f'{cycles[-1]}-eos', start=cycles[-1], end=terminal_cycle, kind='eos')]
    result += [dict(id=f'{c}-restore', start=c, end=c, kind='restore') for c in cycles if c]
    result += [dict(id=f'{a}-{b}', start=a, end=b, kind='link') for a, b in zip(cycles, cycles[1:])]
    return result


def equal_bytes(left, right):
    with left.open('rb') as a, right.open('rb') as b:
        while True:
            x, y = a.read(1024 * 1024), b.read(1024 * 1024)
            if x != y:
                return False
            if not x:
                return True


def compare_images(actual, expected):
    files = image_files(expected)
    require(set(image_files(actual)) == set(files), 'Checkpoint payload set changed')
    mismatches = [name for name in files if not equal_bytes(actual / name, expected / name)]
    require(not mismatches, 'Checkpoint state mismatch: ' + ', '.join(mismatches))
    return {name: digest(actual / name) for name in files}


def check_marker(capture, job):
    marker = json.loads((capture / 'checkpoint-segment.json').read_text())
    require(marker == dict(schema_version=1,
                           phase='eos_v1' if job['kind'] == 'eos' else 'settled_falling_edge_v1',
                           start_cycle=job['start'], end_cycle=job['end']),
            'Missing or inconsistent checkpoint boundary evidence')


def hdf5_lock_refused(log):
    """Recognize the transient HDF5 EAGAIN lock diagnostic, not arbitrary exits."""
    try:
        with log.open('rb') as stream:
            stream.seek(0, os.SEEK_END)
            stream.seek(max(0, stream.tell() - 65536))
            tail = stream.read()
    except OSError:
        return False
    return (b'HDF5-DIAG' in tail and b'unable to lock file' in tail and
            b'errno = 11' in tail and b'Resource temporarily unavailable' in tail)


def check_probe_budget(cancel, deadline):
    require(not cancel.is_set() and time.monotonic() < deadline,
            'Probe cancelled or wall-time limit exceeded')


def probe_once(args, job, cancel, deadline):
    directory = args.output / job['id']
    directory.mkdir(exist_ok=True)
    expected = args.cro / ('eos' if job['kind'] == 'eos' else str(job['end']))
    result = dict(job, passed=False)
    capture = directory / 'capture'
    # An interrupted/failed probe is retained for diagnosis, never overwritten.
    attempt = 0
    while capture.exists():
        attempt += 1
        capture = directory / f'capture-{attempt}'
    capture.mkdir()
    command = [str(args.binary), '--mode=RTL', '--boot=CHECKPOINT', '--converge=NONE', '--force_rtl',
               '--cro=' + str(args.cro if not job['start'] else args.cro / str(job['start'])),
               '--elfs=' + str(args.elf), '--vp=' + str(args.vp), '--etiss=' + str(args.etiss),
               '--pf=' + str(args.pf), '--out=' + str(capture),
               '--h5_out_file=' + str(capture / 'result.h5'), '--h5_out_group=run',
               '--checkpoint_segment=' + str(EOS_STOP if job['kind'] == 'eos' else job['end'])]
    save(directory / 'command.json', command)
    started = time.monotonic()
    try:
        check_probe_budget(cancel, deadline)
        import h5py
        with h5py.File(capture / 'result.h5', 'x') as handle:
            handle.create_group('run')
        with (capture / 'simulation.log').open('wb') as log:
            check_probe_budget(cancel, deadline)
            process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
            while process.poll() is None:
                remaining = deadline - time.monotonic()
                if remaining <= 0 or cancel.wait(min(.1, remaining)):
                    os.killpg(process.pid, signal.SIGKILL)
                    process.wait()
                    raise ValueError('Probe cancelled or wall-time limit exceeded')
            check_probe_budget(cancel, deadline)
            require(process.returncode == 0, f'Simulator exited with {process.returncode}')
        check_marker(capture, job)
        result['compared_files'] = compare_images(capture / 'checkpoint-segment', expected)
        check_probe_budget(cancel, deadline)
        result['passed'] = True
    except (OSError, ValueError, RuntimeError) as error:
        result['error'] = str(error)
    result.update(seconds=time.monotonic() - started, capture=str(capture.relative_to(args.output)))
    return result


def probe(args, job, cancel):
    """Retry transient HDF5 lock refusals within one wall-time budget."""
    started = time.monotonic()
    deadline = started + args.timeout
    transient_attempts = []
    for delay in (*HDF5_LOCK_RETRY_DELAYS, None):
        result = probe_once(args, job, cancel, deadline)
        log = args.output / result['capture'] / 'simulation.log'
        retryable = (result.get('error') == 'Simulator exited with 1' and
                     hdf5_lock_refused(log) and not cancel.is_set())
        if not retryable or delay is None:
            break
        transient_attempts.append({'capture': result['capture'], 'error': result['error']})
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            result['error'] = 'Probe cancelled or wall-time limit exceeded'
            break
        if cancel.wait(min(delay, remaining)):
            result['error'] = 'Probe cancelled after a transient HDF5 lock refusal'
            break
        if time.monotonic() >= deadline:
            result['error'] = 'Probe cancelled or wall-time limit exceeded'
            break
    result['seconds'] = time.monotonic() - started
    if transient_attempts:
        result['transient_hdf5_lock_attempts'] = transient_attempts
    return result


def validate(directory, checkpoints=None):
    """Recheck a completed certificate and its captures without running RTL."""
    directory = Path(directory).resolve()
    binding = json.loads((directory / 'binding.json').read_text())
    report = json.loads((directory / 'verification.json').read_text())
    identity = hashlib.sha256(json.dumps(binding, sort_keys=True).encode()).hexdigest()
    require(report.get('status') == 'passed' and report.get('identity') == identity,
            'Checkpoint chain is incomplete, failed or belongs to different inputs')
    work = binding['plan']
    require(len(report['probes']) == len(work), 'Missing checkpoint probes')
    require(all(digest(p) == sha for p, sha in binding['sources'].items()), 'Verification inputs changed')
    cro = Path(binding['cro'])
    cycles = sorted({0, *(p['start'] for p in work)}, reverse=True)
    require(report.get('certified_checkpoints') == cycles, 'Invalid certified checkpoint domain')
    if checkpoints is not None:
        require(cycles == sorted(set([0, *checkpoints]), reverse=True), 'Checkpoint chain domain differs')
    records = {p['id']: p for p in report['probes']}
    require(len(records) == len(work), 'Duplicate checkpoint probe')
    for job in work:
        row = records.get(job['id'], {})
        require(row.get('passed') is True and row.get('identity') == identity and
                all(row.get(k) == v for k, v in job.items()), 'Invalid checkpoint link result')
        path = (directory / row['capture']).resolve()
        require(path.is_relative_to(directory), 'Checkpoint capture outside verification directory')
        check_marker(path, job)
        expected = cro / ('eos' if job['kind'] == 'eos' else str(job['end']))
        require(row.get('compared_files') == compare_images(path / 'checkpoint-segment', expected),
                'Checkpoint capture changed')
    return report


def verify(args):
    for key in ('binary', 'cro', 'elf', 'vp', 'etiss', 'pf', 'output'):
        setattr(args, key, Path(getattr(args, key)).resolve())
    require(args.timeout > 0 and args.jobs > 0, 'Positive timeout/jobs required')
    terminal = image_cycle(args.cro / 'eos')
    checkpoints = args.checkpoints
    if checkpoints is None:
        checkpoints = sorted(int(p.name) for p in args.cro.iterdir() if p.is_dir() and p.name.isdigit())
    work = plan(checkpoints, terminal)
    sources = [args.binary, args.elf, args.vp, args.etiss, args.pf, Path(__file__).resolve(), args.cro / 'pc.bin',
               args.cro / 'eos/eos.meta']
    for cp in sorted(set(checkpoints) - {0}):
        path = args.cro / str(cp)
        require(image_cycle(path) == cp, 'Checkpoint directory/cycle mismatch')
        sources += [path / f for f in image_files(path)]
    sources += [args.cro / 'eos' / f for f in image_files(args.cro / 'eos')]
    binding = dict(schema_version=1, method='uquintus_adjacent_serialized_v1', cro=str(args.cro), plan=work,
                   sources={str(p): digest(p) for p in sources})
    identity = hashlib.sha256(json.dumps(binding, sort_keys=True).encode()).hexdigest()
    args.output.mkdir(parents=True, exist_ok=True)
    # Prevent concurrent writers and accidental resume under a different model.
    import fcntl
    with (args.output / 'verify.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        path = args.output / 'binding.json'
        if path.exists():
            require(json.loads(path.read_text()) == binding, 'Verification inputs changed; use a new output directory')
        else:
            save(path, binding)
        report = dict(schema_version=1, method=binding['method'], identity=identity, status='running',
                      planned=len(work), completed=0, probes=[],
                      rtl_cycles=sum(p['end']-p['start'] for p in work),
                      scope='Exact serialized RTL replicas, RAM, bridge/replay state and timing; no Dhash or injected fault')
        save(args.output / 'verification.json', report)
        todo = []
        for job in work:
            result_file = args.output / job['id'] / 'result.json'
            if result_file.exists():
                prior = json.loads(result_file.read_text())
                capture = args.output / prior['capture'] / 'checkpoint-segment'
                # Reuse only independently rechecked captures from this binding.
                if prior.get('identity') == identity and prior.get('passed'):
                    require(all(prior.get(k) == v for k, v in job.items()), 'Cached checkpoint job changed')
                    require(capture.resolve().is_relative_to(args.output), 'Cached capture outside verification directory')
                    check_marker(capture.parent, job)
                    expected = args.cro / ('eos' if job['kind'] == 'eos' else str(job['end']))
                    require(prior.get('compared_files') == compare_images(capture, expected), 'Cached verification capture changed')
                    report['probes'].append(prior)
                    continue
            todo.append(job)
        cancel = threading.Event()
        handlers = {sig: signal.signal(sig, lambda *_: cancel.set()) for sig in (signal.SIGINT, signal.SIGTERM)}
        started = time.monotonic()
        try:
            with ThreadPoolExecutor(max_workers=args.jobs) as executor:
                pending = {}
                remaining = iter(todo)
                def schedule():
                    while len(pending) < args.jobs and not cancel.is_set():
                        job = next(remaining, None)
                        if job is None:
                            break
                        pending[executor.submit(probe, args, job, cancel)] = job
                schedule()
                last_print = 0
                while pending:
                    done, _ = wait(pending, timeout=1, return_when=FIRST_COMPLETED)
                    for future in done:
                        job = pending.pop(future)
                        result = future.result()
                        result['identity'] = identity
                        save(args.output / job['id'] / 'result.json', result)
                        report['probes'].append(result)
                        if not result['passed']:
                            cancel.set()  # No failed checkpoint can be dropped from the chain.
                    report['completed'] = len(report['probes'])
                    if cancel.is_set() or time.monotonic() - last_print >= 5:
                        save(args.output / 'verification.json', report)
                        print(f"Checkpoint chain: {report['completed']}/{len(work)} probes; "
                              f"active={len(pending)} elapsed={time.monotonic()-started:.0f}s", file=sys.stderr, flush=True)
                        last_print = time.monotonic()
                    schedule()
        finally:
            for sig, handler in handlers.items():
                signal.signal(sig, handler)
        report['completed'] = len(report['probes'])
        passed = report['completed'] == len(work) and all(p['passed'] for p in report['probes']) and not cancel.is_set()
        report.update(status='passed' if passed else 'failed', seconds=time.monotonic()-started,
                      certified_checkpoints=sorted(set([0, *checkpoints]), reverse=True) if passed else [])
        # Detect modification while the probes ran; never certify mixed inputs.
        require(all(digest(p) == sha for p, sha in binding['sources'].items()), 'Verification inputs changed during execution')
        save(args.output / 'verification.json', report)
        print(json.dumps({key: report[key] for key in ('status', 'completed', 'planned', 'seconds')}))
        return 0 if passed else 1


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('binary', 'cro', 'elf', 'vp', 'etiss', 'pf', 'output'):
        parser.add_argument('--' + key, type=Path, required=True)
    parser.add_argument('--checkpoints', nargs='+', type=int, required=True,
                        help='Declared restart cycles; cold boot is always included and no rejected checkpoint is removed')
    parser.add_argument('--jobs', type=jobs, default='auto')
    parser.add_argument('--timeout', type=float, default=13000,
                        help='Wall seconds per probe, including retries and backoff')
    args = parser.parse_args(argv)
    try:
        return verify(args)
    except (OSError, ValueError) as error:
        parser.exit(1, f'error: {error}\n')


if __name__ == '__main__':
    raise SystemExit(main())
