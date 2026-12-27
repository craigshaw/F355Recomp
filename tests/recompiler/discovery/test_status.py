"""SR admission checks; native semantics are compared by boot.py check_status."""
import unittest
from sh4 import decode
from call_chain import boot_prefix


class StatusAdmission(unittest.TestCase):
    def test_host_only_for_every_source_register(self):
        for base,kind in ((0x400e,'ldc_sr'),(0x402e,'ldc_vbr'),(0x406a,'lds_fpscr'),
                          (0x0002,'stc_sr'),(0x0022,'stc_vbr'),(0x006a,'sts_fpscr'),(0x40fa,'ldc_dbr')):
            for n in range(16):
                op=base+(n<<8)
                self.assertEqual(decode(0,op).kind,'unsupported')
                i=decode(0,op,host=True)
                self.assertEqual((i.kind,i.n),(kind,n))

    def test_unimplemented_status_forms_remain_gaps(self):
        for op in (0x4007,):
            self.assertEqual(decode(0,op,host=True).kind,'unsupported')

    def test_prefix_advances_to_next_system_operation(self):
        nodes={0x1000:dict(opcode=0x400e,edges=[['fallthrough',0x1002,'test']]),
               0x1002:dict(opcode=0x4007,edges=[])}
        p=boot_prefix(nodes,0x1000)
        self.assertEqual(p['locations'],[0x1000])
        self.assertEqual(p['gaps'],[dict(pc=0x1002,reason='unsupported_operation')])

    def test_status_load_in_delay_slot_is_not_admitted(self):
        for op in (0x400e,0x402e,0x406a,0x0002,0x0022,0x006a,0x40fa,
                   0x4062,0x4027,0x4087,0xf009,0x0038,0x401d,0x6058):
            nodes={0x1000:dict(opcode=0xa000,edges=[['delay_slot',0x1002,'test']]),
                   0x1002:dict(opcode=op,edges=[])}
            p=boot_prefix(nodes,0x1000)
            self.assertEqual(p['locations'],[])
            self.assertEqual(p['gaps'],[dict(pc=0x1000,reason='unsupported_delay_slot')])

    def test_checkpoint_admits_fetch_without_expanding_past_it(self):
        nodes={0x1000:dict(opcode=0x400e,edges=[['fallthrough',0x1002,'test']]),
               0x1002:dict(opcode=0x0009,edges=[['fallthrough',0x1004,'test']])}
        p=boot_prefix(nodes,0x1000,checkpoint=0x1002)
        self.assertEqual(p['locations'],[0x1000,0x1002])
        self.assertEqual(p['gaps'],[])

    def test_call_checkpoint_keeps_slot_without_following_call_or_continuation(self):
        nodes={0x1000:dict(opcode=0x410b,edges=[['delay_slot',0x1002,'test'],
                   ['constant_target',0x2000,'test'],['call_continuation',0x1004,'test']]),
               0x1002:dict(opcode=0x0009,edges=[]),
               0x1004:dict(opcode=0x0009,edges=[]),0x2000:dict(opcode=0x0009,edges=[])}
        p=boot_prefix(nodes,0x1000,checkpoint=0x1000)
        self.assertEqual(p['locations'],[0x1000,0x1002])
        self.assertEqual(p['gaps'],[])

    def test_observed_target_is_optional_candidate_with_unresolved_gap(self):
        nodes={0x1000:dict(opcode=0x410b,edges=[['delay_slot',0x1002,'test'],
                   ['observed_indirect_call',0x2000,'test']]),
               0x1002:dict(opcode=0x0009,edges=[]),0x2000:dict(opcode=0x0009,edges=[])}
        self.assertNotIn(0x2000,boot_prefix(nodes,0x1000)['locations'])
        p=boot_prefix(nodes,0x1000,observed_targets=True)
        self.assertIn(0x2000,p['locations'])
        self.assertEqual(p['gaps'],[dict(pc=0x1000,reason='unresolved_indirect')])


if __name__=='__main__': unittest.main()
