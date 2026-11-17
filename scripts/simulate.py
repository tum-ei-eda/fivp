"""Run simulator and Dhash processes, preserving native HDF5 results and diagnostics."""

import os
import shlex
import tempfile

import logging
from contextlib import contextmanager
from pathlib import Path
from shutil import copytree
from xml.sax.saxutils import escape


def get_tcp_port():
    """Choose a currently unused TCP port for a local Dhash server."""
    import socket

    with socket.socket() as listener:
        listener.bind(('', 0))
        return listener.getsockname()[1]


@contextmanager
def running_dhash_server(cmd, *, shutdown_timeout=5, log_path=None,
                         ready_address=None, startup_timeout=10):
    """Run an optional Dhash server and reap it even if campaign work fails."""
    from subprocess import Popen, STDOUT, TimeoutExpired
    import signal
    import socket
    import time

    if ready_address is not None and startup_timeout <= 0:
        raise ValueError("Dhash startup timeout must be positive")
    if cmd is None:
        yield
        return
    # A file prevents verbose server output from filling an undrained pipe.
    with (open(log_path, "w+b") if log_path is not None else tempfile.TemporaryFile()) as output:
        logging.info("> Launch DhashServer: %s", shlex.join(cmd))
        process = Popen(cmd, stdout=output, stderr=STDOUT)
        try:
            if ready_address is not None:
                deadline = time.monotonic() + startup_timeout
                while True:
                    if process.poll() is not None:
                        raise ChildProcessError("Dhash server exited before accepting connections: " + shlex.join(cmd))
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        raise TimeoutError("Dhash server did not become ready within " + str(startup_timeout) + " seconds")
                    try:
                        with socket.create_connection(ready_address, timeout=min(0.1, remaining)):
                            pass
                        if process.poll() is not None:
                            raise ChildProcessError("Dhash server exited during startup: " + shlex.join(cmd))
                        break
                    except (ConnectionError, socket.timeout, OSError) as error:
                        if isinstance(error, ChildProcessError):
                            raise
                        time.sleep(min(0.05, max(0, deadline - time.monotonic())))
            yield
        finally:
            if process.poll() is None:
                process.send_signal(signal.SIGINT)
                try:
                    process.wait(timeout=shutdown_timeout)
                except TimeoutExpired:
                    logging.error("Dhash server timed out: %s", shlex.join(cmd))
                    process.kill()
                    process.wait()
            output.seek(0)
            logging.info("[Dhash Server] output: %s", output.read().decode('utf-8', errors='replace'))
            logging.info("> Terminated DhashServer")


def _hdf5_output_args(h5_file_path, h5_group_path):
    """Select the file and group written directly by the simulator."""
    if not h5_file_path or not h5_group_path:
        raise ValueError('An HDF5 output file and group are required')
    return ["--h5_out_file=" + os.fspath(h5_file_path),
            "--h5_out_group=" + h5_group_path]


def _runtime_args(fargs, *, checkpoint_run=False):
    """Keep one boot/convergence override, preserving shell-quoted arguments."""
    extra_args = shlex.split(fargs or '')
    runtime_args = {}
    remaining = []
    index = 0
    while index < len(extra_args):
        arg = extra_args[index]
        name, separator, value = arg.partition('=')
        if name in ('--boot', '--converge'):
            if not separator:
                index += 1
                if index == len(extra_args) or extra_args[index].startswith('-'):
                    raise ValueError(name + ' requires a value')
                value = extra_args[index]
            if not value:
                raise ValueError(name + ' requires a value')
            # copy_campaign can append overrides to an existing fargs string.
            runtime_args[name] = value
        else:
            remaining.append(arg)
        index += 1
    if checkpoint_run:
        # Preparation must generate/restore checkpoints even for an RTL baseline.
        runtime_args.update({'--boot': 'CHECKPOINT', '--converge': 'NONE'})
    return remaining + [name + '=' + value for name, value in runtime_args.items()]


