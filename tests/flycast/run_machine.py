"""Exercise the production machine with one or both AV backends replaced."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def run(exe, game):
    game = game.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="machine-", dir=exe.parent) as temp:
        root = Path(temp)
        data = root / "data"
        data.mkdir()
        for name in ("MK-0100_vmu_save_A1.bin", "vmu_save_A2.bin", "console-flash.bin"):
            dst = "dc_nvmem.bin" if name == "console-flash.bin" else name
            shutil.copyfile(game / "system" / name, data / dst)
        env = {k: v for k, v in os.environ.items() if not k.startswith("F355_")}
        index = str(game / "F355.files")
        env.update(F355_RUN_DIR=temp, F355_RUNTIME_DIR=temp, F355_FILE_INDEX=index,
                   F355_RTC_SEED="0x905f0000", F355_FILE_MODE="native", F355_SAVE_MODE="native",
                   F355_INPUT_MODE="native", F355_STATIC_MODE="host", F355_STATIC_POLICY="strict",
                   F355_STATIC_START="0xac008300", F355_STATIC_FAST="on", F355_STATIC_DISPATCH="graph")
        subprocess.run([exe, index], cwd=root, env=env, check=True, timeout=30)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--all", action="store_true", help="Also run real graphics and real sound separately")
    parser.add_argument("--exe", type=Path, default=ROOT / "build/Game/Release/machine_test.exe")
    install = ROOT / "private/F355-Game"
    if not install.is_dir():
        install = ROOT / "private/F355"
    parser.add_argument("--game", type=Path, default=install / "game")
    args = parser.parse_args()
    tests = [args.exe]
    if args.all:
        tests.extend(args.exe.with_name(name + "_test.exe") for name in ("graphics", "sound"))
    for exe in tests:
        print(exe.stem, flush=True)
        run(exe.resolve(strict=True), args.game)
