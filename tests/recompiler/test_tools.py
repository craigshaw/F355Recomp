"""Structural failures and SH-4 address/branch boundary checks beyond oracle positives."""
import struct
import tempfile
from pathlib import Path
import unittest

from sh4 import decode,block
from protocol import results


class ToolTests(unittest.TestCase):
    def test_branch_displacement_is_signed_and_wraps(self):
        self.assertEqual(decode(0x8c010000,0xaffe).target,0x8c010000)
        self.assertEqual(decode(0xfffffffc,0xa000).target,0)
        self.assertEqual(decode(0x8c010000,0x8980).target,0x8c00ff04)

    def test_pc_long_alignment_differs_from_word(self):
        self.assertEqual(decode(0x8c010002,0xd100).target,0x8c010004)
        self.assertEqual(decode(0x8c010002,0x9100).target,0x8c010006)

    def test_fail_closed_on_unsupported_or_ambiguous_blocks(self):
        for ops in ([0xf120],[0xa000],[0xa000,0xa000],[0xa000,0x9100],[0x8900,0x0009],[0x0009,0x000b,0x0009,0x0009]):
            with self.subTest(ops=ops),self.assertRaises(ValueError):
                block(0x8c010000,struct.pack("<"+"H"*len(ops),*ops))

    def test_valid_return_delay_slot_can_update_pr(self):
        instructions=block(0x8c010000,struct.pack("<HH",0x000b,0x412a))
        self.assertEqual([i.kind for i in instructions],["rts","lds_pr"])

    def test_incomplete_or_extra_reference_data_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            p=Path(directory)/"result.bin"
            for payload in (b"F355RS01"+struct.pack("<I",1), b"F355RS01"+struct.pack("<I",0)+b"COMPLETEextra"):
                p.write_bytes(payload)
                with self.assertRaises(ValueError): results(p)


if __name__=="__main__": unittest.main()
