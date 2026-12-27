"""Motegi evidence for the standalone execution loop."""
import unittest

from check_files import check_executor, check_scheduler
from check_saves import MOTEGI_EVENTS, MOTEGI_INTERRUPTS, verify_events, verify_interrupts


class ExecutorTest(unittest.TestCase):
    def setUp(self):
        self.stats = dict(name="f355", starts=1, boots=1, slices=10, delay_slots=30, rte_slots=7)
        self.cpu = dict(executor=self.stats, slots=100)

    def test_retired_through_last_frame(self):
        self.assertEqual(check_executor(self.cpu, 4480), self.stats)
        self.assertEqual(check_executor(self.cpu, 4032), self.stats)
        with self.assertRaisesRegex(ValueError, "final frame"):
            check_executor(self.cpu, 4928)

    def test_scheduler_covers_last_scanout(self):
        events = dict(name="f355", callbacks=3, max_late=448, last_cycle=4480,
                      fingerprint="0123456789abcdef")
        self.assertEqual(check_scheduler(dict(self.cpu, scheduler=events), 4480), events)
        for change in (dict(name="unknown"), dict(callbacks=0), dict(max_late=449),
                       dict(last_cycle=4032), dict(last_cycle=4928), dict(fingerprint="")):
            with self.subTest(change=change), self.assertRaises(ValueError):
                check_scheduler(dict(self.cpu, scheduler={**events, **change}), 4480)

    def test_require_matching_scheduler_stream(self):
        count, fingerprint = MOTEGI_EVENTS[False]
        events = dict(name="f355", callbacks=count, fingerprint=fingerprint)
        verify_events(events, False)
        with self.assertRaises(ValueError):
            verify_events(events, True)
        for change in (dict(name="flycast"), dict(callbacks=count + 1), dict(fingerprint="0"*16)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                verify_events({**events, **change}, False)

    def test_require_native_interrupt_stream(self):
        for wide, (level4, level6, signature) in MOTEGI_INTERRUPTS.items():
            events = dict(name="f355", delivered=level4 + level6, exceptions=1, level2=0,
                          level4=level4, level6=level6, timers=0, last_cycle=84446781440,
                          fingerprint=signature)
            verify_interrupts(events, wide)
            with self.assertRaises(ValueError):
                verify_interrupts(events, not wide)
            for change in (dict(name="flycast"), dict(exceptions=0), dict(timers=1),
                           dict(level4=level4 + 1), dict(last_cycle=0), dict(fingerprint="")):
                with self.subTest(change=change), self.assertRaises(ValueError):
                    verify_interrupts({**events, **change}, wide)

    def test_reject_wrong_path(self):
        for change in (dict(name="reference"), dict(boots=2), dict(starts=0),
                       dict(delay_slots=101), dict(rte_slots=0), dict(rte_slots=31)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                check_executor(dict(self.cpu, executor={**self.stats, **change}), 4480)
