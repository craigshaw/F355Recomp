"""Focused dataflow rejection checks, reusing the existing analysed function."""
import copy
import unittest
from roots import ROOT, jsonl
from call_chain import prove, CALL_SITE, DEFINITION


class CallProof(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        required = (ROOT/'private/recomp/static-v1/code-map.jsonl.gz', ROOT/'private/files/1ST_READ.BIN')
        if not all(path.is_file() for path in required):
            raise unittest.SkipTest('Requires the private F355 image and retained code map; see README.md')
        cls.nodes={n['pc']:n for n in jsonl(ROOT/'private/recomp/static-v1/code-map.jsonl.gz')}
        cls.image=(ROOT/'private/files/1ST_READ.BIN').read_bytes()

    def test_original_without_recorded_call_hint(self):
        nodes=self.fork_nodes()
        nodes[CALL_SITE]['edges']=[e for e in nodes[CALL_SITE]['edges'] if not e[0].startswith('observed_')]
        proof=prove(nodes,self.image)
        self.assertEqual(proof['target'],0x0c021ae0)
        self.assertNotIn(10,proof['callee_written_gprs'])

    def test_callee_clobber_rejected(self):
        nodes=self.fork_nodes(); nodes[0x0c021af0]['opcode']=0xea00
        with self.assertRaisesRegex(ValueError,'not constant'): prove(nodes,self.image)

    def test_loop_clobber_rejected(self):
        nodes=self.fork_nodes(); nodes[0x0c021a38]['opcode']=0x7a01
        with self.assertRaisesRegex(ValueError,'not constant'): prove(nodes,self.image)

    def test_definition_bypassed_rejected(self):
        nodes=self.fork_nodes()
        nodes[0x0c021a20]['edges'].append(['conditional',CALL_SITE,'test_bypass'])
        with self.assertRaisesRegex(ValueError,'not constant'): prove(nodes,self.image)

    def test_unknown_effect_rejected(self):
        nodes=self.fork_nodes(); nodes[0x0c021af0]['opcode']=0xffff
        with self.assertRaisesRegex(ValueError,'Unknown register'): prove(nodes,self.image)

    def fork_nodes(self):
        nodes=dict(self.nodes)
        for pc in range(0x0c021a20,0x0c021b12,2):
            if pc in nodes: nodes[pc]=copy.deepcopy(nodes[pc])
        return nodes


if __name__=='__main__': unittest.main()
