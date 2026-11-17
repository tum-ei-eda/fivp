"""Exercise MPI campaign bookkeeping with real HDF5 files and mocked workers."""

from pathlib import Path
from types import SimpleNamespace
import shutil
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

import h5py
import numpy as np
from click.testing import CliRunner

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
# Importing mpi4py initializes an MPI runtime, even for the HDF5-only checks.
mpi = SimpleNamespace(COMM_WORLD=Mock(), ANY_SOURCE=-1, Status=Mock)
mpi.COMM_WORLD.Get_size.return_value = 3
mpi.COMM_WORLD.Get_rank.return_value = 0
with patch.dict(sys.modules, {'mpi4py': SimpleNamespace(MPI=mpi)}):
    import run_campaign


RES_TYPE = np.dtype([(name, '<i8' if name in ('main_ret', 'sim_flags') else '<u8')
                     for name in ('main_ret', 'sim_flags', 'final_cc',
                                  'final_pc_faulty', 'final_pc_shadow', 'final_pc_iss')])
PERF_TYPE = np.dtype([(name, '<u8') for name in run_campaign.hdf_types.PERF_DICT_KEY])
TLM_TYPE = np.dtype([(name, '<u8') for name in run_campaign.hdf_types.TLM_DICT_KEY])
DHASH_TYPE = np.dtype([(name, '<u8') for name in ('match_exp_id', 'match_exp_cycle', 'sim_cycle')])
FINISHED = run_campaign.hdf_types.enum_simulation_event_flags['FINISHED_RTL']
ERROR = -0x8000000000000000


def results(*rows):
    return np.array([(ret, flags, cycle, 0, 0, 0) for ret, flags, cycle in rows], dtype=RES_TYPE)


def traces(*values):
    return np.array([(index, 1, 0x100, value, 0, 4, 0, 1)
                     for index, value in enumerate(values)], dtype=TLM_TYPE)


