"""Reject malformed input scripts and preserve 64-bit frame-run budgets."""
import struct
import sys
import unittest
import copy
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from menu import plan_bytes,validate_capture,validate_menu,normalized_actions
from connected import plan_bytes as region_bytes

class MenuPlanTests(unittest.TestCase):
    def test_analog_limits_and_explicit_neutral_defaults(self):
        actions=[dict(frame=1,buttons=0,flags=0,steering=-32768,throttle=65535,brake=10),
            dict(frame=2,buttons=0,flags=0)]
        data=plan_bytes(actions)
        self.assertEqual(data[:8],b'F355MN02')
        self.assertEqual(struct.unpack('<IIIiII',data[12:36]),(1,0,0,-32768,65535,10))
        self.assertEqual(struct.unpack('<IIIiII',data[36:]),(2,0,0,0,0,0))
        for key,value in (('steering',-32769),('steering',32768),('throttle',65536),('brake',-1),('steer',1),('frame',1.5),('buttons',True)):
            bad=dict(actions[0]);bad[key]=value
            with self.subTest(key=key,value=value),self.assertRaises(ValueError):plan_bytes([bad])

    def test_presses_and_releases_are_explicit(self):
        data=plan_bytes([dict(frame=20,buttons=8,flags=0),dict(frame=28,buttons=0,flags=3)])
        self.assertEqual(data[:8],b'F355MN01')
        self.assertEqual(struct.unpack('<7I',data[8:]),(2,20,8,0,28,0,3))

    def test_rejects_ambiguous_or_invalid_actions(self):
        for actions in ([],[dict(frame=0,buttons=0,flags=0)],
            [dict(frame=1,buttons=65536,flags=0)],[dict(frame=1,buttons=0,flags=4)],
            [dict(frame=2,buttons=0,flags=0),dict(frame=2,buttons=8,flags=0)],
            [dict(frame=2,buttons=0,flags=0),dict(frame=1,buttons=0,flags=0)]):
            with self.subTest(actions=actions), self.assertRaises(ValueError):plan_bytes(actions)

    def test_long_frame_region_budget(self):
        data=region_bytes(dict(schema=3,regions=[dict(entry=0xac010000,exit=0,max_fetches=20000000000,
            blocks=[[0xac010000,0xac010002]],rtc_seed=0x905f0000,exit_frame=2770)]))
        self.assertEqual(data[:8],b'F355RG03')
        self.assertEqual(struct.unpack('<IIQIIIII',data[12:]),(0xac010000,0,20000000000,1,0,0x905f0000,2770,0xac010000))


def region():
    def boundary(i,n):
        s=[0]*69;s[56]=0xac010000 if i==0 else 0x0c020734
        return dict(type='boundary',index=i,fetches=n,state=s)
    return [dict(type='header',schema=3),dict(type='begin'),boundary(0,0),
        dict(type='fetch',index=0,pc=0xac010000,op=9,delay=False),
        dict(type='fetch',index=1,pc=0xac010002,op=9,delay=False),
        boundary(1,2),dict(type='frame_boundary',frame=1,fetches=2),
        boundary(2,4),dict(type='frame_boundary',frame=2,fetches=4),boundary(3,6),
        dict(type='region_end',fetches=6,boundaries=4,disturbances=0),
        dict(type='fetch_digest',unique=2,fnv1a64='1234'),dict(type='frame_exit',frame=3,pc=0x0c020734),
        dict(type='snapshot',name='region-0-entry',frame=0),
        dict(type='end',complete=True,completed_regions=1)]


class MenuEvidenceTests(unittest.TestCase):
    def test_analog_actions_must_reach_controller_poll(self):
        actions=[dict(frame=1,buttons=0,flags=0,steering=-2000,throttle=40000)]
        _,normalized=normalized_actions(actions)
        action=dict(type='action',polls=5,**normalized[0])
        applied=dict(type='input',action_frame=1,frame=1,poll=6,buttons=0,steering=-2000,throttle=40000,brake=0)
        events=[dict(type='header',schema=2,actions=1),action,applied,dict(type='end',frames=3,actions=1,polls=9,complete=True)]
        validate_menu(events,actions,3)
        for key,value in (('steering',2000),('throttle',0),('poll',5),('frame',4),('action_frame',2)):
            bad=copy.deepcopy(events);bad[2][key]=value
            with self.subTest(key=key),self.assertRaises(ValueError):validate_menu(bad,actions,3)
        with self.assertRaises(ValueError):validate_menu(events[:2]+events[3:],actions,3)

    def test_complete_frame_capture(self):
        self.assertEqual(validate_capture(region(),3)['fetches'],6)

    def test_firmware_frames_precede_native_scope(self):
        rows=region()
        for e in rows:
            if e['type'] in ('frame_boundary','frame_exit'):e['frame']+=49
            elif e['type']=='snapshot':e['frame']=50
        self.assertEqual(validate_capture(rows,52)['fetches'],6)

    def test_missing_frame_and_premature_exit(self):
        rows=region();rows.pop(6)
        with self.assertRaises(ValueError):validate_capture(rows,3)
        with self.assertRaises(ValueError):validate_capture(region(),4)

    def test_truncation_and_cpu_count(self):
        with self.assertRaises(ValueError):validate_capture(region()[:-1],3)
        rows=region();rows[9]['state'].pop()
        with self.assertRaises(ValueError):validate_capture(rows,3)

    def test_duplicate_or_unordered_fetches(self):
        rows=region();rows[3]['index']=2
        with self.assertRaises(ValueError):validate_capture(rows,3)
        rows=region();rows[4]['index']=0
        with self.assertRaises(ValueError):validate_capture(rows,3)

    def test_input_release_and_screenshot_timing(self):
        actions=[dict(frame=1,buttons=8,flags=1),dict(frame=2,buttons=0,flags=0)]
        events=[dict(type='header',schema=1,actions=2),dict(type='action',**actions[0]),
            dict(type='image',requested_frame=1,captured_frame=1,ok=True),dict(type='action',**actions[1]),
            dict(type='end',frames=3,actions=2,polls=10,complete=True)]
        validate_menu(events,actions,3)
        delayed=copy.deepcopy(events);delayed[2]['captured_frame']=2
        with self.assertRaises(ValueError):validate_menu(delayed,actions,3)
        validate_menu(delayed,actions,3,max_capture_lag=1)
        delayed[2]['captured_frame']=3
        with self.assertRaises(ValueError):validate_menu(delayed,actions,3,max_capture_lag=1)
        delayed[2]['captured_frame']=0
        with self.assertRaises(ValueError):validate_menu(delayed,actions,3,max_capture_lag=1)
        with self.assertRaises(ValueError):validate_menu(events,actions,3,max_capture_lag=-1)
        pressed=copy.deepcopy(events);pressed[3]['buttons']=8
        with self.assertRaises(ValueError):validate_menu(pressed,actions,3)
        with self.assertRaises(ValueError):validate_menu(events[:-1],actions,3)

if __name__=='__main__':unittest.main()
