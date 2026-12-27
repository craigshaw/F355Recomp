"""Offline checks for the Motegi saved-lap regression."""
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import run_lap as lap


class LapPlans(unittest.TestCase):
    def test_save_preserves_driving_and_confirms_a1(self):
        rows = {5000: [0, 3, 1, 65535, 0], 15104: [0, 0, 0, 0, 0], 15300: [8, 0, 0, 0, 0]}
        with patch.object(lap, "controls", return_value=(lap.encode(rows), [], ())):
            plan = lap.write_plan()
        samples = {f: row for f, *row in lap.ROW.iter_unpack(plan[12:])}
        self.assertEqual(samples[5000], [0, 1, 1, 65535, 0])
        self.assertEqual([f for f, row in samples.items() if row[1]], lap.WRITE_IMAGES)
        self.assertTrue(lap.WRITE_REVIEWED.keys() <= set(lap.WRITE_IMAGES))
        self.assertEqual([row[0] for row in samples.values() if row[0]], [4]*7 + [128, 128, 4, 4, 64, 4, 4])
        self.assertLess(max(samples), lap.WRITE_FRAMES)

    def test_cached_read_stages_only_the_saved_profile(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cache = root / "motegi.sav"
            cache.write_bytes(b"isolated test profile")

            def read(home, writing):
                self.assertFalse(writing)
                saved = home / "checks/saves/player-lap.sav"
                self.assertEqual(saved.read_bytes(), cache.read_bytes())
                saved.write_bytes(b"changed")

            with patch.multiple(lap, PRIVATE=root, CACHE=cache, stage=lambda *_: None, run=read), \
                    patch.object(lap, "check_lap"), patch.object(lap.profile, "cards"):
                self.assertEqual(lap.check(), {"read": None})
            self.assertEqual(cache.read_bytes(), b"isolated test profile")

    def test_read_needs_only_menu_buttons(self):
        with patch.object(lap, "controls", side_effect=AssertionError("Unnecessary race")):
            plan = lap.read_plan()
        rows = list(lap.ROW.iter_unpack(plan[12:]))
        self.assertEqual([f for f, _, flag, *_ in rows if flag], list(lap.READ_REVIEWED))
        self.assertEqual([b for _, b, *_ in rows if b],
                         [8, 8] + [32]*4 + [4]*5 + [64, 4, 4, 2, 4, 32, 4, 132, 132, 128,
                                                    4, 2, 32, 4, 16, 8, 8, 2, 2])
        self.assertLess(rows[-1][0], lap.READ_FRAMES)


if __name__ == "__main__":
    unittest.main()
