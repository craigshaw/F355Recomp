"""Run one isolated Championship, Single Play, Options or Driving Data check against the standalone build."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from championship_edges import SETTINGS_WRITES
from check_files import INDEX_HASH, PRIVATE, ROOT, digest, load, require
from check_series import (FRAMES, RESTORE_FRAMES, check, check_restore, controls,
                          frame_limit, restore_controls)

GAME = PRIVATE / "F355-Game"
if not GAME.is_dir():
    GAME = PRIVATE / "F355"
EXE = ROOT / "build/Game/Release/F355.exe"

REFERENCE = PRIVATE / "traces/20261224T091936070Z-baseline-series-testrun"


def stage(home, package, exe, *, copy=False):
    # Link immutable inputs only. The host writes to a fresh cache and checks
    # directory. No player settings, saves, recordings or working cards.
    index = package / "game/F355.files"
    require(digest(index) == INDEX_HASH, "Expected the installed USA game index")
    files = ["msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll", "vcomp140.dll",
             "game/F355.files", "game/system/console-flash.bin",
             "game/system/MK-0100_vmu_save_A1.bin", "game/system/vmu_save_A2.bin"]
    files.extend("game/" + row.split()[-1] for row in index.read_text().splitlines()[1:])
    (home / "game/system").mkdir(parents=True)
    for name in [*files, "F355.exe"]:
        source = exe if name == "F355.exe" else package / name
        if copy:
            shutil.copyfile(source, home / name)
            continue
        try:
            os.link(source, home / name)
        except OSError:
            shutil.copyfile(source, home / name)


def run(name, full, install=None):
    limit = frame_limit(name, quick=not full)
    plan, _, _ = controls(name, quick=not full)
    aspect = "original" if name == "testrun" else "wide"
    oracle = REFERENCE if full and name == "testrun" else None
    if oracle:
        require(oracle.is_dir(), f"Missing Test Run reference at {oracle}")
    restore = full and name == "setup"
    total = limit + (RESTORE_FRAMES if restore else 0)
    print(f"{name} / {'full' if full else 'quick'} / {total:,} frames (~{total/60:.0f}s)", flush=True)
    with tempfile.TemporaryDirectory(prefix="series-", dir=PRIVATE) as temp:
        home = Path(temp)
        stage(home, install or GAME, install / "F355.exe" if install else EXE)
        checks = home / "checks"
        checks.mkdir()
        (checks / "route.bin").write_bytes(plan)
        trace = checks / "run-case"
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
        try:
            profile = "setup" if name in SETTINGS_WRITES else "-"
            mode = "--check-reference" if oracle else "--check"
            subprocess.run([home / "F355.exe", mode, "case", "route", str(limit), profile, aspect],
                           cwd=home, startupinfo=startup, timeout=60 + limit / 30, check=True)
            result = check(name, trace, oracle, quick=not full)
            require(result["widescreen"] == (aspect == "wide"), "Unexpected game aspect")
            result["wall_seconds"] = load(trace / "metrics.json")["wall_seconds"]
            if restore:
                (checks / "restore.bin").write_bytes(restore_controls())
                subprocess.run([home / "F355.exe", "--check", "restore", "restore",
                                str(RESTORE_FRAMES), profile, aspect], cwd=home, startupinfo=startup,
                               timeout=60 + RESTORE_FRAMES / 30, check=True)
                restart = checks / "run-restore"
                result["restart"] = check_restore(trace, restart)
                result["wall_seconds"] += load(restart / "metrics.json")["wall_seconds"]
            result["scope"] = "full" if full else "quick"
            return result
        except Exception:
            # Keep the failed run for diagnosis, without the game installation.
            failed = Path(tempfile.mkdtemp(prefix=f"failed-{name}-", dir=PRIVATE))
            checks.rename(failed / "checks")
            print(f"Check failed. Evidence saved in {failed}", file=sys.stderr)
            raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", choices=FRAMES, nargs="?", default="grid")
    parser.add_argument("--full", action="store_true", help="Run the original route with all checkpoints")
    parser.add_argument("--install", type=Path, help="Test a packaged game with its own executable")
    parser.add_argument("--list", action="store_true", help="Show estimated seconds at 60 Hz without running")
    args = parser.parse_args()
    if args.list:
        print("case            quick     full")
        for name, frames in FRAMES.items():
            total = frames + (RESTORE_FRAMES if name == "setup" else 0)
            print(f"{name:14} {frame_limit(name, quick=True)/60:6.1f}s {total/60:7.1f}s")
        return
    if sys.platform != "win32":
        parser.error("The standalone executable requires Windows")
    print(json.dumps(run(args.case, args.full, args.install), indent=2))


if __name__ == "__main__":
    main()
