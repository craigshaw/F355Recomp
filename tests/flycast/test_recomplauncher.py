"""Public checks for the Windows package contract. No disc required."""
import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]


class RecompLauncherTests(unittest.TestCase):
    def test_setup_and_play(self):
        manifest = json.loads((ROOT / "recomplauncher.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["format"], 1)
        self.assertEqual(manifest["repo"], "craigshaw/F355Recomp")
        disc, = manifest["inputs"]
        self.assertEqual((disc["id"], disc["role"]), ("game", "game"))
        self.assertEqual(set(disc["formats"][0]["extensions"]), {"chd", "gdi", "cue", "cdi", "iso"})
        for sheet in ("gdi", "cue"):
            self.assertIn("." + sheet, disc["label"].lower())
        prepare = manifest["prepare"]
        self.assertEqual(prepare["program"], ["F355.exe"])
        self.assertEqual(prepare["args"], ["--prepare", "--disc={input:game}"])
        self.assertTrue(prepare["keeps_copy"])
        self.assertEqual(manifest["folders"]["game"], [{"path": "{data}/game"}])
        self.assertIn("{data}/game/F355.files", prepare["done"])
        self.assertEqual(manifest["start"], {"program": ["F355.exe"], "opens": "game"})
        self.assertEqual(manifest["saves"], ["{data}/saves/player-*.sav"])

    def test_shared_ini(self):
        manifest = json.loads((ROOT / "recomplauncher.json").read_text(encoding="utf-8"))
        config, = manifest["config"]
        self.assertEqual(config["format"], "ini")
        self.assertEqual(config["file"], [{"path": "{data}/settings.ini"}])
        self.assertEqual(config["ensure"], {"F355/SkipLauncher": "1"})
        expected = {"Fullscreen": 0, "Widescreen": 1, "RenderScale": 1, "FitSuperwide": 0,
                    "VSync": 1, "ShowFPS": 0, "Volume": 100, "PlayIntro": 0, "SkipLauncher": 1}
        for setting in manifest["settings"]:
            (key, value), = setting["defaults"].items()
            self.assertTrue(key.startswith("F355/"))
            name = key.split("/")[1]
            self.assertEqual(value, str(expected.pop(name)))
            if name == "Volume":
                slider = setting["slider"]
                self.assertEqual((slider["key"], slider["min"], slider["max"]), (key, 0, 100))
                continue
            values = {"Widescreen": range(3), "RenderScale": range(1, 5)}.get(name, range(2))
            self.assertEqual([item["set"] for item in setting["choices"]], [{key: str(v)} for v in values])
            if name == "FitSuperwide":
                self.assertEqual(setting["when"], {"F355/Widescreen": "2"})
        self.assertFalse(expected)
