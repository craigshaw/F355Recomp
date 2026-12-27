"""Synthetic US dispatch records and negative checks for series discovery."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "src/recompiler/discovery"))
from proactive import switch_table
from series_expansion import (LABELS, menu_dispatch, menu_rows, object_callbacks,
                              option_rows, options, saved_call, screen_record)

BASE = 0x0c010000


def words(*ops):
    return {2 * i: op for i, op in enumerate(ops) if op is not None}


class Tables(unittest.TestCase):
    def setUp(self):
        self.image = bytearray(1024)

    def region(self, p, n):
        if BASE <= p and p + n <= BASE + len(self.image):
            return dict(id="main", physical=BASE, file_offset=0, size=len(self.image))

    def decode(self, p):
        # Stand-in for the checked PC-relative literal decoder.
        return dict(opcode=self.code[p], target=BASE + 128 + p)

    def menu(self):
        for i, label in enumerate(LABELS):
            address = 192 + i * 16
            self.image[address:address + len(label)] = label
            struct.pack_into("<5I", self.image, 20 * i, BASE + address, 11, BASE + 320 + 32 * i, 0, 0)

    def test_offline_prefix(self):
        self.menu()
        self.assertEqual(menu_rows(self, BASE), [BASE + 320, BASE + 352, BASE + 384])
        for offset in (4, 20 + 8, 40 + 12, 192, 208, 224):
            self.image[offset] ^= 1
            self.assertIsNone(menu_rows(self, BASE))
            self.image[offset] ^= 1

    def test_reader_requires_common_base_and_checked_arcade(self):
        self.menu()
        self.code = words(0xe314, 0x0237, 0x001a, 0xd100, 0x7104, 0x011e, 0x2812, 0xd700,
                          0x7708, 0x017e, 0x2118, 0x8901, 0x410b)
        self.code[BASE + 320] = 9
        nodes = {p: dict(normal_entry=True, opcode=op) for p, op in self.code.items()}
        for p in (6, 14):
            struct.pack_into("<I", self.image, 128 + p, BASE)
        def entries():
            return list(menu_dispatch(self, nodes, self.code, {26: 9}, 6))
        self.assertEqual([e["target"] for e in entries()], [BASE + 352, BASE + 384])
        self.image[142] ^= 4
        self.assertEqual(entries(), [])
        self.image[142] ^= 4
        del self.code[BASE + 320]
        self.assertEqual(entries(), [])

    def test_screen_fields_require_mapped_update_and_valid_data(self):
        struct.pack_into("<8I", self.image, 0, BASE + 64, 0, BASE + 256, BASE + 384,
                         BASE + 48, BASE + 48, 1, BASE + 96)
        code = {BASE + 256: 9}
        self.assertEqual(screen_record(self, BASE, code), (BASE + 256, BASE + 384))
        self.assertIsNone(screen_record(self, BASE, {}))
        self.image[24] = 2
        self.assertIsNone(screen_record(self, BASE, code))
        self.assertIsNone(screen_record(self, BASE + 1000, code))

    def test_option_count_is_taken_from_shared_tail(self):
        struct.pack_into("<6I", self.image, 0, BASE + 128, 0, 12, BASE + 140, BASE + 320, 23)
        code = words(0xd103, 0x1913, 0xa001, None, None, 0x1914)
        self.assertEqual(list(options(self, code, {6: 0xe102}, 0, BASE))[0]["slot"], BASE + 16)
        self.assertFalse(list(options(self, code, {6: 0xe202}, 0, BASE)))
        self.assertFalse(list(options(self, code | {10: 9}, {6: 0xe102}, 0, BASE)))
        self.assertIsNone(option_rows(self, BASE, 9))
        self.image[20] = 32
        self.assertIsNone(option_rows(self, BASE, 2))

    def test_object_requires_both_the_consumer_and_payload_initialisers(self):
        self.code = words(0xd100, 0x2812, 0x7808, 0xd101, 0x410b, None, 0xd102, 0x410b,
                          None, 0x6142, 0x2118, 0x8b01, None, None, 0x410b)
        for pc, target in [(0, 320), (6, 352), (12, 384)]:
            struct.pack_into("<I", self.image, 128 + pc, BASE + target)
        self.code.update({BASE + 352: 9, BASE + 384: 9})
        nodes = {p: dict(normal_entry=True, opcode=op) for p, op in self.code.items()}
        slots = {10: 0x6483, 16: 0x6483, 30: 0x7408}
        def entries(changes):
            return list(object_callbacks(self, nodes, self.code, slots | changes, {}))
        self.assertEqual(entries({})[0]["target"], BASE + 320)
        self.assertFalse(entries({16: 0x6493}))
        self.assertFalse(entries({30: 0x7404}))


class CallsAndSwitches(unittest.TestCase):
    def test_saved_register_must_reach_jsr(self):
        code = words(None, 0x410b, None, 0xf496, 0x4b0b)
        nodes = {2: dict(edges=[("call_continuation", 6, "")]), 6: dict(edges=[("fallthrough", 8, "")])}
        slots = {4: 9, 10: 9}
        self.assertEqual(saved_call(0, 11, code, slots, nodes), 8)
        self.assertIsNone(saved_call(0, 11, code | {6: 0xeb01}, slots, nodes))
        self.assertIsNone(saved_call(0, 11, code, slots | {4: 0x6b23}, nodes))
        self.assertIsNone(saved_call(0, 11, code | {6: 0xf4b9}, slots, nodes))
        self.assertIsNone(saved_call(0, 5, code, slots, nodes))

    def test_saved_call_through_character_mask(self):
        code = words(None, 0x2149, 0x490b)
        nodes = {2: dict(edges=[("fallthrough", 4, "")])}
        slots = {6: 9}
        self.assertIsNone(saved_call(0, 9, code, slots, nodes))
        self.assertEqual(saved_call(0, 9, code, slots, nodes, allow_and=True), 4)
        code[2] = 0x2949
        self.assertIsNone(saved_call(0, 9, code, slots, nodes, allow_and=True))

    def test_storing_index_in_delay_slot_is_optional(self):
        code = words(0xe101, 0x3216, 0x8d10, None, 0xc704, 0x322c, 0x012d, 0x0123)
        image = bytearray(128)
        struct.pack_into("<hh", image, 28, 24, 80)
        main = dict(physical=0, size=len(image), file_offset=0)
        self.assertIsNone(switch_table(14, code, {6: 0x1821}, image, main))
        result = switch_table(14, code, {6: 0x1821}, image, main, stored_index=True)
        self.assertEqual(result["targets"], [42, 98])
        self.assertIsNone(switch_table(14, code, {6: 0x6202}, image, main, stored_index=True))

    def test_default_path_can_clear_index(self):
        # BF lands on MOVA. Only the out-of-range path clears the index.
        code = words(0xe201, 0x71ff, 0x3126, 0x8b02, 0xe100, 0xa024, None,
                     0xc704, 0x311c, 0x011d, 0x0123)
        image = bytearray(128)
        struct.pack_into("<hh", image, 32, 24, 80)
        main = dict(physical=0, size=len(image), file_offset=0)
        def table(changes, slot=9, enabled=True):
            return switch_table(20, code | changes, {12: slot}, image, main, split_paths=enabled)
        self.assertIsNone(table({}, enabled=False))
        self.assertEqual(table({})["targets"], [48, 104])
        self.assertIsNone(table({6: 0x8b03}))
        self.assertIsNone(table({8: 0xe200}))
        self.assertIsNone(table({}, slot=0x2118))

    def test_split_bound_in_conditional_delay_slot(self):
        code = words(0x8d02, None, 0xa024, None, 0x528e, 0x3216, 0x8958,
                     0xc704, 0x012c, 0x611c, 0x0123)
        image = bytearray(128)
        image[32:34] = bytes([24, 80])
        main = dict(physical=0, size=len(image), file_offset=0)
        def table(changes, bound=0xe101):
            return switch_table(20, code | changes, {2: bound, 6: 0xe000}, image, main,
                                split_paths=True)
        self.assertEqual(table({})["targets"], [48, 104])
        self.assertIsNone(table({0: 0x8d01}))
        self.assertIsNone(table({8: 0x518e}))
        self.assertIsNone(table({}, bound=0xe201))
        self.assertIsNone(table({4: 9}))

    def test_indexed_load_preserves_bound(self):
        code = words(0x8f06, None, 0x9031, 0x02ae, 0x3216, 0x8911, 0xc702,
                     0x012c, 0x611c, 0x0123)
        image = bytearray(128)
        image[24:26] = bytes([12, 60])
        def table(changes):
            return switch_table(18, code | changes, {2: 0xe101}, image,
                                dict(physical=0, size=len(image), file_offset=0), indexed_load=True)
        self.assertEqual(table({})["targets"], [34, 82])
        self.assertIsNone(table({6: 0x01ae}))
        self.assertIsNone(table({4: 0x9131}))
        self.assertIsNone(table({0: 9}))


if __name__ == "__main__":
    unittest.main()
