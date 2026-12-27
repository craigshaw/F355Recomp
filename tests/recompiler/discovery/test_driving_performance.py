"""The speed gate must reject fast but stale, profiled or incomplete evidence."""
import unittest
from driving_performance import validate_measurement


class PerformanceAcceptanceTests(unittest.TestCase):
    def fixture(self):
        return dict(complete=True,profiled=False,executable_sha256='current',run='run-id',config='workload',
            comparison=dict(passed=True,prefix_only=False,game_instruction_interpreter_fallback=0,native='run-id',config='workload'),
            validation=dict(passed=True,native='run-id',timing=dict(emulated_seconds=60.05474944,wall_seconds=63.2,speed_ratio=0.95)))

    def test_accepts_the_boundary_only_with_bound_full_comparison(self):
        validate_measurement(self.fixture(),'current','workload')

    def test_rejects_missing_or_mismatched_proof(self):
        for field,value in (('complete',False),('profiled',True),('executable_sha256','old'),
            ('config','different'),('validation_error','image differs'),('comparison',{}),('validation',{})):
            run=self.fixture();run[field]=value
            with self.subTest(field=field),self.assertRaises(ValueError):validate_measurement(run,'current','workload')
        for field,value in (('prefix_only',True),('game_instruction_interpreter_fallback',1),('native','older-run'),('config','different')):
            run=self.fixture();run['comparison'][field]=value
            with self.subTest(field=field),self.assertRaises(ValueError):validate_measurement(run,'current','workload')

    def test_rejects_each_missed_speed_requirement(self):
        for field,value in (('emulated_seconds',59.99),('wall_seconds',63.201),('speed_ratio',0.9499)):
            run=self.fixture();run['validation']['timing'][field]=value
            with self.subTest(field=field),self.assertRaises(ValueError):validate_measurement(run,'current','workload')


if __name__=='__main__':unittest.main()
