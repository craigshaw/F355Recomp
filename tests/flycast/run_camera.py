"""Compare Motegi driving views or check a 32:9 Arcade or Single Play finish."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

from run_series import EXE, GAME, PRIVATE, stage
from check_series import controls
from hybrid_check import (CAR, PHYSICS, PHYSICS_STRIDE, STRIDE, driving_check, load, projection,
                          require, rows, u32)

BASE = PRIVATE / "recomp/static-v1"
PLAN = BASE / "race-cycle/sdl-startup-correctness-20261011/input-plan.bin"
VIEWS = {"original": 960, "wide": 1280, "superwide": 2560}
DRIVING = (3960, 4460, 4900, 5400, 5600, 5700, 5800, 6000, 6700, 7300, 8000)
REAR = (4460, 5400, 5600)
SIDE = (4460, 5400, 5600, 5700)
FINISH = (14500, 14586, 15150, 15190, 15500, 17700, 18500)
SINGLE_FINISH = (14800, 14836, 14840, 14850, 14890, 14950, 15100, 15400, 15700,
                 16000, 16300, 16600, 16900, 17500)
LIMIT = 8010


def plan(look=None, single=False):
    # Preserve every control transition. New checkpoints repeat held input.
    if single:
        data = controls("race")[0]
    else:
        data = PLAN.read_bytes()
        require(hashlib.sha256(data).hexdigest() == "b7d1c263b705ccf11695b194b6542a9351975080ad8bd92e7ef78f1714e8a2f0",
                "Expected the retained 25,310-frame Motegi plan")
    entry = struct.Struct("<IIIiII")
    actions = {a[0]: list(a) for a in entry.iter_unpack(data[12:])}
    for action in actions.values():
        action[2] = 0
    captures = SINGLE_FINISH if single else (3000, *DRIVING, *FINISH)
    transitions = (4400, 4728, 5300, 5594, 5730) if look == "side" else ()
    for frame in (*captures, *transitions):
        if frame not in actions:
            actions[frame] = actions[max(f for f in actions if f < frame)].copy()
            actions[frame][0] = frame
        actions[frame][2] = 3 if frame in captures else 0  # paired image and memory
    if look == "side":
        # Capture both holds, a direct reversal in flight, then centre.
        for frame, action in actions.items():
            if 2960 <= frame < 3008 or 4400 <= frame < 4728 or 5594 <= frame < 5730:
                action[1] |= 0x2000
            elif 5300 <= frame < 5594:
                action[1] |= 0x4000
    elif look == "rear":
        # Hold in a menu, then twice during the race, including across
        # steering and pedal changes. Release before 4900 and 5700.
        for frame, action in actions.items():
            if 2960 <= frame < 3008 or 4400 <= frame < 4728 or 5300 <= frame < 5650:
                action[1] |= 0x8000
    return data[:8] + struct.pack("<I", len(actions)) + b"".join(entry.pack(*actions[f]) for f in sorted(actions))


def check_trace(trace, view, limit, height=720, fit=False, look=None, single=False):
    config = load(trace / "run.json")
    report = load(trace / "static-report.json")
    require(config["camera_check"] and config["superwide_probe"] == (view == "superwide")
            and config["game_widescreen"] == (view != "original") and not config["profile_name"]
            and config["menu_plan_sha256"] == hashlib.sha256(plan(look, single)).hexdigest()
            and config.get("camera_check_height", 720) == height
            and config.get("camera_check_fit", False) == fit
            and config["frame_limit"] == limit, f"Wrong camera run for {view}")
    require(report["policy"] == "strict" and report["complete"] and report["native"] > 0
            and report["call_sites_scope"] == "guarded_path" and report["call_sites"] and report["return_sites"]
            and not (report["stop"] or report["declined"] or report["stale"])
            and load(trace / "process-exit.json")["exit_code"] == 0, f"Incomplete execution for {view}")
    events = list(rows(trace / "menu-events.jsonl"))
    images = {e["requested_frame"]: e for e in events if e["type"] == "image"}
    if fit:
        log = (trace / "flycast.log").read_text(errors="replace")
        clients = set(re.findall(r"Swapchain resized: (\d+) x (\d+)", log))
        require(len(clients) == 1, f"Expected a stable fullscreen client, saw {clients}")
        w, h = map(int, clients.pop())
        fitted = min(height, w * 9 // 32, h)
    finish = SINGLE_FINISH if single else FINISH
    menu_start = 16000 if single else 18500
    for frame in (finish if single else (3000, *DRIVING, *finish)):
        if frame > limit:
            continue
        width = 960 if frame == 3000 or frame >= menu_start else VIEWS[view]
        # Native render-scale checks read back the actual DX11 target.
        expected_width = {720: width, 960: 1280 if width == 960 else 3414,
                          1440: 1920 if width == 960 else 5120}[height]
        expected_height = height
        if fit and width == 2560:
            expected_height = fitted
            expected_width = 2 * ((32 * fitted + 9) // 18)
        event = images[frame]
        with (trace / f"menu-{frame}.png").open("rb") as png:
            size = struct.unpack_from(">II", png.read(24), 16)
        require(event["ok"] and event["captured_frame"] == frame and size == (expected_width, expected_height)
                and size == (event["width"], event["height"]),
                f"Wrong capture at {frame} for {view}")
        data = (trace / f"menu-{frame}.ram.bin").read_bytes()
        ratio = 0x40638e39 if width == 2560 else 0x3fe38e39
        require(all(u32(data, off) == ratio for off in (0x46f9c, 0x47084, 0x47140, 0x4a814))
                and u32(data, 0x4a818) == 0x3faaaaab, f"Camera and visibility literals at {frame} for {view}")
        if frame in finish:
            expected = {960: 1.217656, 1280: 1.623541, 2560: 3.247082}[width]
            require(abs(projection(data)[2] - expected) < 0.00001 and data[0x2a8aae] == (width != 960),
                    f"Camera did not switch at {frame}")
    clocks, changes = [], []
    for row in rows(trace / "frame-timing.jsonl"):
        if "cycles" in row:
            clocks.append((row["frame"], row["cycles"]))
        elif row.get("type") == "view":
            changes.append((row["frame"], row["view"]))
    if limit >= menu_start:
        # Check every handoff, including the scanouts between GOAL captures.
        require([v for _, v in changes] == [2, 0] and changes[0][0] <= finish[0]
                and max(f for f in finish if f < menu_start) < changes[1][0] <= menu_start,
                f"Expected uninterrupted 32:9 until leaving the track, saw {changes}")
    require([f for f, _ in clocks] == list(range(1, limit + 1)), "Incomplete scanout timing")
    markers = [{k: v for k, v in e.items() if k != "pc"} for e in events if e["type"] in ("action", "input")]
    return config["executable_sha256"], report["native"], clocks, markers


def compare_look(checks, view, limit, look):
    turned = SIDE if look == "side" else REAR
    angles = {}
    front, glance = checks / "front", checks / view
    baseline = check_trace(front, view, limit)
    exe, native, clocks, _ = check_trace(glance, view, limit, look=look)
    require(baseline[0] == exe and baseline[2] == clocks, "Different executable or scanout timing")

    def replies(trace):
        # Scene complexity changes the CPU work between scanouts. Compare
        # the poll numbers and all request/reply words, omitting the cycles.
        packets = []
        with (trace / "input-events.csv").open("rb") as stream:
            for line in stream:
                if line.startswith(b"C,"):
                    _, poll, _, words = line.split(b",", 3)
                    packets.append((poll, words))
        return packets

    packets = replies(front)
    require(packets and replies(glance) == packets, "Looking around changed a Maple reply")
    end = PHYSICS + 8 * PHYSICS_STRIDE
    matrix = 0x2a8da4

    def turn_angle(a, b):
        # Measure the signed turn in the original camera's frame.
        right = struct.unpack_from("<3f", a, matrix)

        def dot(axis):
            row = struct.unpack_from("<3f", b, matrix + axis*16)
            return sum(i*j for i, j in zip(right, row))

        return math.degrees(math.atan2(dot(2), dot(0)))

    for frame in (3000, *DRIVING):
        if frame > limit:
            continue
        png = f"menu-{frame}.png"
        if frame < turned[0] or frame in turned:
            different = (front / png).read_bytes() != (glance / png).read_bytes()
            require(different == (frame in turned), f"Unexpected image at {frame}")
        if frame not in DRIVING:
            continue
        ram = f"menu-{frame}.ram.bin"
        a, b = (front / ram).read_bytes(), (glance / ram).read_bytes()
        require(a[CAR:CAR+STRIDE] == b[CAR:CAR+STRIDE] and a[PHYSICS:end] == b[PHYSICS:end],
                f"Player or physics changed at {frame}")
        for i in range(8):
            car = CAR + i * STRIDE
            require(a[car+0x10:car+0x1c] == b[car+0x10:car+0x1c]
                    and a[car+0x80:car+0xb0] == b[car+0x80:car+0xb0], f"Car {i} moved at {frame}")
        require(projection(a) == projection(b), f"Camera projection changed at {frame}")
        if frame in turned and look == "side":
            angle = turn_angle(a, b)
            angles[frame] = round(angle, 2)
            left = {"original": 60, "wide": 63, "superwide": 68}[view]
            right_limit = 52 if view == "superwide" else 72
            if frame == 5600:
                require(-right_limit + 1 < angle < -1, f"No smooth reversal at {frame}: {angle}")
            else:
                expected = -right_limit if frame == 5400 else left
                require(abs(angle - expected) < 1, f"Wrong side camera at {frame}: {angle}")
        elif frame in turned:
            # A half turn reverses right and depth, retaining the cockpit pitch.
            for axis, sign in enumerate((-1, 1, -1)):
                x, y = [struct.unpack_from("<3f", data, matrix + axis*16) for data in (a, b)]
                require(sign * sum(i*j for i, j in zip(x, y)) > .99, f"Wrong main camera at {frame}")
        else:
            # Sky and car shading can differ after a change of viewpoint.
            # Check the actual restored camera, including the eye position.
            require(a[matrix:matrix+64] == b[matrix:matrix+64], f"Camera failed to restore at {frame}")
    result = dict(executable=exe, native=native, frames=len(clocks), maple_replies=len(packets))
    result[look] = turned
    if angles:
        result["angles"] = angles
    return result


def compare(root):
    runs = {view: check_trace(root / view, view, LIMIT) for view in VIEWS}
    exe, _, clocks, inputs = runs["original"]
    for name, (binary, _, timing, markers) in runs.items():
        require(binary == exe and timing == clocks and markers == inputs, f"Unmatched replay for {name}")
        require((root / name / "menu-3000.png").read_bytes() == (root / "original/menu-3000.png").read_bytes(),
                f"Menu changed in {name}")
    results = []
    for frame in DRIVING:
        a, b, c = [(root / name / f"menu-{frame}.ram.bin").read_bytes() for name in VIEWS]
        results.append({"wide": driving_check(a, b, frame), "superwide": driving_check(a, c, frame, 8/3)})
    return dict(executable=exe, native={name: r[1] for name, r in runs.items()},
                matching_clocks=len(clocks), matching_inputs=len(inputs), samples=results)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--finish", nargs="?", choices=("arcade", "single"), const="arcade",
                      help="Check 32:9 through the finish and return to menus (default: Arcade)")
    mode.add_argument("--height", type=int, choices=(960, 1440), help="Check the live 32:9 render scale through frame 5800")
    mode.add_argument("--look-behind", choices=VIEWS, help="Compare held and released rear view against normal driving")
    mode.add_argument("--look-side", choices=VIEWS, help="Check side holds, reversal and return against normal driving")
    parser.add_argument("--fit", action="store_true", help="Fit the selected maximum height to the fullscreen client")
    args = parser.parse_args()
    if args.fit and not args.height:
        parser.error("--fit requires --height")
    camera = args.look_side or args.look_behind
    look = "side" if args.look_side else "rear" if args.look_behind else None
    views = (camera,) if camera else ("superwide",) if args.finish or args.height else tuple(VIEWS)
    single = args.finish == "single"
    finish = SINGLE_FINISH if single else FINISH
    limit = finish[-1] + 10 if args.finish else 5810 if args.height or camera else LIMIT
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    with tempfile.TemporaryDirectory(dir=PRIVATE, prefix="camera-") as temp:
        home = Path(temp)
        stage(home, GAME, EXE, copy=True)
        checks = home / "checks"
        checks.mkdir()
        runs = [(view, view) for view in views]
        if camera:
            runs.insert(0, ("front", camera))
        for name, view in runs:
            print(f"Checking {name} through frame {limit}", flush=True)
            (checks / "motegi.bin").write_bytes(plan(look if name == camera else None, single))
            command = [home / "F355.exe", "--check-camera", name, "motegi", str(limit), "-", view]
            if args.height:
                command.append(("fit" if args.fit else "") + str(args.height))
            subprocess.run(command, cwd=home, startupinfo=startup, check=True, timeout=60 + limit / 24)
            (checks / ("run-" + name)).rename(checks / name)
        if camera:
            result = compare_look(checks, camera, limit, look)
        elif args.height:
            trace = checks / "superwide"
            exe, native, clocks, _ = check_trace(trace, "superwide", limit, args.height, args.fit)
            image = next(e for e in rows(trace / "menu-events.jsonl")
                         if e["type"] == "image" and e["requested_frame"] == DRIVING[0])
            result = dict(executable=exe, native=native, frames=len(clocks), height=args.height,
                          fit=args.fit, driving_size=[image["width"], image["height"]])
        elif args.finish:
            exe, native, clocks, _ = check_trace(checks / "superwide", "superwide", limit, single=single)
            result = dict(executable=exe, native=native, frames=len(clocks), route=args.finish, captures=finish,
                          transitions=[r for r in rows(checks / "superwide/frame-timing.jsonl")
                                       if r.get("type") == "view"])
        else:
            result = compare(checks)
        out = Path(tempfile.mkdtemp(dir=BASE, prefix="motegi-camera-"))
        for view in views:
            (out / view).mkdir()
            for frame in (finish if args.finish else DRIVING):
                if frame > limit:
                    continue
                shutil.copyfile(checks / view / f"menu-{frame}.png", out / view / f"menu-{frame}.png")
        (out / "comparison.json").write_text(json.dumps(result, indent=2) + "\n")
        print(out)


if __name__ == "__main__":
    main()
