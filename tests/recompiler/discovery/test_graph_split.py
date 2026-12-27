"""Slot admission must retain unknown/stale boundaries across aliases."""
import unittest
from graph_split import slot_source,delay_slot_pairs
from graph import build,emit


class SplitTests(unittest.TestCase):
    def test_only_actual_delayed_transfers_need_slot_dispatch(self):
        # BRA, BSR, JMP, JSR, RTS, BRAF, BSRF, BT/S, BF/S and RTE.
        controls=[0xa000,0xb000,0x402b,0x400b,0x000b,0x0023,0x0003,0x8d00,0x8f00,0x002b]
        pairs=[];expected=[]
        for index,op in enumerate(controls):
            pc=0xc001000+index*6
            pairs += [(pc,op),(pc+2,9),(pc+4,0xe001)]
            expected.append((pc+2,9))
        self.assertEqual(delay_slot_pairs(pairs),expected)
        with self.assertRaises(ValueError):delay_slot_pairs([(0xc001000,0xa000)])

    def test_slot_opcode_zero_is_distinct_from_unmapped(self):
        code='\n'.join(slot_source([(0xc001000,0),(0xc001002,9),(0xc001004,0xafff)]))
        self.assertIn('slot_page_c001[2048]={1,10,0,',code)
        self.assertIn('expected!=u32(opcode)+1',code)
        self.assertIn('(ctx.pc-2)&0x1fffffffu',code)
        self.assertNotIn('case 0xc001000',code)

    def test_repeated_opcode_has_one_semantic_case(self):
        code='\n'.join(slot_source([(0xc001000,9),(0xc009000,9)]))
        self.assertEqual(code.count('case 0x0009:'),1)

    def test_split_units_keep_all_four_policy_instantiations_possible(self):
        pairs=[(p,9) for p in range(0x1000,0x1020,2)]
        g=build({p:dict(edges=[]) for p,o in pairs},pairs,max_instructions=4,max_blocks=1)
        source='\n'.join(emit(g,pairs,[1],False,False))
        self.assertIn('unit_1(Execution& b)',source)
        self.assertNotIn('unit_0(Execution& b)',source)
        self.assertNotIn('graphGenerated',source)
        self.assertNotIn('bool contains',source)


if __name__=='__main__':unittest.main()
