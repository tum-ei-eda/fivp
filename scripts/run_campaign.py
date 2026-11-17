#!/usr/bin/env python3

from mpi4py import MPI
comm = MPI.COMM_WORLD
size = comm.Get_size()
rank = comm.Get_rank()

import h5py
import hdf_types
import numpy as np

from tqdm import tqdm

import click
import logging
format = "%(asctime)s: %(message)s"
logging.basicConfig(format=format, level=logging.INFO, datefmt="%H:%M:%S")

import simulate
import os
from pathlib import Path

import copy
import sys
import json
import math
import tempfile
import time
import uuid
from datetime import datetime, timezone

import hdf_types

from collections import OrderedDict

TAG_CLIENT_ACK=100
TAG_REQUEST_JOB=111
TAG_SEND_JOB=112
TAG_CLI_OPTIONS=121
TAG_ENV_CONFIG=122
TAG_PENDING_JOBS=123
TAG_SETUP_ACK=124
TAG_STOP_ACK=125


class CampaignWatchdog:
    """Bound rank-zero MPI coordination without reading live worker HDF5 files."""

    def __init__(self, timeout, campaign_fpath):
        self.timeout = float(timeout)
        if not math.isfinite(self.timeout) or self.timeout < 0:
            raise ValueError("Inactivity timeout must be finite and nonnegative")
        self.report_path = Path(campaign_fpath).parent / 'watchdog.json'
        self.pending = {}
        self.report = {
            'run_id': str(uuid.uuid4()),
            'started_utc': datetime.now(timezone.utc).isoformat(),
            'timeout_seconds': self.timeout,
        }
        self.failed = False
        self.publish('running')

    def publish(self, status, **details):
        if not self.timeout:
            return
        self.report.update(status=status, **details)
        temporary_path = None
        try:
            with tempfile.NamedTemporaryFile(mode='w', dir=self.report_path.parent,
                                             prefix='.watchdog-', suffix='.json',
                                             delete=False) as output:
                temporary_path = Path(output.name)
                json.dump(self.report, output, indent=2)
                output.write('\n')
            os.replace(temporary_path, self.report_path)
        except OSError:
            logging.exception("Could not write watchdog report %s", self.report_path)
        finally:
            if temporary_path is not None:
                temporary_path.unlink(missing_ok=True)

    def complete(self):
        self.publish('completed', finished_utc=datetime.now(timezone.utc).isoformat())

    def interrupt(self, error):
        if not self.failed:
            self.publish('interrupted', error=str(error),
                         finished_utc=datetime.now(timezone.utc).isoformat())

    def expect(self, worker, phase, joblist=None):
        self.pending[worker] = {
            'phase': phase,
            'since': time.monotonic(),
            'assigned_experiment_ids': [int(job[0][1]) for job in joblist[1]] if joblist else [],
        }

    def forget(self, worker):
        self.pending.pop(worker, None)

    def check(self):
        if not self.timeout:
            return
        now = time.monotonic()
        for worker, state in self.pending.items():
            elapsed = now - state['since']
            if elapsed < self.timeout:
                continue
            # A coordination timeout is not a simulated experiment outcome.
            self.failed = True
            self.publish('failed', reason='mpi_inactivity', phase=state['phase'],
                         rank=worker, assigned_experiment_ids=state['assigned_experiment_ids'],
                         elapsed_seconds=elapsed, finished_utc=datetime.now(timezone.utc).isoformat())
            raise TimeoutError(
                f"MPI inactivity timeout: rank {worker}, phase {state['phase']}, "
                f"experiments {state['assigned_experiment_ids']}, "
                f"{elapsed:.3f}s without progress (limit {self.timeout:g}s)"
            )

    def pause(self):
        # The deadline is checked on every poll, even when another rank is busy.
        self.check()
        time.sleep(min(0.1, self.timeout))


def inactivity_timeout_value(ctx, param, value):
    if not math.isfinite(value) or value < 0:
        raise click.BadParameter('must be finite and nonnegative', ctx=ctx, param=param)
    return value