def gen_fivp_args_common(env_config_group_dict, temp_out_dir, *, checkpoint_run=False):
    fivp_args = []
    logging.debug(str(env_config_group_dict))
    fivp_exe = env_config_group_dict['FIVP_EXE']
    vp=fivp_exe[fivp_exe.rfind('-')+1:]

    fivp_args.append("--mode=RTL")
    fivp_args.append("--vp=" + env_config_group_dict['vp_ini_fpath'])
    fivp_args.append("--etiss=" + env_config_group_dict['etiss_ini_fpath'])
    fivp_args.append("--pf=" + env_config_group_dict['vrtl_ini_fpath'])
    fivp_args.append("--elfs=" + env_config_group_dict['targetsoftware'])
    fivp_args.append("--out=" + temp_out_dir)
    fivp_args.append("--cro=" + env_config_group_dict['cro_path'])

    if ('dhash_host_address' in env_config_group_dict) and (env_config_group_dict['dhash_host_address'] != None): 
        fivp_args.append("--dhash_host_address=" + env_config_group_dict['dhash_host_address'])

    if ('dhash_host_port' in env_config_group_dict) and (env_config_group_dict['dhash_host_port'] != None): 
        fivp_args.append("--dhash_host_port=" + str(env_config_group_dict['dhash_host_port']))

    if ('experiment_uid' in env_config_group_dict) and (env_config_group_dict['experiment_uid'] != None):
        fivp_args.append("--experiment_uid=" + str(env_config_group_dict['experiment_uid']))

    # Experiments and replay use the executable's build-profile defaults unless
    # the campaign explicitly supplies a runtime override.
    fivp_args += _runtime_args(env_config_group_dict.get('fargs'), checkpoint_run=checkpoint_run)

    return fivp_exe, fivp_args, vp

def gen_fivp_args_referencerun(env_config_group_dict, reference_config_group_dict, temp_out_dir,
                              *, checkpoints=True):
    fivp_exe, fivp_args, vp = gen_fivp_args_common(
        env_config_group_dict, temp_out_dir, checkpoint_run=checkpoints)
    if not checkpoints:
        # Explicit override also wins over values loaded from response files.
        fivp_args = [arg for arg in fivp_args
                     if not arg.startswith(('--boot=', '--converge='))]
        fivp_args.extend(['--boot=NONE', '--converge=NONE', '--force_rtl'])
        return fivp_exe, fivp_args, vp

    fivp_args.append("--start_checkpoint=" + str(reference_config_group_dict['checkpoint_reference_start']))#][(0,0)]))
    fivp_args.append("--end_checkpoint=" + str(reference_config_group_dict['checkpoint_reference_end']))
    fivp_args.append("--checkpoint_interval=" + str(reference_config_group_dict['checkpoint_reference_interval']))
    fivp_args.append("--reference")

    return fivp_exe, fivp_args, vp

def get_fi_cfg_str_tname(target_name, bit_offset, injection_cycle):
    _str = """
<faults>
    <definitions>
            <fault name="meta">
                    <triggers>
                            <trigger type="META_COUNTER">
                                    <count>1</count>
                                    <trigger type="VARIABLEVALUE">
                                            <injector>rtl</injector>
                                            <field>fivp::clock</field>
                                            <value>"""
    _str += hex(injection_cycle)[2:] +"</value>"
    _str +="""
                                    </trigger>
                            </trigger>
                    </triggers>
                    <actions>
                            <action type="BITFLIP">
                                    <injector>rtl</injector>
                                    <field>"""
    _str += escape(target_name) + "</field>"
    _str += """
                                    <bit>"""
    _str += str(bit_offset) + "</bit>"
    _str += """
                            </action>
                            <action type="EJECTION">
                                    <fault_ref name="meta"></fault_ref>
                            </action>
                    </actions>
            </fault>
    </definitions>
    <initial>
            <fault_ref name="meta"></fault_ref>
    </initial>
</faults>
"""
    return _str

def get_fi_cfg_str(target_id, bit_offset, injection_cycle, dummy=False):
    target = "__FIVP_DUMMY_TARGET__" if dummy else f"fivp::target_id::{target_id}"
    return get_fi_cfg_str_tname(target, bit_offset, injection_cycle)


