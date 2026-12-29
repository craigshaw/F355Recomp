"""Check quick slots across processes with isolated cards and scripted startup routes."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from check_files import PRIVATE, digest, load, require
from check_series import REVIEWED, ROW, controls, encode
from check_tracks import SLOTS
from run_series import EXE, GAME, stage


def plans():
    # Retire from round one, leaving Start Race highlighted for round two.
    menu = controls("round2save")[0]
    actions = {f: [button, 0, 0, 0, 0] for f, button, *rest in ROW.iter_unpack(menu[12:])
               if f < 4950 and not rest[0]}
    for frame in (4440, 4910, 5300):
        actions[frame] = [0, 1, 0, 0, 0]
    # The new process gets no Championship navigation inputs. From the
    # restored menu, start Suzuka Short, then pause and highlight Retire.
    taps = {430: 4, 1280: 8, 1440: 32}
    resume = {f: [button, 0, 0, 0, 0] for f, button in taps.items()}
    resume.update({f+8: [0]*5 for f in taps})
    for frame in (330, 1120, 1370, 1510, 1710):
        resume[frame] = [0, 1, 0, 0, 0]
    return encode(actions), encode(resume)


def check_stop(trace, cpu, frames):
    # The render thread polls asynchronously. The CPU must stop on the
    # requested scanout, even if the next display update runs much later.
    timing = (trace / "frame-timing.jsonl").read_text().splitlines()
    last, end = map(json.loads, timing[-2:])
    require(end == {"type": "end", "frames": frames} and last["frame"] == frames
            and cpu["scheduler"]["last_cycle"] == last["cycles"],
            "CPU did not stop on the requested scanout")


def play(home, key, plan, frames, action, *, damaged=False, changed=False):
    checks = home / "checks"
    if isinstance(plan, str):
        route = plan
    else:
        (checks / (key + ".bin")).write_bytes(plan)
        route = key
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    proc = subprocess.run([home / "F355.exe", "--check", key, route, str(frames), "quick", "wide", action],
                          cwd=home, startupinfo=startup, timeout=60 + frames / 30)
    trace = checks / ("run-" + key)
    lines = (trace / "quick-result.txt").read_text().splitlines()
    op, frame, pc, cycles, elapsed = lines[0].split()
    expected, due = action.split("@")
    require(op == ("load" if expected == "record" else expected) and int(frame) >= int(due),
            "Wrong quick action")
    cpu = load(trace / "static-report.json")
    require(cpu["complete"] and cpu["policy"] == "strict" and cpu["armed"] and cpu["native"] > 0
            and not (cpu["declined"] or cpu["stale"] or cpu["stop"]), "Incomplete strict execution")
    check_stop(trace, cpu, frames)
    if damaged:
        require(proc.returncode == 1 and "Damaged quick save" in lines[1], "Expected rejection of damaged slot")
        return
    require(proc.returncode == 0 and load(trace / "process-exit.json")["exit_code"] == 0, lines[1])
    for service in ("file", "save"):
        report = load(trace / (service + "-report.json"))
        require(report["mode"] == "native" and not report["host_calls"], "Unexpected host traffic")
    inputs = load(trace / "input-report.json")
    require(inputs["native_replies"] > 0 and not inputs["host_polls"], "Missing native controls")
    require(load(trace / "profile-result.json")["changed"] == changed, "Unexpected card change")
    return dict(pc=int(pc), cycles=int(cycles), frame=int(frame), ms=int(elapsed), native=cpu["native"])


def seed(home):
    checks = home / "checks"
    checks.mkdir()
    first, _ = plans()
    saved = play(home, "first", first, 5540, "save@5000")
    for frame in (4440, 4910):
        require(digest(checks / "run-first" / f"menu-{frame}.png") == REVIEWED["round2save"][frame],
                "Missed round two")
    return saved


def check_short(home, trace):
    archive = SLOTS["short"]
    name = f"CS.{78+archive:03}.cs_data_{archive}.bin"
    sector = next(row.split()[0] for row in (home / "game/F355.files").read_text().splitlines()
                  if row.split()[-1] == name)
    with (trace / "file-events.csv").open() as events:
        require(any(row.startswith("R,") and row.split(",")[2] == sector for row in events),
                "Restored game did not load Suzuka Short")


def verify(home):
    checks = home / "checks"
    saved = seed(home)
    _, second = plans()
    profile = checks / "saves/player-quick.sav"
    slot = checks / "saves/quick-quick.f355state"
    before = digest(profile), digest(slot)
    loaded = play(home, "second", second, 1760, "load@150")
    require((saved["pc"], saved["cycles"]) == (loaded["pc"], loaded["cycles"]), "Different CPU or clock")
    require(before == (digest(profile), digest(slot)), "Resume altered the profile or slot")
    check_short(home, checks / "run-second")
    # A failed load must never publish card changes or replace its slot.
    with slot.open("r+b") as out:
        out.seek(-1, 2)
        last = out.read(1)[0]
        out.seek(-1, 2)
        out.write(bytes([last ^ 1]))
    bad = digest(slot)
    play(home, "damaged", encode({230: [0]*5}), 300, "load@150", damaged=True)
    require((digest(profile), digest(slot)) == (before[0], bad), "Changed data after failed load")
    return dict(save=saved, resume=loaded, bytes=slot.stat().st_size, damaged_rejected=True)


def check_menu(trace, rows):
    # The highlighted text pulses. Check the scene, active menu task and
    # its cursor directly so an extra scanout during restore is harmless.
    for frame, row in rows:
        ram = (trace / f"menu-{frame}.ram.bin").read_bytes()
        def word(offset):
            return int.from_bytes(ram[offset:offset+4], "little")
        require(word(0x2bc1f0) == 10 and word(0x1bd038) == 0x0c03a120 and word(0x1bd05c) == row,
                f"Unexpected main menu selection at frame {frame}")


def verify_startup(home):
    checks = home / "checks"
    checks.mkdir()
    # A tap during the card read must leave only the original movie skip.
    play(home, "early", "skip@100", 1930, "save@1875")
    early = checks / "run-early"
    events = [json.loads(line) for line in (early / "menu-events.jsonl").read_text().splitlines()]
    require(not any(e["type"] == "skip" for e in events) and
            [(e["frame"], e["buttons"]) for e in events if e["type"] == "action"] == [(1800, 8), (1808, 0)],
            "Skipped before the driver loaded")

    # Press during the SEGA logo. Restore the new slot in another process
    # so a plan can exercise the menu after handoff.
    saved = play(home, "boot", "skip@600", 1220, "save@1160")
    boot = checks / "run-boot"
    events = [json.loads(line) for line in (boot / "menu-events.jsonl").read_text().splitlines()]
    require([e["frame"] for e in events if e["type"] == "skip"] == [600], "Missed the splash button press")
    first = load(boot / "input-report.json")["first_live_frame"]
    require(600 < first < 1160, "Unexpected startup handoff")
    actions = {f: [0, 2, 0, 0, 0] for f in (220, 320)}
    actions[250] = [32, 0, 0, 0, 0]
    actions[258] = [0]*5
    loaded = play(home, "navigate", encode(actions), 335, "load@100")
    require((saved["pc"], saved["cycles"]) == (loaded["pc"], loaded["cycles"]), "Different CPU or clock")
    check_menu(checks / "run-navigate", ((220, 0), (320, 1)))
    return dict(first_live_frame=first, save=saved, resume=loaded)


def verify_intro(home):
    checks = home / "checks"
    checks.mkdir()
    # Keep a slot just before the original stop. Exercise natural playback
    # and the game's own Start handler from the same movie state.
    saved = play(home, "watch", "intro@0", 5890, "save@5800")
    watch = checks / "run-watch"
    events = [json.loads(line) for line in (watch / "menu-events.jsonl").read_text().splitlines()]
    first = load(watch / "input-report.json")["first_live_frame"]
    require(1600 < first < 1800 and not any(e["type"] in ("action", "skip") for e in events),
            "Expected a live handoff without a movie skip")

    # Race shot, logos, track flyby, assist demonstration, closing title,
    # logos and back to the opening movie. The title mask assumes 4:3.
    scenes = {405: 5, 800: 2, 2000: 6, 3900: 7, 6100: 7, 6850: 8, 7270: 2, 8900: 4}
    actions = {f: [0, 3 if f == 6850 else 2, 0, 0, 0] for f in scenes}
    loop = play(home, "loop", encode(actions), 8940, "load@100")
    for frame, scene in scenes.items():
        with (checks / "run-loop" / f"menu-{frame}.ram.bin").open("rb") as ram:
            ram.seek(0x2bc1f0)
            require(ram.read(8) == scene.to_bytes(4, "little") * 2, f"Unexpected intro scene at {frame}")
            ram.seek(0x2a8aae)
            require(ram.read(1) == b"\0", f"Unexpected widescreen camera at {frame}")
    images = [json.loads(line) for line in (checks / "run-loop/menu-events.jsonl").read_text().splitlines()]
    require(any(e["type"] == "image" and e["ok"] and e["captured_frame"] == 6850
                and abs(3*e["width"] - 4*e["height"]) <= 4 for e in images), "Expected a 4:3 closing shot")

    actions = {f: [0, 2, 0, 0, 0] for f in (730, 890)}
    for frame, button in ((490, 8), (795, 32)):
        actions[frame] = [button, 0, 0, 0, 0]
        actions[frame+8] = [0]*5
    skipped = play(home, "exit", encode(actions), 910, "load@100")
    check_menu(checks / "run-exit", ((730, 0), (890, 1)))
    for restored in (loop, skipped):
        require((saved["pc"], saved["cycles"]) == (restored["pc"], restored["cycles"]),
                "Different movie CPU or clock")
    fast = play(home, "logos", "intro@600", 1220, "save@1160")
    require(600 < load(checks / "run-logos/input-report.json")["first_live_frame"] < 1160,
            "Intro preference prevented the logo shortcut")
    return dict(first_live_frame=first, save=saved, loop=loop, skipped=skipped, logos=fast)


def run(exe=EXE, package=GAME, startup=False, intro=False):
    with tempfile.TemporaryDirectory(prefix="quick-", dir=PRIVATE) as temp:
        home = Path(temp)
        stage(home, package, exe)
        try:
            if intro:
                return verify_intro(home)
            return verify_startup(home) if startup else verify(home)
        except Exception:
            failed = Path(tempfile.mkdtemp(prefix="failed-quick-", dir=PRIVATE))
            shutil.move(home / "checks", failed / "checks")
            print(f"Evidence saved in {failed}", file=sys.stderr)
            raise


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    route = parser.add_mutually_exclusive_group()
    route.add_argument("--startup", action="store_true", help="Check splash skip and main menu navigation")
    route.add_argument("--intro", action="store_true", help="Watch the opening and driving demos, then test Start")
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--exe", type=Path, default=EXE)
    source.add_argument("--install", type=Path, help="Use the executable and game files from this installation")
    args = parser.parse_args()
    exe = args.install / "F355.exe" if args.install else args.exe
    print(json.dumps(run(exe.resolve(strict=True), args.install or GAME, args.startup, args.intro), indent=2))