class CampaignFiles(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.campaign = self.root / 'campaign.hdf5'
        self.mro = self.root / 'mro'
        self.mro.mkdir()
        self.options = {'campaign_fpath': str(self.campaign), 'resume': False,
                        'consolidate': True, 'eos_diff': False}
        self.core = run_campaign.Core(self.options)
        self.core.hdf_file_path = str(self.campaign)
        self.core.env_cfg = {'mro_path': str(self.mro)}
        with h5py.File(self.campaign, 'w', libver='latest') as h5:
            h5['exps_cfgs'] = np.array([[0, 2, 3, 10, 0], [1, 2, 3, 20, 0]], dtype='u8')
            h5.create_group('env_config')
            ref = h5.create_group('REF/DAT')
            ref['res'] = results((0, FINISHED, 40))
            ref['perf'] = np.zeros(1, dtype=PERF_TYPE)
            ref['tlm'] = traces(7, 8)
        self.addCleanup(patch.stopall)
        patch.object(run_campaign, 'rank', 0).start()
        patch.object(run_campaign, 'size', 3).start()
        self.comm = patch.object(run_campaign, 'comm').start()

    def job(self, exp_id=0):
        with h5py.File(self.campaign, 'r') as h5:
            cfg = self.core.get_experiment_cfg(h5['exps_cfgs'], exp_id)
        return ((self.core.get_experiment_name(exp_id), exp_id), cfg)

    def worker_result(self, exp_id=0, worker=1, *, result=None, tlm=(7,), attr_id='default'):
        job = self.job(exp_id)
        group_path = self.core.get_experiment_group_path(job[1])
        with h5py.File(self.core.get_worker_hdf5_path(worker), 'a', libver='latest') as h5:
            group = h5.require_group(group_path)
            if attr_id is not None:
                group.attrs['id'] = exp_id if attr_id == 'default' else attr_id
            group['res'] = results((0, FINISHED, 40)) if result is None else result
            if tlm is not None:
                group['tlm'] = traces(*tlm)
        return group_path

    def consolidate(self, *exp_ids, worker=1):
        self.core.process_done_job_list((None, [self.job(exp_id) for exp_id in exp_ids]), worker)

    def test_worker_paths_and_links_stay_with_campaign(self):
        self.core.options['campaign_fpath'] = 'campaign.hdf5'
        self.assertEqual(self.core.get_worker_hdf5_path(1), 'w_1.hdf5')
        self.core.options['campaign_fpath'] = str(self.campaign)
        self.worker_result()
        self.consolidate(0)
        with h5py.File(self.campaign, 'r') as h5:
            link = h5['exps/EX_000'].get('pDAT', getlink=True)
            self.assertEqual(link.filename, 'w_1.hdf5')
            self.assertEqual(h5['exps/EX_000/pDAT/res'][0]['final_cc'], 40)
        moved = self.root / 'moved'
        moved.mkdir()
        shutil.copy2(self.campaign, moved / self.campaign.name)
        shutil.copy2(self.root / 'w_1.hdf5', moved / 'w_1.hdf5')
        with h5py.File(moved / self.campaign.name, 'r') as h5:
            self.assertEqual(h5['exps/EX_000/pDAT/res'][0]['final_cc'], 40)

    def test_resume_checks_identity_before_skipping(self):
        for attr_id in (-1, 2, 1):
            with self.subTest(attr_id=attr_id):
                self.worker_result(attr_id=attr_id)
                with self.assertRaisesRegex(RuntimeError, 'experiment|configuration'):
                    self.core.discover_completed_jobs()
                (self.root / 'w_1.hdf5').unlink()

    def test_resume_recovers_legacy_id_zero_and_skips_only_clean_jobs(self):
        self.worker_result(attr_id=None)
        self.worker_result(1, worker=2, result=results((1, FINISHED, 41)))
        self.options['resume'] = True
        self.core.restore_completed_jobs()
        self.core.create_job_list()
        self.assertEqual(self.core.completed_experiment_ids, {0})
        self.assertEqual(self.core.n_experiments, 1)
        self.assertEqual(self.core.experiment_job_partitions[1], [])
        self.assertEqual(self.core.experiment_job_partitions[2][0][1][0][0][1], 1)

    def test_clean_results_require_success_and_completion(self):
        for ret, flags, clean in ((0, FINISHED, True), (1, FINISHED, False),
                                  (0, ERROR | FINISHED, False), (0, 0, False)):
            with self.subTest(ret=ret, flags=flags):
                result = run_campaign.hdf_types.get_res_as_dict(results((ret, flags, 1))[0])
                self.assertEqual(self.core.is_clean_completed_result(result), clean)

    def test_consolidation_preserves_short_long_and_missing_traces(self):
        group_path = self.worker_result(tlm=(7,))
        self.worker_result(1, tlm=(1, 2, 3, 4))
        self.consolidate(0, 1)
        with h5py.File(self.campaign, 'r') as h5:
            self.assertEqual(h5['RES/DTLM'].shape, (2, 4))
            np.testing.assert_array_equal(h5['RES/DTLM_LENGTHS'][()], [1, 4])
            np.testing.assert_array_equal(h5['RES/DTLM'][1]['data'], [1, 2, 3, 4])
        with h5py.File(self.root / 'w_1.hdf5', 'a') as h5:
            del h5[group_path]['tlm']
        self.consolidate(0)
        with h5py.File(self.campaign, 'r') as h5:
            self.assertEqual(h5['RES/DTLM_LENGTHS'][0], 0)
            np.testing.assert_array_equal(h5['RES/DTLM'][0], np.zeros(4, dtype=TLM_TYPE))
            self.assertEqual(h5['RES/DTLM_LENGTHS'][1], 4)
        with h5py.File(self.root / 'w_1.hdf5', 'a') as h5:
            h5[group_path]['tlm'] = traces()
        self.consolidate(0)
        with h5py.File(self.campaign, 'r') as h5:
            self.assertEqual(h5['RES/DTLM_LENGTHS'][0], 0)

    def test_legacy_fixed_tlm_snapshot_expands_without_losing_other_rows(self):
        with h5py.File(self.campaign, 'a') as h5:
            h5.create_group('RES')['DTLM'] = np.array([traces(3, 4), traces(5, 6)])
            h5['RES']['DTLM_LENGTHS'] = np.array([2, 2], dtype='u8')
        self.worker_result(tlm=(1, 2, 3))
        self.consolidate(0)
        with h5py.File(self.campaign, 'r') as h5:
            self.assertEqual(h5['RES/DTLM'].shape, (2, 3))
            np.testing.assert_array_equal(h5['RES/DTLM'][1]['data'], [5, 6, 0])
            np.testing.assert_array_equal(h5['RES/DTLM_LENGTHS'][()], [3, 2])
            self.assertNotIn('_DTLM_resized', h5['RES'])

    def test_consolidation_uses_latest_failure_and_clears_old_optional_cells(self):
        path = self.worker_result(result=results((1, ERROR, 3), (1, ERROR, 9)))
        with h5py.File(self.root / 'w_1.hdf5', 'a') as h5:
            h5[path]['perf'] = np.ones(2, dtype=PERF_TYPE)
            h5[path]['dhash'] = np.ones(1, dtype=DHASH_TYPE)
        self.consolidate(0)
        with h5py.File(self.campaign, 'r') as h5:
            self.assertEqual(h5['RES/DRES'][0]['final_cc'], 9)
            self.assertEqual(h5['RES/DPERF'][0]['simulation_us'], 1)
            self.assertTrue(h5['RES/DPERF_PRESENT'][0])
            self.assertTrue(h5['RES/DHASH_PRESENT'][0])
        with h5py.File(self.root / 'w_1.hdf5', 'a') as h5:
            del h5[path]['perf']
            del h5[path]['dhash']
        self.consolidate(0)
        with h5py.File(self.campaign, 'r') as h5:
            self.assertEqual(h5['RES/DPERF'][0]['simulation_us'], 0)
            self.assertEqual(h5['RES/DHASH'][0]['match_exp_id'], 0)
            self.assertFalse(h5['RES/DPERF_PRESENT'][0])
            self.assertFalse(h5['RES/DHASH_PRESENT'][0])

    def test_missing_or_empty_differences_are_marked_absent(self):
        self.options['eos_diff'] = True
        self.worker_result()
        self.consolidate(0)
        with h5py.File(self.mro / 'mro_w_1.hdf5', 'w', libver='latest') as h5:
            h5['UID_2_3/10/rtl'] = np.zeros((0, 3), dtype='u8')
        self.consolidate(0)
        with h5py.File(self.campaign, 'r') as h5:
            self.assertFalse(h5['RES/DDIF_PRESENT'][0])
        with h5py.File(self.campaign, 'a') as h5:
            h5['RES/DDIF_PRESENT'][0] = True
        self.options['eos_diff'] = False
        self.consolidate(0)
        with h5py.File(self.campaign, 'r') as h5:
            self.assertFalse(h5['RES/DDIF_PRESENT'][0])

    def test_consolidation_tolerates_optional_reference_data_and_empty_results(self):
        with h5py.File(self.campaign, 'a') as h5:
            del h5['REF/DAT/perf']
            del h5['REF/DAT/tlm']
        self.worker_result(result=results(), tlm=None)
        self.consolidate(0)
        with h5py.File(self.campaign, 'r') as h5:
            self.assertNotIn('DPERF', h5['RES'])
            self.assertNotIn('DTLM', h5['RES'])
            self.assertEqual(h5['RES/DRES'][0]['sim_flags'], 0)
            self.assertEqual(h5['RES/DTLM_LENGTHS'][0], 0)

    def test_worker_reuses_only_with_resume_and_clears_retried_data(self):
        for resume, successful, expected_calls in ((True, True, 0), (False, True, 1), (True, False, 1)):
            with self.subTest(resume=resume, successful=successful):
                worker_path = self.root / 'w_1.hdf5'
                if worker_path.exists():
                    worker_path.unlink()
                group_path = self.worker_result(result=results((0 if successful else 1,
                                                               FINISHED if successful else ERROR, 40)))
                with h5py.File(worker_path, 'a') as h5:
                    h5['unrelated'] = [123]
                mro_file = self.mro / 'mro_w_1.hdf5'
                with h5py.File(mro_file, 'w', libver='latest') as h5:
                    h5['UID_2_3/10/stale'] = [456]
                    h5['unrelated'] = [789]
                self.options['resume'] = resume
                core = run_campaign.Core(self.options)
                core.env_cfg = {'mro_path': str(self.mro)}
                core.send_recv_cli_options = Mock()
                core.send_recv_common_env_cfg = Mock()
                core.send_recv_has_pending_jobs = Mock(return_value=True)
                core.client_requests_job = Mock(side_effect=[(None, [self.job()]), None])

                def simulate(*args, **kwargs):
                    with h5py.File(kwargs['h5_file_path'], 'r') as h5:
                        self.assertEqual(list(h5[group_path]), [])
                        self.assertEqual(h5[group_path].attrs['id'], 0)
                        self.assertEqual(h5['unrelated'][0], 123)
                    with h5py.File(mro_file, 'r') as h5:
                        self.assertEqual(list(h5['UID_2_3/10']), [])
                        self.assertEqual(h5['unrelated'][0], 789)
                    return '', '', 0

                with patch.object(run_campaign, 'rank', 1), patch.object(run_campaign, 'Core', return_value=core), \
                     patch.object(run_campaign.simulate, 'run_simulate', side_effect=simulate) as invoke:
                    run_campaign.client()
                self.assertEqual(invoke.call_count, expected_calls)

    def test_no_pending_jobs_releases_clients_without_barrier(self):
        core = Mock()
        core.n_experiments = 0
        core.send_recv_has_pending_jobs.return_value = False
        run_campaign.run_jobs(core)
        core.send_recv_has_pending_jobs.assert_called_once_with(False)
        self.comm.Barrier.assert_not_called()

    def test_single_rank_reports_mpi_requirement(self):
        with patch.object(run_campaign, 'size', 1):
            result = CliRunner().invoke(run_campaign.server, [str(self.campaign)])
        self.assertNotEqual(result.exit_code, 0)
        self.assertIn('at least two MPI ranks', result.output)


class CampaignLifecycle(unittest.TestCase):
    def test_server_wraps_job_execution_in_shared_dhash_lifecycle(self):
        for enabled in (True, False):
            core = Mock()
            core.is_dhash.return_value = enabled
            core.env_cfg = {'FIVP_EXE': '/build/fivp-cv32e40p', 'dhash_path': '/campaign/dhash.h5'}
            with self.subTest(enabled=enabled), patch.object(run_campaign, 'Core', return_value=core), \
                 patch.object(run_campaign.simulate, 'get_tcp_port', return_value=23456), \
                 patch.object(run_campaign.simulate, 'running_dhash_server') as server, \
                 patch.object(run_campaign, 'run_jobs', side_effect=RuntimeError('campaign failed')) as jobs:
                with self.assertRaisesRegex(RuntimeError, 'campaign failed'):
                    run_campaign.server.callback('campaign.hdf5', 'INFO', False, False, False)
            expected_cmd = ['/build/src/common/dhash_server', '23456', '/campaign/dhash.h5'] if enabled else None
            server.assert_called_once_with(expected_cmd)
            server.return_value.__enter__.assert_called_once_with()
            self.assertIs(server.return_value.__exit__.call_args.args[0], RuntimeError)
            jobs.assert_called_once_with(core)
            if enabled:
                core.send_recv_common_env_cfg.assert_called_once_with(
                    {'dhash_host_address': '127.0.0.1', 'dhash_host_port': 23456})
            else:
                core.send_recv_common_env_cfg.assert_called_once_with()

    def test_worker_exception_aborts_peers_and_help_uses_click_on_all_ranks(self):
        with patch.object(run_campaign, 'rank', 1), patch.object(run_campaign, 'size', 2), \
             patch.object(run_campaign, 'comm') as comm, patch.object(sys, 'argv', ['run_campaign.py']), \
             patch.object(run_campaign, 'client', side_effect=RuntimeError('worker failed')):
            with self.assertRaisesRegex(RuntimeError, 'worker failed'):
                run_campaign.main()
            comm.Abort.assert_called_once_with(1)
        with patch.object(run_campaign, 'rank', 1), patch.object(sys, 'argv', ['run_campaign.py', '--help']), \
             patch.object(run_campaign, 'server') as server, patch.object(run_campaign, 'client') as client:
            run_campaign.main()
            server.assert_called_once_with()
            client.assert_not_called()


if __name__ == '__main__':
    unittest.main()
