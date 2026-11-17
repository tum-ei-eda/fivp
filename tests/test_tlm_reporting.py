"""Focused TLM completion/reporting regression; run with the scripts/requirements.txt dependencies.

Load the production analysis modules without optional plotting/UI imports.
This tests completion classification independently of fault outcome classification.
"""
import importlib.util
import io
import json
from contextlib import redirect_stdout
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

import h5py
import numpy as np

ROOT = Path(__file__).resolve().parents[1]


def module_at(name, relative):
    spec = importlib.util.spec_from_file_location(name, ROOT / relative)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class TlmReporting(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.hdf = module_at('test_hdf_types', 'scripts/hdf_types.py')
        cls.flags = cls.hdf.enum_simulation_event_flags
        with patch.dict(sys.modules, {'hdf_types': cls.hdf}), patch.object(
                sys, 'path', [str(ROOT / 'scripts')] + sys.path):
            cls.summary = module_at('test_campaign_analysis', 'scripts/analyze_campaign.py')
            checker = module_at('test_campaign_match', 'scripts/checkmatch_campaign.py')
        cls.scope = vars(cls.summary)
        cls.match = staticmethod(checker.check_dynamic_as_tlm)

    def result(self, extra=0):
        return [0, self.flags['FINISHED_TLM_RANGE'] | extra, 17, 0x80, 0x80, 0x80]

    def test_reason_and_error_precedence(self):
        classify = self.scope['classify_result_from_compound']
        self.assertEqual(classify(self.hdf.get_res_as_dict(self.result())), 'tlm')
        self.assertEqual(classify(self.hdf.get_res_as_dict(
            self.result(self.flags['ERROR_UNKNOWN_CPU_MUX_ERROR']))), 'errors')
        self.assertEqual(classify({'sim_flags': self.flags['FINISHED_RTL']}), 'rtl')

    def test_output_oracle_is_still_required(self):
        classify = self.scope['classify_output']
        ref = [[1, 1, 0x1000, 42, 0, 4, 0, 1]]
        data = {'res': [self.result()], 'tlm': [[17, 1, 0x1000, 42, 0, 4, 0, 1]]}
        self.assertEqual(classify(data, {}, False, (ref, None)), 'o_plat')
        data['tlm'][0][3] = 43
        self.assertEqual(classify(data, {}, False, (ref, None)), 'o_sdc')
        del data['tlm']
        self.assertEqual(classify(data, {}, False, (ref, None)), 'o_help')
        data['res'] = [self.result(self.flags['RUNTIME_EXIT_MANAGER_MAX_CYCLE_COUNT'])]
        self.assertEqual(classify(data, {}, False, (ref, None)), 'o_due')

    def test_match_checks_all_effects_and_preserves_errors(self):
        event_type = np.dtype([(name, '<u8') for name in self.hdf.TLM_DICT_KEY])
        with tempfile.TemporaryDirectory() as tmp:
            for mode, cycle in [('dyn', 17), ('crrtl', 20)]:
                folder = Path(tmp) / mode
                folder.mkdir()
                with h5py.File(folder / 'campaign.hdf5', 'w') as h5:
                    gp = h5.create_group('exps/EX_000/pDAT')
                    gp['res'] = np.array([self.result()], dtype=np.uint64)
                    gp['tlm'] = np.array([(cycle, 1, 0x1000, 42, 0, 4, 0, 1)], dtype=event_type)
                    gp['mem_hash'] = np.array([[0, 4096, 123]], dtype=np.uint64)
            self.assertTrue(self.match(tmp, 0))
            path = Path(tmp) / 'dyn/campaign.hdf5'
            with h5py.File(path, 'r+') as h5:
                gp = h5['exps/EX_000/pDAT']
                value = gp['tlm'][0]; value['data'] = 43; gp['tlm'][0] = value
            self.assertFalse(self.match(tmp, 0))
            with h5py.File(path, 'r+') as h5:
                gp = h5['exps/EX_000/pDAT']
                value = gp['tlm'][0]; value['data'] = 42; gp['tlm'][0] = value
                gp['res'][0] = self.result(self.flags['ERROR_UNKNOWN_CPU_MUX_ERROR'])
            self.assertFalse(self.match(tmp, 0))
            with h5py.File(path, 'r+') as h5:
                gp = h5['exps/EX_000/pDAT']; gp['res'][0] = self.result()
                del gp['mem_hash']
            self.assertFalse(self.match(tmp, 0))

    def test_iss_pc_validity_preserves_legacy_rows(self):
        reader = self.hdf.get_res_as_dict
        self.assertTrue(reader(self.result())['final_pc_iss_valid'])
        self.assertFalse(reader(self.result() + [0])['final_pc_iss_valid'])
        self.assertTrue(reader(self.result() + [1])['final_pc_iss_valid'])

    def test_summary_covers_incomplete_warmup_and_dhash_results(self):
        from click.testing import CliRunner

        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            with h5py.File(path, 'w') as h5:
                h5.create_group('exps/EX_000/pDAT')
                for name, flag in [('EX_001', 'ERROR_FAULT_INJECTION_WARMUP_TIMEOUT'),
                                   ('EX_002', 'FINISHED_DHASH_HIT')]:
                    h5.create_group(f'exps/{name}/pDAT')['res'] = np.array(
                        [[0, self.flags[flag], 17, 0x80, 0x80, 0x80]], dtype=np.uint64)
            result = CliRunner().invoke(self.summary.run, [str(path)])
            self.assertEqual(result.exit_code, 0, result.output)
            self.assertIn('total[3]', result.output)
            self.assertIn("unsim[1] ['EX_000']", result.output)
            self.assertIn("errors[1] ['EX_001']", result.output)
            self.assertIn('dhash[1]', result.output)

    def make_campaign(self, path, storage='local', timing=True):
        """Build equivalent local, externally linked, and consolidated results."""
        result_type = np.dtype([(name, '<u8') for name in ('main_ret', 'sim_flags', 'final_cc', 'final_pc_faulty', 'final_pc_shadow', 'final_pc_iss')])
        trace_type = np.dtype([(name, '<u8') for name in self.hdf.TLM_DICT_KEY])
        perf_type = np.dtype([(name, '<u8') for name in self.hdf.PERF_DICT_KEY])
        cfg_type = np.dtype([(name, '<u8') for name in ('ubit', 'target_id', 'bit_offset', 'cycle', 'fault_type')])
        results = [tuple(self.result()), tuple(self.result())]
        traces = [[(17, 1, 0x1000, value, 0, 4, 0, 1)] for value in (42, 43)]
        perf = (0, 0, 1_000_000, 0, 0, 0, 0, 0)
        with h5py.File(path, 'w') as h5:
            h5.create_group('env_config').attrs['number_of_experiments'] = 2
            ref = h5.create_group('REF')
            ref.attrs['checkpoint_reference_interval'] = 1
            ref_data = ref.create_group('DAT')
            ref_data['res'] = np.array([tuple(self.result())], dtype=result_type)
            ref_data['tlm'] = np.array(traces[0], dtype=trace_type)
            h5['target_dictionary'] = np.array([(32,)], dtype=[('size', '<u8')])
            h5['exps_cfgs'] = np.array([(0, 0, 0, 1, 0), (1, 0, 1, 2, 0)], dtype=cfg_type)
            exps = h5.create_group('exps')
            if storage == 'consolidated':
                res = h5.create_group('RES')
                res['DRES'] = np.array(results, dtype=result_type)
                res['DTLM'] = np.array(traces, dtype=trace_type)
                if timing:
                    res['DPERF'] = np.array([perf, perf], dtype=perf_type)
                for index in range(2):
                    exps.create_group(f'EX_{index:03d}')
            else:
                for index in range(2):
                    exp = exps.create_group(f'EX_{index:03d}')
                    if storage == 'worker':
                        worker_path = path.parent / f'w_{index}.hdf5'
                        group_path = f'exps/T_0/B_{index}/C_{index + 1}'
                        with h5py.File(worker_path, 'w') as worker:
                            data = worker.create_group(group_path)
                            data['res'] = np.array([results[index]], dtype=result_type)
                            data['tlm'] = np.array(traces[index], dtype=trace_type)
                            if timing:
                                data['perf'] = np.array([perf], dtype=perf_type)
                        exp['pDAT'] = h5py.ExternalLink(worker_path.name, group_path)
                    else:
                        data = exp.create_group('pDAT')
                        data['res'] = np.array([results[index]], dtype=result_type)
                        data['tlm'] = np.array(traces[index], dtype=trace_type)
                        if timing:
                            data['perf'] = np.array([perf], dtype=perf_type)

    def test_hdf5_layouts_share_timings_and_output_classification(self):
        for storage in ('local', 'worker', 'consolidated'):
            with self.subTest(storage=storage), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / 'campaign.hdf5'
                self.make_campaign(path, storage)
                before = path.read_bytes()
                with redirect_stdout(io.StringIO()):
                    timings = self.summary.analyze_campaign(path)
                    outcomes = self.summary.analyze_campaign_workers(path)
                    groups = self.summary.summarize_campaign(path)
                self.assertEqual(timings[3]['simulation_us'], [1.0, 1.0])
                self.assertEqual(timings[4:7], (1.0, 1.0, 1.0))
                self.assertEqual(groups['tlm'], ['EX_000', 'EX_001'])
                self.assertEqual(len(outcomes[9]['o_plat']), 1)
                self.assertEqual(len(outcomes[9]['o_sdc']), 1)
                self.assertEqual(path.read_bytes(), before)

    def test_output_classification_does_not_depend_on_study_path_names(self):
        names = ('custom-workload', 'toycar_none', 'toycar_abed_fc_fic_only',
                 'toycar_abed_fc_fic_dmrisland', 'aww_none')
        with tempfile.TemporaryDirectory() as tmp:
            for name in names:
                for storage in ('local', 'worker', 'consolidated'):
                    with self.subTest(name=name, storage=storage):
                        path = Path(tmp) / name / storage / 'campaign.hdf5'
                        path.parent.mkdir(parents=True)
                        self.make_campaign(path, storage)
                        with redirect_stdout(io.StringIO()):
                            outcomes = self.summary.analyze_campaign_workers(path)
                        self.assertEqual(outcomes[3]['simulation_us'], [1.0, 1.0])
                        self.assertEqual(outcomes[9]['o_plat'], [(0, 0, 1, 'tlm', 0)])
                        self.assertEqual(outcomes[9]['o_sdc'], [(0, 1, 2, 'tlm', 1)])
                        self.assertEqual(sum(map(len, outcomes[9].values())), 2)

    def test_canonical_profiles_keep_distinct_labels_in_both_analyzers(self):
        profiles = ('rtl', 'crb', 'crb_cmsk', 'crb_mls', 'crb_cdif_feec')
        with tempfile.TemporaryDirectory() as tmp:
            labels = []
            for profile in profiles:
                with self.subTest(profile=profile):
                    # A historical ancestor must not hide the current profile.
                    path = Path(tmp) / 'dyn' / profile / 'campaign.hdf5'
                    path.parent.mkdir(parents=True)
                    self.make_campaign(path)
                    with redirect_stdout(io.StringIO()):
                        timings = self.summary.analyze_campaign(path)
                        outcomes = self.summary.analyze_campaign_workers(path)
                    expected = profile + '_N2_D17_I1'
                    self.assertEqual(timings[0], expected)
                    self.assertEqual(outcomes[0], expected)
                    labels.append(timings[0])
            self.assertEqual(len(set(labels)), len(profiles))

    def test_historical_archive_labels_are_preserved(self):
        legacy = {
            'dyn': ('dyn_', 'rtl_crb_msk_dif_iss_'),
            'crrtl': ('crrtl_', 'rtl_crb_xxx_xxx_xxx'),
            'dyn_diff': ('diff_', 'rtl_crb_msk_dif_xxx'),
            'rtl_crb_msk_dif_iss': ('rtl_', 'rtl_crb_msk_dif_iss_'),
            'rtl_crb_xxx_xxx_xxx': ('rtl_', 'rtl_crb_xxx_xxx_xxx'),
            'rtl_crb_msk_dif_xxx': ('rtl_', 'rtl_crb_msk_dif_xxx'),
            'rtl_crb_msk_xxx_iss': ('rtl_', 'rtl_crb_msk_xxx_iss'),
            'crb_mls_backup': ('rtl_', 'rtl_'),
        }
        with tempfile.TemporaryDirectory() as tmp:
            for mode, (timing_prefix, outcome_prefix) in legacy.items():
                with self.subTest(mode=mode):
                    # Only the campaign's directory denotes a canonical profile.
                    path = Path(tmp) / 'crb_mls' / mode / 'campaign.hdf5'
                    path.parent.mkdir(parents=True)
                    self.make_campaign(path)
                    with redirect_stdout(io.StringIO()):
                        timings = self.summary.analyze_campaign(path)
                        outcomes = self.summary.analyze_campaign_workers(path)
                    self.assertEqual(timings[0], timing_prefix + 'N2_D17_I1')
                    self.assertEqual(outcomes[0], outcome_prefix + 'N2_D17_I1')

    def test_json_cache_discovers_arbitrary_archive_layouts(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            layouts = [
                ('aha-mont64', 'I10k/N1000', mode)
                for mode in ('crb_cmsk', 'crb_mls', 'crb_cdif_feec', 'smsk_sdif')
            ] + [
                ('new-workload', 'interval-7/samples-23', 'custom-profile'),
                ('new-workload', 'repeat/interval-9/samples-42', 'custom-profile'),
                ('other-workload', '', 'custom-profile'),
            ]
            paths = []
            for benchmark, intervening, mode in layouts:
                path = root / benchmark / intervening / mode / 'campaign.hdf5'
                path.parent.mkdir(parents=True)
                self.make_campaign(path)
                paths.append((benchmark, mode, path))
            # A benchmark and mode are both required; unrelated files are ignored.
            (root / 'campaign.hdf5').write_text('not an archive campaign')
            (root / 'shallow').mkdir()
            (root / 'shallow/campaign.hdf5').write_text('no mode directory')
            (root / 'unrelated.hdf5').write_text('not a campaign')
            output = root / 'reports.json'
            with redirect_stdout(io.StringIO()), patch.object(
                    sys, 'path', [str(ROOT / 'scripts')] + sys.path):
                self.summary.run_json(output, root, n_workers=1)
            cached = json.loads(output.read_text())
            for benchmark, mode, path in paths:
                with self.subTest(benchmark=benchmark, mode=mode, path=path):
                    result = cached[mode][benchmark][str(path)]
                    self.assertEqual(result['data']['simulation_us'], [1.0, 1.0])
                    self.assertEqual(len(result['exp_oc']['o_plat']), 1)
            self.assertEqual(set(cached), {mode for _, _, mode in layouts})
            self.assertEqual(len(cached['custom-profile']['new-workload']), 2)
            self.assertEqual(set(cached['custom-profile']), {'new-workload', 'other-workload'})

    def test_live_worker_results_take_precedence_over_stale_consolidation(self):
        from click.testing import CliRunner

        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            self.make_campaign(path, 'worker')
            with h5py.File(path, 'r+') as h5:
                snapshot = h5.create_group('RES')
                data = h5['exps/EX_000/pDAT']
                snapshot['DRES'] = np.zeros(2, dtype=data['res'].dtype)
                snapshot['DPERF'] = np.zeros(2, dtype=data['perf'].dtype)
                snapshot['DTLM'] = np.zeros((2, 1), dtype=data['tlm'].dtype)
            result = CliRunner().invoke(self.summary.run, [str(path)])
            self.assertEqual(result.exit_code, 0, result.output)
            self.assertIn('tlm[2]', result.output)
            with redirect_stdout(io.StringIO()):
                timings = self.summary.analyze_campaign(path)
            self.assertEqual(timings[3]['simulation_us'], [1.0, 1.0])
            # A current empty result is incomplete, even if a snapshot exists.
            with h5py.File(path, 'r+') as h5:
                del h5['exps/EX_000/pDAT']
                h5['exps/EX_000'].create_group('pDAT')
            result = CliRunner().invoke(self.summary.run, [str(path)])
            self.assertEqual(result.exit_code, 0, result.output)
            self.assertIn("unsim[1] ['EX_000']", result.output)

    def test_consolidated_match_chains_keep_the_snapshot_source(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            self.make_campaign(path, 'worker')
            with h5py.File(path, 'r+') as h5:
                snapshot = h5.create_group('RES')
                original = h5['exps/EX_000/pDAT']
                rows = np.repeat(original['res'][()], 2)
                rows[0]['sim_flags'] = self.flags['FINISHED_DHASH_HIT']
                snapshot['DRES'] = rows
                snapshot['DTLM'] = np.array([original['tlm'][()], original['tlm'][()]])
                snapshot['DHASH'] = np.array([(1, 17, 17), (0, 0, 0)],
                                            dtype=[('match_exp_id', '<u8'), ('match_exp_cycle', '<u8'), ('sim_cycle', '<u8')])
            with h5py.File(path, 'r') as h5:
                reference = (h5['REF/DAT/tlm'][()], None)
                data = self.summary._experiment_data(h5, 'EX_000', prefer_consolidated=True)
                self.assertEqual(self.summary.classify_output(data, h5, False, reference), 'o_plat')
                live = self.summary._experiment_data(h5, 'EX_001')
                self.assertEqual(self.summary.classify_output(live, h5, False, reference), 'o_sdc')
            # The worker API deliberately retains consolidated study semantics.
            with redirect_stdout(io.StringIO()):
                outcomes = self.summary.analyze_campaign_workers(path)
            self.assertEqual(len(outcomes[9]['o_plat']), 2)

    def test_consolidated_fallback_does_not_read_unrequested_trace_rows(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            self.make_campaign(path, 'consolidated')
            with h5py.File(path, 'r+') as h5:
                h5['exps/EX_000']['pDAT'] = h5py.ExternalLink('missing-worker.hdf5', '/exps/missing')
                del h5['RES/DTLM']
                # Resolving an unused external trace would fail if fetched eagerly.
                h5['RES']['DTLM'] = h5py.ExternalLink('missing-trace.hdf5', '/tlm')
            with redirect_stdout(io.StringIO()):
                groups = self.summary.summarize_campaign(path)
                timings = self.summary.analyze_campaign(path)
            self.assertEqual(groups['tlm'], ['EX_000', 'EX_001'])
            self.assertEqual(timings[3]['simulation_us'], [1.0, 1.0])

    def test_missing_result_groups_and_short_snapshots_remain_incomplete(self):
        for storage in ('local', 'consolidated'):
            with self.subTest(storage=storage), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / 'campaign.hdf5'
                self.make_campaign(path, storage)
                with h5py.File(path, 'r+') as h5:
                    if storage == 'local':
                        del h5['exps']
                    else:
                        for name in ('DRES', 'DPERF', 'DTLM'):
                            row = h5[f'RES/{name}'][:1]
                            del h5[f'RES/{name}']
                            h5[f'RES/{name}'] = row
                with redirect_stdout(io.StringIO()):
                    groups = self.summary.summarize_campaign(path)
                    outcomes = self.summary.analyze_campaign_workers(path)
                missing = ['EX_000', 'EX_001'] if storage == 'local' else ['EX_001']
                self.assertEqual(groups['unsim'], missing)
                self.assertEqual(len(outcomes[9]['o_help']), len(missing))

    def test_empty_database_summary_has_no_results(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            with h5py.File(path, 'w'):
                pass
            with redirect_stdout(io.StringIO()):
                groups = self.summary.summarize_campaign(path)
            self.assertFalse(any(groups.values()))

    def test_consolidated_trace_lengths_exclude_missing_output_padding(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            self.make_campaign(path, 'consolidated')
            with h5py.File(path, 'r+') as h5:
                h5['RES/DTLM_LENGTHS'] = np.array([0, 1], dtype=np.uint64)
                reference = h5['REF/DAT/tlm'][0]
                reference['data'] = 0
                h5['REF/DAT/tlm'][0] = reference
                h5['RES/DTLM'][0] = np.zeros(1, dtype=h5['RES/DTLM'].dtype)
            with redirect_stdout(io.StringIO()):
                outcomes = self.summary.analyze_campaign_workers(path)
            self.assertEqual(len(outcomes[9]['o_help']), 1)
            self.assertEqual(len(outcomes[9]['o_sdc']), 1)
            self.assertEqual(len(outcomes[9]['o_plat']), 0)

    def test_consolidated_presence_flags_distinguish_missing_data_from_zero(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            self.make_campaign(path, 'consolidated')
            with h5py.File(path, 'r+') as h5:
                h5['RES/DPERF'][:] = np.zeros(2, dtype=h5['RES/DPERF'].dtype)
                h5['RES/DPERF_PRESENT'] = np.array([True, False])
                h5['RES/DHASH'] = np.zeros((2, 3), dtype=np.uint64)
                h5['RES/DHASH_PRESENT'] = np.array([False, False])
                row = h5['RES/DRES'][1]
                row['sim_flags'] = self.flags['FINISHED_DHASH_HIT']
                h5['RES/DRES'][1] = row
            with redirect_stdout(io.StringIO()):
                timings = self.summary.analyze_campaign(path)
                outcomes = self.summary.analyze_campaign_workers(path)
            self.assertEqual(timings[3]['simulation_us'], [0.0])
            self.assertEqual(outcomes[3]['simulation_us'], [0.0])
            self.assertEqual(len(outcomes[9]['o_help']), 1)
            self.assertEqual(len(outcomes[9]['o_plat']), 1)

    def test_match_chains_handle_long_cycles_and_missing_records(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            self.make_campaign(path, 'consolidated')
            count = 1100
            with h5py.File(path, 'r+') as h5:
                results = np.repeat(h5['RES/DRES'][:1], count)
                results[:-1]['sim_flags'] = self.flags['FINISHED_DHASH_HIT']
                traces = np.repeat(h5['RES/DTLM'][:1], count, axis=0)
                del h5['RES/DRES'], h5['RES/DTLM']
                h5['RES/DRES'], h5['RES/DTLM'] = results, traces
                hashes = np.zeros((count, 3), dtype=np.uint64)
                hashes[:, 0] = np.arange(1, count + 1)
                h5['RES/DHASH'] = hashes
                reference = (h5['REF/DAT/tlm'][()], None)

                def outcome():
                    data = self.summary._experiment_data(h5, 'EX_000', prefer_consolidated=True)
                    return self.summary.classify_output(data, h5, False, reference)

                self.assertEqual(outcome(), 'o_plat')
                row = results[-1]
                row['sim_flags'] = self.flags['FINISHED_DHASH_HIT']
                h5['RES/DRES'][-1] = row
                h5['RES/DHASH'][-1] = (0, 0, 0)
                self.assertEqual(outcome(), 'o_invalid')
                h5['RES/DHASH'][-1] = (count, 0, 0)
                self.assertEqual(outcome(), 'o_help')
                del h5['RES/DHASH']
                self.assertEqual(outcome(), 'o_help')

    def test_differential_match_reports_unavailable_reference(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            self.make_campaign(path)
            with h5py.File(path, 'r+') as h5:
                data = h5['exps/EX_000/pDAT']
                row = data['res'][0]
                row['sim_flags'] = self.flags['FINISHED_DIFF_MASKED']
                data['res'][0] = row
                reference = (h5['REF/DAT/tlm'][()], None)
                self.assertEqual(self.summary.classify_output(data, h5, False, reference), 'o_help')
                data['dmr'] = np.array([(0, 1, 2, 17)], dtype=np.uint64)
                self.assertEqual(self.summary.classify_output(data, h5, False, reference), 'o_sdc')
                data['dmr'][0] = (0, 99, 2, 17)
                self.assertEqual(self.summary.classify_output(data, h5, False, reference), 'o_help')

    def test_linked_and_consolidated_outcomes_share_exit_reason_precedence(self):
        for storage in ('local', 'consolidated'):
            with self.subTest(storage=storage), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / 'campaign.hdf5'
                self.make_campaign(path, storage)
                with h5py.File(path, 'r+') as h5:
                    results = h5['RES/DRES'] if storage == 'consolidated' else h5['exps/EX_000/pDAT/res']
                    row = results[0]
                    row['sim_flags'] = (self.flags['FINISHED_DHASH_HIT'] |
                                        self.flags['RUNTIME_EXIT_MANAGER_INSTRUCTION_DATA_DECODE'])
                    results[0] = row
                    group = h5['RES'] if storage == 'consolidated' else h5['exps/EX_000/pDAT']
                    group['DHASH' if storage == 'consolidated' else 'dhash'] = np.array([(1, 17, 17)], dtype=np.uint64)
                with redirect_stdout(io.StringIO()):
                    outcomes = self.summary.analyze_campaign_workers(path)
                self.assertEqual(len(outcomes[9]['o_plat']), 1)
                self.assertEqual(len(outcomes[9]['o_sdc']), 1)

    def test_duplicate_trial_configurations_keep_distinct_experiment_ids(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            self.make_campaign(path)
            with h5py.File(path, 'r+') as h5:
                h5['exps_cfgs'][1] = h5['exps_cfgs'][0]
            with redirect_stdout(io.StringIO()):
                outcomes = self.summary.analyze_campaign_workers(path)
            self.assertEqual(outcomes[9]['o_plat'][0][-1], 0)
            self.assertEqual(outcomes[9]['o_sdc'][0][-1], 1)

    def test_missing_timing_and_output_do_not_discard_completion_results(self):
        for storage in ('local', 'consolidated'):
            with self.subTest(storage=storage), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / 'campaign.hdf5'
                self.make_campaign(path, storage, timing=False)
                with h5py.File(path, 'r+') as h5:
                    if storage == 'consolidated':
                        del h5['RES/DTLM']
                    else:
                        del h5['exps/EX_000/pDAT/tlm']
                        del h5['exps/EX_001/pDAT/tlm']
                output = io.StringIO()
                with redirect_stdout(output):
                    timing = self.summary.analyze_campaign(path)
                    outcomes = self.summary.analyze_campaign_workers(path)
                    skipped = self.summary.analyze_campaign_workers(path, do_classify_output=False)
                self.assertIn('tlm[2]', output.getvalue())
                self.assertEqual(timing[3]['simulation_us'], [])
                self.assertEqual(timing[4:7], (0.0, 0.0, 0.0))
                self.assertEqual(len(outcomes[9]['o_help']), 2)
                self.assertEqual(len(skipped[9]['o_unknown']), 2)

    def test_empty_result_and_timing_datasets_are_incomplete(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            self.make_campaign(path)
            with h5py.File(path, 'r+') as h5:
                for experiment in h5['exps'].values():
                    data = experiment['pDAT']
                    for name in ('res', 'perf'):
                        dtype = data[name].dtype
                        del data[name]
                        data.create_dataset(name, shape=(0,), dtype=dtype)
            output = io.StringIO()
            with redirect_stdout(output):
                timing = self.summary.analyze_campaign(path)
                outcomes = self.summary.analyze_campaign_workers(path)
                groups = self.summary.summarize_campaign(path)
            self.assertEqual(groups['unsim'], ['EX_000', 'EX_001'])
            self.assertEqual(timing[3]['simulation_us'], [])
            self.assertEqual(len(outcomes[9]['o_help']), 2)

    def test_unavailable_reference_output_remains_unclassified(self):
        data = {'res': [self.result()], 'tlm': [[17, 1, 0x1000, 42, 0, 4, 0, 1]]}
        for reference in (None, (None, None), ([], None)):
            self.assertEqual(self.summary.classify_output(data, {}, False, reference), 'o_help')
        data['tlm'] = []
        self.assertEqual(self.summary.classify_output(data, {}, False, ([[1] * 8], None)), 'o_help')

    def test_histogram_styles_can_be_reused_without_mutation(self):
        styles = [{'label': 'baseline', 'color': 'blue'},
                  {'label': 'candidate', 'color': 'orange'}]
        expected = [dict(style) for style in styles]
        axes, plot = Mock(), Mock()
        for _ in range(2):
            artists = self.summary.stack_hist(
                axes, [[1, 2], [2, 3]], styles,
                plot_func=plot, plot_kwargs={'alpha': 0.75})
            self.assertEqual(styles, expected)
            self.assertEqual(list(artists), ['baseline', 'candidate'])
        self.assertEqual(plot.call_count, 4)

    def test_histogram_skips_missing_samples(self):
        axes, histogram, plot = Mock(), Mock(return_value=([1], [0, 1])), Mock()
        artists = self.summary.stack_hist(
            axes, [[], [0.5]], [{'label': 'empty'}, {'label': 'present'}],
            hist_func=histogram, plot_func=plot)
        histogram.assert_called_once_with([0.5])
        self.assertEqual(list(artists), ['present'])
        with self.assertRaisesRegex(ValueError, 'at least one'):
            self.summary.filled_hist(axes, [0], [])

    def test_numpy_json_encoder_handles_boolean_scalars(self):
        encoder = self.summary.NpEncoder
        self.assertEqual(json.loads(json.dumps({'flag': np.bool_(False)}, cls=encoder)), {'flag': False})

    @unittest.skipUnless(importlib.util.find_spec('matplotlib'), 'optional matplotlib dependency unavailable')
    def test_plot_keeps_duplicate_labels_and_more_than_eight_overlays(self):
        import matplotlib
        matplotlib.use('Agg')
        import matplotlib.pyplot as plt

        def analyze(path, out):
            label = 'same' if path in ('a', 'b') else path
            return label, {'number_of_experiments': 2}, {}, {'simulation_us': [1., 2.]}, 1., 2., 1.5, 17, 32

        rendered = []

        def capture():
            rendered.extend((len(ax.collections), ax.get_visible(),
                             [text.get_text() for text in ax.get_legend().get_texts()] if ax.get_legend() else [])
                            for ax in plt.gcf().axes)

        with tempfile.TemporaryDirectory() as tmp, redirect_stdout(io.StringIO()), patch.object(
                self.summary, 'analyze_campaign', side_effect=analyze), patch.object(plt, 'show', side_effect=capture):
            self.summary.plot_campaign('a;b|c@' + ';'.join(f'p{i}' for i in range(11)), tmp)
            self.assertTrue((Path(tmp) / 'hist.png').is_file())
        self.assertEqual([entry[0] for entry in rendered], [2, 11, 1, 0])
        self.assertEqual(len(set(rendered[0][2])), 2)
        self.assertFalse(rendered[3][1])

    @unittest.skipUnless(importlib.util.find_spec('matplotlib'), 'optional matplotlib dependency unavailable')
    def test_plot_cli_writes_histogram_for_constant_timings(self):
        from click.testing import CliRunner
        import matplotlib
        matplotlib.use('Agg')

        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            self.make_campaign(path)
            before = path.read_bytes()
            result = CliRunner().invoke(self.summary.run, [str(path), '--plot', '--out', tmp])
            self.assertEqual(result.exit_code, 0, result.output)
            self.assertTrue((Path(tmp) / 'hist.png').read_bytes().startswith(b'\x89PNG'))
            self.assertEqual(path.read_bytes(), before)

    @unittest.skipUnless(importlib.util.find_spec('matplotlib'), 'optional matplotlib dependency unavailable')
    def test_plot_cli_reports_missing_timings(self):
        from click.testing import CliRunner

        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'campaign.hdf5'
            self.make_campaign(path, timing=False)
            result = CliRunner().invoke(self.summary.run, [str(path), '--plot', '--out', tmp])
            self.assertNotEqual(result.exit_code, 0)
            self.assertIn('No timing samples', result.output)
            self.assertFalse((Path(tmp) / 'hist.png').exists())


if __name__ == '__main__':
    unittest.main()