class Core:
    def __init__(self, options=None):
        self.options = options
        self.watchdog = None
        if rank == 0 and options is not None:
            self.watchdog = CampaignWatchdog(options.get('inactivity_timeout', 0), options['campaign_fpath'])

        self.sim_targets = []
        self.rank = rank

        self.n_experiments = 0
        self.completed_experiment_ids = set()
        self.completed_experiment_sources = {}
        self.created_tids_ = []
        self.created_offs_ = {}
        self.created_iccs_ = {}

    #def __del__(self):
        #self.hdf_file.close()
    def get_hdf5_path(self):
        return self.hdf_file_path

    def get_worker_hdf5_filename(self, worker): return ("w_"+str(worker)+ ".hdf5")
    def get_worker_mro_hdf5_filename(self, worker): return ("mro_w_"+str(worker)+ ".hdf5")

    def get_worker_hdf5_path(self, worker):
        return str(Path(self.options['campaign_fpath']).parent / self.get_worker_hdf5_filename(worker))
    
    def get_worker_diff_hdf5_path(self, worker):
        return str(Path(self.env_cfg['mro_path']) / self.get_worker_mro_hdf5_filename(worker))

    def get_experiment_name(self, exp_id):
        return "EX_" + str(exp_id).zfill(3)

    def get_experiment_cfg(self, cfg_set, exp_id):
        dict = hdf_types.get_empty_experiment_attrs_dict()
        exp_cfg_raw = cfg_set[exp_id,]
        dict['ubit'] = exp_cfg_raw[0]
        dict['target_id'] = exp_cfg_raw[1]
        dict['bit_offset'] = exp_cfg_raw[2]
        dict['cycle'] = exp_cfg_raw[3]
        dict['fault_type'] = exp_cfg_raw[4]
        return dict

    def get_experiment_group_path(self, expcfg):
        tid_str = 'T_' + str(expcfg['target_id'])
        off_str = 'B_' + str(expcfg['bit_offset'])
        icc_str = 'C_' + str(expcfg['cycle'])
        return 'exps/' + tid_str + "/" + off_str + "/" + icc_str

    def get_experiment_lookup(self, cfg_set):
        lookup = {}
        for exp_id in range(len(cfg_set)):
            expcfg = self.get_experiment_cfg(cfg_set, exp_id)
            lookup[(str(expcfg['target_id']), str(expcfg['bit_offset']), str(expcfg['cycle']))] = exp_id
        return lookup

    def strip_prefix(self, value, prefix):
        if value.startswith(prefix):
            return value[len(prefix):]
        return value

    def get_resume_worker_files(self):
        out_dir = Path(os.path.dirname(self.options['campaign_fpath']))
        return sorted(out_dir.glob("w_*.hdf5"))

    def get_worker_from_h5_path(self, worker_h5_path):
        worker_name = Path(worker_h5_path).stem
        try:
            worker = int(worker_name.split("_")[1])
            if worker <= 0 or worker_name != f'w_{worker}':
                raise ValueError(worker_name)
            return worker
        except (IndexError, ValueError):
            raise RuntimeError(f"Unexpected worker HDF5 filename: {worker_h5_path}")

    def get_assigned_worker(self, exp_id):
        n_workers = size - 1
        if n_workers <= 0:
            raise RuntimeError("Campaign scheduling requires at least one worker")
        return 1 + (exp_id % n_workers)

    def is_clean_completed_result(self, result):
        sim_flags = int(result['sim_flags'])
        error_mask = int(hdf_types.enum_simulation_event_flags['ERROR'])
        finished_mask = (
            int(hdf_types.enum_simulation_event_flags['FINISHED_ISS'])
            | int(hdf_types.enum_simulation_event_flags['FINISHED_RTL'])
            | int(hdf_types.enum_simulation_event_flags['FINISHED_MASKED'])
            | int(hdf_types.enum_simulation_event_flags['FINISHED_DIFF_MASKED'])
            | int(hdf_types.enum_simulation_event_flags['FINISHED_DHASH_HIT'])
            | int(hdf_types.enum_simulation_event_flags['FINISHED_TLM_RANGE'])
        )
        return int(result['main_ret']) == 0 and not (sim_flags & error_mask) and bool(sim_flags & finished_mask)

    def get_latest_clean_result_index(self, exp_group):
        if 'res' not in exp_group:
            return None

        for idx in range(len(exp_group['res']) - 1, -1, -1):
            if self.is_clean_completed_result(hdf_types.get_res_as_dict(exp_group['res'][idx])):
                return idx

        return None

    def has_clean_completed_result(self, exp_group):
        return self.get_latest_clean_result_index(exp_group) is not None

    def ensure_equivalent_completed_experiment(self, cfg_set, exp_id, first_h5_path, first_group_path, second_h5_path, second_group_path):
        expected_group_path = self.get_experiment_group_path(self.get_experiment_cfg(cfg_set, exp_id))
        if first_group_path != expected_group_path or second_group_path != expected_group_path:
            raise RuntimeError(
                f"Completed experiment {exp_id} is stored under inconsistent paths: "
                f"{first_h5_path}:{first_group_path}, {second_h5_path}:{second_group_path}; "
                f"expected {expected_group_path}"
            )

        expected_worker = self.get_assigned_worker(exp_id)
        first_worker = self.get_worker_from_h5_path(first_h5_path)
        second_worker = self.get_worker_from_h5_path(second_h5_path)
        if first_worker != expected_worker or second_worker != expected_worker:
            raise RuntimeError(
                f"Completed experiment {exp_id} is assigned to worker {expected_worker}, but found in "
                f"{first_h5_path} and {second_h5_path}"
            )

        with h5py.File(first_h5_path, 'r', libver='latest') as first_h5_file, h5py.File(second_h5_path, 'r', libver='latest') as second_h5_file:
            first_group = first_h5_file[first_group_path]
            second_group = second_h5_file[second_group_path]

            first_attr_exp_id = first_group.attrs.get('id')
            if first_attr_exp_id is not None and int(first_attr_exp_id) != exp_id:
                raise RuntimeError(f"Completed experiment {exp_id} has mismatching id attribute in {first_h5_path}:{first_group_path}")

            second_attr_exp_id = second_group.attrs.get('id')
            if second_attr_exp_id is not None and int(second_attr_exp_id) != exp_id:
                raise RuntimeError(f"Completed experiment {exp_id} has mismatching id attribute in {second_h5_path}:{second_group_path}")

            first_keys = set(first_group.keys())
            second_keys = set(second_group.keys())
            if first_keys != second_keys:
                raise RuntimeError(
                    f"Completed experiment {exp_id} has different stored datasets in "
                    f"{first_h5_path}:{first_group_path} and {second_h5_path}:{second_group_path}"
                )

            for dataset_name in first_keys:
                first_dataset = first_group[dataset_name]
                second_dataset = second_group[dataset_name]
                if not isinstance(first_dataset, h5py.Dataset) or not isinstance(second_dataset, h5py.Dataset):
                    raise RuntimeError(
                        f"Completed experiment {exp_id} contains unsupported duplicate group structure for dataset {dataset_name}"
                    )
                if not np.array_equal(first_dataset[()], second_dataset[()]):
                    raise RuntimeError(
                        f"Completed experiment {exp_id} differs between "
                        f"{first_h5_path}:{first_group_path}/{dataset_name} and "
                        f"{second_h5_path}:{second_group_path}/{dataset_name}"
                    )

    def discover_completed_jobs(self):
        if rank != 0:
            return OrderedDict()

        logging.info("Server: Scanning worker HDF5 files for completed experiments...")
        worker_jobs = OrderedDict()

        with h5py.File(self.hdf_file_path, 'r', libver='latest') as h5_file:
            cfg_set = h5_file['exps_cfgs'][()]
        exp_lookup = self.get_experiment_lookup(cfg_set)

        for worker_h5_path in self.get_resume_worker_files():
            try:
                worker = self.get_worker_from_h5_path(worker_h5_path)
            except RuntimeError:
                logging.warning("Server: Skipping unexpected worker HDF5 filename %s", worker_h5_path)
                continue

            with h5py.File(worker_h5_path, 'r', libver='latest') as worker_h5_file:
                if 'exps' not in worker_h5_file:
                    continue

                for tid_key in worker_h5_file['exps']:
                    tid_group = worker_h5_file['exps'][tid_key]
                    for off_key in tid_group:
                        off_group = tid_group[off_key]
                        for icc_key in off_group:
                            exp_group = off_group[icc_key]
                            if not self.has_clean_completed_result(exp_group):
                                continue
                            group_path = f'exps/{tid_key}/{off_key}/{icc_key}'

                            exp_id = exp_group.attrs.get('id')
                            if exp_id is None:
                                exp_id = exp_lookup.get(
                                    (
                                        self.strip_prefix(tid_key, 'T_'),
                                        self.strip_prefix(off_key, 'B_'),
                                        self.strip_prefix(icc_key, 'C_'),
                                    )
                                )
                                if exp_id is None:
                                    logging.warning("Server: Missing experiment id attribute for %s/%s/%s in %s", tid_key, off_key, icc_key, worker_h5_path)
                                    continue

                            exp_id = int(exp_id)
                            if not 0 <= exp_id < len(cfg_set):
                                raise RuntimeError(f"Invalid completed experiment id {exp_id} in {worker_h5_path}:{group_path}")
                            expcfg = self.get_experiment_cfg(cfg_set, exp_id)
                            if group_path != self.get_experiment_group_path(expcfg):
                                raise RuntimeError(f"Completed experiment {exp_id} has mismatching configuration in {worker_h5_path}:{group_path}")
                            if exp_id in self.completed_experiment_ids:
                                first_h5_path, first_group_path = self.completed_experiment_sources[exp_id]
                                self.ensure_equivalent_completed_experiment(
                                    cfg_set,
                                    exp_id,
                                    first_h5_path,
                                    first_group_path,
                                    worker_h5_path,
                                    group_path,
                                )
                                logging.warning("Server: Duplicate completed experiment %s found in %s, keeping first occurrence", exp_id, worker_h5_path)
                                continue

                            worker_jobs.setdefault(worker, []).append(((self.get_experiment_name(exp_id), exp_id), expcfg))
                            self.completed_experiment_ids.add(exp_id)
                            self.completed_experiment_sources[exp_id] = (worker_h5_path, group_path)

        if self.completed_experiment_ids:
            logging.info("Server: Found %s completed experiments to reuse", len(self.completed_experiment_ids))
        else:
            logging.info("Server: No completed experiments found in worker HDF5 files")

        return worker_jobs

    def restore_completed_jobs(self):
        if rank != 0 or not self.options.get('resume', False):
            return

        worker_jobs = self.discover_completed_jobs()
        for worker, jobs in worker_jobs.items():
            self.process_done_job_list((None, jobs), worker)

        if worker_jobs:
            logging.info("Server: Restored campaign links for %s completed experiments", len(self.completed_experiment_ids))

    def open_h5_file(self):
        if rank == 0:
            self.hdf_file_path = self.options['campaign_fpath']
        else:
            #out_dir = os.path.dirname(self.options['campaign_fpath'])
            self.hdf_file_path = self.get_worker_hdf5_path(rank)# out_dir + "/w_"+str(rank)+ ".hdf5"
        with h5py.File(self.hdf_file_path, 'a', libver='latest') as h5_file:
            logging.debug(" ".join(["Rank[", str(rank), "] hdf_file_path:", str(self.hdf_file_path)]))

        #self.hdf_file = h5py.File(self.hdf_file_path, 'a')

    def write_h5_env_cfg(self):
        if rank != 0:
            self.env_cfg['mro_path'] += "/mro_w_"+str(rank)+ ".hdf5"

            with h5py.File(self.hdf_file_path, 'a', libver='latest') as h5_file:
                if 'env_config' not in h5_file:
                    h5_env_config_group = h5_file.create_group('env_config')
                else:
                    h5_env_config_group = h5_file['env_config']

                if 'exps' not in h5_file:
                    h5_file.create_group('exps')

                hdf_types.write_h5_group_attributes(h5_env_config_group, self.env_cfg)

    def create_mro_h5(self):
        if rank != 0:
            out_dir = os.path.dirname(self.options['campaign_fpath'])
            self.mro_h5_file_path = self.env_cfg['mro_path']
            with h5py.File(self.mro_h5_file_path, 'a', libver='latest') as mro_h5_file:
                logging.debug(" ".join(["Rank[", str(rank), "] mro_h5_file_path:", str(self.mro_h5_file_path)]))

    def distribute(self, value, tag, phase):
        # Startup uses point-to-point object messages so rank zero can time out
        # even when a worker never reaches the initial options rendezvous.
        if rank != 0:
            value = comm.recv(source=0, tag=tag)
            comm.send('ack', dest=0, tag=TAG_SETUP_ACK)
            return value
        sends = {}
        acknowledgements = {}
        for worker in range(1, size):
            self.watchdog.expect(worker, phase)
            acknowledgements[worker] = comm.irecv(source=worker, tag=TAG_SETUP_ACK)
            sends[worker] = comm.isend(value, dest=worker, tag=tag)
        if not self.watchdog.timeout:
            for worker in sends:
                sends[worker].wait()
                acknowledgements[worker].wait()
                self.watchdog.forget(worker)
            return value
        while sends or acknowledgements:
            progressed = False
            for worker, request in list(sends.items()):
                if request.test()[0]:
                    del sends[worker]
                    progressed = True
                    if worker not in acknowledgements:
                        self.watchdog.forget(worker)
            for worker, request in list(acknowledgements.items()):
                if request.test()[0]:
                    del acknowledgements[worker]
                    progressed = True
                    if worker not in sends:
                        self.watchdog.forget(worker)
            self.watchdog.check()
            if (sends or acknowledgements) and not progressed:
                self.watchdog.pause()
        return value

    def send_recv_cli_options(self, options=None):
        self.options = self.distribute(options, TAG_CLI_OPTIONS, 'options')

    def is_dhash(self):
        dict = hdf_types.get_empty_h5_env_attrs_dict()
        with h5py.File(self.hdf_file_path, 'r', libver='latest') as h5_file:
            dict = hdf_types.read_h5_group_attributes(h5_file['env_config'], dict)
            print(dict)
            if 'dhash_path' in dict:
                return dict['dhash_path'] != None
        return False

    def send_recv_common_env_cfg(self, add_options=None):
        dict = hdf_types.get_empty_h5_env_attrs_dict()
        if rank == 0:
            with h5py.File(self.hdf_file_path, 'r', libver='latest') as h5_file:
                dict = hdf_types.read_h5_group_attributes(h5_file['env_config'], dict)
                if add_options != None:
                    if 'dhash_host_address' in add_options: dict['dhash_host_address'] = add_options['dhash_host_address']
                    if 'dhash_host_port' in add_options: dict['dhash_host_port'] = add_options['dhash_host_port']

        self.env_cfg = self.distribute(dict, TAG_ENV_CONFIG, 'environment')
        logging.debug(" ".join(["Rank[", str(rank), "] env_cfg:", str(self.env_cfg)]))

    def send_recv_has_pending_jobs(self, has_pending_jobs=None):
        return self.distribute(has_pending_jobs, TAG_PENDING_JOBS, 'pending_jobs')

    def client_requests_job(self):
        if rank != 0:
            comm.send('req', dest=0, tag=TAG_REQUEST_JOB)
            data = comm.recv(source=0, tag=TAG_SEND_JOB)
            cmd = data[0]
            if cmd == 'job':
                logging.debug("C[" + str(rank) + "] gathered job " + str(data))
                comm.send('ack', dest=0, tag=TAG_CLIENT_ACK)
                return data[1]
            if cmd == 'stop' and self.options.get('inactivity_timeout', 0):
                comm.send('ack', dest=0, tag=TAG_STOP_ACK)
        return None

    def create_job_list(self):
        if rank == 0:
            self.experiment_job_partitions = {worker: [] for worker in range(1, size)}
            #self.job_list = []
            logging.info("Server: Creating Job List...")
            with h5py.File(self.hdf_file_path, 'r', libver='latest') as h5_file:
                n_experiments = len(h5_file['exps_cfgs']) #len(h5_file["experiments"])

            queued_experiments = 0
            worker_batch_size = 1

            with tqdm(total=n_experiments, desc="Created Jobs") as pbar:
                cfg_set = None
                with h5py.File(self.hdf_file_path, 'r', libver='latest') as h5_file:
                    cfg_set = h5_file['exps_cfgs'][()]
                    # TODO: do we need to sort here in case of dhash? Should be sorted by cycle in exps_cfgs dataset from prepare_campaign
                for experiment in range(n_experiments): #h5_file["experiments"]:
                    dict = self.get_experiment_cfg(cfg_set, experiment)
                    #print(dict)
                    #dict = hdf_types.read_h5_group_attributes(h5_file["experiments"][experiment]["exps_cfgs"], dict)
                    n_exp = self.get_experiment_name(experiment)

                    if experiment in self.completed_experiment_ids:
                        pbar.update()
                        continue

                    worker = self.get_assigned_worker(experiment)
                    worker_joblists = self.experiment_job_partitions[worker]
                    if not worker_joblists or len(worker_joblists[-1][1]) >= worker_batch_size:
                        worker_joblists.append(((worker, len(worker_joblists)), []))
                    worker_joblists[-1][1].append(((n_exp, experiment), dict))
                
                    queued_experiments += 1
                    pbar.update()

            self.n_experiments = queued_experiments
            logging.info(
                "Server: Queued %s pending experiments, skipped %s completed experiments",
                self.n_experiments,
                len(self.completed_experiment_ids),
            )

    def process_done_job_list(self, joblist, worker):
        #with h5py.File(self.hdf_file_path, 'a') as h5_worker_file:
        #print("DONE LIST", joblist)
        with h5py.File(self.hdf_file_path, 'a', libver='latest') as h5_file:
            if 'exps' not in h5_file:
                g = h5_file.create_group('exps')
            else:
                g = h5_file['exps']

            if self.options['consolidate'] == True:
                n_experiments = len(h5_file['exps_cfgs'])
                reference_data = h5_file['REF']['DAT']
                inner_shape_tlm = len(reference_data['tlm']) if 'tlm' in reference_data else 0
                if 'RES' not in h5_file:
                    r = h5_file.create_group('RES')
                else:
                    r = h5_file['RES']

                if 'DPERF' not in r and 'perf' in reference_data:
                    dt = reference_data['perf'].dtype
                    dperf = r.create_dataset('DPERF', dtype=dt, shape=(n_experiments,))
                else:
                    dperf = r.get('DPERF')
                
                if 'DRES' not in r:
                    dt = h5_file['REF']['DAT']['res'].dtype
                    dres = r.create_dataset('DRES', dtype=dt, shape=(n_experiments,))
                else:
                    dres = r['DRES']

                if 'DTLM' not in r and 'tlm' in reference_data:
                    dt = reference_data['tlm'].dtype
                    dtlm = r.create_dataset('DTLM', dtype=dt, shape=(n_experiments,inner_shape_tlm,),
                                            maxshape=(n_experiments, None))
                else:
                    dtlm = r.get('DTLM')
                if 'DTLM_LENGTHS' not in r:
                    tlm_lengths = r.create_dataset('DTLM_LENGTHS', dtype='uint64', shape=(n_experiments,))
                else:
                    tlm_lengths = r['DTLM_LENGTHS']
                
                if 'DHASH' not in r:
                    dt = np.dtype([('match_exp_id', 'uint64'), ('match_exp_cycle', 'uint64'), ('sim_cycle', 'uint64') ])
                    dhash = r.create_dataset('DHASH', dtype=dt, shape=(n_experiments,))
                else:
                    dhash = r['DHASH']
                
                if self.options['eos_diff'] == True:
                    if 'DDIF' not in r:
                        dt = np.dtype([('worker', 'int8'),
                                       ('rtl_diff_final_cc', 'uint64'), ('rtl_diff_length','uint64'), ('rtl_diff_hash','uint64'),
                                       ('sys_diff_final_cc', 'uint64'), ('sys_diff_length','uint64'), ('sys_diff_hash','uint64') ])
                        ddif = r.create_dataset('DDIF', dtype=dt, shape=(n_experiments,))
                    else:
                        ddif = r['DDIF']
                optional_names = ['DPERF', 'DHASH']
                if 'DDIF' in r:
                    optional_names.append('DDIF')
                optional_presence = {
                    name: r.require_dataset(name + '_PRESENT', shape=(n_experiments,), dtype='bool')
                    for name in optional_names
                }
            Gs = {}

            ubit = joblist[0]
            for job in joblist[1]:
                (exp_name, exp_id) = job[0]
                expcfg = job[1]

                if exp_name not in g:
                    e = g.create_group(exp_name)
                else:
                    e = g[exp_name]

                if 'pDAT' in e:
                    del e['pDAT']

                tid = expcfg['target_id']
                tid_str = 'T_'+str(tid)
                off = expcfg['bit_offset']
                off_str = 'B_'+str(off)
                icc = expcfg['cycle']
                icc_str = 'C_'+str(icc)
                group_path = 'exps/' + tid_str + "/" + off_str + "/" + icc_str
                e['pDAT'] = h5py.ExternalLink(self.get_worker_hdf5_filename(worker),
                                            #"experiments/" + exp_name + "/DAT"
                                            group_path
                                            )
                Gs[exp_id] = group_path

            if self.options['consolidate'] == True:
                for job in joblist[1]:
                    (exp_name, exp_id) = job[0]
                    group_path = Gs[exp_id]

                    with h5py.File(f"{self.get_worker_hdf5_path(worker)}", 'r', libver='latest', swmr=True) as worker_h5_file:
                        data = worker_h5_file[group_path]
                        # A retry can omit datasets written by its previous attempt.
                        dres[exp_id] = np.zeros((), dtype=dres.dtype)
                        dhash[exp_id] = np.zeros((), dtype=dhash.dtype)
                        if dperf is not None:
                            dperf[exp_id] = np.zeros((), dtype=dperf.dtype)
                        if dtlm is not None:
                            dtlm[exp_id, :] = np.zeros(dtlm.shape[1], dtype=dtlm.dtype)
                        tlm_lengths[exp_id] = 0
                        for present in optional_presence.values():
                            present[exp_id] = False
                        if 'DDIF' in r:
                            r['DDIF'][exp_id] = np.zeros((), dtype=r['DDIF'].dtype)

                        if 'res' not in data or len(data['res']) == 0:
                            logging.warning("Worker %s has no result for experiment %s", worker, exp_id)
                            continue
                        clean_result_idx = self.get_latest_clean_result_index(data)
                        result_idx = len(data['res']) - 1 if clean_result_idx is None else clean_result_idx
                        dres[exp_id] = data['res'][result_idx]
                        if 'perf' in data and len(data['perf']):
                            if dperf is None:
                                dperf = r.create_dataset('DPERF', dtype=data['perf'].dtype, shape=(n_experiments,))
                            perf_idx = result_idx if len(data['perf']) > result_idx else 0
                            dperf[exp_id] = data['perf'][perf_idx]
                            optional_presence['DPERF'][exp_id] = True

                        if 'tlm' in data:
                            trace_length = len(data['tlm'])
                            if dtlm is None:
                                dtlm = r.create_dataset('DTLM', dtype=data['tlm'].dtype,
                                                        shape=(n_experiments, trace_length),
                                                        maxshape=(n_experiments, None))
                            elif trace_length > dtlm.shape[1]:
                                if dtlm.maxshape[1] is not None:
                                    # Older snapshots used a fixed-width dataset.
                                    temporary_name = '_DTLM_resized'
                                    if temporary_name in r:
                                        del r[temporary_name]
                                    resized = r.create_dataset(temporary_name, dtype=dtlm.dtype,
                                                               shape=(n_experiments, trace_length),
                                                               maxshape=(n_experiments, None))
                                    for start in range(0, n_experiments, 128):
                                        resized[start:start + 128, :dtlm.shape[1]] = dtlm[start:start + 128, :]
                                    del r['DTLM']
                                    r.move(temporary_name, 'DTLM')
                                    dtlm = r['DTLM']
                                else:
                                    dtlm.resize(trace_length, axis=1)
                            dtlm[exp_id, :trace_length] = data['tlm'][()]
                            tlm_lengths[exp_id] = trace_length

                        if 'dhash' in data and len(data['dhash']):
                            dhash_idx = result_idx if len(data['dhash']) > result_idx else 0
                            dhash[exp_id] = data['dhash'][dhash_idx]
                            optional_presence['DHASH'][exp_id] = True
                        
                        if self.options['eos_diff'] == True:
                            def get_res_as_dict(res):
                                ret = { 'main_ret': res[0]
                                    , 'sim_flags': res[1]
                                    , 'final_cc': res[2]
                                    , 'final_pc_faulty': res[3]
                                    , 'final_pc_shadow': res[4]
                                    , 'final_pc_iss': res[5]
                                }
                                return ret
                            def get_tid_bid_inj(path):
                                tid = path[path.find('/T_')+3:path.find('/B_')]
                                bid = path[path.find('/B_')+3:path.find('/C_')]
                                inj = path[path.find('/C_')+3:]
                                return int(tid), int(bid), int(inj)

                            rtl_diff_final_cc = rtl_diff_length = sys_diff_final_cc = sys_diff_length = rtl_diff_hash = sys_diff_hash = 0
                            #1: retrieve the experiment's worker h5 path w_<worker_nmb>.hdf5/exps/T_<TID>/B_<BID>/C_<INJ>
                            tid, bid, inj, = get_tid_bid_inj(group_path)
                            #1.1: retrieve the eos cc from res
                            eos_cc = get_res_as_dict(worker_h5_file[group_path]['res'][result_idx])['final_cc']
                            mro_fpath = self.get_worker_diff_hdf5_path(worker)
                            #2: reconstruct path to the experiments mro group path UID_<TID>_<BID>/<INJ>
                            if os.path.isfile(mro_fpath):
                                with h5py.File(mro_fpath, 'r', libver='latest') as mro_h5:
                                    mro_o = mro_h5.get(f"UID_{tid}_{bid}/{inj}")
                                    if mro_o is not None:
                                        if 'rtl' in mro_o and len(mro_o['rtl']):
                                            rtl_diff_final_cc, rtl_diff_hash, rtl_diff = mro_o['rtl'][-1,]
                                            rtl_diff_length = len(rtl_diff)
                                            optional_presence['DDIF'][exp_id] = True
                                        if 'sys' in mro_o and len(mro_o['sys']):
                                            sys_diff_final_cc, sys_diff_hash, sys_diff = mro_o['sys'][-1,]
                                            sys_diff_length = len(sys_diff)
                                            optional_presence['DDIF'][exp_id] = True

                            ddif[exp_id] = (worker, rtl_diff_final_cc, rtl_diff_length, rtl_diff_hash, sys_diff_final_cc, sys_diff_length, sys_diff_hash)



