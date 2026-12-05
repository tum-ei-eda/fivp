#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
import importlib.util
import json
from pathlib import Path
import struct
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('verify_checkpoints', Path(__file__).resolve().parents[1] / 'scripts/verify_checkpoints.py')
v = importlib.util.module_from_spec(spec)
spec.loader.exec_module(v)


class CheckpointChainTests(unittest.TestCase):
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


if __name__=='__main__':unittest.main()