def gen_fivp_args_experimentrun(env_config_group_dict, experiment_group_dict, temp_out_dir, dummy=False,
                              *, checkpoint_run=False):
    fivp_exe, fivp_args, vp = gen_fivp_args_common(env_config_group_dict, temp_out_dir,
                                               checkpoint_run=checkpoint_run)

    fivp_args.append("--mro=" + env_config_group_dict['mro_path'])
    fivp_args.append("--faults=" + temp_out_dir+"/fault.xml")

    with open(temp_out_dir+"/fault.xml", "w") as fcfg:
        _str =get_fi_cfg_str(experiment_group_dict['target_id'], experiment_group_dict['bit_offset'], experiment_group_dict['cycle'], dummy=dummy)
        fcfg.write(_str)

    return fivp_exe, fivp_args, vp


def run(fivp_exe, fivp_args):
    """Return decoded stdout/stderr and the process status, including on timeout."""
    from subprocess import Popen, PIPE, TimeoutExpired

    cmd = [fivp_exe, *fivp_args]
    logging.debug("%s", shlex.join(cmd))
    environment = os.environ.copy()
    environment["SYSTEMC_DISABLE_COPYRIGHT_MESSAGE"] = "1"
    with Popen(cmd, env=environment, stdout=PIPE, stderr=PIPE) as process:
        try:
            stdout, stderr = process.communicate(timeout=13000)
            returncode = process.returncode
        except TimeoutExpired:
            logging.error("Simulator timed out: %s", shlex.join(cmd))
            process.kill()
            stdout, stderr = process.communicate()
            returncode = -255
    return (stdout.decode('utf-8', errors='replace'),
            stderr.decode('utf-8', errors='replace'), returncode)


def _execute(fivp_exe, fivp_args, out_dir, diagnostic_dir=None):
    """Run once; retain command and streams alongside failed-run artifacts."""
    command = shlex.join([fivp_exe, *fivp_args])
    logging.info(">LAUNCH FIVP: %s", command)
    stdout, stderr, returncode = run(fivp_exe, fivp_args)
    logging.debug("%s", stdout)
    if stderr:
        logging.log(logging.ERROR if returncode else logging.DEBUG, "%s", stderr)
    if returncode and diagnostic_dir is not None:
        destination = Path(diagnostic_dir(returncode) if callable(diagnostic_dir) else diagnostic_dir)
        copytree(out_dir, destination, dirs_exist_ok=True)
        for name, text in [('cmd', command), ('stdout', stdout), ('stderr', stderr)]:
            (destination / name).write_text(text)
    return stdout, stderr, returncode


def _experiment_diagnostic_dir(env, fault, returncode):
    return Path(env['output_directory']) / (
        f"e{returncode}_{fault['target_id']}_{fault['bit_offset']}_{fault['cycle']}")


def run_reference(env_config_group_dict, reference_config_group, *, h5_file_path, h5_group_path,
                  checkpoints=True):
    h5_output_args = _hdf5_output_args(h5_file_path, h5_group_path)
    with tempfile.TemporaryDirectory(prefix='fivp-') as out_dir:
        fivp_exe, fivp_args, _ = gen_fivp_args_referencerun(
            env_config_group_dict, reference_config_group, out_dir, checkpoints=checkpoints)
        fivp_args.extend(h5_output_args)
        return _execute(fivp_exe, fivp_args, out_dir)


def run_checkpoint(env_config_group_dict, checkpoint, *, h5_file_path, h5_group_path):
    from hdf_types import get_empty_experiment_attrs_dict

    h5_output_args = _hdf5_output_args(h5_file_path, h5_group_path)
    dummy_fault_config = get_empty_experiment_attrs_dict()
    dummy_fault_config.update(cycle=checkpoint + 1, bit_offset=0)
    with tempfile.TemporaryDirectory(prefix='fivp-') as out_dir:
        fivp_exe, fivp_args, _ = gen_fivp_args_experimentrun(
            env_config_group_dict, dummy_fault_config, out_dir,
            dummy=True, checkpoint_run=True)
        fivp_args.extend(h5_output_args)
        fivp_args.append('--force_rtl')
        destination = Path(env_config_group_dict['output_directory']) / f're_cr{checkpoint}'
        return _execute(fivp_exe, fivp_args, out_dir, destination)


