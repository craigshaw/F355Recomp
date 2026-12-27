"""Synthetic checks for finding new native candidates without a game trace."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "src/recompiler/discovery"))
from proactive import call_use, scan, switch_table


def words(*ops):
    return {2 * n: op for n, op in enumerate(ops) if op is not None}


class Readers(unittest.TestCase):
    def setUp(self):
        self.image = bytearray(256)
        self.regions = [dict(id="main", physical=0x0c010000, size=256, file_offset=0)]
        self.pc = 0x0c010000
        self.code = {self.pc: 0xd503, self.pc + 2: 0x410b, self.pc + 4: 9}
        self.nodes = {pc: dict(region="main", normal_entry=True, slots=[self.pc + 2] if op == 9 else [],
                               opcode=op) for pc, op in self.code.items()}

    def decode(self, pc):
        return dict(opcode=self.code[pc], target=self.pc + 16, target_kind=3 if pc == self.pc else 0)

    def region(self, address, width):
        return self.regions[0]

    def candidates(self, offset=32, origin="pointer", occupied=()):
        struct.pack_into("<I", self.image, 16, self.pc + offset)
        return scan(self, self.nodes, self.code, {self.pc + offset: origin}, set(), occupied)["candidates"]

    def test_only_mapped_unoccupied_function_candidates(self):
        self.assertEqual(self.candidates()[0]["target"], self.pc + 32)
        self.assertFalse(self.candidates(offset=34))
        self.assertFalse(self.candidates(offset=256))
        self.assertFalse(self.candidates(origin="branch"))
        self.assertFalse(self.candidates(occupied=[self.pc + 32]))
        self.nodes[self.pc]["classification"] = "literal_code_overlap"
        self.assertFalse(self.candidates())

    def test_bad_reader_rejected(self):
        self.nodes[self.pc]["opcode"] ^= 1
        with self.assertRaises(ValueError):
            self.candidates()


class Calls(unittest.TestCase):
    def test_argument_survives_until_call(self):
        code = words(None, 0xd104, 0x410b)
        self.assertEqual(call_use(0, 5, code, {6: 9})["kind"], "argument")
        self.assertIsNone(call_use(0, 5, code, {6: 0xe500}))
        self.assertIsNone(call_use(0, 5, code, {}))
        self.assertIsNone(call_use(0, 5, code | {2: 0xd504}, {6: 9}))

    def test_argument_copy_in_delay_slot(self):
        code = words(None, 0xd104, 0x6403, 0x410b)
        self.assertEqual(call_use(0, 8, code, {8: 0x6583})["register"], 5)
        self.assertIsNone(call_use(0, 8, code, {8: 0x6573}))

    def test_stack_callback(self):
        code = words(None, 0x1f22, 0xe201, 0x410b)
        self.assertEqual(call_use(0, 2, code, {8: 9})["store"], 2)
        self.assertIsNone(call_use(0, 2, code, {8: 0x7ff0}))
        self.assertIsNone(call_use(0, 2, code | {2: 0x1e22}, {8: 9}))

    def test_direct_call_uses_register_before_its_delay_slot(self):
        code = words(None, 0xa002, None, None, None, 0x410b)
        self.assertEqual(call_use(0, 1, code, {4: 0x655d, 12: 0xe100})["call"], 10)
        self.assertIsNone(call_use(0, 1, code, {4: 0x611d, 12: 9}))

    def test_float_argument_setup_before_shared_call(self):
        code = words(0xd100, 0xa002, None, None, 0xd100, 0x66a3, 0x67e2, 0xf4cc, 0x410b)
        slots = {4: 0x6483, 18: 0xf5dc}
        for pc in (0, 8):
            self.assertIsNone(call_use(pc, 1, code, slots))
            use = call_use(pc, 1, code, slots, fp_moves=True)
            self.assertEqual(use["call"], 16)
            self.assertEqual(use["branch"], None if pc else 2)
            # Overwriting the pointer or advancing it with FMOV @R1+,FR4
            # must still end the search.
            for op in (0x61a3, 0xf419):
                self.assertIsNone(call_use(pc, 1, code | {14: op}, slots, fp_moves=True))

    def test_conditional_fallthrough_is_bounded(self):
        code = words(None, 0x8d02, None, 0x4d0b)
        self.assertEqual(call_use(0, 13, code, {4: 0x6483, 8: 9})["kind"], "direct_call")
        self.assertIsNone(call_use(0, 13, code, {4: 0x6d83, 8: 9}))
        self.assertIsNone(call_use(0, 13, words(None, *([9] * 20), 0x4d0b), {44: 9}))


class Switches(unittest.TestCase):
    def setUp(self):
        self.image = bytearray(256)
        self.main = dict(physical=0, size=len(self.image), file_offset=0)
        # Two byte offsets at 24. Jump base is 14.
        self.code = words(0xe101, 0x3216, 0x8906, 0xc704, 0x012c, 0x0123)
        self.image[24:26] = bytes([0xfc, 20])

    def test_signed_and_unsigned_byte(self):
        tab = switch_table(10, self.code, {}, self.image, self.main)
        self.assertEqual(tab["targets"], [10, 34])
        code = self.code | {10: 0x611c, 12: 0x0123}
        self.image[24] = 148
        tab = switch_table(12, code, {}, self.image, self.main)
        self.assertEqual(tab["targets"], [164, 36])
        self.assertIsNone(switch_table(12, code | {10: 0x611d}, {}, self.image, self.main))

    def test_format_character_switch(self):
        # BF goes straight to MOVA, while BRA bypasses the table.
        code = words(0xe178, 0x3216, 0x8b01, 0xa0a0, None, 0xc705, 0x322c, 0x012d, 0x0123)
        image = bytearray(512)
        main = dict(physical=0, size=len(image), file_offset=0)
        struct.pack_into("<128h", image, 32, *([300]*128))
        struct.pack_into("<h", image, 32+2*ord("c"), 340)
        self.assertIsNone(switch_table(16, code, {8: 9}, image, main))
        tab = switch_table(16, code, {8: 9}, image, main, wide_switches=True)
        self.assertEqual(len(tab["targets"]), 121)
        self.assertEqual(tab["targets"][ord("c")], 360)
        for change in ({0: 0xe180}, {2: 0x3217}, {4: 0x8b02}, {12: 0x312c}):
            self.assertIsNone(switch_table(16, code | change, {8: 9}, image, main, wide_switches=True))
        struct.pack_into("<h", image, 32+2*120, 299)
        self.assertIsNone(switch_table(16, code, {8: 9}, image, main, wide_switches=True))

    def test_float_formatter_bypasses_return_length(self):
        code = words(0xe122, 0x3c16, 0x8b02, 0x39d8, 0xa020, None,
                     0xc704, 0x3ccc, 0x01cd, 0x0123)
        struct.pack_into("<35h", self.image, 32, *([104]*35))
        self.assertIsNone(switch_table(18, code, {10: 0x6093}, self.image, self.main))

        def scan(changes, slot=0x6093):
            return switch_table(18, code | changes, {10: slot}, self.image, self.main, wide_switches=True)

        self.assertEqual(scan({})["targets"], [126]*35)
        for change in ({4: 0x8b03}, {6: 0x39dc}, {8: 9}):
            self.assertIsNone(scan(change))
        self.assertIsNone(scan({}, 0x6083))
        self.assertIsNone(scan({}, None))

    def test_delayed_bound_and_scaled_word(self):
        code = words(0xe101, 0x72d0, 0x3216, 0x8f02, None, 0xa005, None,
                     0xc704, 0x322c, 0x012d, 0x0123)
        struct.pack_into("<hh", self.image, 32, -10, 24)
        tab = switch_table(20, code, {8: 0x7a01}, self.image, self.main)
        self.assertEqual(tab["targets"], [14, 48])
        self.assertIsNone(switch_table(20, code, {8: 0x7201}, self.image, self.main))
        self.assertIsNone(switch_table(20, code | {16: 9}, {8: 9}, self.image, self.main))

    def test_bound_before_index_copy_and_adjustment(self):
        code = words(0xe101, 0x64c3, 0x74fa, 0x3416, 0x8949, 0xc703, 0x014c, 0x611c, 0x0123)
        self.image[24:26] = bytes([28, 30])
        tab = switch_table(16, code, {}, self.image, self.main, copied_index=True)
        self.assertEqual(tab["targets"], [48, 50])
        self.assertIsNone(switch_table(16, code | {2: 0x61c3}, {}, self.image, self.main, copied_index=True))

    def test_bad_bound_or_register(self):
        for changes in ({0: 0xe140}, {0: 0xe201}, {2: 0x3226}, {4: 9}, {10: 0x0223}):
            self.assertIsNone(switch_table(10, self.code | changes, {}, self.image, self.main))

    def test_table_bounds_and_invalid_targets(self):
        self.assertIsNone(switch_table(10, self.code, {}, self.image, self.main | {"size": 25}))
        for offset in (1, 10, 0x80):
            self.image[24] = offset
            self.assertIsNone(switch_table(10, self.code, {}, self.image, self.main))


if __name__ == "__main__":
    unittest.main()