@click.command()
@click.argument('campaign_fpath', nargs=1, type=click.Path(exists=True))
@click.option('--log-level', '-log', default="INFO", metavar='LOGLEVEL')
@click.option('--consolidate/--no-consolidate', default=False)
@click.option('--eos_diff/--no-eos_diff', default=False)
@click.option('--resume/--no-resume', default=False, help='Reuse completed worker results and only issue unfinished experiments')
@click.option('--inactivity-timeout', default=0.0, type=float, callback=inactivity_timeout_value,
              show_default=True, metavar='SECONDS',
              help='Abort on per-worker MPI coordination inactivity; 0 disables the watchdog')
#@click.option('--analyze/--no-analyze', default=False)
def server(campaign_fpath, log_level, consolidate, eos_diff, resume, inactivity_timeout=0.0):
    logging.info("Starting Run Campaign - SERVER(" + str(rank) + ")")
    if size < 2:
        raise click.ClickException("Campaign execution requires at least two MPI ranks (one server and one worker)")

    #if analyze: consolidate = True
    options = {
        'campaign_fpath': campaign_fpath,
        'log_level': log_level,
        'consolidate': consolidate,
        'eos_diff': eos_diff,
        'resume': resume,
        'inactivity_timeout': inactivity_timeout,
        #'analyze': analyze,
    }

    core = Core(options)
    try:
        logging.info("Send options")
        core.send_recv_cli_options(options)
        logging.info("Open HDF5 Files")
        core.open_h5_file()
        logging.info("Read and Distribute Environment Config")

        # Launch the first instance of the DhashServer
        #core.send_recv_common_env_cfg()
        dhash_cmd = None
        if core.is_dhash():
            dhash_cfg = {}
            port = simulate.get_tcp_port()
            dhash_cfg['dhash_host_address'] = '127.0.0.1'
            dhash_cfg['dhash_host_port'] = port #'46853'#port #'1234'#port#'1234'#port

            logging.info("Write Environment Config in Worker HDF5s")
            core.send_recv_common_env_cfg(dhash_cfg)

            dhash_server_exe = os.path.dirname(core.env_cfg['FIVP_EXE']) + "/src/common/dhash_server"
            dhash_cmd = [dhash_server_exe, str(dhash_cfg['dhash_host_port']), core.env_cfg['dhash_path']]
        else:
            core.send_recv_common_env_cfg()

        with simulate.running_dhash_server(dhash_cmd):
            run_jobs(core)
    except BaseException as error:
        core.watchdog.interrupt(error)
        raise
    else:
        core.watchdog.complete()


