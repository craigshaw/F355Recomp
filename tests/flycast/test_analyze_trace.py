"""Small synthetic checks for address matching and incomplete/corrupt recordings."""
import json
from pathlib import Path
import tempfile
import unittest

from analyze_trace import analyze, ranges


class TraceTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.binary = self.root / "main.bin"
        self.binary.write_bytes(bytes.fromhex("05c703d1"))
        self.trace = self.root / "events.jsonl"
        self.events = [{"type": "header", "schema": 1, "unique_cap": 1000000}]

    def fetch(self, pc, op, phys, changed=False):
        self.events.append(dict(type="fetch", pc=pc, op=op, physical=phys, changed=changed, mmu=False, sequence=len(self.events)))

    def report(self):
        self.trace.write_text("".join(json.dumps(e) + "\n" for e in self.events), encoding="utf-8")
        return analyze(self.trace, self.binary)

    def test_aliases_and_changed_code(self):
        self.fetch(0x8c010000, 0xc705, 0x0c010000)
        self.fetch(0xac010000, 0xc705, 0x0c010000)
        self.fetch(0xac010002, 0x0009, 0x0c010002, True)
        self.fetch(0xac100000, 0x0009, 0x0c100000)
        result = self.report()
        self.assertEqual(result["unique_virtual_pcs"], 4)
        self.assertEqual(result["unique_direct_physical_pcs"], 3)
        self.assertEqual(result["main_matching_halfword_addresses"], 1)
        self.assertEqual(result["main_mismatching_halfword_addresses"], 1)
        self.assertEqual(result["outside_main_halfword_addresses"], 1)
        self.assertEqual(result["alias_observations"]["P2_uncached"], 3)
        self.assertFalse(result["complete"])

    def test_no_physical_guess_for_mmu_address(self):
        self.fetch(0x00010000, 0xc705, -1)
        result = self.report()
        self.assertEqual(result["main_matching_halfword_addresses"], 0)
        self.assertEqual(result["unresolved_physical_observations"], 1)

    def test_ranges_end_exclusive(self):
        self.assertEqual(ranges({10, 12, 18}), [["0x0000000a", "0x0000000e"], ["0x00000012", "0x00000014"]])

    def test_bad_schema(self):
        self.events[0]["schema"] = 2
        with self.assertRaises(ValueError):
            self.report()

    def test_truncated_record(self):
        self.trace.write_text('{"type":', encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "line 1"):
            analyze(self.trace, self.binary)


if __name__ == "__main__":
    unittest.main()
