"""Exercise the importer's trust boundary using only synthetic files."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/disc"))
import native_files
from check_files import audit, check_boot, same_file_events


class NativeFilesTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.directory = self.root / "files"
        self.directory.mkdir()
        self.member = self.directory / "A.001.test"
        self.member.write_bytes(b"test")
        self.index = self.directory / native_files.INDEX
        self.index.write_bytes(
            f"F355-USA-1\n45150 4 {native_files.digest(self.member)} A.001.test\n".encode()
        )
        pins = patch.multiple(native_files, FILES=self.directory, INDEX_HASH=native_files.digest(self.index))
        pins.start()
        self.addCleanup(pins.stop)

    def test_reuse_does_not_require_disc(self):
        native_files.prepare()

    def test_explicit_disc_is_not_masked_by_a_valid_cache(self):
        with self.assertRaisesRegex(ValueError, "audited USA"):
            native_files.prepare(self.member)
        native_files.verify(self.directory)

    def test_wrong_gdi_bootstrap_stops_before_extraction(self):
        image = self.root / "disc.gdi"
        image.write_text("1\n1 45000 4 2048 track.bin 0\n")
        (self.root / "track.bin").write_bytes(bytes(21 * 2048))
        with self.assertRaisesRegex(ValueError, "USA MK-0100 bootstrap"):
            native_files.prepare(image, self.root / "fresh")
        self.assertFalse((self.root / "fresh").exists())
        self.assertFalse((self.root / "iso").exists())

    def test_corrupt_or_short_member(self):
        for data in (b"Test", b"tes"):
            with self.subTest(data=data), self.assertRaisesRegex(ValueError, "changed native file"):
                self.member.write_bytes(data)
                native_files.verify(self.directory)

    def test_do_not_reimport_over_a_changed_index(self):
        self.index.write_bytes(self.index.read_bytes().replace(b"45150", b"45151"))
        with self.assertRaisesRegex(ValueError, "Wrong USA file index"):
            native_files.prepare(self.root / "missing.chd")

    def test_reject_wrong_image_before_extracting(self):
        with patch.object(native_files, "FILES", self.root / "fresh"):
            with self.assertRaisesRegex(ValueError, "audited USA"):
                native_files.prepare(self.member)
            self.assertFalse(native_files.FILES.exists())


class AuditTest(unittest.TestCase):
    # Synthetic firmware replies followed by a two-burst read into RAM.
    events = """T,0,45150,1,-1,0123456789abcdef
G,1,0,30,12,2,32,0,0,0
M,2,30,16,32,0123456789abcdef
G,2,2,0,0,0,0,0,0,0
G,3,1,2,8,2,0,0,10,0
G,4,0,40,12,3,32,0,0,0
M,5,40,28,32,0123456789abcdef
G,5,2,0,0,0,0,0,0,0
G,6,1,3,8,2,0,0,0,0
G,7,0,17,12,4,45150,6,201326592,0
G,8,2,0,0,0,0,0,0,0
R,1000008,45150,5,0,0123456789abcdef
G,1000200,1,4,8,1,0,0,10240,0
R,1004104,45155,1,10240,0123456789abcdef
G,1004200,1,4,8,2,0,0,12288,0
"""

    def check_log(self, text, services=10, track=1):
        report = dict(track_sectors=track, gd_requests=2, gd_sectors=6, audited_services=services,
                      native_calls=services, host_calls=0, idle=True)
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "file-events.csv").write_bytes(text.encode("ascii"))
            return audit(Path(tmp), report, 1004200)

    def test_native_boot_has_no_track_and_preserves_game_events(self):
        legacy = self.check_log(self.events)
        native = self.check_log(self.events.split("\n", 1)[1], track=0)
        self.assertEqual(legacy["game_event_sha256"], native["game_event_sha256"])
        self.assertNotEqual(legacy["event_sha256"], native["event_sha256"])
        self.assertTrue(same_file_events(legacy, dict(native, native_boot={})))
        self.assertFalse(same_file_events(legacy, native))
        with self.assertRaises(ValueError):
            self.check_log(self.events, track=0)

    def test_motegi_boot_identity_and_accounting(self):
        boot = dict(boots=1, ram_xxh64="0ffc7193535c5f62", system_init=2, system_id=3,
                    flash_info=8, flash_read=468, flash_write=2, misc=1)
        report = dict(native_boot=boot, mode="native", track_sectors=0, native_calls=10)
        cpu = dict(bios_services=494)
        check_boot(report, cpu)
        check_boot(dict(track_sectors=802), cpu)
        for invalid in (dict(track_sectors=0), dict(report, track_sectors=802),
                        dict(report, native_calls=11), dict(report, native_boot=dict(boot, boots=0)),
                        dict(report, native_boot=dict(boot, ram_xxh64="0"*16)),
                        dict(report, native_boot=dict(boot, flash_write=0))):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                check_boot(invalid, cpu)

    def test_shutdown_uses_last_recorded_clock(self):
        base = self.check_log(self.events)
        extra = self.check_log(self.events + "G,1005000,4,32,0,0,1,128,0,0\n", 11)
        self.assertEqual(base["event_sha256"], extra["event_sha256"])
        self.assertNotEqual(base["full_log_sha256"], extra["full_log_sha256"])
        self.assertEqual(extra["shutdown_services"], 1)
        with self.assertRaisesRegex(ValueError, "beyond recorded route"):
            self.check_log(self.events + "G,1005000,0,17,12,5,45150,6,201326592,0\n", 11)

    def test_reject_changed_destination_progress_and_early_completion(self):
        for old, new in [("45155,1,10240", "45155,1,10244"), ("10240,0\n", "10241,0\n"),
                         ("4,8,1,0", "4,8,2,0")]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                self.check_log(self.events.replace(old, new))
