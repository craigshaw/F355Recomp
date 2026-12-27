"""Protect the boot RAM comparison against accepting new execution differences."""
import unittest
from boot import compare_ram


class BootRamComparison(unittest.TestCase):
    def test_matching_writes_and_unchanged_distinct_inputs(self):
        changes,initial=compare_ram(b'abc',b'aBc',b'xbc',b'xBc')
        self.assertEqual(changes,{1:ord('B')})
        self.assertEqual(initial,[0])

    def test_extra_native_write_is_rejected(self):
        with self.assertRaisesRegex(ValueError,'result differs'):
            compare_ram(b'abc',b'aBc',b'abc',b'aBC')

    def test_missing_native_write_is_rejected(self):
        with self.assertRaisesRegex(ValueError,'result differs'):
            compare_ram(b'abc',b'aBc',b'abc',b'abc')

    def test_different_input_cannot_hide_a_write(self):
        for reference,native in ((b'ybc',b'xbc'),(b'abc',b'ybc'),(b'ybc',b'ybc')):
            with self.assertRaisesRegex(ValueError,'input was modified'):
                compare_ram(b'abc',reference,b'xbc',native)

    def test_truncated_snapshot_is_rejected(self):
        with self.assertRaisesRegex(ValueError,'Incomplete'):
            compare_ram(b'abc',b'ab',b'abc',b'abc')


if __name__=='__main__': unittest.main()
