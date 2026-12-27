"""Synthetic port A traffic with one setup poll and two condition packets."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from check_controller import audit


class ControllerAuditTest(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.write("run.json", dict(input_mode="native"))
        self.write("menu-events.jsonl", dict(type="action", frame=60, polls=1,
                                              buttons=8, steering=-32768, throttle=65535, brake=0))
        self.report = dict(mode="native", native_replies=2, compared_replies=0, host_polls=0,
                           polls=3, first_live_frame=0, live_polls=0, metadata=1)
        self.events = [
            "P,1,59,100,0,0,0,0",
            "P,2,60,200,8,-32768,65535,0",
            "C,2,200,16785417,16777216,52625416,16777216,16777207,2155905024",
            "P,3,61,300,8,-32768,65535,0",
            "C,3,300,16785417,16777216,52625416,16777216,16777207,2155905024",
        ]

    def write(self, name, data):
        (self.root / name).write_text(json.dumps(data) + "\n", encoding="ascii")

    def verify(self):
        self.write("input-report.json", self.report)
        (self.root / "input-events.csv").write_text("\n".join(self.events) + "\n", encoding="ascii")
        return audit(self.root, {59: 100, 60: 200, 61: 300})

    def test_setup_poll_and_held_action(self):
        result = self.verify()
        self.assertEqual((result["recorded_polls"], result["recorded_replies"]), (3, 2))

    def test_maple_dma_accounting(self):
        # Two VMU identity replies share the second poll's transport delay.
        path = self.root / "save-events.csv"
        path.write_text("200,0,1,0,0,4,116,0,0\n200,1,1,0,0,4,116,0,0\n", encoding="ascii")
        bus = dict(lists=3, pad=3, empty=9, delivered=3, cards=2, aborted=0,
                   cycles=262897 + 575675 + 49881)
        self.report["native_maple"] = bus
        self.verify()
        for key in bus:
            self.report["native_maple"] = {**bus, key: bus[key] + 1}
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, "Maple"):
                self.verify()
        self.report["native_maple"] = bus
        path.write_text("201,0,1,0,0,4,116,0,0\n", encoding="ascii")
        with self.assertRaisesRegex(ValueError, "outside Maple poll"):
            self.verify()

    def test_wrong_steering_byte(self):
        self.events[2] = self.events[2].replace("2155905024", "2155905025")
        with self.assertRaisesRegex(ValueError, "packet differs"):
            self.verify()

    def test_delayed_reply(self):
        self.events[4] = self.events[4].replace(",300,", ",301,")
        with self.assertRaisesRegex(ValueError, "unexpected port A packet"):
            self.verify()

    def test_early_poll(self):
        self.events[3] = self.events[3].replace(",300,", ",299,")
        with self.assertRaisesRegex(ValueError, "outside frame"):
            self.verify()

    def test_missing_reply(self):
        del self.events[2]
        with self.assertRaisesRegex(ValueError, "unexpected port A packet"):
            self.verify()

    def test_unexpected_host_sample(self):
        self.report["host_polls"] = 1
        with self.assertRaisesRegex(ValueError, "Unexpected controller path"):
            self.verify()

    def test_early_release(self):
        self.events[3] = "P,3,61,300,0,0,0,0"
        with self.assertRaisesRegex(ValueError, "Input differs"):
            self.verify()
