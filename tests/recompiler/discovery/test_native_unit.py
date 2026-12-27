"""Capability selection and manifest checks with synthetic driving entries."""
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import native_unit as unit
from roots import digest


def fixture(codes):
    record = {key: [] for key in unit.SPECIAL}
    record.update(regions=[], opcodes=[])
    for index, code in enumerate(codes):
        pc = 0x0c010000 + 4*index
        record["regions"].append(dict(entry=pc, linear=[pc, pc+2], branch=None, slot=None))
        record["opcodes"].extend([(pc, 0x0009), (pc+2, code)])
    return record


def retain(root, record):
    files = []
    for i, group in enumerate(unit.batches(record["regions"])):
        source = root / f"driving-fast-{i:03}.cpp"
        source.write_text(unit.driving_unit(group, dict(record["opcodes"]), set(), set(), set(), set()))
        files.append(dict(path=source.name, sha256=digest(source)))
    manifest = root / "sources.json"
    manifest.write_text(json.dumps(dict(files=files)))
    (root / "generation.json").write_text(json.dumps(dict(manifest=dict(sha256=digest(manifest)))))
    (root / "driving-fast.json").write_text(json.dumps(record))


class DrivingBatch(unittest.TestCase):
    def test_whole_regions_and_specialisations_have_one_owner(self):
        record = fixture([0x6103, 0x4001, 0xf129, 0xf010, 0x0009])
        regions = record["regions"]
        record["onchip_entries"].append(regions[-1]["entry"])
        record["batched_counters"].append(regions[-1]["entry"])
        native, host, reasons, missing = unit.partition(record)
        self.assertEqual(native, regions)
        self.assertEqual((host, reasons, missing), ([], {}, {}))
        code = unit.emit(native, dict(record["opcodes"]), native=True,
                         specials=[set(record[key]) for key in unit.SPECIAL])
        self.assertIn("OnChipMemory memory", code)
        self.assertIn("s.cpu.wide()", code)
        self.assertIn("fpAdd(", code)
        for token in ("Sh4Context", "Sh4Cycles", "s.ctx.", "mem_b", "dream::", "CCN_", "debug/"):
            self.assertNotIn(token, code)

    def test_reject_conflicting_device_paths(self):
        record = fixture([0x6103])
        pc = record["regions"][0]["entry"]
        record["vram_entries"] = record["onchip_entries"] = [pc]
        with self.assertRaisesRegex(ValueError, "Conflicting"):
            unit.partition(record)

    @patch.object(unit, "SUPPORTED", unit.SUPPORTED - {"shlr"})
    def test_repack_across_files_and_keep_both_partial_tails(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            output = root / "candidate"
            record = fixture([0x4001] + [0x6103]*(unit.WIDTH+1))
            retain(root, record)
            plan = unit.generate(root, output)
            self.assertEqual(len(plan["originals"]), 2)
            self.assertEqual(len(plan["cpu"]), 2)
            self.assertEqual(len(plan["host"]), 1)
            entries = (output / "fast_entries.inc").read_text().splitlines()
            self.assertEqual(entries, [f'F355_REGION({r["entry"]:x}, 2)' for r in record["regions"][1:]])
            self.assertIn("region_c010000(", (output / plan["host"][0]).read_text())
            self.assertIn("region_c010200(", (output / plan["cpu"][0]).read_text())
            self.assertIn("region_c010204(", (output / plan["cpu"][1]).read_text())
            self.assertEqual(unit.generate(root, output), json.loads((output / "units.json").read_text()))

    def test_reject_duplicate_or_unmatched_specialisation(self):
        record = fixture([0x6103])
        record["poll_entries"] = [0x0c010004]
        with self.assertRaisesRegex(ValueError, "Specialisation"):
            unit.partition(record)
        record["regions"] *= 2
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            unit.partition(record)

    def test_changed_lowering_does_not_publish_a_partial_plan(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            record = fixture([0x6103]*(unit.WIDTH+1))
            retain(root, record)
            record["opcodes"][-1] = (record["opcodes"][-1][0], 0x0009)
            (root / "driving-fast.json").write_text(json.dumps(record))
            with self.assertRaisesRegex(ValueError, "Retained lowering differs"):
                unit.generate(root, root / "candidate")
            self.assertFalse((root / "candidate").exists())
            with self.assertRaisesRegex(ValueError, "retained generation"):
                unit.generate(root, root)
