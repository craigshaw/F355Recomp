"""Check coverage comparison across aliases, changed code and run-local IDs."""
import unittest

from compare_coverage import observations, differences, ranges


class ComparisonTests(unittest.TestCase):
    def capture(self, block_id, pc, source="09000900", entered=True):
        events = [dict(type="compiled", id=block_id, pc=pc, physical=0x0c010000,
                       source_hex=source)]
        if entered:
            events += [dict(type="entered", id=block_id, pc=pc),
                       dict(type="edge", from_id=block_id, to_id=block_id,
                            from_pc=pc, to_pc=pc, kind=0)]
        return events

    def test_recompilations_merge_but_virtual_aliases_remain(self):
        old = observations(self.capture(1, 0x8c010000), bytes.fromhex("09000900"))
        new = observations(self.capture(99, 0xac010000) + self.capture(100, 0xac010000), bytes.fromhex("09000900"))
        self.assertEqual(old["physical_block_starts"], new["physical_block_starts"])
        self.assertEqual(differences(old["virtual_address_transitions"], new["virtual_address_transitions"]),
                         dict(baseline=1, current=1, shared=0, added=1, baseline_only=1, union=2))

    def test_unentered_and_changed_bytes_do_not_inflate_main_matches(self):
        events = self.capture(1, 0x8c010000, source="07000900") + self.capture(2, 0x8c010000, entered=False)
        report = observations(events, bytes.fromhex("09000900"))
        self.assertEqual(report["main_matching_halfword_addresses"], {0x0c010002})
        self.assertEqual(len(report["candidate_halfword_addresses"]), 2)

    def test_ranges_use_exclusive_byte_end_and_preserve_gaps(self):
        self.assertEqual(ranges({0x100, 0x102, 0x106}), [
            dict(start="0x00000100", end_exclusive="0x00000104", halfwords=2),
            dict(start="0x00000106", end_exclusive="0x00000108", halfwords=1)])


if __name__ == "__main__":
    unittest.main()
