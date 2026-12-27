"""Validate the distinction between compilation, entry and source-span evidence."""
import json
from pathlib import Path
import tempfile
import unittest
from analyze_coverage import analyze


class CoverageTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.binary = self.root / "main.bin"
        self.binary.write_bytes(bytes.fromhex("05c703d1"))
        self.events = [dict(type="header", schema=2, mode="dynarec_block_entry")]

    def block(self, id, pc=0xac010000, source="05c703d1"):
        self.events.append(dict(type="compiled", id=id, pc=pc, physical=pc & 0x1fffffff, size=len(source)//2, source_hex=source, end_type=8))

    def report(self):
        (self.root / "coverage-events.jsonl").write_text("".join(json.dumps(e) + "\n" for e in self.events))
        return analyze(self.root, self.binary)

    def test_compiled_is_not_entered(self):
        self.block(1); self.block(2)
        self.events.append(dict(type="entered", id=1, pc=0xac010000, sequence=1))
        report = self.report()
        self.assertEqual(report["compiled_but_not_entered_versions"], 1)
        self.assertEqual(report["candidate_main_matching_halfwords"], 2)
        self.assertFalse(report["complete"])

    def test_unknown_id_is_rejected(self):
        self.events.append(dict(type="entered", id=99, pc=0, sequence=1))
        with self.assertRaises(ValueError): self.report()

    def test_code_variants_keep_separate_ids(self):
        self.block(1); self.block(2, source="090003d1")
        self.events += [dict(type="entered", id=i, pc=0xac010000, sequence=i) for i in (1,2)]
        report = self.report()
        self.assertEqual(report["addresses_with_multiple_source_variants"], {"0xac010000": 2})
        self.assertEqual(report["candidate_main_mismatching_halfwords"], 1)

    def test_bad_length_is_rejected(self):
        self.block(1)
        self.events[-1]["size"] = 2
        with self.assertRaises(ValueError): self.report()

    def test_bad_header_is_rejected(self):
        self.events[0]["schema"] = 1
        with self.assertRaises(ValueError): self.report()


if __name__ == "__main__": unittest.main()
