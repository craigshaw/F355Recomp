"""Build the standalone Windows game or its backend-independent link test."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build/Game"
SOURCE = ROOT / "private/recomp/static-v1/saved-lap-v1/generated"
TESTS = ROOT / "tests/flycast"


def revision(name):
    path = ROOT / "third_party" / name

    def git(base, *args):
        return subprocess.check_output(
            ["git", "-c", f"safe.directory={base.as_posix()}", "-C", base, *args], text=True).strip()

    commit = git(path, "rev-parse", "HEAD")
    if (commit != git(ROOT, "rev-parse", f":third_party/{name}") or
            git(path, "status", "--porcelain", "--untracked-files=no")):
        raise RuntimeError(f"Expected the clean pinned {name} submodule")
    return commit


def toolchain():
    where = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    root = subprocess.check_output([where, "-latest", "-products", "*", "-requires",
                                    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                                    "-property", "installationPath"], text=True).strip()
    if not root:
        raise RuntimeError("Install Visual Studio C++ Build Tools with CMake")
    setup = Path(root) / "Common7/Tools/VsDevCmd.bat"
    env = subprocess.check_output(f'call "{setup}" -arch=x64 -host_arch=x64 >nul && set',
                                  shell=True, text=True)
    os.environ.update(line.split("=", 1) for line in env.splitlines() if "=" in line and not line.startswith("="))
    for key in ("CL", "_CL_", "LINK", "_LINK_"):
        os.environ.pop(key, None)
    tools = Path(root) / "Common7/IDE/CommonExtensions/Microsoft/CMake"
    return tools / "CMake/bin/cmake.exe", tools / "Ninja/ninja.exe"


def build(args):
    local = args.disc is not None or args.from_files
    directory = (args.build_dir or (ROOT / "build/DiscGame" if local or args.selection else BUILD)).resolve()
    pins = {"dream-recomp": revision("dream-recomp")}
    if not args.machine_only or not args.deps:
        pins["flycast"] = revision("flycast")
    deps = args.deps or ROOT / "third_party/flycast/core/deps"
    directory.mkdir(parents=True, exist_ok=True)
    py = [sys.executable, "-B"]
    generated = directory / "generated"
    if local:
        import prepare_game
        kernel = prepare_game.prepare(args.disc, directory, pins)
        if args.generate_only:
            print(f"Generated kernel {kernel}")
            return
    elif args.selection:
        subprocess.run([*py, ROOT / "src/recompiler/discovery/standalone.py",
                        "--selection", args.selection, "--output", generated], check=True)
        kernel = json.loads((generated / "candidate.json").read_text())["kernel_sha256"]
    else:
        fp = json.loads((ROOT / "private/recomp/live-v8-split/fp.json").read_text())
        if pins["dream-recomp"] != fp["upstream"]:
            raise RuntimeError("Generated FP code and dream-recomp revision differ")
        subprocess.run([*py, ROOT / "src/recompiler/discovery/native_graph.py", SOURCE, generated], check=True)
        kernel = hashlib.sha256((SOURCE / "kernel.inc").read_bytes()).hexdigest()
    cmake, ninja = toolchain()
    targets = ["machine_test"] if args.machine_only else ["media_test", "machine_test", "graphics_test", "sound_test", "F355"]
    configure = [cmake, "-S", ROOT, "-B", directory, "-G", "Ninja", "-DF355_GAME=ON",
                 "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_TRY_COMPILE_CONFIGURATION=Release",
                 "-DCMAKE_POLICY_VERSION_MINIMUM=3.5", f"-DCMAKE_MAKE_PROGRAM={ninja}",
                 f"-DF355_DEPS={deps.resolve(strict=True)}",
                 "-DF355_WITH_FLYCAST=" + ("OFF" if args.machine_only else "ON")]
    for name, command in [("configure", configure),
                          ("build", [cmake, "--build", directory, "--parallel", str(args.jobs),
                                     "--target", *targets])]:
        log = directory / (name + ".log")
        print(f"CMake {name} log at {log}", flush=True)
        with log.open("w") as output:
            result = subprocess.run(command, stdout=output, stderr=subprocess.STDOUT)
        if result.returncode:
            raise RuntimeError(f"{name} failed, see {log}")
    subprocess.run([*py, TESTS / "check_boundary.py", "--build", directory], check=True)
    # The Game target checks its own newly assembled installation.
    if not local:
        machine = [*py, TESTS / "run_machine.py", "--exe", directory / "Release/machine_test.exe"]
        if args.machine_only:
            subprocess.run(machine, check=True)
        elif (ROOT / "private/F355-Game/game/F355.files").is_file():
            subprocess.run([*machine, "--all"], check=True)
        else:
            print("No installed game data. Linked and audited all tests, skipped runtime checks.")
    exe = directory / "Release" / (targets[-1] + ".exe")
    sha = hashlib.sha256(exe.read_bytes()).hexdigest()
    (directory / (exe.stem + ".json")).write_text(json.dumps(
        dict(sha256=sha, revisions=pins, kernel=kernel),
        indent=2) + "\n")
    print(f"Built {exe} ({sha[:8]})")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path)
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--disc", type=Path, help="Verify and build from a USA CHD or GDI")
    source.add_argument("--from-files", action="store_true", help="Reuse the verified USA extraction")
    source.add_argument("--selection", type=Path, help="Generate directly from the USA instruction selection")
    parser.add_argument("--generate-only", action="store_true", help="Stop before compiling the game")
    parser.add_argument("--jobs", type=int, default=5)
    parser.add_argument("--machine-only", action="store_true")
    parser.add_argument("--deps", type=Path, help="Directory of upstream libraries in core/deps layout")
    args = parser.parse_args()
    if args.generate_only and not (args.disc or args.from_files):
        parser.error("--generate-only requires --disc or --from-files")
    try:
        build(args)
    except (ValueError, OSError, RuntimeError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Build failed: {exc}\n")
