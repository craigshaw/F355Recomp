"""A callback is folded only with complete, matching code and CFG evidence."""
import unittest
from fast_trace import discover,emit_trace,stable_reads


class TraceTests(unittest.TestCase):
    def fixture(self):
        pc=0xc010000;target=0xc011000
        main=[0x54ad,0x51ac,0x410b,9,0x528c,0x518b,0x321c,0x7201,0x519e,0x3126,0x89b2,0x519f,0x2118,0x8bf1]
        callee=[0x2fe6,0x6ef3,0x6fe3,11,0x6ef6]
        pairs=[(pc+2*j,o) for j,o in enumerate(main)]+[(target+2*j,o) for j,o in enumerate(callee)]
        edge=dict(kind='call',target=target)
        graph=dict(blocks=[dict(unit=0,entry=pc,locations=[pc,pc+2,pc+4],edges=[edge,edge])])
        return graph,pairs,target

    def test_duplicate_call_evidence_yields_one_guarded_trace(self):
        graph,pairs,target=self.fixture();traces=discover(graph,pairs,{0})
        self.assertEqual(len(traces),1)
        code='\n'.join(emit_trace(traces[0]))
        self.assertIn('callback&0x1fffffffu',code)
        self.assertIn('memcmp',code)
        self.assertIn('return count-slots',code)
        self.assertNotIn('AotFetch',code)

    def test_changed_or_incomplete_frame_is_not_folded(self):
        graph,pairs,target=self.fixture()
        for changed in (pairs[:-1],pairs[:-1]+[(target+8,0x6df6)],pairs[:-1]+[(target+8,9)]):
            self.assertEqual(discover(graph,changed,{0}),[])

    def test_no_call_evidence_no_trace(self):
        graph,pairs,target=self.fixture();graph['blocks'][0]['edges']=[]
        self.assertEqual(discover(graph,pairs,{0}),[])

    def test_batching_requires_loop_invariant_read_bases_and_saved_value(self):
        graph,pairs,target=self.fixture();trace=discover(graph,pairs,{0})[0]
        self.assertEqual(stable_reads(trace),[(10,52),(10,48),(8,48),(8,44),(9,56),(9,60)])
        for index,opcode in ((0,0x54ed),(5,0x512b),(7,0x7e01),(12,0x7101)):
            changed=dict(trace,main=trace['main'][:]);changed['main'][index]=opcode
            if index==0:
                # Reading through the saved frame register is invariant because
                # it is restored, but overwriting it on each loop is not.
                changed['main'][4]=0x5e8c
            with self.subTest(index=index):self.assertIsNone(stable_reads(changed))


if __name__=='__main__':unittest.main()
