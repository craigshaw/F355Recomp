"""Recorded controller routes preserve held inputs and reject incomplete evidence."""
import copy
import sys
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'tools/flycast'))
from input_recording import convert


class RecordingTests(unittest.TestCase):
    def rows(self):
        samples=[dict(type='input',frame=f,poll=i+1,cycles=f*100,buttons=b,steering=s,throttle=t,brake=0)
            for i,(f,b,s,t) in enumerate([(1,0,0,0),(1800,8,0,0),(1808,0,0,0),(4000,0,-1200,65535)])]
        scripts=[{k:v for k,v in s.items() if k not in ('type','poll','cycles')} | dict(type='script',flags=0) for s in samples[1:3]]
        return [dict(type='header',schema=1,sampling='first_poll_per_scanout',port=0,handoff_frame=1810)]+scripts+samples+[
            dict(type='end',frames=5000,polls=5001,changes=4,dropped=0,complete=True)]

    def test_checkpoints_keep_held_controls_and_release_is_a_separate_tail(self):
        result=convert(self.rows(),[4500,5000]);actions={a['frame']:a for a in result['actions']}
        self.assertEqual(actions[4500],dict(frame=4500,buttons=0,flags=3,steering=-1200,throttle=65535,brake=0))
        self.assertEqual(actions[5000]['throttle'],65535)
        self.assertEqual(actions[5002]['throttle'],0)
        self.assertEqual(result['frames'],5010)

    def test_rejects_dropped_truncated_unordered_and_unskipped_recordings(self):
        rows=self.rows();cases=[rows[:-1],rows[:4]+rows[5:]]
        for field,value in [('dropped',1),('complete',False),('changes',3),('frames',3000)]:
            bad=copy.deepcopy(rows);bad[-1][field]=value;cases.append(bad)
        for field,value in [('poll',1),('cycles',0),('frame',1),('buttons',0),('steering',40000)]:
            bad=copy.deepcopy(rows);bad[4][field]=value;cases.append(bad)
        for bad in cases:
            with self.assertRaises(ValueError):convert(bad)
        with self.assertRaises(ValueError):convert(rows,[5001])

    def test_dense_analog_route_exceeds_the_old_menu_only_limit(self):
        rows=self.rows();scripts=rows[1:3];samples=rows[3:-1]
        samples += [dict(samples[-1],frame=4100+i,poll=5+i,cycles=(4100+i)*100,steering=i%2) for i in range(300)]
        rows=[rows[0]]+scripts+samples+[dict(rows[-1],changes=len(samples))]
        self.assertGreater(len(convert(rows)['actions']),256)

    def test_unpolled_release_stays_at_the_validated_script_frame(self):
        rows=self.rows();rows[5]['frame']=1811;rows[5]['cycles']=181100
        result=convert(rows)
        by_frame={a['frame']:a for a in result['actions']}
        self.assertIn(1808,by_frame)
        self.assertNotIn(1811,by_frame)


if __name__=='__main__':unittest.main()
