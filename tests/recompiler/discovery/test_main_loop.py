"""Reject truncated evidence and a first arrival mistaken for loop completion."""
import copy
import unittest
from main_loop import validate_events


def capture():
    def boundary(index,count,pc):
        state=[0]*69;state[56]=pc
        return dict(type='boundary',index=index,fetches=count,state=state)
    return [dict(type='header',schema=2),dict(type='begin'),
        boundary(0,0,0xac010000),dict(type='fetch',index=0,pc=0xac010000,op=9,delay=False),
        boundary(1,1,0x0c020734),dict(type='fetch',index=1,pc=0x0c020734,op=9,delay=False),
        dict(type='disturbance'),dict(type='fetch',index=3,pc=0x0c020778,op=9,delay=True),
        boundary(2,4,0x0c020734),dict(type='region_end',fetches=4,boundaries=3,disturbances=1),
        dict(type='fetch_digest',previous=0x0c020778,unique=3),dict(type='end',complete=True,completed_regions=1)]


class CompactEvidence(unittest.TestCase):
    def test_complete_iteration_accepts_recorded_interrupt(self):
        self.assertEqual(validate_events(capture())[0]['fetches'],4)

    def test_missing_boundary_cannot_hide_behind_footer_counts(self):
        data=capture();del data[4]
        with self.assertRaises(ValueError):validate_events(data)

    def test_first_arrival_is_not_completion(self):
        data=capture();data[4]['state'][56]=0x0c020732
        with self.assertRaises(ValueError):validate_events(data)

    def test_wrong_predecessor_is_not_completion(self):
        data=capture();data[-2]['previous']=0x0c020732
        with self.assertRaises(ValueError):validate_events(data)

    def test_reordered_fetches_and_missing_footer_rejected(self):
        for alter in ('reorder','truncate'):
            data=copy.deepcopy(capture())
            if alter=='truncate':data.pop()
            else:data[3]['index']=2
            with self.assertRaises(ValueError):validate_events(data)


if __name__=='__main__':unittest.main()
