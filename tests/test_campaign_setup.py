"""Campaign preparation/copy regressions with synthetic simulator results.

The generated target module and simulator calls are mocked; HDF5 creation,
configuration copying, target translation and checkpoint consolidation are real.
"""

import contextlib
import io
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import Mock, call, patch

import h5py
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import copy_campaign
import prepare_campaign
import simulate
import td


TARGETS = [dict(id=0, name='register', size=2, ubit_start=0, ubit_end=1)]
UBITS = {0: (0, 'register', 0), 1: (0, 'register', 1)}


class CampaignSetup(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.executable = self.root / 'fivp-cv32e40p'
        self.executable.touch()
        self.elf = self.root / 'target.elf'
        self.elf.touch()
        self.ini = self.root / 'ini'
        self.ini.mkdir()
        for name in ('vp.ini', 'etiss.ini', 'vrtl.ini'):
            (self.ini / name).touch()

    def reference(self, env, config, *, h5_file_path, h5_group_path):
        # Opening independently verifies that setup has closed its writer.
        with h5py.File(h5_file_path, 'a') as h5:
            group = h5[h5_group_path]
            group['res'] = np.array([[0, 8, 20, 128, 128, 128]], dtype='u8')
        return '', '', 0

    def prepare_args(self, out, *extra):
        return ['prepare_campaign.py', '-scc', '0', '-ecc', '1', '-N', '4',
                '-fivp', str(self.executable), '-elf', str(self.elf),
                '-ini', str(self.ini), '-o', str(out), '-cro_scc', '0',
                '-cro_ecc', '20', '-cro_int', '10', '-skipcp', *extra]

    def invoke(self, module, argv, *, targets=TARGETS, reference=None):
        with contextlib.ExitStack() as stack:
            stack.enter_context(patch.object(sys, 'argv', argv))
            stack.enter_context(patch.object(td, 'get_target_id_map', return_value=targets))
            stack.enter_context(patch.object(td, 'get_target_ubit_map', return_value=UBITS))
            stack.enter_context(patch.object(simulate, 'run_reference',
                                            side_effect=reference or self.reference))
            stack.enter_context(contextlib.redirect_stdout(io.StringIO()))
            stack.enter_context(contextlib.redirect_stderr(io.StringIO()))
            return module.main()

    def create_source(self, *extra):
        out = self.root / 'source'
        self.assertEqual(self.invoke(prepare_campaign, self.prepare_args(out, *extra)), 0)
        return out / 'campaign.hdf5'

    def copy_args(self, source, out, *extra):
        return ['copy_campaign.py', '-cpy', str(source), '-o', str(out), *extra]

    def test_prepare_plain_campaign_covers_full_inclusive_space_without_duplicates(self):
        source = self.create_source()
        with h5py.File(source, 'r') as h5:
            actual = {(int(row['ubit']), int(row['cycle'])) for row in h5['exps_cfgs']}
            self.assertEqual(actual, {(0, 0), (0, 1), (1, 0), (1, 1)})
            self.assertEqual(len(h5['exps_cfgs']), 4)
            self.assertEqual(h5['env_config'].attrs['clock_start'], 0)
            self.assertEqual(h5['env_config'].attrs['number_of_experiments'], 4)
            self.assertNotIn('dhash_path', h5['env_config'].attrs)
            self.assertIn('res', h5['REF/DAT'])

    def test_exhaustive_single_cycle_records_real_population(self):
        source = self.create_source('-N', '-1', '-scc', '2', '-ecc', '2')
        with h5py.File(source, 'r') as h5:
            self.assertEqual(h5['env_config'].attrs['number_of_experiments'], 2)
            np.testing.assert_array_equal(h5['exps_cfgs']['cycle'], [2, 2])
            np.testing.assert_array_equal(h5['exps_cfgs']['bit_offset'], [0, 1])

    def test_impossible_population_and_invalid_ranges_do_not_truncate_existing_campaign(self):
        out = self.root / 'output'
        out.mkdir()
        campaign = out / 'campaign.hdf5'
        campaign.write_bytes(b'existing campaign')
        for extra in (['-N', '5'], ['-ecc', '-1'], ['-scc', '-1'], ['-cro_int', '0']):
            with self.subTest(extra=extra), self.assertRaises(SystemExit) as error:
                self.invoke(prepare_campaign, self.prepare_args(out, *extra))
            self.assertEqual(error.exception.code, 2)
            self.assertEqual(campaign.read_bytes(), b'existing campaign')

    def test_reference_failure_returns_failure_before_checkpoint_verification(self):
        out = self.root / 'failed'
        argv = self.prepare_args(out)
        argv.remove('-skipcp')
        with patch.object(simulate, 'run_checkpoint') as checkpoint:
            self.assertEqual(self.invoke(prepare_campaign, argv,
                                         reference=lambda *a, **k: ('', 'failure', 7)), 1)
        checkpoint.assert_not_called()

    def test_non_numeric_checkpoint_directories_are_ignored_and_failed_runs_need_no_result(self):
        def reference(env, config, **kwargs):
            for name in ('5', 'faulty-10', 'notes'):
                (Path(env['cro_path']) / name).mkdir()
            return self.reference(env, config, **kwargs)

        argv = self.prepare_args(self.root / 'checkpoints')
        argv.remove('-skipcp')
        with patch.object(simulate, 'run_checkpoint', return_value=('', 'failure', 7)) as run:
            self.assertEqual(self.invoke(prepare_campaign, argv, reference=reference), 1)
        self.assertEqual(run.call_count, 1)
        self.assertEqual(run.call_args.args[1], 5)

    def test_successful_checkpoint_result_is_consolidated_and_temp_file_removed(self):
        def reference(env, config, **kwargs):
            (Path(env['cro_path']) / '5').mkdir()
            return self.reference(env, config, **kwargs)

        def checkpoint(env, cycle, *, h5_file_path, h5_group_path):
            with h5py.File(h5_file_path, 'a') as h5:
                h5[h5_group_path]['res'] = np.array([[0, 0x108, 20, 128, 0, 128]], dtype='u8')
            return '', '', 0

        out = self.root / 'checkpoints'
        argv = self.prepare_args(out)
        argv.remove('-skipcp')
        with patch.object(simulate, 'run_checkpoint', side_effect=checkpoint) as run:
            self.assertEqual(self.invoke(prepare_campaign, argv, reference=reference), 0)
        with h5py.File(out / 'campaign.hdf5', 'r') as h5:
            np.testing.assert_array_equal(h5['REF/CHECKPOINTS/DAT_5/res'][()],
                                          [[0, 0x108, 20, 128, 0, 128]])
        self.assertFalse(Path(run.call_args.kwargs['h5_file_path']).exists())

    def test_plain_copy_remains_plain_and_honors_single_checkpoint_override(self):
        source = self.create_source()
        out = self.root / 'copy'
        self.assertEqual(self.invoke(copy_campaign,
                                    self.copy_args(source, out, '-cro_scc', '1')), 0)
        with h5py.File(out / 'campaign.hdf5', 'r') as copied, h5py.File(source, 'r') as original:
            np.testing.assert_array_equal(copied['exps_cfgs'][()], original['exps_cfgs'][()])
            self.assertNotIn('dhash_path', copied['env_config'].attrs)
            self.assertEqual(copied['env_config'].attrs['cro_path'], str(out / 'cro'))
            self.assertEqual(copied['REF'].attrs['checkpoint_reference_start'], 1)
            self.assertEqual(copied['REF'].attrs['checkpoint_reference_interval'], 10)

    def test_copy_rejects_source_as_destination_before_truncation(self):
        source = self.create_source()
        before = source.read_bytes()
        with self.assertRaises(SystemExit) as error:
            self.invoke(copy_campaign, self.copy_args(source, source.parent))
        self.assertEqual(error.exception.code, 2)
        self.assertEqual(source.read_bytes(), before)

    def test_copy_regenerates_checkpoints_in_destination_without_changing_source(self):
        source = self.create_source()
        source_checkpoint = source.parent / 'cro/10'
        source_checkpoint.mkdir()
        (source_checkpoint / 'state').write_text('original checkpoint')
        before = source.read_bytes()

        def reference(env, config, **kwargs):
            checkpoint = Path(env['cro_path']) / '10'
            checkpoint.mkdir(exist_ok=True)
            (checkpoint / 'state').write_text('copied reference checkpoint')
            return self.reference(env, config, **kwargs)

        out = self.root / 'isolated'
        self.assertEqual(self.invoke(copy_campaign, self.copy_args(source, out), reference=reference), 0)
        self.assertEqual((source_checkpoint / 'state').read_text(), 'original checkpoint')
        self.assertEqual((out / 'cro/10/state').read_text(), 'copied reference checkpoint')
        self.assertEqual(source.read_bytes(), before)

    def test_copy_translates_different_dictionary_sizes_by_target_name(self):
        source = self.create_source()
        out = self.root / 'translated'
        targets = [dict(id=0, name='new', size=3, ubit_start=0, ubit_end=2),
                   dict(id=1, name='register', size=2, ubit_start=3, ubit_end=4)]
        self.assertEqual(self.invoke(copy_campaign, self.copy_args(source, out), targets=targets), 0)
        with h5py.File(out / 'campaign.hdf5', 'r') as h5:
            np.testing.assert_array_equal(h5['exps_cfgs']['target_id'], [1, 1, 1, 1])
            np.testing.assert_array_equal(h5['exps_cfgs']['ubit'], [3, 3, 4, 4])
            np.testing.assert_array_equal(h5['exps_cfgs']['cycle'], [0, 1, 0, 1])

    def test_copy_rejects_missing_or_shrunk_destination_targets(self):
        source = self.create_source()
        for name, size, message in [('missing', 2, 'missing target'),
                                    ('register', 1, 'outside destination target')]:
            with self.subTest(name=name, size=size), self.assertRaisesRegex(ValueError, message):
                self.invoke(copy_campaign, self.copy_args(source, self.root / name),
                            targets=[dict(id=0, name=name, size=size, ubit_start=0, ubit_end=size - 1)])

    def test_copy_legacy_zero_start_attributes(self):
        source = self.create_source()
        with h5py.File(source, 'a') as h5:
            del h5['env_config'].attrs['clock_start']
            del h5['REF'].attrs['checkpoint_reference_start']
        out = self.root / 'legacy'
        self.assertEqual(self.invoke(copy_campaign, self.copy_args(source, out)), 0)
        with h5py.File(out / 'campaign.hdf5', 'r') as h5:
            self.assertEqual(h5['env_config'].attrs['clock_start'], 0)
            self.assertEqual(h5['REF'].attrs['checkpoint_reference_start'], 0)

    def test_copy_reference_failure_returns_failure(self):
        source = self.create_source()
        self.assertEqual(self.invoke(copy_campaign, self.copy_args(source, self.root / 'failed-copy'),
                                     reference=lambda *a, **k: ('', '', 7)), 1)

    def test_dhash_server_is_reaped_when_reference_raises(self):
        source = self.create_source()
        with h5py.File(source, 'a') as h5:
            h5['env_config'].attrs['dhash_path'] = str(source.parent / 'dhash.h5')
        cases = [(prepare_campaign, self.prepare_args(self.root / 'dhash-prepare', '-dhash')),
                 (copy_campaign, self.copy_args(source, self.root / 'dhash-copy'))]
        for module, argv in cases:
            process = Mock()
            process.poll.return_value = None
            process.wait.side_effect = [subprocess.TimeoutExpired('server', 1), None]
            with self.subTest(module=module.__name__), patch('subprocess.Popen', return_value=process) as launch, \
                    patch('simulate.get_tcp_port', return_value=23456):
                with self.assertRaisesRegex(RuntimeError, 'reference failed'):
                    self.invoke(module, argv, reference=Mock(side_effect=RuntimeError('reference failed')))
            process.send_signal.assert_called_once_with(signal.SIGINT)
            process.kill.assert_called_once_with()
            self.assertEqual(process.wait.call_args_list, [call(timeout=1), call()])
            self.assertEqual(launch.call_args.kwargs['stderr'], subprocess.STDOUT)
            self.assertTrue(launch.call_args.kwargs['stdout'].closed)

    def test_verbose_dhash_server_can_finish_writing_before_reference_returns(self):
        source = self.create_source()
        with h5py.File(source, 'a') as h5:
            h5['env_config'].attrs['dhash_path'] = str(source.parent / 'dhash.h5')
        cases = [(prepare_campaign, self.prepare_args(self.root / 'verbose-prepare', '-dhash')),
                 (copy_campaign, self.copy_args(source, self.root / 'verbose-copy'))]
        launch_process = subprocess.Popen
        for module, argv in cases:
            marker = self.root / (module.__name__ + '.written')
            server_code = (
                'import pathlib, signal, sys, time; '
                'signal.signal(signal.SIGINT, lambda *_: sys.exit(0)); '
                'sys.stdout.write("x" * 1048576); sys.stdout.flush(); '
                'pathlib.Path(sys.argv[1]).touch(); time.sleep(30)'
            )

            def launch(command, **kwargs):
                return launch_process([sys.executable, '-c', server_code, str(marker)], **kwargs)

            def reference(env, config, **kwargs):
                deadline = time.monotonic() + 5
                while not marker.exists() and time.monotonic() < deadline:
                    time.sleep(0.01)
                self.assertTrue(marker.exists(), 'Dhash output blocked before reference completion')
                self.assertEqual(env['dhash_host_address'], '127.0.0.1')
                return self.reference(env, config, **kwargs)

            with self.subTest(module=module.__name__), patch('subprocess.Popen', side_effect=launch), \
                    patch('simulate.get_tcp_port', return_value=23456), patch('logging.info'):
                self.assertEqual(self.invoke(module, argv, reference=reference), 0)

    def test_copy_can_disable_inherited_dhash(self):
        source = self.create_source()
        with h5py.File(source, 'a') as h5:
            h5['env_config'].attrs['dhash_path'] = str(source.parent / 'dhash.h5')
        out = self.root / 'disabled'
        with patch('subprocess.Popen') as server:
            self.assertEqual(self.invoke(copy_campaign, self.copy_args(source, out, '-no-dhash')), 0)
        server.assert_not_called()
        with h5py.File(out / 'campaign.hdf5', 'r') as h5:
            self.assertNotIn('dhash_path', h5['env_config'].attrs)

    def test_relative_output_paths_are_stored_absolutely(self):
        previous = os.getcwd()
        try:
            os.chdir(self.root)
            self.assertEqual(self.invoke(prepare_campaign, self.prepare_args('relative')), 0)
        finally:
            os.chdir(previous)
        with h5py.File(self.root / 'relative/campaign.hdf5', 'r') as h5:
            for key in ('output_directory', 'cro_path', 'mro_path'):
                self.assertTrue(Path(h5['env_config'].attrs[key]).is_absolute())


if __name__ == '__main__':
    unittest.main()
