import unittest
import json
import tempfile
from pathlib import Path
from menu_transitions import audio_rows,audio_window,compare_audio,whole_boot_audio


class AudioEvidenceTests(unittest.TestCase):
    def test_whole_boot_includes_negative_time_and_excludes_shutdown(self):
        pushes=[dict(wall_seconds=-.1,wait_seconds=0),dict(wall_seconds=.1,wait_seconds=0)]
        callbacks=[dict(wall_seconds=t,requested=1024,delivered=d)
            for t,d in ((-.08,0),(.2,1024),(1.1,0))]
        result=whole_boot_audio(pushes,callbacks,1)
        self.assertEqual((result['callbacks'],result['underruns'],result['missing_samples']),(2,1,1024))
        self.assertEqual(audio_window(pushes,callbacks,0,1)['underruns'],0)

    def rows(self):
        return [dict(type='header',schema=1,origin='first_video_scanout',synchronized=True,
            backend='sdl2',sample_rate=44100),
            dict(type='push',wall_seconds=1,wait_seconds=.02),
            dict(type='push',wall_seconds=1.1,wait_seconds=0),
            dict(type='consume',wall_seconds=.99,requested=1024,delivered=0),
            dict(type='consume',wall_seconds=1.05,requested=1024,delivered=0),
            dict(type='consume',wall_seconds=1.08,requested=1024,delivered=1024),
            dict(type='end',pushes=2,callbacks=3,push_drops=0,callback_drops=0)]

    def test_window_counts_silence_and_separates_producer_wait(self):
        _,pushes,callbacks=audio_rows(self.rows());result=audio_window(pushes,callbacks,1,1.2)
        self.assertEqual((result['callbacks'],result['underruns'],result['missing_samples']),(2,1,1024))
        self.assertAlmostEqual(result['worst_compute_gap']['compute_gap_ms'],80)
        self.assertAlmostEqual(result['worst_delivery']['gap_ms'],100)

    def test_incomplete_dropped_and_unsupported_records_rejected(self):
        for section,key,value in ((0,'synchronized',False),(0,'backend','null'),
            (-1,'callback_drops',1),(-1,'callbacks',4),(3,'delivered',2048)):
            rows=self.rows();rows[section][key]=value
            with self.assertRaises(ValueError):audio_rows(rows)
        with self.assertRaises(ValueError):audio_rows(self.rows()[:-1])

    def test_unordered_and_empty_window_rejected(self):
        rows=self.rows();rows[2]['wall_seconds']=.5
        with self.assertRaises(ValueError):audio_rows(rows)
        _,pushes,callbacks=audio_rows(self.rows())
        with self.assertRaises(ValueError):audio_window(pushes,callbacks,2,3)

    def test_nonfinite_timing_and_negative_wait_rejected(self):
        for key,value in (('wall_seconds',float('nan')),('wait_seconds',float('inf')),('wait_seconds',-1)):
            rows=self.rows();rows[1][key]=value
            with self.assertRaises(ValueError):audio_rows(rows)

    def test_audio_comparison_rejects_changed_content_and_settings(self):
        with tempfile.TemporaryDirectory(dir=Path(__file__).parent) as temporary:
            left,right=Path(temporary)/'reference',Path(temporary)/'native'
            left.mkdir();right.mkdir();rows=self.rows()
            rows[0].update(buffer_frames=2822,pcm_fingerprint='fnv1a64_stereo_u32')
            for row in rows:
                if row['type']=='push':row.update(frame=2180,samples=512,pcm_hash='1234567890abcdef')
            def write(path):
                (path/'audio-timing.jsonl').write_text(''.join(json.dumps(r)+'\n' for r in rows),encoding='utf-8')
            write(left);write(right)
            self.assertEqual(compare_audio(left,right)['buffers'],2)
            rows[2]['pcm_hash']='0000000000000000';write(right)
            with self.assertRaises(ValueError):compare_audio(left,right)
            rows[2]['pcm_hash']='1234567890abcdef';rows[0]['buffer_frames']=5644;write(right)
            with self.assertRaises(ValueError):compare_audio(left,right)


if __name__=='__main__':unittest.main()
