"""A duration claim needs applied steering and throttle throughout the window."""
import unittest
import copy
from driving import driving_inputs,host_contract,same_host_contract,scanout_clocks,strict_start,execution_scope


def applied(frame,steering=0,throttle=65535):
    return dict(type='input',frame=frame,steering=steering,throttle=throttle,brake=0)


class DrivingEvidenceTests(unittest.TestCase):
    def test_strict_scope_reports_earlier_bootstrap_interpretation(self):
        self.assertEqual(strict_start({}),'0xac010000')
        self.assertTrue(execution_scope(strict_start({}))['pre_main_disc_bootstrap_interpreted'])
        start=strict_start(dict(static_start='0xac008300'))
        self.assertFalse(execution_scope(start)['pre_main_disc_bootstrap_interpreted'])
        for invalid in ('0xac020000','0',0xac008300):
            with self.assertRaisesRegex(ValueError,'strict entry'):
                strict_start(dict(static_start=invalid))

    def test_requested_clocks_keep_every_guest_boundary_and_reject_holes(self):
        rows=[dict(semantics='video_scanout_not_unique_images')]+[
            dict(frame=f,cycles=100*f) for f in range(1,6)]+[dict(type='end',frames=5)]
        self.assertEqual(scanout_clocks(rows,4),[(1,100),(2,200),(3,300),(4,400)])
        for bad in [rows[:-1],rows[:2]+rows[3:]]:
            with self.assertRaises(ValueError):scanout_clocks(bad,4)
        with self.assertRaises(ValueError):scanout_clocks(rows,6)
        changed=copy.deepcopy(rows);changed[3]['cycles']=200
        with self.assertRaises(ValueError):scanout_clocks(changed,4)

    def test_only_native_headers_are_excluded_from_host_equivalence(self):
        baseline=dict(integration='pin',configuration=['same'],runtime_sources=[dict(file='src/runtime/flycast/debug/f355_menu.cpp',sha256='input')])
        changed=copy.deepcopy(baseline)
        changed['runtime_sources'].append(dict(file='src/runtime/flycast/debug/f355_fast_memory.h',sha256='native'))
        changed['runtime_sources'].append(dict(file='src/runtime/flycast/debug/f355_static_impl.h',sha256='guarded-native'))
        changed['runtime_sources'].append(dict(file='src/runtime/flycast/debug/f355_fast_code.h',sha256='code-guard'))
        changed['runtime_sources'].append(dict(file='src/runtime/flycast/debug/f355_fast_impl.h',sha256='direct-accounting'))
        self.assertTrue(same_host_contract(baseline,changed))
        changed['runtime_sources'][0]['sha256']='different input'
        self.assertFalse(same_host_contract(baseline,changed))
        changed=copy.deepcopy(baseline);changed['configuration']=['different compiler']
        self.assertFalse(same_host_contract(baseline,changed))
        changed=copy.deepcopy(baseline)
        changed['runtime_sources'].append(dict(file='src/runtime/flycast/debug/f355_fp.cpp',sha256='bridge'))
        self.assertFalse(same_host_contract(baseline,changed))
        self.assertFalse(same_host_contract(None,baseline))

    def test_reference_reuse_binds_hardware_and_inputs(self):
        names=['src/runtime/flycast/debug/f355_menu.cpp','src/runtime/flycast/debug/f355_trace.cpp',
            'src/runtime/flycast/integration.cmake','tools/flycast/run.ps1']
        build=dict(integration='pin',upstream='upstream',fp_upstream='fp',configure_arguments=['host'],
            maintained_files=[dict(file=n,sha256='original') for n in names],static_source_sha256='native-old')
        baseline=host_contract(build)
        build['static_source_sha256']='native-new'
        self.assertEqual(baseline,host_contract(build))
        for key,value in (('integration','different pin'),('configure_arguments',['different host'])):
            changed=copy.deepcopy(build);changed[key]=value
            self.assertNotEqual(baseline,host_contract(changed))
        build['maintained_files'][-1]['sha256']='changed input launcher'
        self.assertNotEqual(baseline,host_contract(build))
        build['maintained_files'].pop()
        with self.assertRaises(ValueError):host_contract(build)

    def test_state_is_held_until_next_actual_poll(self):
        events=[applied(10),applied(20,-3000),applied(40,3000),applied(80,0,0)]
        self.assertEqual(driving_inputs(events,15,75),[
            dict(first=15,last=20,steering=0,throttle=65535,brake=0),
            dict(first=20,last=40,steering=-3000,throttle=65535,brake=0),
            dict(first=40,last=75,steering=3000,throttle=65535,brake=0)])

    def test_rejects_missing_inactive_or_unapplied_controls(self):
        for events in ([],[applied(20,-3000)],[applied(10)],
            [applied(10,-3000),applied(30,0,0)],
            [dict(type='action',frame=10,steering=-3000,throttle=65535)],
            [applied(10,-3000),applied(30),applied(20)]):
            with self.subTest(events=events),self.assertRaises(ValueError):driving_inputs(events,15,75)

    def test_steering_outside_window_is_not_driving_evidence(self):
        with self.assertRaises(ValueError):driving_inputs([applied(10),applied(75,-3000)],15,75)
        with self.assertRaises(ValueError):driving_inputs([applied(10,-3000)],75,75)

    def test_recorded_coasting_requires_activity_inside_the_window(self):
        events=[applied(10,-3000),applied(30,0,0)]
        with self.assertRaises(ValueError):driving_inputs(events,15,75)
        segments=driving_inputs(events,15,75,continuous_throttle=False)
        self.assertEqual(segments[-1]['throttle'],0)
        self.assertEqual(segments[-1]['last'],75)
        with self.assertRaises(ValueError):driving_inputs([applied(10,-3000,0)],15,75,continuous_throttle=False)
        with self.assertRaises(ValueError):driving_inputs(events,35,75,continuous_throttle=False)


if __name__=='__main__':unittest.main()
