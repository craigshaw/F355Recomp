"""Synthetic cards only. No game or Flycast installation needed."""
import binascii
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

import save_profile as saves


def card(value=None, *, player=None, lap=False):
    data = bytearray(saves.SIZE)
    data[-512:-496] = b"\x55" * 16
    struct.pack_into("<7H", data, len(data) - 448, 255, 0, 255, 254, 1, 253, 13)
    if value is not None:
        entries = [(b"F355DATA.PLY", 0, 8), (b"F355DATA.SYS", 8, 14)]
        if lap:
            entries.append((b"F355DATA.MTG", 22, 17))
        for i, (name, first, length) in enumerate(entries):
            struct.pack_into("<BxH12s8xH", data, 253 * 512 + 32 * i, 0x33, first, name, length)
            for block in range(first, first + length):
                next_block = block + 1 if block + 1 < first + length else 0xfffa
                struct.pack_into("<H", data, 254 * 512 + block * 2, next_block)
            start = first * 512
            struct.pack_into("<4HI", data, start + 64, 1, 0, 0, 0, 1)
            data[start + 640] = player if not i and player is not None else value
            struct.pack_into("<H", data, start + 70, binascii.crc_hqx(data[start:start + 641], 0))
    return bytes(data)


class Profiles(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        paths = patch.multiple(saves, ROOT=self.root, PROFILES=self.root / "private/profiles")
        paths.start()
        self.addCleanup(paths.stop)
        self.path = saves.profile_path("driver")

    def prepare(self, label, progress=1, count=26, stop=None, *, settings=False, lap=False):
        trace = self.root / "private/traces" / label
        home = self.root / "private/flycast" / label / "data"
        trace.mkdir(parents=True)
        home.mkdir(parents=True)
        for name, data in zip(saves.NAMES, (card(0), card())):
            (home / name).write_bytes(data)
        saves.checkout("driver", trace, home)
        (trace / "cards").mkdir()
        updated = card(progress, player=0 if settings else None, lap=lap)
        for name, data in zip(saves.NAMES, (updated, card())):
            (trace / "cards" / name).write_bytes(data)
        seeds = [dict(name=n, sha256=saves.digest(d)) for n, d in zip(saves.NAMES, saves.cards(home))]
        saves.record(trace / "run.json", dict(profile_name="driver", initial_vmus=seeds,
                                              save_mode="native", save_audit=True))
        saves.record(trace / "process-exit.json", dict(exit_code=0))
        saves.record(trace / "static-report.json", dict(mode="host", policy="strict", armed=True,
                     complete=True, native=10, stop=stop, declined=0, stale=0))
        saves.record(trace / "save-report.json", dict(mode="native", host_calls=0, calls=2 + 5 * count,
                     idle=True, reads=[1, 1], writes=[4 * count, 0], blocks=[count, 0]))
        with (trace / "save-events.csv").open("w") as events:
            def event(slot, cmd, addr, size, reply):
                events.write(f"1,{slot},{cmd},33554432,{addr},{size},{reply},{0:016x},{0:016x}\n")
            for slot in (0, 1):
                event(slot, 11, 0, 12, 524)
            order = [] if settings else [*range(8), 253, 254]
            order.extend([*range(8, 22), 253, 254])
            if lap:
                order = [*range(22, 39), 253, 254]
            for block in order[:count]:
                for phase in range(4):
                    event(0, 12, block << 24 | phase << 8, 140, 4)
                event(0, 13, block << 24 | 1024, 12, 4)
        return trace

    def test_settings_only_requires_system_directory_and_fat(self):
        for count in (1, 14, 15):
            with self.assertRaises(ValueError):
                saves.publish("driver", self.prepare(f"partial-{count}", count=count, settings=True))
            self.assertFalse(self.path.exists())
        saves.publish("driver", self.prepare("settings", count=16, settings=True))
        self.assertEqual(saves.decode(self.path.read_bytes()), (card(1, player=0), card()))

    def test_restart_backup_and_conflict(self):
        saves.publish("driver", self.prepare("first"))
        old = self.path.read_bytes()
        conflict = self.prepare("conflict")
        new = self.prepare("second", 2)
        self.assertEqual(saves.cards(self.root / "private/flycast/second/data"), (card(1), card()))
        saves.publish("driver", new)
        self.assertEqual(self.path.with_suffix(".previous").read_bytes(), old)
        with self.assertRaisesRegex(ValueError, "another session"):
            saves.publish("driver", conflict)
        self.assertEqual(saves.decode(self.path.read_bytes()), (card(2), card()))

    def test_lap_save_must_commit_directory_and_fat(self):
        for n in (1, 17, 18):
            with self.assertRaises(ValueError):
                saves.publish("driver", self.prepare(f"lap-{n}", 0, count=n, lap=True))
            self.assertFalse(self.path.exists())
        saves.publish("driver", self.prepare("lap", 0, count=19, lap=True))
        self.assertEqual(saves.decode(self.path.read_bytes()), (card(0, lap=True), card()))

    def test_lap_directory_and_checksum(self):
        data = card(1, lap=True)
        chains = {}
        files = saves.inspect_card(data, chains)
        self.assertEqual(files["F355DATA.MTG"]["payload_sha256"], saves.digest(b"\x01"))
        self.assertEqual(chains["F355DATA.MTG"], [*range(22, 39), 253, 254])
        for pos in (22*512+640, 254*512+22*2, 253*512+64+24):
            damaged = bytearray(data)
            damaged[pos] ^= 1
            with self.assertRaises(ValueError):
                saves.inspect_card(damaged)

    def test_bad_card_checksum_chain_and_profile(self):
        for pos in (640, 254 * 512, 253 * 512 + 32):
            damaged = bytearray(card(1))
            damaged[pos] ^= 1
            with self.assertRaises(ValueError):
                saves.inspect_card(damaged)
        with self.assertRaises(ValueError):
            saves.decode(saves.encode((card(1), card()))[:-1])
        with self.assertRaises(ValueError):
            saves.profile_path("../outside")

    def test_interrupted_writes_and_stops_never_replace(self):
        saves.publish("driver", self.prepare("base"))
        old = self.path.read_bytes()
        for bad in (self.prepare("partial", 2, count=10), self.prepare("abort", 2, stop="gap"),
                    self.prepare("missing", 2, count=0)):
            with self.assertRaises(ValueError):
                saves.publish("driver", bad)
            self.assertEqual(self.path.read_bytes(), old)
        short = self.prepare("short", 2)
        log = short / "save-events.csv"
        log.write_text("".join(log.read_text().splitlines(True)[:-1]))
        with self.assertRaises(ValueError):
            saves.publish("driver", short)
        self.assertEqual(self.path.read_bytes(), old)
