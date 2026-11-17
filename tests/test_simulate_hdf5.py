"""Exercise the simulation entry points against a small native HDF5 producer."""

from pathlib import Path
import json
import shlex
import signal
import subprocess
import sys
import tempfile
import textwrap
import unittest
from unittest.mock import Mock, patch
import xml.etree.ElementTree as ET

import h5py
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import simulate


class DhashServer(unittest.TestCase):
    def test_disabled_server_does_not_launch(self):
        with patch('subprocess.Popen') as launch:
            with simulate.running_dhash_server(None):
                pass
        launch.assert_not_called()

    def test_log_does_not_use_a_pipe_and_cleanup_runs_on_failure(self):
        process = Mock()
        process.poll.return_value = None
        with patch('subprocess.Popen', return_value=process) as launch, patch('logging.info') as log_info:
            with self.assertRaisesRegex(RuntimeError, 'campaign failed'):
                with simulate.running_dhash_server(['fake-dhash', '1234']):
                    output = launch.call_args.kwargs['stdout']
                    self.assertGreaterEqual(output.fileno(), 0)
                    output.write(b'output\xff\n' * 10000)
                    raise RuntimeError('campaign failed')
        process.send_signal.assert_called_once_with(signal.SIGINT)
        process.wait.assert_called_once_with(timeout=5)
        self.assertTrue(output.closed)
        log_info.assert_any_call('[Dhash Server] output: %s', 'output\ufffd\n' * 10000)

    def test_timeout_kills_and_reaps_process(self):
        process = Mock()
        process.poll.return_value = None
        process.wait.side_effect = [subprocess.TimeoutExpired('fake-dhash', 5), None]
        with patch('subprocess.Popen', return_value=process):
            with simulate.running_dhash_server(['fake-dhash']):
                pass
        process.kill.assert_called_once_with()
        self.assertEqual(process.wait.call_count, 2)

    def test_exited_server_is_not_signalled(self):
        process = Mock()
        process.poll.return_value = 0
        with patch('subprocess.Popen', return_value=process):
            with simulate.running_dhash_server(['fake-dhash']):
                pass
        process.send_signal.assert_not_called()
        process.kill.assert_not_called()

    def test_ready_server_is_probed_before_caller_runs(self):
        from contextlib import nullcontext
        process = Mock()
        process.poll.return_value = None
        with patch('subprocess.Popen', return_value=process), \
                patch('socket.create_connection', return_value=nullcontext()) as connect:
            with simulate.running_dhash_server(['fake-dhash'], ready_address=('127.0.0.1', 2345)):
                connect.assert_called_once()
                self.assertEqual(connect.call_args.args[0], ('127.0.0.1', 2345))
        process.send_signal.assert_called_once_with(signal.SIGINT)

    def test_server_exit_before_ready_rejects_and_never_enters_caller(self):
        process = Mock()
        process.poll.return_value = 7
        with patch('subprocess.Popen', return_value=process), patch('socket.create_connection') as connect:
            with self.assertRaisesRegex(ChildProcessError, 'exited before'):
                with simulate.running_dhash_server(['fake-dhash'], ready_address=('127.0.0.1', 2345)):
                    self.fail('caller entered before server readiness')
        connect.assert_not_called()
        process.send_signal.assert_not_called()

    def test_unready_server_is_bounded_and_reaped(self):
        process = Mock()
        process.poll.return_value = None
        with patch('subprocess.Popen', return_value=process), \
                patch('socket.create_connection', side_effect=ConnectionRefusedError), \
                patch('time.monotonic', side_effect=[0, 0, 0.03, 0.11]), patch('time.sleep'):
            with self.assertRaisesRegex(TimeoutError, 'did not become ready'):
                with simulate.running_dhash_server(['fake-dhash'], ready_address=('127.0.0.1', 2345),
                                                    startup_timeout=0.1):
                    self.fail('caller entered with unavailable server')
        process.send_signal.assert_called_once_with(signal.SIGINT)
        process.wait.assert_called_once_with(timeout=5)