def run_jobs(core):
    core.restore_completed_jobs()
    core.create_job_list()
    has_pending_jobs = core.send_recv_has_pending_jobs(core.n_experiments > 0)
    if not has_pending_jobs:
        logging.info("NO JOBS left to do.")
        return
    if core.options.get('inactivity_timeout', 0):
        run_jobs_with_watchdog(core)
        return
    comm.Barrier()

    issued_job_lists = {}
    done_job_list = []
    stopped_workers = set()

    logging.info("Server: Starting Job List Assignment...")
    with tqdm(total=core.n_experiments, desc="Issued Experiments", position=0, leave=True, dynamic_ncols=True) as issue_pbar:
        with tqdm(total=core.n_experiments, desc="Completed Experiments", position=1, leave=True, dynamic_ncols=True) as complete_pbar:
            while True:
                logging.debug(" ".join(['Rank[', str(0),'] wait for request']))
                info = MPI.Status()
                req = comm.irecv(source=MPI.ANY_SOURCE, tag=TAG_REQUEST_JOB)
                data = req.wait(status=info)
                src = worker_rank = info.Get_source()
                logging.debug(" ".join(['Rank[', str(src),'] sent:', data]))

                # which means any other older requests are done.
                if src in issued_job_lists:
                    done_job_list = issued_job_lists.pop(src)

                if done_job_list != []:
                    core.process_done_job_list(done_job_list, src)
                    complete_pbar.update(len(done_job_list[1]))
                    done_job_list = []

                if core.experiment_job_partitions[src]:
                    joblist = core.experiment_job_partitions[src].pop(0)
                    comm.send(['job', joblist], dest=src, tag=TAG_SEND_JOB)
                    comm.recv(source=src, tag=TAG_CLIENT_ACK)
                    issued_job_lists[src] = joblist
                    issue_pbar.update(len(joblist[1]))
                    issue_pbar.refresh()
                else:
                    comm.send(['stop', ], dest=src, tag=TAG_SEND_JOB)
                    stopped_workers.add(src)

                if issued_job_lists == {} and len(stopped_workers) == size - 1:
                    break

    logging.info("NO JOBS left to do.")