def run_simulate(env_config_group_dict, fault_config_group_dict, *, h5_file_path, h5_group_path):
    h5_output_args = _hdf5_output_args(h5_file_path, h5_group_path)
    with tempfile.TemporaryDirectory(prefix='fivp-') as out_dir:
        fivp_exe, fivp_args, _ = gen_fivp_args_experimentrun(
            env_config_group_dict, fault_config_group_dict, out_dir)
        fivp_args.extend(h5_output_args)
        # The existing diagnostic directory includes the process's return code.
        # _execute obtains that code before resolving the destination.
        destination = lambda rc: _experiment_diagnostic_dir(
            env_config_group_dict, fault_config_group_dict, rc)
        return _execute(fivp_exe, fivp_args, out_dir, destination)


def run_replay(env_config_group_dict, fault_config_group_dict, h5_file_path, h5_group_path):
    return run_simulate(env_config_group_dict, fault_config_group_dict,
                        h5_file_path=h5_file_path, h5_group_path=h5_group_path)


def run_prepared_reference(fivp_exe, args_file, *, directory, timeout=13000,
                           dhash_server=None, cancel_event=None):
    """Launch a prepared response file with isolated native output and Dhash.

    The caller owns configuration and validation. This function creates a fresh
    reference.h5/run, retains logs and command, and bounds the entire simulator
    process group. It never samples or injects faults. Each concurrent call must
    use a separate directory, including its own checkpoint and Dhash paths.
    """
    import h5py
    import signal
    import subprocess
    import time

    if timeout <= 0:
        raise ValueError('timeout must be positive')
    directory = Path(directory).resolve()
    args_file = Path(args_file).resolve()
    if not args_file.is_file():
        raise ValueError('missing prepared response file: ' + str(args_file))
    command = [os.fspath(fivp_exe), '--args-file', str(args_file)]
    dhash_command = None
    if dhash_server is not None:
        database = directory / 'dhash.h5'
        if database.exists():
            raise FileExistsError(database)
        port = get_tcp_port()
        dhash_command = [os.fspath(dhash_server), str(port), str(database)]
        command += ['--dhash_host_address=127.0.0.1', '--dhash_host_port=' + str(port)]
    with h5py.File(directory / 'reference.h5', 'x') as output:
        output.create_group('run')
    (directory / 'command.txt').write_text(shlex.join(command) + '\n')
    environment = os.environ.copy()
    environment['SYSTEMC_DISABLE_COPYRIGHT_MESSAGE'] = '1'
    started = time.monotonic()
    with running_dhash_server(dhash_command, log_path=directory / 'dhash.log',
                              ready_address=('127.0.0.1', port) if dhash_command else None,
                              startup_timeout=min(timeout, 10)), (directory / 'simulation.log').open('wb') as log:
        process = subprocess.Popen(command, cwd=directory, env=environment,
                                   stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
        def stop_process():
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            process.wait()

        timed_out = cancelled = False
        try:
            deadline = time.monotonic() + timeout
            while True:
                remaining = deadline - time.monotonic()
                cancelled = cancel_event is not None and cancel_event.is_set()
                if cancelled or remaining <= 0:
                    timed_out = not cancelled
                    stop_process()
                    break
                try:
                    process.wait(timeout=min(remaining, 0.25) if cancel_event is not None else remaining)
                    break
                except subprocess.TimeoutExpired:
                    if cancel_event is not None:
                        continue
                    timed_out = True
                    stop_process()
                    break
        except BaseException:
            stop_process()
            raise
    return {'returncode': process.returncode, 'timed_out': timed_out,
            'wall_seconds': time.monotonic() - started, 'dhash_started': dhash_command is not None,
            'cancelled': cancelled}
