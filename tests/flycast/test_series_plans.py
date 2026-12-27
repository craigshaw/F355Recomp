"""Check the focused mode plans without launching the game or reading private captures."""
import struct
import unittest
from unittest.mock import patch

import check_series as series
import run_resume


def synthetic(path, expected):
    # Dense stick and pedal changes, including on screenshot frames.
    start, stop = (3961, 15500) if path == series.MOTEGI else (3837, 8950)
    return ((f, 4 if f % 11 == 0 else 0, 0, -f, f, f // 2) for f in range(start, stop))


def samples(plan):
    count, = struct.unpack_from("<I", plan, 8)
    assert plan[:8] == series.HEADER and len(plan) == 12 + series.ROW.size * count
    return list(series.ROW.iter_unpack(plan[12:]))


def changes(rows, limit):
    previous = (0, 0, 0, 0)
    for frame, buttons, _, steer, gas, brake in rows:
        if frame >= limit:
            break
        current = (buttons, steer, gas, brake)
        if current != previous:
            yield frame, current
        previous = current


class SeriesPlansTest(unittest.TestCase):
    @patch.object(series, "recording", synthetic)
    def test_short_routes_preserve_controls_and_reviewed_images(self):
        for name, total in series.FRAMES.items():
            with self.subTest(name=name):
                limit = series.frame_limit(name, quick=True)
                full, images, _ = series.controls(name)
                short, expected, states = series.controls(name, quick=True)
                rows = samples(short)
                self.assertLessEqual(limit, total)
                self.assertLess(max(series.REVIEWED[name]), limit)
                self.assertLess(rows[-1][0], limit)
                self.assertEqual(expected, sorted(series.REVIEWED[name]))
                self.assertTrue(set(expected).issubset(images))
                self.assertFalse(states)
                self.assertEqual([(r[0], r[2]) for r in rows if r[2]], [(f, 1) for f in expected])
                self.assertEqual(list(changes(rows, limit)), list(changes(samples(full), limit)))

    def test_resume_routes_start_after_load_and_include_releases(self):
        with patch.object(series, "recording", side_effect=AssertionError("unneeded capture")):
            for case in run_resume.CASES:
                plan, frames = run_resume.route(case)
                rows = samples(plan)
                self.assertGreater(rows[0][0], 150)
                self.assertLess(rows[-1][0], frames)
                releases = {row[0] for row in rows if not row[1]}
                self.assertTrue(all(f+8 in releases for f, b, *_ in rows if b))
                self.assertEqual(rows[-1][1], 0)
            self.assertNotEqual(run_resume.recipe("race"), run_resume.recipe("setup"))

    def test_pause_toggles_music_and_resumes_twice(self):
        data, frames, states = series.controls("pause", quick=True)
        rows = samples(data)
        self.assertEqual([(f, button) for f, button, *_ in rows if f > 3660 and button],
                         [(4760, 8), (4860, 4), (4960, 8), (5120, 8), (5220, 8)])
        self.assertEqual(frames, [3660, 4830, 4930, 5070, 5190, 5350])
        self.assertFalse(states)
        self.assertTrue(all(row[3:] == (0, 0, 0) for row in rows))

    def test_menu_visits_all_local_rows_in_both_directions(self):
        with patch.object(series, "recording", side_effect=AssertionError("Unneeded capture")):
            plan, frames, states = series.controls("menu", quick=True)
        rows = samples(plan)
        self.assertFalse(states)
        moves = [(f, b) for f, b, *_ in rows if b]
        self.assertEqual([b for f, b in moves], [8, 8] + [32]*8 + [16]*8)
        for (start, _), (end, _) in zip(moves[2:], moves[3:] + [(series.FRAMES["menu"], 0)]):
            self.assertTrue(any(start + 8 < frame < end for frame in frames))

    def test_driving_data_records_use_only_menu_inputs(self):
        with patch.object(series, "recording", side_effect=AssertionError("Unneeded capture")):
            plan, frames, states = series.controls("data", quick=True)
        rows = samples(plan)
        self.assertFalse(states)
        self.assertEqual([b for _, b, *_ in rows if b],
                         [8, 8] + [32]*4 + [4, 32, 4, 128, 32, 2, 2])
        self.assertEqual(frames, [3070, 3590, 3850, 4140, 4460])
        self.assertLess(rows[-1][0], series.frame_limit("data", quick=True))

    def test_devices_visits_each_screen_and_finishes_pending_reads(self):
        with patch.object(series, "recording", side_effect=AssertionError("Unneeded capture")):
            plan, images, states = series.controls("devices", quick=True)
        rows = samples(plan)
        self.assertFalse(states)
        self.assertTrue(all(row[3:] == (0, 0, 0) for row in rows))
        self.assertEqual([b for f, b, *_ in rows if b and f < 3200],
                         [8, 8] + [32]*5 + [4, 32, 32, 4])
        self.assertEqual([b for f, b, *_ in rows if 6500 <= f <= 6800 and b], [32, 16, 32, 4])
        self.assertTrue({3350, 5020, 5750, 6550, 6670, 6760, 7180, 8200} <= set(images))
        self.assertEqual(series.frame_limit("devices", quick=True), series.FRAMES["devices"])

    def test_options_change_and_return_use_only_menu_inputs(self):
        with patch.object(series, "recording", side_effect=AssertionError("Unneeded capture")):
            plan, frames, states = series.controls("options", quick=True)
        rows = samples(plan)
        self.assertFalse(states)
        self.assertEqual([b for _, b, *_ in rows if b],
                         [8, 8] + [32]*5 + [4, 4] + [32]*6 + [4, 128, 4, 2, 2])
        self.assertEqual(frames, [3180, 3410, 3710, 3960, 4240])
        self.assertLess(rows[-1][0], series.frame_limit("options", quick=True))

    def test_setup_does_not_need_a_race(self):
        with patch.object(series, "recording", side_effect=AssertionError("Unneeded capture")):
            data, frames, states = series.controls("setup", quick=True)
        self.assertFalse(states)
        self.assertIn(5440, frames)
        self.assertLess(series.frame_limit("setup", quick=True), 5500)
        self.assertTrue(all(row[3:] == (0, 0, 0) for row in samples(data)))
        self.assertEqual([(f, b) for f, b, *_ in samples(data) if f >= 4240 and b],
                         [(4240, 4), (4520, 4), (4720, 64), (4780, 4)])

    def test_championship_edges_use_only_buttons_and_clean_cards(self):
        with patch.object(series, "recording", side_effect=AssertionError("Unneeded capture")):
            for name in series.edges.FRAMES:
                with self.subTest(name=name):
                    data, _, states = series.controls(name)
                    rows = samples(data)
                    self.assertFalse(states)
                    self.assertTrue(all(row[3:] == (0, 0, 0) for row in rows))
                    self.assertLess(rows[-1][0], series.FRAMES[name])
                    releases = {row[0] for row in rows if not row[1]}
                    self.assertTrue(all(f+8 in releases for f, b, *_ in rows if b))
        final = samples(series.controls("final")[0])
        self.assertEqual([f for f, b, *_ in final if f > 2900 and b == 8],
                         [4000+i*1870 for i in range(6)])
        self.assertEqual(series.edges.SETTINGS_WRITES,
                         {"setup": 1, "round2save": 1, "delete": 2, "overwrite": 2})

    def test_retire_and_quit_take_different_test_run_exits(self):
        def taps(name):
            return [(f, b) for f, b, *_ in samples(series.controls(name, quick=True)[0]) if f >= 4800 and b]
        self.assertEqual(taps("testretire")[:3], [(4900, 8), (5050, 32), (5150, 4)])
        self.assertEqual(taps("testquit")[:4], [(4830, 8), (4950, 32), (5010, 32), (5100, 4)])
        self.assertGreater(series.frame_limit("retire", quick=True), 6417)
        self.assertGreater(series.frame_limit("testretire", quick=True), 6469)

    def test_round_two_reuses_setup_after_first_retirement(self):
        def taps(name, start):
            return [(f-start, b) for f, b, *_ in samples(series.controls(name)[0]) if b and f >= start]
        self.assertEqual(taps("round2save", 4990), taps("setup", 3120))
        self.assertLess(series.frame_limit("round2save", quick=True), 7500)
        self.assertLess(series.FRAMES["final"], series.FRAMES["championship"])

    def test_restore_after_restart(self):
        rows = samples(series.restore_controls())
        self.assertEqual([f for f, _, flags, *_ in rows if flags == 1], list(series.RESTORED))
        self.assertLess(rows[-1][0], series.RESTORE_FRAMES)
        self.assertTrue(all(row[3:] == (0, 0, 0) for row in rows))

    def test_entry_checks_do_not_require_recorded_driving(self):
        with patch.object(series, "recording", side_effect=AssertionError("Unneeded capture")):
            for name in ("grid", "pause", "testrun", "single", "driving"):
                limit = series.frame_limit(name, quick=True)
                self.assertLessEqual(limit, 5400)
                if name in ("single", "driving"):
                    # The mode screen alone precedes the Motegi course read.
                    self.assertGreater(limit, 4950)
                series.controls(name, quick=True)


if __name__ == "__main__":
    unittest.main()
