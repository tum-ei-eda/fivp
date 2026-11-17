"""Check campaign metadata and comparisons with small, independent HDF5 fixtures."""

from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

import h5py
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import checkmatch_campaign as comparison
import hdf_types


class CampaignComparison(unittest.TestCase):
    def test_attribute_roundtrip_preserves_zero_false_empty_and_arrays(self):
        values = {'clock_start': 0, 'enabled': False, 'fargs': '',
                  'target_ids': np.array([0, 2]), 'unset': None}
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'metadata.h5'
            with h5py.File(path, 'w') as h5:
                hdf_types.write_h5_group_attributes(h5, values)
            with h5py.File(path, 'r') as h5:
                actual = hdf_types.read_h5_group_attributes(h5, dict.fromkeys(values))
                self.assertIn('clock_start', h5.attrs)
                self.assertNotIn('unset', h5.attrs)
                self.assertEqual(actual['clock_start'], 0)
                self.assertEqual(actual['enabled'], False)
                self.assertEqual(actual['fargs'], '')
                self.assertIsNone(actual['unset'])
                np.testing.assert_array_equal(actual['target_ids'], [0, 2])

    def test_memory_comparison_rejects_missing_or_truncated_hashes(self):
        expected = np.array([[0, 16, 7], [16, 32, 9]], dtype='u8')
        self.assertTrue(comparison.compare_memory_hashes(expected, expected.copy()))
        for other in (expected[:1], expected[:0], np.array([[0, 16, 7], [16, 32, 8]])):
            self.assertFalse(comparison.compare_memory_hashes(expected, other))
            self.assertFalse(comparison.compare_memory_hashes(other, expected))
        self.assertFalse(comparison.compare_memory_hashes(expected[:0], expected[:0]))

    def test_trace_alignment_uses_samples_and_requires_a_nonempty_matching_suffix(self):
        trace = np.arange(54, dtype='u8').reshape(6, 9)
        restored = trace[2:].copy()
        # Restoring a checkpoint can produce two startup samples that differ.
        restored[:2] = 0
        self.assertTrue(comparison.compare_rtl_traces(trace, restored))
        self.assertTrue(comparison.compare_rtl_traces(restored, trace))
        # A matching prefix must not hide a missing tail.
        self.assertFalse(comparison.compare_rtl_traces(trace, trace[:4]))
        self.assertFalse(comparison.compare_rtl_traces(trace, trace[:2]))
        self.assertFalse(comparison.compare_rtl_traces(trace[:0], trace[:0]))
        self.assertTrue(comparison.compare_rtl_traces(trace, trace.copy()))
        changed = trace.copy()
        changed[-1, -1] += 1
        self.assertFalse(comparison.compare_rtl_traces(trace, changed))

    def test_trace_comparison_supports_native_compound_rows(self):
        trace = np.array([(i, i + 10) for i in range(6)],
                         dtype=[('clock_cycle', 'u8'), ('pc', 'u8')])
        restored = trace[2:].copy()
        restored['pc'][:2] = 0
        self.assertTrue(comparison.compare_rtl_traces(trace, restored))
        self.assertFalse(comparison.compare_rtl_traces(trace, trace[:4]))

    def test_campaign_comparison_rejects_unequal_populations_before_results(self):
        configs = np.array([(0, 1, 0, 2, 0), (1, 1, 1, 2, 0)],
                           dtype=[('ubit', 'u8'), ('target_id', 'u8'),
                                  ('bit_offset', 'u8'), ('cycle', 'u8'), ('fault_type', 'u8')])
        with tempfile.TemporaryDirectory() as tmp:
            for mode, rows in [('rtl', configs[:1]), ('crrtl', configs), ('dyn', configs[:1])]:
                path = Path(tmp) / mode / 'campaign.hdf5'
                path.parent.mkdir()
                with h5py.File(path, 'w') as h5:
                    h5['exps_cfgs'] = rows
            with patch.object(comparison, 'compare_rtl_results') as compare:
                self.assertFalse(comparison.checkmatch_campaign(tmp))
                compare.assert_not_called()

    def test_differential_reference_cycles_are_rejected(self):
        flags = hdf_types.enum_simulation_event_flags['FINISHED_DIFF_MASKED']
        config = [(0, 1, 0, 7, 0)]
        with tempfile.TemporaryDirectory() as tmp:
            for mode in ('crrtl', 'dyn'):
                path = Path(tmp) / mode / 'campaign.hdf5'
                path.parent.mkdir()
                with h5py.File(path, 'w') as h5:
                    group = h5.create_group('exps/EX_000/pDAT')
                    group['res'] = np.array([[0, flags, 9, 0, 0, 0]], dtype='u8')
                    group['dmr'] = np.array([[1, 0, 7, 9]], dtype='u8')
            self.assertEqual(comparison.compare_dyn_results(tmp, 0, config),
                             (False, 'UNKOWN_FAULTY_MISMATCH'))
            with h5py.File(Path(tmp) / 'dyn/campaign.hdf5', 'a') as h5:
                h5['exps/EX_000/pDAT/dmr'][0] = [2, 0, 7, 9]
            self.assertEqual(comparison.compare_dyn_results(tmp, 0, config),
                             (False, 'UNKOWN_FAULTY_MISMATCH'))

    def test_long_differential_chain_does_not_recurse(self):
        flags = hdf_types.enum_simulation_event_flags
        count = 600
        config = [(index, 1, 0, index + 1, 0) for index in range(count)]
        dtype = [('tid', 'u2'), ('ibit', 'u2'), ('icc', 'u8'), ('scc', 'u8')]
        with tempfile.TemporaryDirectory() as tmp:
            for mode in ('crrtl', 'dyn'):
                path = Path(tmp) / mode / 'campaign.hdf5'
                path.parent.mkdir()
                with h5py.File(path, 'w') as h5:
                    for index in range(count):
                        group = h5.create_group(f'exps/EX_{index:03d}/pDAT')
                        done = index == count - 1
                        flag = flags['FINISHED_TLM_RANGE' if done else 'FINISHED_DIFF_MASKED']
                        group['res'] = np.array([[0, flag, 900, 0, 0, 0]], dtype='u8')
                        if done:
                            group['tlm'] = np.array([[900, 1, 32, 42, 15, 4, 4, 1]], dtype='u8')
                            group['mem_hash'] = np.array([[0, 32, 123]], dtype='u8')
                        else:
                            group['dmr'] = np.array([(1, 0, index + 2, 900)], dtype=dtype)
            self.assertEqual(comparison.compare_dyn_results(tmp, 0, config),
                             (True, 'TLM_FAULTY_MISMATCH'))


if __name__ == '__main__':
    unittest.main()
