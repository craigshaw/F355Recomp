"""CFG recovery must preserve alternate paths, context changes and resumption."""
import unittest
from graph import build,emit


def graph(pairs,extra=None,**kwargs):
    nodes={pc:dict(pc=pc,opcode=op,edges=(extra or {}).get(pc,[])) for pc,op in pairs}
    return build(nodes,pairs,**kwargs)


class GraphTests(unittest.TestCase):
    def test_straight_line_and_interior_resume(self):
        pairs=[(0xc010000,0xe001),(0xc010002,0x7001),(0xc010004,0x0009)]
        g=graph(pairs)
        self.assertEqual([b['locations'] for b in g['blocks']],[[p for p,o in pairs]])
        source='\n'.join(emit(g,pairs))
        self.assertIn('case 0xc010002:goto Lc010002;',source)
        self.assertIn('++directLinks; goto Lc010002;',source)

    def test_delayed_conditional_keeps_normal_slot_path(self):
        pairs=[(0x1000,0x8f01),(0x1002,0x7001),(0x1004,0x7002),(0x1006,0x0009)]
        g=graph(pairs);b=g['blocks'][0]
        self.assertEqual(b['delay_slot'],0x1002)
        self.assertEqual({e['target'] for e in b['edges']},{0x1002,0x1006})
        self.assertTrue(any(b['entry']==0x1002 for b in g['blocks']))

    def test_calls_discover_functions_but_returns_do_not_absorb_callers(self):
        pairs=[(0x1000,0xb006),(0x1002,9),(0x1004,9),(0x1010,0x7001),(0x1012,11),(0x1014,9)]
        g=graph(pairs,{0x1012:[['observed_return',0x1004,'capture']]})
        f=next(f for f in g['functions'] if f['entry']==0x1010)
        self.assertEqual(f['evidence'],['direct_call'])
        self.assertNotIn(0x1004,{p for j in f['blocks'] for p in g['blocks'][j]['locations']})
        self.assertEqual(f['exits'],[dict(kind='return',pc=0x1012)])

    def test_unknown_target_remains_runtime_dispatch(self):
        pairs=[(0x1000,0x410b),(0x1002,9),(0x1004,9),(0x2000,11),(0x2002,9)]
        g=graph(pairs,{0x1000:[['observed_indirect_call',0x2000,'capture']]})
        source='\n'.join(emit(g,pairs))
        self.assertIn('b.ctx.pc&0x1fffffffu)==0x2000u',source)
        self.assertTrue(any(e['pc']==0x1000 for e in g['unresolved']))

    def test_status_transfer_breaks_straight_line(self):
        pairs=[(0x1000,0x400e),(0x1002,9)]
        g=graph(pairs)
        self.assertEqual(len(g['blocks']),2)
        self.assertEqual(g['blocks'][0]['edges'][0]['kind'],'dynamic')
        source='\n'.join(emit(g,pairs)).split('L1000:')[1].split('}')[0]
        self.assertNotIn('goto L1002',source)

    def test_unit_bounds_and_missing_bytes(self):
        pairs=[(p,9) for p in range(0x1000,0x1020,2)]+[(0x2000,9)]
        g=graph(pairs,max_instructions=4,max_blocks=2)
        self.assertEqual(sum(len(b['locations']) for b in g['blocks']),len(pairs))
        for group in g['units']:
            self.assertLessEqual(sum(len(g['blocks'][j]['locations']) for j in group),4)
        self.assertFalse(g['blocks'][-1]['edges'][0]['admitted'])

if __name__=='__main__':unittest.main()
