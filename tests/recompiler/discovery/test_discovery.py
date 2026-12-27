"""Focused mapping and traversal checks. No emulator or whole AOT build."""
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path
from roots import ROOT, BASE, mapping, physical
from map import Walker, decoder, exact_constants

HELPER = ROOT / 'build/recomp/static-analysis/Release/f355_analysis.exe'


class MappingTests(unittest.TestCase):
    def test_aliases_and_rejected_addresses(self):
        self.assertEqual([physical(p) for p in (0x0c010000, 0x8c010000, 0xac010000)], [BASE] * 3)
        for p in (0x8c010001, 0xcc010000, 0x7e000000, 0x8d010000): self.assertIsNone(physical(p))

    def test_bytes_bounds_and_copied_offset(self):
        image = bytes(range(32))
        regions = [dict(physical=BASE, size=16, file_offset=0),
                   dict(physical=0x0c004000, size=16, file_offset=16)]
        self.assertEqual(mapping(BASE, image[:4], image, regions), (regions[0], None))
        self.assertEqual(mapping(0x0c004002, image[18:22], image, regions), (regions[1], None))
        self.assertEqual(mapping(BASE, b'xx', image, regions)[1], 'byte_mismatch')
        self.assertEqual(mapping(BASE + 14, image[14:18], image, regions)[1], 'span_out_of_region')
        self.assertEqual(mapping(BASE, b'', image, regions)[1], 'missing_bytes')


class TraversalTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls): cls.table = decoder(HELPER)

    def walk(self, words, roots=(0,), hints=(), constants=None):
        image = struct.pack('<' + 'H' * len(words), *words)
        w = Walker(image, [dict(id='main', physical=BASE, file_offset=0, size=len(image))], self.table,
                   [dict(physical=BASE + r) for r in roots], hints)
        w.constants = constants or {}
        return w.walk()

    def test_both_conditional_paths_and_delay_slot(self):
        w = self.walk([0x8d02, 0xe001, 0x000b, 0x0009, 0x000b, 0x0009])
        self.assertEqual(set(w.nodes), {BASE + p for p in (0, 2, 4, 6, 8, 10)})
        self.assertFalse(w.nodes[BASE+2]['normal_entry'])
        self.assertIn(['conditional', BASE+8, 'decoder'], w.nodes[BASE]['edges'])
        self.assertIn(['fallthrough', BASE+4, 'decoder'], w.nodes[BASE]['edges'])

    def test_call_continuation_literal_pool_and_invalid_barrier(self):
        w = self.walk([0xb002, 0x0009, 0x000b, 0x0009, 0xd101, 0x000b, 0x0009, 0x0000, 0, 0])
        self.assertIn(BASE+8, w.nodes)
        self.assertNotIn(BASE+16, w.nodes)
        self.assertEqual(w.literals[(BASE+16, 4)], {BASE+8})
        invalid = self.walk([0x0000, 0x0009])
        self.assertEqual(set(invalid.nodes), {BASE})

    def test_missing_targets_and_observed_hint_is_not_exhaustive(self):
        hint = dict(source=BASE, target=BASE+4, opcode=0x412b, transition=7)
        w = self.walk([0x412b, 0x0009, 0x000b, 0x0009], hints=[hint])
        self.assertEqual(w.gaps[(BASE, 'dynamic', None)]['reason'], 'indirect_target_set_not_proven')
        outside = self.walk([0xa010, 0x0009])
        self.assertTrue(any(g['reason'] == 'outside_mapped_regions' for g in outside.gaps.values()))

    def test_newly_reached_constants_are_applied(self):
        w = self.walk([0x412b, 0x0009, 0x422b, 0x0009, 0x000b, 0x0009], constants={
            BASE: dict(start=BASE, target=BASE+4, target_virtual=0x8c010004),
            BASE+4: dict(start=BASE+4, target=BASE+8, target_virtual=0x8c010008)})
        self.assertIn(BASE+8, w.nodes)
        self.assertTrue(any(e[0] == 'constant_target' for e in w.nodes[BASE+4]['edges']))

    def test_ingress_prevents_using_an_earlier_definition(self):
        w = self.walk([0xe104, 0x0009, 0x412b, 0x0009], roots=(0, 2))
        self.assertEqual(w.queries(), [(BASE+2, BASE+4)])

    def test_upstream_constant_pass_and_control_barrier(self):
        with tempfile.TemporaryDirectory(prefix='f355-discovery-') as temp:
            path = Path(temp) / 'fixture.bin'
            path.write_bytes(struct.pack('<HHHHI', 0xd101, 0x412b, 0x0009, 0x0009, 0x8c01000c))
            text = f'{0x8c010000} {0x8c010002}\n'
            r = subprocess.run([str(HELPER), 'constants', str(path), '0x8c010000'], input=text,
                               text=True, capture_output=True, check=True)
            self.assertIn(str(0x8c01000c), r.stdout)
            path.write_bytes(struct.pack('<HHHH', 0xe10c, 0xb000, 0x0009, 0x412b))
            r = subprocess.run([str(HELPER), 'constants', str(path), '0x8c010000'],
                               input=f'{0x8c010000} {0x8c010006}\n', text=True, capture_output=True, check=True)
            self.assertIn('null', r.stdout)
            bootstrap=0x0c008000
            path.write_bytes(struct.pack('<HHHHI', 0xd101, 0x412b, 0x0009, 0x0009, bootstrap+12|0x80000000))
            resolved=exact_constants(HELPER,path,[(bootstrap,bootstrap+2)],base=bootstrap)
            self.assertEqual(resolved[bootstrap+2]['target'],bootstrap+12)


if __name__ == '__main__': unittest.main()