def run_jobs_with_watchdog(core):
    watchdog = core.watchdog
    workers = {}
    for worker in range(1, size):
        watchdog.expect(worker, 'worker_request')
        workers[worker] = {
            'phase': 'worker_request',
            'receive': comm.irecv(source=worker, tag=TAG_REQUEST_JOB),
            'joblist': None,
        }

    logging.info("Server: Starting Job List Assignment with %gs inactivity timeout", watchdog.timeout)
    with tqdm(total=core.n_experiments, desc="Issued Experiments", position=0, leave=True, dynamic_ncols=True) as issue_pbar:
        with tqdm(total=core.n_experiments, desc="Completed Experiments", position=1, leave=True, dynamic_ncols=True) as complete_pbar:
            while workers:
                progressed = False
                # Poll every rank before checking deadlines. A completed request
                # from one rank cannot reset another rank's activity timestamp.
                for worker, state in list(workers.items()):
                    if 'send' in state and state['send'].test()[0]:
                        del state['send']
                        progressed = True
                    if 'receive' in state:
                        ready, _ = state['receive'].test()
                        if ready:
                            del state['receive']
                            progressed = True
                    if 'receive' in state or 'send' in state:
                        continue
                    if state['phase'] == 'stop_ack':
                        watchdog.forget(worker)
                        del workers[worker]
                        continue
                    if state['phase'] == 'job_ack':
                        state['phase'] = 'worker_request'
                        state['receive'] = comm.irecv(source=worker, tag=TAG_REQUEST_JOB)
                        watchdog.expect(worker, 'worker_request', state['joblist'])
                        continue

                    watchdog.forget(worker)
                    if state['joblist'] is not None:
                        core.process_done_job_list(state['joblist'], worker)
                        complete_pbar.update(len(state['joblist'][1]))
                    if core.experiment_job_partitions[worker]:
                        joblist = core.experiment_job_partitions[worker].pop(0)
                        watchdog.expect(worker, 'job_ack', joblist)
                        workers[worker] = {
                            'phase': 'job_ack',
                            'joblist': joblist,
                            'receive': comm.irecv(source=worker, tag=TAG_CLIENT_ACK),
                            'send': comm.isend(['job', joblist], dest=worker, tag=TAG_SEND_JOB),
                        }
                        issue_pbar.update(len(joblist[1]))
                    else:
                        # Eager send completion alone does not prove that the
                        # worker received stop; keep watching until it confirms.
                        watchdog.expect(worker, 'stop_ack')
                        workers[worker] = {
                            'phase': 'stop_ack',
                            'receive': comm.irecv(source=worker, tag=TAG_STOP_ACK),
                            'send': comm.isend(['stop'], dest=worker, tag=TAG_SEND_JOB),
                        }
                watchdog.check()
                if workers and not progressed:
                    watchdog.pause()
    logging.info("NO JOBS left to do.")


