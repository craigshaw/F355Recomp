"""Synthetic Options state tables and SH-4 dispatch readers."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "src/recompiler/discovery"))
from options_expansion import callbacks


class Options(unittest.TestCase):
    def setUp(self):
        self.base = base = 0x0c010000
        self.image = bytearray(2048)
        self.rows, self.table = base + 512, base + 640
        self.initial, self.cell = base + 128, base + 2048
        self.functions = {base + 1024 + 32*i: "pointer" for i in range(1, 7)}
        self.write_table([1, 2, 3, 4, 6])
        self.code = {base + 2*i: op for i, op in enumerate((
            0xd900, 0xdb00, 0xda00, 0x490b, None, 0x6282, 0x5181, 0x3210,
            0x8903, 0x61b2, 0x6023, 0x4008, 0x091e, 0x4a0b, None, 0xaff2)) if op}
        self.code.update({self.initial + 2*i: op for i, op in enumerate((
            0xd100, 0xd200, 0x2212, 0xd100, 0xd300, 0x2312))})
        self.pool = {base: self.initial, base+2: self.cell, base+4: base+192,
                     self.initial: self.rows, self.initial+2: self.cell+4,
                     self.initial+6: self.table, self.initial+8: self.cell}
        self.slots = {base+8: 0x6483, base+28: 0xe401, base+32: 9}

    def write_table(self, states):
        struct.pack_into("<I", self.image, 640, self.initial)
        for i, state in enumerate(states):
            pos = 704 + 32*i
            label = {1: b"GAME SETTINGS", 6: b"EXIT"}.get(state, b"MENU")
            struct.pack_into("<32s", self.image, pos, label)
            struct.pack_into("<III", self.image, 512 + 12*i, self.base + pos, state, self.base + 960)
            struct.pack_into("<I", self.image, 640 + 4*state, self.base + 1024 + 32*state)
        struct.pack_into("<III", self.image, 512 + 12*len(states), 0, 0xffffffff, 0)

    def region(self, address, size):
        if self.base <= address and address + size <= self.base + len(self.image):
            return dict(id="main", physical=self.base, file_offset=0)

    def decode(self, pc):
        offset = 256 + 4*list(self.pool).index(pc)
        struct.pack_into("<I", self.image, offset, self.pool[pc])
        return dict(opcode=self.code[pc], target=self.base + offset)

    def scan(self):
        nodes = {pc: dict(opcode=op, normal_entry=True) for pc, op in self.code.items()}
        return [(e.get("state"), e["target"]) for e in callbacks(self, nodes, self.code, self.slots, self.functions)]

    def test_menu_uses_state_column_and_both_store_forms(self):
        self.assertEqual([s for s, _ in self.scan()], [1, 2, 3, 4, 6])
        self.write_table(range(1, 7))
        self.code[self.initial+10] = 0xa007
        self.assertFalse(self.scan())
        self.slots[self.initial+12] = 0x2312
        self.assertEqual([t for _, t in self.scan()], list(self.functions))

    def test_reject_unrelated_cell_and_changed_dispatch(self):
        self.pool[self.initial+8] += 4
        self.assertFalse(self.scan())
        self.pool[self.initial+8] = self.cell
        self.code[self.base+24] = 0x081e
        self.assertFalse(self.scan())

    def test_all_three_settings_readers_must_agree(self):
        base = self.base
        self.code, self.pool, self.slots = {}, {}, {}
        target = base + 1024
        self.functions[target] = "call"
        for i in range(11):
            pair = (target, target) if i < 10 else (0, 0)
            struct.pack_into("<6I", self.image, 512 + i*24, base+880, base+960, 0, 0, *pair)
        self.image[880:885] = b"EXIT\0"
        for i, (prefix, column) in enumerate((
                ((0xe718, 0x0277, 0x001a, 0xd300, 0x730c), 0x013e),
                ((0xe718, 0x0277, 0x001a, 0xd300, 0x7310), 0x013e),
                ((0xe318, 0x0a37, 0x001a, 0xd200, 0x7214), 0x012e))):
            pc = base + i*48
            self.pool[pc+6] = self.rows
            ops = (*prefix, column, 0x2118, 0x8901, 0x410b, None, 0x7a01, 0xe10b, 0x3a13, 0x8bd1)
            self.code.update({pc+2*n: op for n, op in enumerate(ops) if op})
            self.slots[pc+18] = 0x6493
        self.assertEqual(len(self.scan()), 20)
        self.pool[base+6] += 24
        self.assertFalse(self.scan())
        self.pool[base+6] = self.rows
        self.code[base+96+22] = 0xe10c
        self.assertFalse(self.scan())

    def test_sound_screen_inclusive_bound_and_delay_slot(self):
        base = self.base
        self.pool = {base: self.table}
        self.slots = {base-2: 0xe800, base+16: 0x6493, base+28: 0x6083}
        self.code = {base + 2*i: op for i, op in enumerate((
            0xdb00, 0xea06, 0x6083, 0x4008, 0x01be, 0x2118, 0x8901, 0x410b,
            None, 0x6183, 0x7101, 0x681c, 0x38a6, 0x8ff4)) if op}
        struct.pack_into("<8I", self.image, 640, *([base+1056] * 8))
        self.assertEqual(len(self.scan()), 7)
        self.slots[base+28] = 0x6003
        self.assertFalse(self.scan())

    def test_reject_damaged_rows_and_unconfirmed_targets(self):
        for offset, value in ((640, self.initial+4), (644, self.base+7), (528, 1),
                              (516, 7), (572, 1), (704, 0)):
            with self.subTest(offset=offset):
                self.write_table([1, 2, 3, 4, 6])
                struct.pack_into("<I", self.image, offset, value)
                self.assertFalse(self.scan())
        self.write_table([1, 2, 3, 4, 6])
        self.functions[self.base+1056] = "sweep"
        self.assertFalse(self.scan())


if __name__ == "__main__":
    unittest.main()
