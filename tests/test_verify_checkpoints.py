#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
import importlib.util
import h5py
import json
from pathlib import Path
import struct
import tempfile
import threading
import unittest
from types import SimpleNamespace
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('verify_checkpoints', Path(__file__).resolve().parents[1] / 'scripts/verify_checkpoints.py')
v = importlib.util.module_from_spec(spec)
spec.loader.exec_module(v)


class CheckpointChainTests(unittest.TestCase):
    def test_only_transient_hdf5_lock_failure_retries(self):
        lock_log = (b'HDF5-DIAG: Error detected in HDF5\n'
                    b'unable to lock file, errno = 11, '
                    b"error message = 'Resource temporarily unavailable'\n")
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            args = SimpleNamespace(output=root, cro=root / 'cro', binary=Path('/bin/true'),
                                   elf=root / 'program.elf', vp=root / 'vp.ini',
                                   etiss=root / 'etiss.ini', pf=root / 'plugins.ini', timeout=10)
            job = dict(id='10-20', start=10, end=20, kind='link')
            calls = []

            class FinishedProcess:
                def __init__(self, command, stdout, **_):
                    calls.append(command)
                    self.returncode = 1 if len(calls) == 1 else 0
                    stdout.write(lock_log if self.returncode else b'completed\n')

                def poll(self):
                    return self.returncode

            with patch.object(v.subprocess, 'Popen', FinishedProcess), \
                 patch.object(v, 'check_marker'), \
                 patch.object(v, 'compare_images', return_value={'state': 'digest'}):
                result = v.probe(args, job, threading.Event())
            self.assertTrue(result['passed'])
            self.assertEqual(len(calls), 2)
            self.assertEqual(result['capture'], '10-20/capture-1')
            self.assertEqual(result['transient_hdf5_lock_attempts'][0]['capture'],
                             '10-20/capture')
            self.assertTrue((root / '10-20/capture/simulation.log').is_file())

    def test_non_lock_failure_does_not_retry(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            args = SimpleNamespace(output=root, cro=root / 'cro', binary=Path('/bin/true'),
                                   elf=root / 'program.elf', vp=root / 'vp.ini',
                                   etiss=root / 'etiss.ini', pf=root / 'plugins.ini', timeout=10)
            job = dict(id='10-20', start=10, end=20, kind='link')
            calls = []

            class FailedProcess:
                def __init__(self, command, stdout, **_):
                    calls.append(command)
                    self.returncode = 1
                    stdout.write(b'Checkpoint state mismatch\n')

                def poll(self):
                    return self.returncode

            with patch.object(v.subprocess, 'Popen', FailedProcess):
                result = v.probe(args, job, threading.Event())
            self.assertFalse(result['passed'])
            self.assertEqual(result['error'], 'Simulator exited with 1')
            self.assertEqual(len(calls), 1)

    def test_chain_covers_all_intervals_and_roundtrips(self):
        work = v.plan([100, 0, 25], 121)
        self.assertEqual(work[0], dict(id='100-eos', start=100, end=121, kind='eos'))
        self.assertEqual([(p['start'], p['end']) for p in work if p['kind']=='link'], [(0,25),(25,100)])
        self.assertEqual([p['start'] for p in work if p['kind']=='restore'], [25,100])
        self.assertEqual(sum(p['end']-p['start'] for p in work), 121)

    def test_invalid_domain(self):
        for checkpoints in ([1,1], [-1], [True], [122], [121]):
            with self.assertRaises(ValueError):
                v.plan(checkpoints,121)

    def test_cold_boot_only(self):
        self.assertEqual(v.plan([0], 10), [dict(id='0-eos',start=0,end=10,kind='eos')])

    def test_full_payload_mismatch_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            a,b=(Path(temp)/name for name in ('a','b'))
            a.mkdir();b.mkdir()
            for name in v.FILES:
                (a/name).write_bytes(b'payload');(b/name).write_bytes(b'payload')
            self.assertEqual(set(v.compare_images(a,b)),set(v.FILES))
            for name in v.FILES:
                (a/name).write_bytes(b'corrupted')
                with self.assertRaisesRegex(ValueError, 'state mismatch'):
                    v.compare_images(a,b)
                (a/name).write_bytes(b'payload')
            (a/'dyn_syshash.bin').write_bytes(b'0')
            with self.assertRaisesRegex(ValueError,'payload set'):
                v.compare_images(a,b)

    def test_boundary_marker_rejects_wrong_phase_or_cycle(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            job = dict(kind='link', start=10, end=20)
            marker = dict(schema_version=1, phase='settled_falling_edge_v1', start_cycle=10, end_cycle=20)
            path = root / 'checkpoint-segment.json'
            path.write_text(json.dumps(marker))
            v.check_marker(root, job)
            for key, value in (('phase', 'eos_v1'), ('start_cycle', 0), ('end_cycle', 21)):
                path.write_text(json.dumps(dict(marker, **{key: value})))
                with self.assertRaisesRegex(ValueError, 'boundary evidence'):
                    v.check_marker(root, job)

    def test_metadata_version_and_length(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp);p=root/'checkpoint.meta'
            p.write_bytes(struct.pack('<9Q',v.MAGIC,1,0,0,0,123,0,0,0))
            self.assertEqual(v.image_cycle(root),123)
            p.write_bytes(p.read_bytes()+b'x')
            with self.assertRaises(ValueError):v.image_cycle(root)
            p.write_bytes(struct.pack('<9Q',0,1,0,0,0,123,0,0,0))
            with self.assertRaises(ValueError):v.image_cycle(root)


class ProbeRetryBudgetTests(unittest.TestCase):
    LOCK_LOG = (b'HDF5-DIAG: Error detected in HDF5\n'
                b'unable to lock file, errno = 11, '
                b"error message = 'Resource temporarily unavailable'\n")

    class ClockEvent:
        def __init__(self):
            self.now = 0.0
            self.cancel_at = None
            self.cancelled = False
            self.waits = []

        def is_set(self):
            return self.cancelled

        def wait(self, seconds):
            if self.cancelled:
                return True
            self.waits.append(seconds)
            target = self.now + seconds
            if self.cancel_at is not None and self.cancel_at <= target:
                self.now = self.cancel_at
                self.cancelled = True
            else:
                self.now = target
            return self.cancelled

    class Process:
        def __init__(self, clock, duration, code, pid):
            self.clock = clock
            self.finished_at = clock.now + duration
            self.exit_code = code
            self.returncode = None
            self.pid = pid
            self.waited = False

        def poll(self):
            if self.returncode is None and self.clock.now + 1e-12 >= self.finished_at:
                self.returncode = self.exit_code
            return self.returncode

        def wait(self):
            self.waited = True
            return self.returncode

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.args = SimpleNamespace(output=self.root, cro=self.root / 'cro',
                                    binary=Path('/bin/true'), elf=self.root / 'program.elf',
                                    vp=self.root / 'vp.ini', etiss=self.root / 'etiss.ini',
                                    pf=self.root / 'plugins.ini', timeout=1.0)
        self.job = dict(id='10-20', start=10, end=20, kind='link')
        expected = self.args.cro / '20'
        expected.mkdir(parents=True)
        for name in v.FILES:
            (expected / name).write_bytes(b'checkpoint payload')
        self.clock = self.ClockEvent()
        self.outcomes = []
        self.processes = []
        self.launch_times = []
        self.killed = []
        self.launch_delay = 0.0
        for patcher in (patch.object(v.time, 'monotonic', lambda: self.clock.now),
                        patch.object(v.subprocess, 'Popen', self.launch),
                        patch.object(v.os, 'killpg', self.kill)):
            patcher.start()
            self.addCleanup(patcher.stop)

    def launch(self, command, stdout, **_):
        duration, code = self.outcomes[len(self.processes)]
        self.launch_times.append(self.clock.now)
        self.clock.now += self.launch_delay
        process = self.Process(self.clock, duration, code, 100 + len(self.processes))
        self.processes.append(process)
        stdout.write(self.LOCK_LOG if code == 1 else b'completed\n')
        if code == 0:
            capture = Path(stdout.name).parent
            actual = capture / 'checkpoint-segment'
            actual.mkdir()
            for name in v.FILES:
                (actual / name).write_bytes(b'checkpoint payload')
            (capture / 'checkpoint-segment.json').write_text(json.dumps(dict(
                schema_version=1, phase='settled_falling_edge_v1',
                start_cycle=10, end_cycle=20)))
        return process

    def kill(self, pid, sig):
        self.killed.append((pid, sig))
        next(p for p in self.processes if p.pid == pid).returncode = -sig

    def assert_budget_failure(self, result):
        self.assertFalse(result['passed'])
        self.assertIn('wall-time limit exceeded', result['error'])

    def test_retry_uses_remaining_budget_and_preserves_captures(self):
        self.outcomes = [(0.3, 1), (2.0, 0)]
        result = v.probe(self.args, self.job, self.clock)
        self.assert_budget_failure(result)
        self.assertEqual(len(self.processes), 2)
        self.assertAlmostEqual(self.launch_times[1], 0.55)
        self.assertAlmostEqual(result['seconds'], self.args.timeout)
        self.assertEqual(self.killed, [(self.processes[1].pid, v.signal.SIGKILL)])
        self.assertTrue(self.processes[1].waited)
        self.assertEqual(result['capture'], '10-20/capture-1')
        self.assertEqual(result['transient_hdf5_lock_attempts'][0]['capture'],
                         '10-20/capture')
        for capture in ('capture', 'capture-1'):
            self.assertTrue((self.root / '10-20' / capture / 'simulation.log').is_file())

    def test_timeout_during_backoff_does_not_launch_retry(self):
        self.args.timeout = 0.2
        self.outcomes = [(0.0, 1)]
        result = v.probe(self.args, self.job, self.clock)
        self.assert_budget_failure(result)
        self.assertEqual(len(self.processes), 1)
        self.assertAlmostEqual(result['seconds'], 0.2)
        self.assertEqual(self.clock.waits, [0.2])

    def test_lock_failures_stop_after_four_attempts(self):
        self.args.timeout = 10.0
        self.outcomes = [(0.0, 1)] * 4
        result = v.probe(self.args, self.job, self.clock)
        self.assertFalse(result['passed'])
        self.assertEqual(result['error'], 'Simulator exited with 1')
        self.assertEqual(len(self.processes), 4)
        self.assertEqual(len(result['transient_hdf5_lock_attempts']), 3)
        self.assertEqual(result['capture'], '10-20/capture-3')
        self.assertAlmostEqual(result['seconds'], 1.75)

    def test_cancellation_during_backoff_does_not_launch_retry(self):
        self.outcomes = [(0.0, 1)]
        self.clock.cancel_at = 0.1
        result = v.probe(self.args, self.job, self.clock)
        self.assertFalse(result['passed'])
        self.assertIn('cancelled', result['error'])
        self.assertEqual(len(self.processes), 1)
        self.assertAlmostEqual(result['seconds'], 0.1)
        self.assertEqual(self.killed, [])

    def test_cancellation_kills_and_reaps_running_process(self):
        self.outcomes = [(2.0, 1)]
        self.clock.cancel_at = 0.04
        result = v.probe(self.args, self.job, self.clock)
        self.assertFalse(result['passed'])
        self.assertIn('cancelled', result['error'])
        self.assertEqual(len(self.processes), 1)
        self.assertEqual(self.killed, [(self.processes[0].pid, v.signal.SIGKILL)])
        self.assertTrue(self.processes[0].waited)
        self.assertAlmostEqual(result['seconds'], 0.04)

    def test_cancelled_probe_does_not_launch_process(self):
        self.clock.cancelled = True
        result = v.probe(self.args, self.job, self.clock)
        self.assertFalse(result['passed'])
        self.assertIn('cancelled', result['error'])
        self.assertEqual(self.processes, [])
        self.assertTrue((self.root / result['capture']).is_dir())

    def test_setup_time_counts_toward_budget(self):
        save = v.save

        def slow_save(*args):
            save(*args)
            self.clock.now += 2.0

        with patch.object(v, 'save', side_effect=slow_save):
            result = v.probe(self.args, self.job, self.clock)
        self.assert_budget_failure(result)
        self.assertEqual(self.processes, [])

    def test_late_completed_process_cannot_pass(self):
        self.outcomes = [(0.0, 0)]
        self.launch_delay = 2.0
        result = v.probe(self.args, self.job, self.clock)
        self.assert_budget_failure(result)
        self.assertEqual(len(self.processes), 1)

    def test_validation_time_counts_toward_budget(self):
        self.outcomes = [(0.0, 0)]
        compare_images = v.compare_images

        def slow_comparison(*args):
            compared = compare_images(*args)
            self.clock.now += 2.0
            return compared

        with patch.object(v, 'compare_images', side_effect=slow_comparison):
            result = v.probe(self.args, self.job, self.clock)
        self.assert_budget_failure(result)
        self.assertEqual(len(self.processes), 1)
        self.assertAlmostEqual(result['seconds'], 2.0)


if __name__=='__main__':unittest.main()
