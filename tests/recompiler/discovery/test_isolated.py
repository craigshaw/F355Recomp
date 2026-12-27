"""Synthetic coverage for the isolated generator. No game files or compiler required."""
import unittest
from isolated import emit_regions
from driving_fast import region_source
from native_unit import emit


class IsolatedRegionTests(unittest.TestCase):
    def setUp(self):
        self.fast = dict(entry=0xc010000, linear=[0xc010000], branch=0xc010002, slot=0xc010004)
        self.guarded = dict(entry=0xc010020, linear=[0xc010020], branch=0xc010022, slot=None)
        self.ops = {0xc010000: 0x6233, 0xc010002: 0x000b, 0xc010004: 0x6453,
                    0xc010020: 0x7134, 0xc010022: 0x8b01}

    def test_uses_shared_emitters_and_slot_first_timing(self):
        text = emit_regions(self.fast, self.guarded, self.ops)
        self.assertIn("timingOps[]={0x6233,0x6453,0x000b}", text)
        self.assertIn("b.template step<Direct>", text)
        self.assertIn("b.branch(0x8b01u,control_8b01)", text)
        self.assertIn("ctx.delayed=3", text)
        for name in ("Sh4Context", "Sh4Cycles", "mem_b", "hw/sh4", "debug/f355"):
            self.assertNotIn(name, text)
        original = "\n".join(region_source(self.fast, self.ops))
        self.assertIn("Sh4Context& ctx,Sh4Cycles& cycles", original)
        self.assertIn("accountDelayedRegion(3)", original)

    def test_rejects_discontinuous_and_unaligned_inputs(self):
        for change in (dict(entry=0xc010001), dict(slot=0xc010006), dict(linear=[])):
            with self.subTest(change=change), self.assertRaises(ValueError):
                emit_regions({**self.fast, **change}, self.guarded, self.ops)

    def test_rejects_unsupported_instructions(self):
        for pc, op in ((0xc010000, 0xf010), (0xc010004, 0x000b),
                       (0xc010020, 0x8411), (0xc010022, 0x8d00)):
            with self.subTest(pc=pc, op=op), self.assertRaises(ValueError):
                emit_regions(self.fast, self.guarded, {**self.ops, pc: op})

    def test_unit_publishes_prefix_before_pref_and_uses_live_status(self):
        group = [dict(entry=0xc010000, linear=[0xc010000, 0xc010002], branch=None, slot=None)]
        ops = {0xc010000: 0x0002, 0xc010002: 0x0183}
        native = emit(group, ops, native=True)
        self.assertIn("s.cpu.status() | s.t()", native)
        self.assertIn("s.area!=3 && s.area!=4", native)
        self.assertIn("block.commit(1); ctx.prefetch(s.r[1],0x0183)", native)
        self.assertNotIn("CCN_", native)
        self.assertIn("ctx.doSqWrite", emit(group, ops, native=False))

    def test_unit_rejects_traps_and_invalid_branch_shapes(self):
        for pc, op in ((0xc010000, 0xc300), (0xc010002, 0x8b01), (0xc010004, 0x000b)):
            with self.subTest(pc=pc, op=op), self.assertRaises(ValueError):
                emit([self.fast], {**self.ops, pc: op}, native=True)