def client():
    logging.info("Starting Run Campaign - CLIENT(" + str(rank) + ")")
    core = Core()
    core.send_recv_cli_options(None)
    core.send_recv_common_env_cfg()
    has_pending_jobs = core.send_recv_has_pending_jobs()
    if not has_pending_jobs:
        return
    if not core.options.get('inactivity_timeout', 0):
        comm.Barrier()
    core.open_h5_file()
    core.write_h5_env_cfg()
    core.create_mro_h5()

    while True:
        message = core.client_requests_job()
        #print (message)
        if message == None:
            break
        else:
            joblist = message[1]
            joblist.sort(key=lambda x: x[1]['cycle']) # sort it by cycles

            # write group lists for the full job
            if True:#if core.is_dhash():
                with h5py.File(core.mro_h5_file_path, 'a', libver='latest') as h5_file:
                    h5_file.swmr_mode = True
                    expcfg = joblist[0][1]
                    #print("expcfg0 ", expcfg)

                    uid_group_path = "UID_" +  str(expcfg['target_id']) + "_" + str(expcfg['bit_offset'])
                    # create if not exists and open the UID group within MRO
                    if uid_group_path not in h5_file:
                        h5_file.create_group(uid_group_path)
                    g_uid = h5_file[uid_group_path]

                    # now create a new group for each of this unique targets
                    # create if not exists the injection cycle group within the UID group
                    for job in joblist:
                        expcfg = job[1]
                        #print("expcfg1 ", expcfg)
                        inj_group_path = str(expcfg['cycle'])
                        if inj_group_path not in g_uid:
                            g_uid.create_group(inj_group_path)

            group_path = ""


            with h5py.File(core.hdf_file_path, 'a', libver='latest') as h5_file:
                h5_file.swmr_mode = True
                for job in joblist:
                    (exp_name, exp_id) = job[0]
                    expcfg = job[1]

                    tid = expcfg['target_id']
                    tid_str = 'T_'+str(tid)
                    off = expcfg['bit_offset']
                    off_str = 'B_'+str(off)
                    icc = expcfg['cycle']
                    icc_str = 'C_'+str(icc)
                    group_path = 'exps/' + tid_str + "/" + off_str + "/" + icc_str

                    if tid not in core.created_offs_:
                        core.created_offs_[tid] = []

                    if tid not in core.created_iccs_:
                        core.created_iccs_[tid] = {}
                    if off not in core.created_iccs_[tid]:
                        core.created_iccs_[tid][off] = []

                    if tid not in core.created_tids_:
                    #try:
                        if tid_str not in h5_file['exps']:
                            h5_file['exps'].create_group(tid_str)
                        core.created_tids_.insert(0, tid)
                    #except:
                    #    print("failed to create", tid_str, "in exps/", "[", core.hdf_file_path,"]")

                    if off not in core.created_offs_[tid]:
                    #try:
                #with h5py.File(core.hdf_file_path, 'a', libver='latest') as h5_file:
                        if off_str not in h5_file['exps'][tid_str]:
                            h5_file['exps'][tid_str].create_group(off_str)
                        core.created_offs_[tid].insert(0, off)
                    #except:
                    #    print("failed to create", off_str, "in exps/"+tid_str, "[", core.hdf_file_path,"]")

                    if icc not in core.created_iccs_[tid][off]:
                        #try:
                    #with h5py.File(core.hdf_file_path, 'a', libver='latest') as h5_file:
                        if icc_str not in h5_file['exps'][tid_str][off_str]:
                            g = h5_file['exps'][tid_str][off_str].create_group(icc_str)
                            # write the ID the experiment as an attribute for faster backwards analysis (from worker hdf5 to campaign hdf5)
                            hdf_types.write_h5_group_attributes(g, {'id': exp_id} )
                        core.created_iccs_[tid][off].insert(0, icc)
                    #except:
                    #    print("failed to create", icc_str, "in exps/"+tid_str+"/"+off_str, "[", core.hdf_file_path,"]")

            for job in joblist:
                #exp_name = job[0]
                (exp_name, exp_id) = job[0]
                expcfg = job[1]
                tid = expcfg['target_id']
                tid_str = 'T_'+str(tid)
                off = expcfg['bit_offset']
                off_str = 'B_'+str(off)
                icc = expcfg['cycle']
                icc_str = 'C_'+str(icc)
                group_path = 'exps/' + tid_str + "/" + off_str + "/" + icc_str

                with h5py.File(core.hdf_file_path, 'r', libver='latest', swmr=True) as h5_file:
                    if core.options.get('resume', False) and group_path in h5_file and core.has_clean_completed_result(h5_file[group_path]):
                        logging.info("Client[%s]: Reusing existing outcome for experiment %s", rank, exp_id)
                        continue

                # Native writers may leave old rows or optional datasets behind.
                # Replace only the experiment that is about to be executed.
                with h5py.File(core.hdf_file_path, 'a', libver='latest') as h5_file:
                    if group_path in h5_file:
                        del h5_file[group_path]
                    h5_file.create_group(group_path).attrs['id'] = exp_id
                with h5py.File(core.mro_h5_file_path, 'a', libver='latest') as h5_file:
                    diff_path = f"UID_{tid}_{off}/{icc}"
                    if diff_path in h5_file:
                        del h5_file[diff_path]
                    h5_file.create_group(diff_path)

                core.env_cfg['experiment_uid'] = exp_id
                stdout, stderr, rc = simulate.run_simulate(core.env_cfg, expcfg, h5_file_path=core.hdf_file_path,
                                                           #h5_group_path='exps/'+exp_name+'/DAT'
                                                           h5_group_path=group_path
                                                           )
                if(rc != 0):
                    print(stderr)

def main():
    try:
        # Help exits before the server broadcasts; let every rank exit together.
        if rank == 0 or '--help' in sys.argv[1:]:
            server()
        else:
            client()
    except BaseException as error:
        if size > 1 and (not isinstance(error, SystemExit) or error.code):
            comm.Abort(1)
        raise


if __name__ == '__main__':
    main()
