"""Prove a new record crosses processes through a named native save profile."""
import argparse
import json
import struct
from pathlib import Path

from check_controller import audit as controller
from check_files import REFERENCE, load, require, rows, digest
from check_saves import audit, profile
from save_plans import HASHES


def clocks(trace):
    return {r["frame"]: r["cycles"] for r in rows(trace / "frame-timing.jsonl") if "cycles" in r}


def strict(trace, plan, frames):
    run, cpu = load(trace / "run.json"), load(trace / "static-report.json")
    end = list(rows(trace / "menu-events.jsonl"))[-1]
    require(run["menu_plan_sha256"] == HASHES[plan] and run["frame_limit"] == frames
            and load(trace / "process-exit.json")["exit_code"] == 0 and end["type"] == "end"
            and end["complete"] and end["frames"] in (frames, frames + 1), f"Incomplete run {trace}")
    require(cpu["mode"] == "host" and cpu["policy"] == "strict" and cpu["armed"]
            and cpu["start_pc"] == 0xac008300 and cpu["complete"] and cpu["native"] > 0
            and not (cpu["stop"] or cpu["declined"] or cpu["stale"]), "Strict execution failed")
    timing = clocks(trace)
    require(list(timing) == list(range(1, end["frames"] + 1)), "Truncated frame timing")
    # The UI thread may retire one extra scanout on exit. Check every input,
    # fingerprint only events through the requested guest clock.
    timing.pop(frames + 1, None)
    controls = controller(trace, timing)
    require(controls["polls"] == end["polls"], "Input audit truncated")
    return run, audit(trace), controls["event_sha256"]


def compare_menu(native, shadow, oracle):
    run, saves, inputs = strict(native, "menu-b", 4080)
    other, compared, events = strict(shadow, "menu-b", 4080)
    reference = load(oracle / "run.json")
    require(reference["cpu"].startswith("SH-4 interpreter") and reference["frame_limit"] == 4080
            and load(oracle / "process-exit.json")["exit_code"] == 0, "Missing interpreter reference")
    for key in ("initial_vmus", "rtc_seed", "flash_seed_sha256", "menu_plan_sha256"):
        require(run[key] == other[key] == reference[key], f"Mismatched menu input {key}")
    require(saves["mode"] == "native" and compared["mode"] == "shadow" and inputs == events
            and saves["blocks"] == [26, 0] and saves["event_sha256"] == compared["event_sha256"]
            and saves["final"] == compared["final"]
            == [digest(Path(reference["runtime"]) / "data" / n) for n in profile.NAMES],
            "Save Game disagrees with Flycast")
    require(clocks(native) == clocks(shadow) == clocks(oracle), "Save clocks differ")
    for frame in (2350, 3750):
        for suffix in ("cpu.json", "ram.bin"):
            name = f"menu-{frame}.{suffix}"
            require(digest(native / name) == digest(shadow / name) == digest(oracle / name), name)
    for frame in (2470, 2710, 2950, 3010, 3170, 3380, 3610, 3750, 4050):
        name = f"menu-{frame}.png"
        require(digest(native / name) == digest(shadow / name) == digest(oracle / name), name)
    return dict(native=native.name, shadow=shadow.name, interpreter_reference=oracle.name,
                matching_snapshots=2, matching_images=9, **saves)


def board(trace, frame):
    with (trace / f"menu-{frame}.ram.bin").open("rb") as stream:
        stream.seek(0x2c2650)
        return stream.read(16)


