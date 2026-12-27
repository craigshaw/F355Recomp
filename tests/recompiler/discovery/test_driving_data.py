"""Synthetic Driving Data table and state dispatch, independent of game files."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "src/recompiler/discovery"))
from driving_data_expansion import tasks


class DrivingData(unittest.TestCase):
    def setUp(self):
        self.base = base = 0x0c010000
        self.image = bytearray(1536)
        self.loop = pc = base + 16
        self.first, self.second = base + 224, base + 288
        self.table = table = base + 640
        self.functions = {base + 1024: "pointer", base + 1056: "call", base + 1088: "pointer"}
        for i, target in enumerate(self.functions):
            struct.pack_into("<I", self.image, 640 + i*72 + 68, target)
            struct.pack_into("<I", self.image, 640 + 3*72 + i*4, table + 72*i)
        self.pool = {pc: table + 64, pc + 4: self.first, pc + 6: self.second,
                     self.first + 10: table, self.second + 10: table}
        self.code = {pc + 2*i: op for i, op in enumerate((
            0xe800, 0xe202, 0xdb00, 0xda00, 0xdd00, 0xdc00, 0xe148, 0x0817, 0x001a,
            0x00be, 0x8802, 0x8d29, None, 0x8d07), -2) if op is not None}
        self.code.update({pc+40: 0x8d2e, pc+108: 0x6483, pc+110: 0x4d0b, pc+136: 0x4c0b,
                          pc+140: 0x7801, pc+142: 0xe202, pc+144: 0x3827, pc+146: 0x8fba})
        self.slots = {pc+20: 0x3026, pc+24: 0x8803, pc+42: 0x6483, pc+112: 0x6593,
                      pc+138: 0x6593, pc+148: 0xe148}
        for start in (self.first, self.second):
            ops = (0xe148, 0x0417, 0x021a, 0xd100, 0x321c, 0x512f, 0x4115, 0x8f03,
                   None, 0x71ff, 0xa005, None, 0x6123, 0x7140, 0x5111, 0x410b)
            self.code.update({start + 4 + i*2: op for i, op in enumerate(ops) if op is not None})
            self.slots.update({start+20: 0x6ef3, start+26: 0x121f, start+36: 0x6453})

    def region(self, address, size):
        if self.base <= address and address + size <= self.base + len(self.image):
            return dict(id="main", physical=self.base, file_offset=0)

    def decode(self, pc):
        offset = 400 + 4*list(self.pool).index(pc)
        struct.pack_into("<I", self.image, offset, self.pool[pc])
        return dict(opcode=self.code[pc], target=self.base + offset)

    def scan(self):
        nodes = {p: dict(opcode=op, normal_entry=True) for p, op in self.code.items()}
        return list(tasks(self, nodes, self.code, self.slots, self.functions))

    def test_three_rows_and_two_readers(self):
        found = self.scan()
        self.assertEqual([e["target"] for e in found], list(self.functions))
        self.assertEqual([e["slot"] for e in found], [self.table+i*72+68 for i in range(3)])
        self.assertEqual(found[0]["calls"], [self.first+34, self.second+34])

    def test_reject_wrong_state_reader_stride_or_bound(self):
        for offset in (0, 8, 142, 146):
            with self.subTest(offset=offset):
                pc = self.loop + offset
                self.code[pc] ^= 0x100
                self.assertFalse(self.scan())
                self.code[pc] ^= 0x100
        self.pool[self.loop] += 4
        self.assertFalse(self.scan())

    def test_both_readers_must_agree(self):
        self.pool[self.second+10] += 72
        self.assertFalse(self.scan())
        self.pool[self.second+10] -= 72
        self.code[self.first+32] = 0x5110
        self.assertFalse(self.scan())

    def test_missing_delay_slots(self):
        for key in (self.loop+148, self.loop+112, self.first+26, self.second+36):
            with self.subTest(key=key):
                op = self.slots.pop(key)
                self.assertFalse(self.scan())
                self.slots[key] = op

    def test_reject_invalid_table_or_hint_as_a_unit(self):
        for offset in (640 + 2*72 + 68, 640 + 3*72 + 4):
            original = self.image[offset:offset+4]
            struct.pack_into("<I", self.image, offset, 0)
            self.assertFalse(self.scan())
            self.image[offset:offset+4] = original
        self.functions[self.base+1024] = "sweep"
        self.assertFalse(self.scan())


if __name__ == "__main__":
    unittest.main()
