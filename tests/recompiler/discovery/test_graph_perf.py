"""Performance targets use guest time, and reject incomplete timing evidence."""
import json
from pathlib import Path
import tempfile
import unittest
from graph_perf import interval


class GuestTimingTests(unittest.TestCase):
    def measure(self,rows,first=1,last=3):
        with tempfile.TemporaryDirectory() as temporary:
            path=Path(temporary)
            (path/'frame-timing.jsonl').write_text('\n'.join(json.dumps(r) for r in rows))
            return interval(path,first,last)

    def rows(self):
        return [dict(type='header',clock_hz=200000000,semantics='video_scanout_not_unique_images'),
            dict(frame=1,cycles=100,wall_seconds=0),
            dict(frame=2,cycles=200000100,wall_seconds=2),
            dict(frame=3,cycles=400000100,wall_seconds=4),dict(type='end',frames=3)]

    def test_original_speed_uses_guest_seconds(self):
        result=self.measure(self.rows())
        self.assertEqual(result['emulated_seconds'],2)
        self.assertEqual(result['speed_ratio'],0.5)
        self.assertEqual(result['real_time_speedup_needed'],2)

    def test_missing_scanout_or_footer_is_rejected(self):
        rows=self.rows()
        for broken in (rows[:-1],rows[:2]+rows[3:]):
            with self.assertRaises(ValueError):self.measure(broken)

    def test_reversed_time_is_rejected(self):
        rows=self.rows();rows[3]['wall_seconds']=-1
        with self.assertRaises(ValueError):self.measure(rows)


if __name__=='__main__':unittest.main()
