"""Pause candidates require the live call shape, matching records and pointer hints."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "src/recompiler/discovery"))
from pause_expansion import BASE, CALL, FRONTIER, TABLE, pause_callbacks, paused_task, sound_methods


class PauseTests(unittest.TestCase):
    def setUp(self):
        self.image = bytearray(TABLE - BASE + 92)
        self.methods = list(range(BASE, BASE + 40, 2))
        self.methods[18] = FRONTIER
        self.hints = set(self.methods)
        struct.pack_into("<20I", self.image, TABLE - BASE + 12, *self.methods)
        struct.pack_into("<3H", self.image, 0x0c10d7dc - BASE, 0xd378, 0xed00, 0x2e32)
        struct.pack_into("<I", self.image, 0x0c10d9c0 - BASE, TABLE)
        ops = (0x52ee, 0xe054, 0x55ec, 0x66f3, 0x1f22, 0x6322, 0x013e, 0x410b, 0x6423)
        self.code = {CALL + 2*i: op for i, op in enumerate(ops)}
        state = [0x54, FRONTIER, 123, TABLE, 123] + [0]*32
        state[-11] = CALL + 18
        self.stop = dict(pc=FRONTIER, state=state)

    def scan(self):
        return sound_methods(self.image, self.code, self.stop, self.hints)

    def test_live_slot_and_its_siblings(self):
        self.assertEqual(list(self.scan()), self.methods)
        self.hints.remove(self.methods[0])
        with self.assertRaises(ValueError):
            self.scan()

    def test_live_dispatch_is_required(self):
        self.stop["state"][0] = 0x58
        with self.assertRaises(ValueError):
            self.scan()
        self.stop["state"][0] = 0x54
        self.code[CALL + 14] = 9
        with self.assertRaises(ValueError):
            self.scan()

    def test_reject_bad_slots_even_with_a_hint(self):
        for p in (BASE - 2, BASE + 1, TABLE + 92, self.methods[1]):
            with self.subTest(p=p), self.assertRaises(ValueError):
                self.hints.add(p)
                struct.pack_into("<I", self.image, TABLE - BASE + 12, p)
                self.scan()

    def test_saved_task_replacement(self):
        pc = 0x0c020e88
        code = {pc + 2*i: op for i, op in enumerate((0xd512, 0x3050, 0x890b, 0x1806, 0x4a0b, 0x5481))}
        stub = 0x0c020ee0
        struct.pack_into("<I", self.image, 0x0c020ed4 - BASE, stub)
        self.assertEqual(paused_task(self.image, code, {stub}), stub)
        code[pc + 8] = 9
        with self.assertRaises(ValueError):
            paused_task(self.image, code, {stub})

    def test_pause_menu_layouts(self):
        image = self.image
        code = {0x0c03748a: 0xda63, 0x0c037490: 0xda62, 0x0c0374aa: 0xda5d, 0x0c0374b0: 0xda5c}
        menus = [BASE + 64*i for i in range(4)]
        struct.pack_into("<4I", image, 0x0c037618 - BASE, *menus)
        labels = [b"BGM", b"RETIRE", b"QUIT", b"RETRY", b"BGM "]
        for i, label in enumerate(labels):
            image[300+8*i:300+8*i+len(label)] = label
        hints = set(range(BASE + 400, BASE + 410, 2))
        for menu, layout in zip(menus, ((0, 1), (0, 1, 2), (3, 2), (4, 3, 2))):
            for row, k in enumerate(layout):
                draw = BASE + 408 if k in (0, 4) else 0
                struct.pack_into("<3I", image, menu - BASE + 12*row, BASE + 300 + 8*k,
                                 draw, BASE + 400 + 2*(k % 4))
        self.assertEqual(pause_callbacks(image, code, hints), sorted(hints))
        image[300] = 0
        with self.assertRaises(ValueError):
            pause_callbacks(image, code, hints)