FAKE_SIMULATOR = r'''
import json
import sys
from pathlib import Path
import h5py
import numpy as np

args = dict(arg[2:].split('=', 1) for arg in sys.argv[1:] if '=' in arg)
out = Path(args['out'])
(out / 'artifact.txt').write_text('simulator diagnostic')
# Logged CSV artifacts must not be parsed or substituted for native HDF5 data.
(out / 'pipeline_0.csv').write_text('not a campaign dataset')
(out / 'uart0_0.csv').write_text('not a campaign dataset')
if 'fake-no-output' not in args:
    with h5py.File(args['h5_out_file'], 'a') as h5:
        group = h5.require_group(args['h5_out_group'])
        group['res'] = np.array([[0, 0x80, 17, 0x80, 0x80, 0x80]], dtype='u8')
        group['native_payload'] = np.array([3, 5, 8], dtype='u4')
        group.attrs['producer'] = 'simulator'
        group.attrs['argv'] = json.dumps(sys.argv[1:])
# This legacy stdout marker must not overwrite the simulator's exit status.
print('SIM_FLAGS[0x80]')
if 'fake-stderr' in args:
    sys.stderr.buffer.write(b'simulator diagnostic: \xff\n')
raise SystemExit(int(args.get('fake-exit', '0')))
'''


