"""Check the retained Suzuka Short finish against the original standalone stop."""
import argparse
import hashlib
import json
from pathlib import Path

from check_files import digest, load, require, rows
from check_save_progress import clocks
from check_saves import FINISH_SOURCES, TRACK_SOURCE
from check_tracks import audit
from suzuka_plan import CAPTURES, INPUT_HASH, STATES, WORK, markers

# Reviewed 16:9 frames on the reference renderer.
CREDITS = "50298c6599529c2652ccc7b2a7b5727116389eece1541e4098aec00eb99110cf"
SAVE_PROMPT = "e16437b9b369d02e64d0cdaf9005d53335124a0837bac6b6aeec2d4790a4cfe1"


def reproduce(before, data):
    report = load(WORK / "live/report.json")
    old = load(before / "run.json")
    cpu = load(before / "static-report.json")
    end = list(rows(before / "menu-events.jsonl"))[-1]
    require(report["executable_sha256"] == old["executable_sha256"] and
            report["kernel_sha256"] == old["static_source_sha256"] == TRACK_SOURCE and
            report["wide"] and old["game_widescreen"] and report["input_plan_sha256"] == INPUT_HASH and
            old["menu_plan_sha256"] == hashlib.sha256(markers(data)).hexdigest() and
            report["initial_cards"] == [v["sha256"] for v in old["initial_vmus"]], "Wrong stop replay")
    require(end["type"] == "end" and not end["complete"] and
            end["frames"] == report["metrics.json"]["frames"] == 15689 and
            end["polls"] == report["input-report.json"]["polls"], "Different stop timing")
    # The bounded test and unbounded player have different instruction budgets.
    live = report["execution"]
    require(cpu == dict(live, instruction_limit=cpu["instruction_limit"]) and
            cpu["stop"]["reason"] == "untranslated_pc" and cpu["stop"]["pc"] == 0x0c05c8e0,
            "Original CPU stop was not reproduced")
    return old, end["frames"]


def check(before, trace):
    data = (WORK / "live/input-plan.bin").read_bytes()
    old, stop = reproduce(before, data)
    run = load(trace / "run.json")
    for key in ("initial_vmus", "rtc_seed", "flash_seed_sha256", "game_widescreen", "file_index_sha256"):
        require(old[key] == run[key], f"Different {key}")
    route = {21920: "ending", 18920: "advance"}.get(run["frame_limit"])
    require(run["static_source_sha256"] in FINISH_SOURCES and route, "Unexpected finish test")
    result = audit("short", trace, run, markers(data, route), list(CAPTURES[route]), STATES)
    require(result["captures"]["menu-15880.png"] == CREDITS, "Missing post-finish credits")
    prompt = CAPTURES[route][-1]
    require(result["captures"][f"menu-{prompt}.png"] == SAVE_PROMPT, "Missing save prompt")
    prior, timing = clocks(before), clocks(trace)
    require(len(prior) == stop and all(prior.get(f) == timing[f] for f in range(1, stop+1)),
            "Different frame clocks before the original stop")
    for name in ("file-events.csv", "input-events.csv", "save-events.csv"):
        prefix = (before / name).read_bytes()
        with (trace / name).open("rb") as stream:
            require(prefix and stream.read(len(prefix)) == prefix, f"Different {name} before the stop")
    for name, value in result["captures"].items():
        frame = int(name.split("-")[1].split(".")[0])
        if frame < stop:
            require(digest(before / name) == value, f"Different capture at {name}")
    return dict(result, original_stop_frame=stop, route=route)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("trace", type=Path)
    args = parser.parse_args()
    print(json.dumps(check(args.before, args.trace), indent=2))
