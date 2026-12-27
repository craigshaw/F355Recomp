"""Control-flow unit boundaries, bounded grouping and non-authoritative hints."""
import unittest
from units import plan,observed_edges
from sh4 import decode


class UnitTests(unittest.TestCase):
    def test_both_conditional_successors_and_mid_block_entry(self):
        pairs=[(0xc000000,0x7101),(0xc000002,0x8bfd),(0xc000004,0x7201),(0xc000006,9)]
        runs=[[0,1],[2,3]]
        groups,links=plan(pairs,runs,lambda op:decode(0,op).flow!='linear')
        self.assertEqual(groups,[[0,1]])
        self.assertEqual(links[0],[0xc000000,0xc000004])

    def test_limits_split_connected_graph_without_dropping_entries(self):
        pairs=[(0xc000000+2*i,0x7101) for i in range(12)]
        runs=[[i,i+1] for i in range(0,12,2)]
        groups,links=plan(pairs,runs,lambda op:False,max_instructions=4,max_blocks=2)
        self.assertEqual(sorted(b for group in groups for b in group),list(range(6)))
        self.assertTrue(all(len(group)==2 for group in groups))
        self.assertEqual(sum(map(len,links.values())),3)

    def test_unknown_destination_is_never_admitted_by_a_hint(self):
        pairs=[(0xc000000,0x430b),(0xc000002,9),(0xc000004,9)]
        groups,links=plan(pairs,[[0],[1,2]],lambda op:op==0x430b,
            hints={(0xc000000,0x430b):{0xc700000}})
        self.assertEqual(links,{0:[],1:[]})
        self.assertEqual(groups,[[0],[1]])

    def test_abnormal_exit_cannot_supply_indirect_hint(self):
        records=[dict(id=1,pc=0x8c000000,source_hex='0b430900',mmu=False)]
        transitions=[dict(from_id=1,to_pc=0x8c100000,kind=1),dict(from_id=1,to_pc=0x8c200000,kind=0)]
        self.assertEqual(observed_edges(records,transitions),{(0xc000000,0x430b):{0xc200000}})


if __name__=='__main__': unittest.main()
