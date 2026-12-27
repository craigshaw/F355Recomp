"""Connected translator boundaries, call destinations and complete-output checks."""
import struct
import tempfile
from pathlib import Path
import unittest
from connected import boundary_results
from sh4 import block,decode,emit_function
from prepare import make_case


class ConnectedTests(unittest.TestCase):
    def test_call_targets_and_return_address_are_distinct(self):
        self.assertEqual(decode(0x8c010000,0xbffe).target,0x8c010000)
        source=struct.pack("<HH",0x410b,0xe100)
        cpp=emit_function("call",0x8c010000,source)
        self.assertLess(cpp.index("target=s.r[1]"),cpp.index("s.r[1] = 0x00000000u"))
        self.assertIn("s.pr=0x8c010004u",cpp)

    def test_delayed_condition_uses_pre_slot_t_and_executes_both_slots(self):
        for op in (0x8d04,0x8f04):
            for t in (0,1):
                c=make_case("test",[op,0x0018],seed=t)
                self.assertEqual(c["steps"],1 if bool(t)==(op==0x8d04) else 2)
                cpp=emit_function("conditional",c["pc"],bytes.fromhex(c["source_hex"]))
                self.assertLess(cpp.index("const bool taken"),cpp.index("s.set_t(true)"))

    def test_call_without_delay_slot_is_rejected(self):
        with self.assertRaises(ValueError): block(0x8c010000,struct.pack("<H",0x410b))

    def test_incomplete_boundary_trace_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            p=Path(directory)/"trace.bin"
            p.write_bytes(b"F355BN01"+struct.pack("<I",1))
            with self.assertRaises(ValueError): boundary_results(p,1)

    def test_out_of_order_boundary_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            p=Path(directory)/"trace.bin"
            p.write_bytes(b"F355BN01"+struct.pack("<I",1)+struct.pack("<II69I",0,1,*([0]*69))+b"COMPLETE")
            with self.assertRaises(ValueError): boundary_results(p,1)


if __name__=="__main__": unittest.main()
