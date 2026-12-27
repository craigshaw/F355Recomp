"""Reject incomplete timing and expose stalls hidden by a whole-run average."""
import copy
import unittest
from pathlib import Path
from unittest.mock import patch
import driving_pacing
from driving_pacing import analyse


class PacingTests(unittest.TestCase):
    def test_extended_route_reports_a_stall_after_the_retained_drive(self):
        goal=dict(frames=10010,driving_window=[4460,8060],pacing_phases=[4460,8060,10000])
        rows=[dict(type='header',clock_hz=60,semantics='video_scanout_not_unique_images')]+[
            dict(frame=i,cycles=i,wall_seconds=i/60+(0.5 if i>=9000 else 0)) for i in range(1,10011)
        ]+[dict(type='end',frames=10010)]
        def read(path):return goal if path==driving_pacing.CONFIG else dict(executable_sha256='fixture')
        with patch.object(driving_pacing,'read',side_effect=read), patch.object(driving_pacing,'jsonl',return_value=rows), patch.object(driving_pacing,'identity',return_value={}):
            result=driving_pacing.report(Path('fixture'))
            self.assertAlmostEqual(result['driving']['speed_ratio'],1)
            self.assertEqual(result['phases'][-1]['last_frame'],10000)
            self.assertLess(result['phases'][-1]['rolling'][-1]['worst']['speed_ratio'],0.92)
            self.assertLess(result['whole_run']['speed_ratio'],1)
            self.assertEqual(result['whole_run']['last_frame'],10010)
            goal['pacing_phases']=[4460,10000,8060]
            with self.assertRaises(ValueError):driving_pacing.report(Path('fixture'))

    def rows(self):
        # Clock units deliberately differ from both seconds and scanouts.
        return [dict(type='header',clock_hz=100,semantics='video_scanout_not_unique_images')]+[
            dict(frame=i,cycles=i*10,wall_seconds=i*.1+(0.5 if i>=6 else 0)) for i in range(1,12)
        ]+[dict(type='end',frames=11)]

    def test_rolling_window_exposes_local_stall(self):
        result=analyse(self.rows(),1,11,windows=(2,5))
        self.assertAlmostEqual(result['emulated_seconds'],1)
        self.assertAlmostEqual(result['speed_ratio'],2/3)
        self.assertAlmostEqual(result['rolling'][0]['worst']['speed_ratio'],2/7)
        self.assertAlmostEqual(result['scanout_wall_ms']['max'],600)
        self.assertEqual(result['rolling'][0]['windows'],9)

    def test_rejects_missing_nonmonotonic_and_unfinished_data(self):
        good=self.rows()
        cases=[good[:-1],good[:4]+good[5:]]
        for field,value in [('frame',20),('cycles',0),('wall_seconds',0),('wall_seconds',float('nan'))]:
            rows=copy.deepcopy(good);rows[5][field]=value;cases.append(rows)
        for rows in cases:
            with self.assertRaises(ValueError):analyse(rows,1,11,windows=(2,))
        with self.assertRaises(ValueError):analyse(good,1,11,windows=(11,))


if __name__=='__main__':unittest.main()
