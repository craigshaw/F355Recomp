"""Recovery boundaries for the independently compiled fast path."""
import unittest
from fast import select,source


class FastTests(unittest.TestCase):
    def test_context_and_floating_ops_end_runs(self):
        pairs=list(zip(range(0x1000,0x1014,2),[9,9,9,0x400e,9,9,9,0xf000,9,9]))
        graph={'blocks':[{'unit':1,'locations':[pc for pc,op in pairs]}]}
        self.assertEqual([len(b) for b in select(graph,pairs,{1})],[3,3])

    def test_other_units_are_not_selected(self):
        pairs=[(0x1000,9),(0x1002,9),(0x1004,9)]
        graph={'blocks':[{'unit':1,'locations':[pc for pc,op in pairs]}]}
        self.assertEqual(select(graph,pairs,{2}),[])

    def test_emitted_block_has_no_instruction_fetch_or_cycle_helper(self):
        code=source([[(0xc010000,0xe001),(0xc010002,0x7001),(0xc010004,9)]])
        self.assertNotIn('AotFetch',code)
        self.assertNotIn('executeCycles',code)
        self.assertIn('block.commit(3)',code)
        self.assertIn('block.sideExit(1)',code)


if __name__=='__main__':unittest.main()
