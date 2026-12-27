"""Check incremental builds with a synthetic index and a stand-in generator."""
from contextlib import ExitStack
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import prepare_game as game


class LocalBuildTest(unittest.TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        self.root = Path(stack.enter_context(TemporaryDirectory()))
        self.build = self.root / "build"
        self.build.mkdir()
        self.files = self.root / "files"
        self.files.mkdir()
        self.image = self.root / "game.chd"
        self.pins = {"dream-recomp": "a", "flycast": "b"}
        compiler = self.root / "src/recompiler"
        stack.enter_context(patch.multiple(game, ROOT=self.root, COMPILER=compiler,
                                            SELECTION=self.build / "selection.json"))
        for name in (*game.HELPERS, "tools/cmake-cache.ps1", "tools/flycast/prepare_game.py",
                     "config/usa-driving.toml", "config/usa-selection.toml", "src/recompiler/emit.py",
                     "src/runtime/engine.cpp"):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"original")
        self.file = self.files / "input"
        self.file.write_bytes(b"game")
        index = self.files / game.native_files.INDEX
        index.write_text(f"header\n0 4 {game.native_files.digest(self.file)} input\n")
        stack.enter_context(patch.multiple(game.native_files, FILES=self.files,
                                            INDEX_HASH=game.native_files.digest(index)))
        self.generate = stack.enter_context(patch.object(game, "generate", side_effect=self.emit))

    @staticmethod
    def emit(directory):
        directory.mkdir(exist_ok=True)
        game.SELECTION.write_bytes(b"selection")
        (directory / "candidate.json").write_bytes(b'{"kernel_sha256":"test"}')
        (directory / "guarded_kernels.inc").write_bytes(b"header")
        (directory / "unit.cpp").write_bytes(b"source")

    def prepare(self, disc=None):
        self.assertEqual(game.prepare(disc, self.build, self.pins), "test")

    def test_runtime_edits_reuse_code_but_settings_compiler_and_pins_invalidate_it(self):
        self.prepare()
        (self.root / "src/runtime/engine.cpp").write_bytes(b"edit")
        self.prepare()
        self.generate.assert_called_once()
        for name in ("config/usa-driving.toml", "config/usa-selection.toml", "src/recompiler/emit.py"):
            (self.root / name).write_bytes(b"edit")
            self.prepare()
        self.pins["dream-recomp"] = "c"
        self.prepare()
        self.assertEqual(self.generate.call_count, 5)

    def test_invalid_or_missing_outputs_regenerate(self):
        self.prepare()
        for name in ("selection.json", "generated/guarded_kernels.inc", "generated/unit.cpp",
                     "generated/candidate.json", "generation.json"):
            path = self.build / name
            path.write_bytes(b"broken")
            self.prepare()
        (self.build / "generated/unit.cpp").unlink()
        self.prepare()
        self.assertEqual(self.generate.call_count, 7)

    def test_verified_cache_never_masks_damaged_files_or_a_changed_disc(self):
        self.image.write_bytes(b"disc")
        with patch.object(game.native_files, "prepare") as extract:
            self.prepare(self.image)
            self.prepare(self.image)
            extract.assert_called_once()
            self.file.write_bytes(b"oops")
            with self.assertRaisesRegex(ValueError, "changed native"):
                self.prepare(self.image)
            self.image.write_bytes(b"bad!")
            extract.side_effect = ValueError("wrong image")
            with self.assertRaisesRegex(ValueError, "wrong image"):
                self.prepare(self.image)
        self.generate.assert_called_once()

    def test_track_contents_are_part_of_gdi_identity(self):
        gdi = self.root / "game.gdi"
        track = self.root / "track 3.bin"
        gdi.write_text('1\n1 45000 4 2048 "track 3.bin" 0\n')
        track.write_bytes(bytes(2048))
        first = game.disc_hash(gdi)
        track.write_bytes(b"!" * 2048)
        self.assertNotEqual(first, game.disc_hash(gdi))

    def test_first_build_needs_disc(self):
        with patch.object(game.native_files, "FILES", self.root / "missing"):
            with self.assertRaisesRegex(ValueError, "DiscPath"):
                self.prepare()
        self.generate.assert_not_called()