def check(control, progress, restart):
    base, clean, inputs = strict(control, "restart", 3850)
    race, saved, _ = strict(progress, "progress", 23800)
    boot, loaded, replayed = strict(restart, "restart", 3850)
    require(all(item["mode"] == "native" for item in (clean, saved, loaded)), "Expected native runs")
    # Keep the accepted race through the return to the main menu. The shorter
    # save plan changes capture flags and then takes the Save Game branch.
    def prefix(trace):
        return [{k: v for k, v in e.items() if k != "flags"} for e in rows(trace / "menu-events.jsonl")
                if e["type"] in ("action", "input") and e["frame"] <= 21908]
    require(prefix(progress) == prefix(REFERENCE)
            and list(clocks(progress).items())[:21908] == list(clocks(REFERENCE).items())[:21908],
            "Progress run diverged before Save Game")
    for key in ("executable_sha256", "disc_sha256", "flash_seed_sha256", "rtc_seed", "game_widescreen"):
        require(base[key] == race[key] == boot[key], f"Different environment {key}")
    require(base["initial_vmus"] == race["initial_vmus"] == load(REFERENCE / "run.json")["initial_vmus"]
            and inputs == replayed and list(clocks(control).items())[:3850] == list(clocks(restart).items())[:3850],
            "Control run differs")
    require(race["pid"] != boot["pid"] and race["runtime"] != boot["runtime"]
            and load(progress / "process-exit.json")["ended_utc"] < boot["launched_utc"]
            and race["profile_name"] == boot["profile_name"] and race["profile_name"], "No cold restart")
    published, opened = load(progress / "profile-result.json"), load(restart / "profile.json")
    require(load(progress / "profile.json")["revision"] is None and published["changed"]
            and published["revision"] == opened["revision"] == load(restart / "profile-result.json")["revision"]
            and published["revision"] == profile.digest(profile.encode(profile.cards(progress / "cards"))),
            "Profile did not survive restart")
    require(clean["initial"] == clean["final"] == saved["initial"]
            and saved["final"] == published["cards"] == loaded["initial"] == loaded["final"]
            and clean["blocks"] == loaded["blocks"] == [0, 0] and saved["blocks"] == [26, 0]
            and saved["initial"][1] == saved["final"][1], "Card contents differ")
    old = board(control, 3640)
    new = board(REFERENCE, 24600)
    require(old == board(control, 2350) and old[:8] == struct.pack("<HH4s", 182, 0, b"YOJ")
            and new == struct.pack("<HH4s", 168, 1045, b"AAA") + old[:8], "Unexpected reference record")
    # Visually checked 4:3 loading screens, before any driving.
    require(digest(control / "menu-3640.png") == "3f97703226ebd7a8c8cace922ad8da406c4e33a9b2b5b0998ed17fdfac830e53"
            and digest(restart / "menu-3640.png") == "9abebb6d33574844addb4a2eeea51e85e9f0b020376fa72d87cb8cf61260d1df",
            "Unexpected Motegi loading screen")
    for trace, frames in ((progress, (22100, 23470)), (restart, (2350, 3640))):
        for frame in frames:
            require(board(trace, frame) == new, f"Record absent at {trace.name} frame {frame}")
    for trace, record in ((control, old), (progress, new), (restart, new)):
        # Fixed physical location on the audited initialized A1 card.
        require(profile.cards(trace / "cards")[0][0x174f0:0x17500] == record, "Card record differs")
    before = load(progress / "profile.json")["files"][0]
    after = profile.inspect_card(profile.cards(restart / "cards")[0])
    require(all(before[key]["payload_sha256"] != after[key]["payload_sha256"] for key in before)
            and after == published["files"][0] == opened["files"][0], "Game payloads did not persist")
    return dict(control=control.name, progress=progress.name, restart=restart.name,
                matching_race_clocks=21908, matching_clocks=3850, shutdown_frames=len(clocks(restart))-3850,
                original="YOJ 3:02.000", reloaded="AAA 2:49.045", profile_sha256=published["revision"],
                game_instruction_interpreter_fallback=0, player=after["F355DATA.PLY"]["description"],
                saved=saved, loaded=loaded)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("control", "progress", "restart"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--menu", nargs=3, type=Path, metavar=("NATIVE", "SHADOW", "INTERPRETER"))
    args = parser.parse_args()
    result = check(args.control, args.progress, args.restart)
    if args.menu:
        result["menu"] = compare_menu(*args.menu)
    print(json.dumps(result, indent=2))