class NativeHdf5Simulation(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        executable = self.root / 'fivp-cv32e40p'
        executable.write_text('#!' + sys.executable + '\n' + textwrap.dedent(FAKE_SIMULATOR))
        executable.chmod(0o755)
        self.env = {
            'FIVP_EXE': str(executable),
            'vp_ini_fpath': 'vp.ini',
            'etiss_ini_fpath': 'etiss.ini',
            'vrtl_ini_fpath': 'vrtl.ini',
            'targetsoftware': 'target.elf',
            'cro_path': 'cro',
            'mro_path': 'mro',
            'output_directory': str(self.root),
            'fargs': '',
        }
        self.fault = {'target_id': 2, 'bit_offset': 3, 'cycle': 11}
        self.reference = {
            'checkpoint_reference_start': 0,
            'checkpoint_reference_end': 20,
            'checkpoint_reference_interval': 10,
        }
        self.entry_points = {
            'reference': (simulate.run_reference, self.reference),
            'checkpoint': (simulate.run_checkpoint, 10),
            'experiment': (simulate.run_simulate, self.fault),
            'replay': (simulate.run_replay, self.fault),
        }

    def invoke(self, kind, output):
        entry_point, config = self.entry_points[kind]
        return entry_point(self.env, config, h5_file_path=output,
                           h5_group_path='results/native')

    def assert_native_result(self, output):
        with h5py.File(output, 'r') as h5:
            group = h5['results/native']
            self.assertEqual(set(group), {'res', 'native_payload'})
            self.assertEqual(group.attrs['producer'], 'simulator')
            np.testing.assert_array_equal(group['res'][()],
                                          [[0, 0x80, 17, 0x80, 0x80, 0x80]])
            np.testing.assert_array_equal(group['native_payload'][()], [3, 5, 8])

    def captured_args(self, output):
        with h5py.File(output, 'r') as h5:
            return json.loads(h5['results/native'].attrs['argv'])

    def assert_runtime_args(self, output, boot=None, converge=None):
        args = self.captured_args(output)
        for name, value in [('boot', boot), ('converge', converge)]:
            matches = [arg for arg in args if arg == '--' + name or arg.startswith('--' + name + '=')]
            self.assertEqual(matches, [] if value is None else ['--' + name + '=' + value])

    def test_all_entry_points_preserve_native_results(self):
        for kind in self.entry_points:
            with self.subTest(kind=kind):
                output = self.root / (kind + '.h5')
                stdout, stderr, returncode = self.invoke(kind, output)
                self.assertEqual(returncode, 0)
                self.assertIn('SIM_FLAGS[0x80]', stdout)
                self.assert_native_result(output)
                if kind in ('reference', 'checkpoint'):
                    self.assert_runtime_args(output, 'CHECKPOINT', 'NONE')
                else:
                    # Leave both options absent so the executable selects its
                    # compiled profile, independently of its file/directory name.
                    self.assert_runtime_args(output)
                self.assertEqual('--force_rtl' in self.captured_args(output), kind == 'checkpoint')

    def test_runtime_overrides_are_unique_and_preparation_uses_checkpoints(self):
        self.env['fargs'] = '--boot CHECKPOINT --converge=TEST_MASK --boot=NONE --converge NONE'
        for kind in self.entry_points:
            with self.subTest(kind=kind):
                output = self.root / (kind + '.h5')
                _, _, returncode = self.invoke(kind, output)
                self.assertEqual(returncode, 0)
                if kind in ('reference', 'checkpoint'):
                    self.assert_runtime_args(output, 'CHECKPOINT', 'NONE')
                else:
                    self.assert_runtime_args(output, 'NONE', 'NONE')

    def test_shell_quoted_arguments_reach_the_simulator_intact(self):
        self.env['fargs'] = ('--fake-message "two words" --fake-equals="three words" '
                             '--hash_memory="0:0x40;0x80:0xa0" --log "/tmp/runtime log.txt"')
        output = self.root / 'quoted.h5'
        _, _, returncode = self.invoke('experiment', output)
        self.assertEqual(returncode, 0)
        args = self.captured_args(output)
        start = args.index('--fake-message')
        self.assertEqual(args[start:start + 6],
                         ['--fake-message', 'two words', '--fake-equals=three words',
                          '--hash_memory=0:0x40;0x80:0xa0', '--log', '/tmp/runtime log.txt'])
        self.assert_runtime_args(output)

    def test_argument_files_are_forwarded_by_every_entry_point(self):
        args_file = self.root / 'path with spaces.args'
        self.env['fargs'] = '--args-file "' + str(args_file) + '"'
        # This checks forwarding only. The fake simulator does not expand
        # response files; production FIVP owns their parsing and precedence.
        self.assertFalse(args_file.exists())
        for kind in self.entry_points:
            with self.subTest(kind=kind):
                output = self.root / (kind + '.h5')
                _, _, returncode = self.invoke(kind, output)
                self.assertEqual(returncode, 0)
                self.assert_native_result(output)
                args = self.captured_args(output)
                self.assertEqual(args.count('--args-file'), 1)
                index = args.index('--args-file')
                self.assertEqual(args[index:index + 2], ['--args-file', str(args_file)])
                if kind in ('reference', 'checkpoint'):
                    self.assert_runtime_args(output, 'CHECKPOINT', 'NONE')
                else:
                    self.assert_runtime_args(output)
        self.assertFalse(args_file.exists())

    def test_runtime_overrides_require_values(self):
        for fargs in ['--boot', '--converge', '--boot=', '--converge=', '--boot --converge NONE']:
            with self.subTest(fargs=fargs):
                self.env['fargs'] = fargs
                with self.assertRaisesRegex(ValueError, 'requires a value'):
                    simulate.gen_fivp_args_common(self.env, str(self.root))

    def test_failure_preserves_native_results_and_process_status(self):
        self.env['fargs'] = '--fake-exit=7'
        for kind in self.entry_points:
            with self.subTest(kind=kind):
                output = self.root / (kind + '.h5')
                stdout, stderr, returncode = self.invoke(kind, output)
                self.assertEqual(returncode, 7)
                self.assertIn('SIM_FLAGS[0x80]', stdout)
                self.assert_native_result(output)
                if kind != 'reference':
                    folder = 're_cr10' if kind == 'checkpoint' else 'e7_2_3_11'
                    self.assertEqual((self.root / folder / 'artifact.txt').read_text(),
                                     'simulator diagnostic')

    def test_replay_failure_before_output_returns_process_status(self):
        self.env['fargs'] = '--fake-exit=7 --fake-no-output=1'
        output = self.root / 'missing.h5'
        stdout, stderr, returncode = self.invoke('replay', output)
        self.assertEqual(returncode, 7)
        self.assertFalse(output.exists())
        self.assertTrue((self.root / 'e7_2_3_11' / 'artifact.txt').is_file())

    def test_hdf5_destination_is_required_before_launch(self):
        for kind, (entry_point, config) in self.entry_points.items():
            with self.subTest(kind=kind), patch.object(simulate, 'run') as launch:
                with self.assertRaises(TypeError):
                    entry_point(self.env, config)
                for output, group in [('', 'results'), (None, 'results'),
                                      (self.root / 'out.h5', ''),
                                      (self.root / 'out.h5', None)]:
                    with self.assertRaises(ValueError):
                        entry_point(self.env, config, h5_file_path=output,
                                    h5_group_path=group)
                launch.assert_not_called()

    def test_failure_captures_stderr_and_repeated_checkpoint_diagnostics(self):
        self.env['fargs'] = '--fake-exit=7 --fake-stderr=1 --fake-message="two words"'
        for attempt in range(2):
            output = self.root / f'checkpoint-{attempt}.h5'
            stdout, stderr, rc = self.invoke('checkpoint', output)
            self.assertEqual(rc, 7)
            self.assertIn('simulator diagnostic: \ufffd', stderr)
            artifacts = self.root / 're_cr10'
            self.assertEqual((artifacts / 'stderr').read_text(), stderr)
            self.assertEqual((artifacts / 'stdout').read_text(), stdout)
            command = shlex.split((artifacts / 'cmd').read_text())
            self.assertEqual(command[0], self.env['FIVP_EXE'])
            self.assertIn('--fake-message=two words', command)

    def test_timeout_preserves_both_streams_and_status(self):
        process = Mock()
        process.communicate.side_effect = [
            subprocess.TimeoutExpired('simulator', 13000),
            (b'partial output\xff', b'partial error\xfe'),
        ]
        with patch('subprocess.Popen') as popen:
            popen.return_value.__enter__.return_value = process
            stdout, stderr, rc = simulate.run('simulator', [])
        process.kill.assert_called_once()
        self.assertEqual(rc, -255)
        self.assertEqual(stdout, 'partial output\ufffd')
        self.assertEqual(stderr, 'partial error\ufffd')
        self.assertEqual(popen.call_args.kwargs['stderr'], subprocess.PIPE)

    def test_temporary_directories_are_removed_when_launch_fails(self):
        temporary_directory = tempfile.TemporaryDirectory
        paths = []

        def make_temporary(**kwargs):
            directory = temporary_directory(dir=self.root, **kwargs)
            paths.append(Path(directory.name))
            return directory

        for kind in self.entry_points:
            with self.subTest(kind=kind), patch.object(
                    simulate.tempfile, 'TemporaryDirectory', side_effect=make_temporary), patch.object(
                    simulate, 'run', side_effect=OSError('cannot launch')):
                with self.assertRaisesRegex(OSError, 'cannot launch'):
                    self.invoke(kind, self.root / (kind + '.h5'))
                self.assertFalse(paths[-1].exists())

    def test_named_faults_escape_xml_and_numeric_faults_share_the_format(self):
        xml = ET.fromstring(simulate.get_fi_cfg_str_tname('core<0>&state', 3, 17))
        self.assertEqual(xml.find('.//action[@type="BITFLIP"]/field').text, 'core<0>&state')
        self.assertEqual(xml.find('.//trigger[@type="VARIABLEVALUE"]/value').text, '11')
        for dummy, expected in [(False, 'fivp::target_id::2'), (True, '__FIVP_DUMMY_TARGET__')]:
            xml = ET.fromstring(simulate.get_fi_cfg_str(2, 3, 17, dummy=dummy))
            self.assertEqual(xml.find('.//action[@type="BITFLIP"]/field').text, expected)


class PreparedReferences(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)
        self.args_file = self.directory / 'run.args'
        self.args_file.write_text('--mode RTL\n')

    def test_native_group_process_log_and_no_implicit_dhash(self):
        executable = self.directory / 'fake simulator'
        executable.write_text('#!' + sys.executable + '\nprint("reference-output")\n')
        executable.chmod(0o755)
        with patch.object(simulate, 'get_tcp_port') as port:
            result = simulate.run_prepared_reference(executable, self.args_file,
                                                      directory=self.directory, timeout=5)
        port.assert_not_called()
        self.assertEqual(result['returncode'], 0)
        self.assertFalse(result['timed_out'])
        self.assertFalse(result['dhash_started'])
        with h5py.File(self.directory / 'reference.h5', 'r') as handle:
            self.assertIn('run', handle)
        self.assertIn('reference-output', (self.directory / 'simulation.log').read_text())
        self.assertEqual(shlex.split((self.directory / 'command.txt').read_text()),
                         [str(executable), '--args-file', str(self.args_file)])
        with self.assertRaises(FileExistsError):
            simulate.run_prepared_reference(executable, self.args_file, directory=self.directory)

    def test_timeout_reaps_process_group_and_stops_dhash(self):
        from contextlib import contextmanager
        events = []
        @contextmanager
        def server(command, **kwargs):
            events.append(command)
            try:
                yield
            finally:
                events.append('server-stopped')
        process = Mock(pid=456, returncode=-9)
        process.wait.side_effect = [subprocess.TimeoutExpired('fake-fivp', 1), None]
        with patch('subprocess.Popen', return_value=process) as launch, \
                patch('os.killpg') as kill, \
                patch.object(simulate, 'get_tcp_port', return_value=2345), \
                patch.object(simulate, 'running_dhash_server', side_effect=server):
            result = simulate.run_prepared_reference('fake-fivp', self.args_file,
                        directory=self.directory, timeout=1, dhash_server='dhash')
        self.assertEqual(events, [['dhash', '2345', str(self.directory / 'dhash.h5')], 'server-stopped'])
        self.assertTrue(result['timed_out'])
        kill.assert_called_once_with(456, signal.SIGKILL)
        self.assertEqual(process.wait.call_count, 2)
        self.assertTrue(launch.call_args.kwargs['start_new_session'])
        self.assertIn('--dhash_host_port=2345', launch.call_args.args[0])

    def test_cancelled_parallel_work_reaps_process_without_calling_it_a_timeout(self):
        from threading import Event
        cancellation = Event()
        cancellation.set()
        process = Mock(pid=457, returncode=-9)
        with patch('subprocess.Popen', return_value=process), patch('os.killpg') as kill:
            result = simulate.run_prepared_reference('fake-fivp', self.args_file,
                         directory=self.directory, cancel_event=cancellation)
        kill.assert_called_once_with(457, signal.SIGKILL)
        process.wait.assert_called_once_with()
        self.assertTrue(result['cancelled'])
        self.assertFalse(result['timed_out'])

    def test_reference_argument_builder_supports_plain_rtl_explicitly(self):
        environment = {'FIVP_EXE': 'fivp-uquintus', 'vp_ini_fpath': 'vp.ini',
                       'etiss_ini_fpath': 'etiss.ini', 'vrtl_ini_fpath': 'plugins.ini',
                       'targetsoftware': 'app.elf', 'cro_path': 'cro',
                       'fargs': '--boot CHECKPOINT --converge TEST_MASK'}
        _, arguments, _ = simulate.gen_fivp_args_referencerun(
            environment, {}, str(self.directory), checkpoints=False)
        self.assertIn('--boot=NONE', arguments)
        self.assertIn('--converge=NONE', arguments)
        self.assertIn('--force_rtl', arguments)
        self.assertNotIn('--reference', arguments)
        self.assertNotIn('--boot=CHECKPOINT', arguments)


if __name__ == '__main__':
    unittest.main()
