"""Bounded Championship dispatch shapes, independent of private game bytes."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "src/recompiler/discovery"))
from edge_expansion import event_rows, events
from proactive import switch_table


class Guards(unittest.TestCase):
    def table(self, prefix, slots=None, *, enabled=True):
        image = bytearray(128)
        code = {2*i: op for i, op in enumerate(prefix) if op is not None}
        mova = 2 * len(prefix)
        code.update({mova: 0xc708, mova+2: 0x012c, mova+4: 0x0123})
        table = ((mova + 4) & ~3) + 32
        image[table:table+2] = bytes((0, 2))
        return switch_table(mova+4, code, slots or {}, image,
                            dict(physical=0, size=len(image), file_offset=0), edge_guards=enabled)

    def test_copy_on_branch_and_fallthrough(self):
        jump = [0xe101, 0x3416, 0x8f02, None, 0xa006, None]
        self.assertIsNone(self.table(jump, {6: 0x6243, 10: 9}, enabled=False))
        self.assertEqual(self.table(jump, {6: 0x6243, 10: 9})["targets"], [20, 22])
        for slots in ({6: 0x6253, 10: 9}, {6: 0x6243}, {6: 0x6243, 10: 0xe200}):
            self.assertIsNone(self.table(jump, slots))
        fall = [0xe101, 0x3416, 0x8d38, None, 0x6243]
        self.assertIsNone(self.table(fall, {6: 0xe400}))
        self.assertEqual(self.table(fall, {6: 0xe300})["targets"], [18, 20])
        self.assertIsNone(self.table([0xe401, 0x3446, *fall[2:]], {6: 9}))

    def test_delayed_bound_and_detached_target(self):
        fall = [0x8d22, None, 0x525a, 0x3216, 0x8908]
        self.assertEqual(self.table(fall, {2: 0xe101})["targets"], [18, 20])
        self.assertIsNone(self.table(fall, {2: 0xe202}))
        detached = [0x8d02, None, None, None, 0x3216, 0x8908]
        self.assertEqual(self.table(detached, {2: 0xe101})["targets"], [20, 22])
        for branch in (0x8900, 0xa000, 0x8d00):
            self.assertIsNone(self.table([*detached[:2], branch, *detached[3:]], {2: 0xe101}))
        self.assertIsNone(self.table([0x8d03, *detached[1:]], {2: 0xe101}))

    def test_adjustment_and_floating_point_slot(self):
        self.assertTrue(self.table([0xe101, 0x3268, 0x3216, 0x8908]))
        self.assertIsNone(self.table([0xe101, 0x3168, 0x3216, 0x8908]))
        fall = [0xe101, 0x3216, 0x8d08, None]
        self.assertTrue(self.table(fall, {6: 0xfd8d}))
        self.assertIsNone(self.table(fall, {6: 0x7201}))


class EventLoop(unittest.TestCase):
    def setUp(self):
        self.base = base = 0x0c010000
        self.image = bytearray(512)
        self.table = base + 64
        self.functions = {base + 128: "pointer", base + 160: "call"}
        struct.pack_into("<II", self.image, 40, self.table, self.table+4)
        struct.pack_into("<IIII", self.image, 64, 2, base+128, 6, base+160)
        self.code = {base+2*i: op for i, op in enumerate((
            0xd609, 0xd70a, 0xe300, 0x6033, 0x4008, 0x300c, 0x027e, 0x2228,
            0x8905, 0x016e, 0x3140, 0x8ff6, None, 0x420b)) if op}
        self.nodes = {pc: dict(opcode=op, normal_entry=True) for pc, op in self.code.items()}
        self.slots = {base+24: 0x7301, base+28: 0x6453}

    def region(self, address, size):
        if self.base <= address and address + size <= self.base + len(self.image):
            return dict(id="main", physical=self.base, file_offset=0)

    def decode(self, pc):
        return dict(opcode=self.code[pc], target=self.base + 40 + 2*(pc-self.base))

    def scan(self):
        return list(events(self, self.nodes, self.code, self.slots, self.functions))

    def test_calls_only_with_matching_loop_and_columns(self):
        self.assertEqual([(e["key"], e["target"]) for e in self.scan()],
                         [(2, self.base+128), (6, self.base+160)])
        self.code[self.base+22] = 0x8ff5
        self.assertFalse(self.scan())
        self.code[self.base+22] = 0x8ff6
        self.slots[self.base+24] = 9
        self.assertFalse(self.scan())
        self.slots[self.base+24] = 0x7301
        struct.pack_into("<I", self.image, 44, self.table+8)
        self.assertFalse(self.scan())

    def test_require_complete_valid_table(self):
        for offset, value in ((72, 2), (76, self.base+130), (76, self.base+192),
                              (76, self.base+512), (80, 1)):
            before = self.image[:]
            struct.pack_into("<I", self.image, offset, value)
            self.assertFalse(self.scan())
            self.image = before
        self.assertFalse(event_rows(self, self.table+1, self.functions))
        del self.image[80:]
        self.assertFalse(self.scan())


if __name__ == "__main__":
    unittest.main()
