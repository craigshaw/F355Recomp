"""Disc-independent selection checks and an optional complete USA regression."""
import hashlib
from pathlib import Path
import struct
import tempfile
import unittest

from map import decoder
from roots import BASE, encode, startup_copy
from selection import (FILES, HANDLERS, HELPER, HINTS, IP_BASE, IP_ENTRY,
                       SelectionWalker, boot_image, discover, generate, hints,
                       selection, validate_gaps)


class SelectionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.table = decoder(HELPER)

    def walker(self, words, stops=()):
        image = struct.pack(f'<{len(words)}H', *words)
        region = dict(id='main', physical=BASE, file_offset=0, size=len(image))
        return SelectionWalker(image, [region], self.table, [BASE], set(stops))

    def test_only_explicit_stops_can_end_a_path(self):
        words = [0x8901, 0x000b, 0x0009, 0x0009]
        walker = self.walker(words, [BASE + 6]).walk()
        validate_gaps(walker)
        self.assertEqual(set(walker.nodes), {BASE, BASE + 2, BASE + 4})
        with self.assertRaisesRegex(ValueError, 'Unexpected gap'):
            validate_gaps(self.walker(words).walk())
        with self.assertRaisesRegex(ValueError, 'Unused'):
            validate_gaps(self.walker(words, [BASE + 6, BASE + 10]).walk())

    def test_stop_cannot_split_delay_slot(self):
        with self.assertRaisesRegex(ValueError, 'missing_delay_slot'):
            validate_gaps(self.walker([0x000b, 0x0009], [BASE + 2]).walk())

    def test_constant_target_must_survive_new_block_boundaries(self):
        walker = self.walker([0x412b, 0x0009, 0x000b, 0x0009])
        result = {BASE: dict(target=BASE + 4, target_virtual=0x8c010004)}
        discover(walker, lambda queries: result)
        self.assertIn(BASE + 6, walker.nodes)
        changing = iter([result, {}])
        with self.assertRaisesRegex(ValueError, 'invalidated'):
            discover(self.walker([0x412b, 0x0009, 0x000b, 0x0009]), lambda queries: next(changing))

    def test_boot_copy_and_versioned_words(self):
        program = bytearray(0x2300)
        struct.pack_into('<III', program, 0xd0, 0x8c010100, 0x8c004000, 0x8c006060)
        struct.pack_into('<9H', program, 0x1a5c, *([0x0009] * 9))
        ip = bytes.fromhex('01 e0') * 0x4000
        image, regions = boot_image(program, ip)
        reader = SelectionWalker(image, regions, self.table, [], set())
        self.assertEqual(reader.decode(0x0c004000)['file_offset'], 0x100)
        self.assertIsNone(reader.decode(0x0c006060))
        for pc in HANDLERS:
            self.assertEqual(reader.decode(pc + 16)['opcode'], 0x0009)
            self.assertEqual(reader.decode(pc + 18)['opcode'], 0xe001)
        pcs = range(0x0c00fa0c, 0x0c00fa12, 2)
        result = selection({p: reader.decode(p)['opcode'] for p in pcs}, ip)
        self.assertEqual(result['variants'], [(p, 0xe001) for p in pcs])
        with self.assertRaisesRegex(ValueError, 'outside original image'):
            startup_copy(program[:0x200])
        struct.pack_into('<I', program, 0xd8, 0x8c006062)
        with self.assertRaisesRegex(ValueError, 'bounds'):
            startup_copy(program)

    def test_hints_and_bad_media(self):
        entries, stops = hints(HINTS)
        self.assertIn(IP_ENTRY, entries)
        self.assertTrue(stops)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / '1ST_READ.BIN').write_bytes(b'wrong region')
            with self.assertRaisesRegex(ValueError, 'MK-0100'):
                generate(path)
            bad = path / 'bad.toml'
            bad.write_text(f'stop = [{IP_BASE}]\n[entry]\nroot = [{IP_BASE}]\n')
            with self.assertRaisesRegex(ValueError, 'conflicting'):
                hints(bad)

    @unittest.skipUnless(all((FILES / f).is_file() for f in ('IP.BIN', '1ST_READ.BIN')),
                         'Requires the extracted USA boot files')
    def test_full_selection_matches_verified_reference(self):
        result = generate(FILES)
        self.assertEqual([len(result[k]) for k in ('locations', 'variants', 'external_fp')],
                         [297884, 3, 1169])
        self.assertEqual(hashlib.sha256(encode(result).encode()).hexdigest(),
                         '2e5d0fdc70535b034078db00884606f7e07039e9603372e4addca5e7d7950ac8')
