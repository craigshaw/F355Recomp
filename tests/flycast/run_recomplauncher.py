"""Exercise the actual Windows Easy Setup pipe in a disposable release extraction."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/flycast"))
import save_profile


def verify(archive, disc, temp, startup):
    package = temp / "F355 Recomp"
    with zipfile.ZipFile(archive) as z:
        files = {"F355.exe", "recomplauncher.json", "setup/F355.files", "msvcp140.dll",
                 "vcomp140.dll", "vcruntime140.dll", "vcruntime140_1.dll",
                 "LICENSE.txt", "README.txt", "THIRD-PARTY-NOTICES.txt"}
        assert sorted(i.filename for i in z.infolist() if not i.is_dir()) == sorted(
            "F355 Recomp/" + name for name in files)
        z.extractall(temp)
    manifest = (package / "recomplauncher.json").read_bytes()
    assert manifest == (ROOT / "recomplauncher.json").read_bytes()
    setup = json.loads(manifest)["prepare"]
    exe = package / setup["program"][0]
    data = temp / "Test = 1 車" / "recompdata"
    data.mkdir(parents=True)
    settings = data / "settings.ini"
    settings.write_bytes(b"[F355]\nVolume=43\n")
    saves = data / "saves"
    saves.mkdir()
    previous = saves / "player-test.sav"
    previous.write_bytes(b"untouched")

    def run(source=None, error=None, home=data):
        args = [a.replace("{input:game}", str(source)) for a in setup["args"]
                if source or "{input:game}" not in a]
        env = dict(os.environ, RECOMPLAUNCHER="1", RECOMPLAUNCHER_DATA=str(home))
        result = subprocess.run([exe, *args], cwd=package, capture_output=True,
                                env=env, timeout=60, encoding="utf-8")
        if error:
            assert result.returncode == 1 and error in result.stdout, result
            assert ("wrong-input game " in result.stdout) == error.startswith("wrong-input"), result
        else:
            assert result.returncode == 0 and "progress 1 " in result.stdout, result
            for item in setup["done"]:
                assert Path(item.replace("{data}", str(data))).is_file()
        assert previous.read_bytes() == b"untouched"
        assert settings.read_bytes() == b"[F355]\nVolume=43\n"
        assert not list(data.glob("game-import-*"))
        assert not any((package / p).exists() for p in ["cache", "game", "settings.ini", "saves"])
        print(result.stdout.strip().splitlines()[-1], flush=True)

    game = data / "game"
    run(error="RECOMPLAUNCHER_DATA", home="relative")
    run(error="F355 setup failed", home=settings)
    run(error="Choose your USA disc")
    with (data / "cache/session.lock").open("rb"):
        run(disc, "already running")
    bad = temp / "Bad image 車.chd"
    bad.write_bytes(b"invalid")
    run(bad, "wrong-input game")
    gdi = temp / "Missing.gdi"
    gdi.write_bytes(b"1\n1 45000 4 2352 missing.bin 0")
    run(gdi, "wrong-input game Missing")
    assert not game.exists()
    run(disc)
    program = game / "1ST_READ.BIN"
    good = hashlib.sha256(program.read_bytes()).digest()
    before = program.stat().st_mtime_ns
    run()
    run(bad, "wrong-input game")
    run(disc)
    assert program.stat().st_mtime_ns == before
    program.write_bytes(b"damaged")
    run(error="Choose your USA disc")
    run(bad, "wrong-input game")
    assert program.read_bytes() == b"damaged"
    run(disc)
    assert hashlib.sha256(program.read_bytes()).digest() == good
    run()
    if startup:
        # Run the native smoke test on a disposable copy with the actual
        # RecompLauncher folder name and no existing drivers.
        managed = package / "recompdata"
        managed.mkdir()
        game.rename(managed / "game")
        (managed / "settings.ini").write_bytes(settings.read_bytes())
        subprocess.run([startup, exe, "managed"], check=True, timeout=55)
        assert (managed / "saves/player-default.sav").stat().st_size == 262184
        assert len(list((managed / "screenshots").glob("*.png"))) == 1
        assert not any((package / p).exists() for p in ["cache", "game", "settings.ini", "saves", "screenshots"])
        report = json.loads((managed / "cache/last/static-report.json").read_text())
        assert report["native"] and report["complete"] and report["policy"] == "strict"
        assert not (report["stale"] or report["declined"] or report.get("stop"))
        print("Managed play, F9, in-game settings and clean exit passed", flush=True)

        # An explicit target still wins, even when the neighbouring import is good.
        run(error="Choose your USA disc")
        native = {k: v for k, v in os.environ.items() if not k.startswith("RECOMPLAUNCHER")}
        result = subprocess.run([exe, "--prepare"], cwd=package, env=native, capture_output=True,
                                timeout=20)
        assert result.returncode == 1 and b"requires RECOMPLAUNCHER_DATA" in result.stdout

        # Distinguish the selected driver's cards from a fresh default profile.
        a, b = save_profile.decode((managed / "saves/player-default.sav").read_bytes())
        pit = subprocess.run([startup.with_name("profile_test.exe"), "prepare"], input=a,
                             capture_output=True, check=True, timeout=10).stdout
        assert pit != a
        profile = managed / "saves/player-pit.sav"
        profile.write_bytes(save_profile.encode([pit, b]))
        ini = managed / "settings.ini"
        prefs = ini.read_bytes().replace(b"Profile=default", b"Profile=pit")
        assert b"Profile=pit" in prefs and b"SkipLauncher=1" in prefs
        ini.write_bytes(prefs)
        report_path = managed / "cache/last/static-report.json"
        report_path.unlink()
        subprocess.run([startup, exe, "shared"], check=True, timeout=45)
        report = json.loads(report_path.read_text())
        assert report["complete"] and report["native"] and report["policy"] == "strict"
        assert not (report["stale"] or report["declined"] or report.get("stop"))
        assert ini.read_bytes() == prefs and profile.read_bytes() == save_profile.encode([pit, b])
        for name, card in zip(save_profile.NAMES, [pit, b]):
            assert (managed / "cache/last/cards" / name).read_bytes() == card
        assert not any((package / p).exists() for p in ["cache", "game", "settings.ini", "saves", "screenshots"])
        print("Direct EXE loaded the shared driver and settings without launcher variables", flush=True)

        # Even the genuine index alone must not redirect standalone play.
        (managed / "game").rename(package / "game")
        (managed / "game").mkdir()
        (managed / "game/F355.files").write_bytes((package / "game/F355.files").read_bytes())
        (package / "settings.ini").write_bytes(b"[F355]\nSkipLauncher=1\n")
        subprocess.run([startup, exe, "skip"], check=True, timeout=75)
        assert (package / "saves/player-default.sav").stat().st_size == 262184
        assert ini.read_bytes() == prefs and profile.read_bytes() == save_profile.encode([pit, b])
        print("An incomplete shared import left standalone play beside the EXE")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--startup", type=Path, help="Path to the standalone_start test executable")
    parser.add_argument("--disc", type=Path, default=ROOT / "chd/F355 Challenge - Passione Rossa (USA).chd")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="rl-setup-", dir=ROOT / "private") as home:
        verify(args.archive, args.disc.resolve(strict=True), Path(home), args.startup)
