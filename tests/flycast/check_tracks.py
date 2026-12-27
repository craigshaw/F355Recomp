"""Verify one strict Arcade course start or extended scripted drive."""
import argparse
import hashlib
import json
from pathlib import Path

from check_controller import audit as controller
from check_files import INDEX_HASH, PRIVATE, audit as files, digest, load, require, rows
from check_save_progress import clocks
from check_saves import COURSE_SOURCES, audit as cards
from track_plans import COURSES, plan

# Confirm the selected circuit from actual course data reads. The order
# on the Arcade screen differs from the file archive's slot order.
SLOTS = {"motegi": 1, "short": 0, "monza": 5, "sugo": 4, "suzuka": 2, "beach": 3}


def check(track, trace, oracle=None):
    run = load(trace / "run.json")
    frames = run["frame_limit"]
    extended = frames == 8360
    require(frames in (5120, 5122, 8360), "Unexpected course length")
    expected = [2540, 2590, 2790, 3070, 3540, 3760, 4080, 4580, 5090]
    if extended:
        expected += [6000, 7300, 8340]
    return audit(track, trace, run, plan(COURSES.index(track), extended), expected, (3760, 4580), oracle)


def audit(track, trace, run, controls, expected, checkpoints, oracle=None, *, settings_writes=0,
          lap_save=False, game_save=False):
    cpu = load(trace / "static-report.json")
    frames = run["frame_limit"]
    require(run["static_source_sha256"] in COURSE_SOURCES, "Unexpected course build")
    require(run["menu_plan_sha256"] == hashlib.sha256(controls).hexdigest(), "Unexpected course plan")
    require(load(trace / "process-exit.json")["exit_code"] == 0 and cpu["complete"] and
            cpu["armed"] and cpu["mode"] == "host" and cpu["policy"] == "strict" and
            cpu["start_pc"] == 0xac008300 and cpu["native"] > 0 and
            not (cpu["stop"] or cpu["declined"] or cpu["stale"]), "Incomplete strict execution")
    events = list(rows(trace / "menu-events.jsonl"))
    end = events[-1]
    timing = clocks(trace)
    require(end["type"] == "end" and end["complete"] and end["frames"] in (frames, frames+1) and
            list(timing) == list(range(1, end["frames"]+1)), "Incomplete timing or actions")
    # An in-flight DMA may finish after the final scanout and before the
    # host closes. Audit that tail through the end of the same video frame.
    last = end["frames"]
    boundary = timing[last] + (timing[last] - timing[last-1])
    inputs = controller(trace, timing)
    file_report = load(trace / "file-report.json")
    require(file_report["mode"] == "native" and not file_report["host_calls"], "Host file access")
    transfers = files(trace, file_report, boundary)
    saves = cards(trace, run["static_source_sha256"])
    require(saves["mode"] == "native" and not saves["host_calls"], "Unexpected VMU traffic")
    if settings_writes or lap_save or game_save:
        # Each write also commits the directory and FAT. A Motegi lap uses
        # 17 data blocks and a settings file uses 14.
        # Save Game writes both PLY (8+2) and SYS (14+2).
        blocks = 16 * settings_writes + (19 if lap_save else 0) + (26 if game_save else 0)
        require(saves["blocks"] == [blocks, 0] and saves["initial"][0] != saves["final"][0]
                and saves["initial"][1] == saves["final"][1], f"Expected {blocks} block commits on A1")
    else:
        require(saves["initial"] == saves["final"] and saves["blocks"] == [0, 0], "Unexpected card changes")
    index = PRIVATE / "native-files/usa-v1/F355.files"
    require(digest(index) == run["file_index_sha256"] == INDEX_HASH, "Unexpected index")
    extents = {fields[-1]: int(fields[0]) for fields in
               (line.split() for line in index.read_text().splitlines()[1:])}
    courses = {extents[f"CS.{78+slot:03}.cs_data_{slot}.bin"]: name for name, slot in SLOTS.items()}
    with (trace / "file-events.csv").open() as stream:
        reads = (int(line.split(",")[2]) for line in stream if line.startswith("R,"))
        selected = tuple(dict.fromkeys(courses[sector] for sector in reads if sector in courses))
    # Check course order across rounds. The unattended demo streams its own data.
    expected_courses = track if isinstance(track, tuple) else (() if track is None else (track,))
    require(selected == expected_courses, f"Expected {expected_courses}, read {selected}")
    pictures = [e for e in events if e["type"] == "image"]
    require([e["captured_frame"] for e in pictures if e["ok"] and
             e["captured_frame"] == e["requested_frame"]] == expected, "Missing or late screenshot")
    names = [f"menu-{n}.png" for n in expected]
    names += [f"menu-{n}.{ext}" for n in checkpoints for ext in ("cpu.json", "ram.bin")]
    hashes = {name: digest(trace / name) for name in names}
    if oracle:
        ref = load(oracle / "run.json")
        require(ref["cpu"].startswith("SH-4 interpreter") and not run["game_widescreen"] and
                load(oracle / "process-exit.json")["exit_code"] == 0, "Expected closed 4:3 interpreter reference")
        for key in ("menu_plan_sha256", "initial_vmus", "rtc_seed", "flash_seed_sha256"):
            require(run[key] == ref[key], f"Changed reference input {key}")
        # Native runs can leave two frames after the last scheduled input
        # so its poll precedes asynchronous window shutdown.
        limit = ref["frame_limit"]
        require(limit == frames or (limit, frames) == (5120, 5122), "Wrong reference length")
        reference = clocks(oracle)
        require(all(reference.get(k) == timing[k] for k in range(1, limit+1)), "Different frame clocks")
        for name, value in hashes.items():
            require(digest(oracle / name) == value, f"Reference differs at {name}")
    return dict(course=track, frames=frames, native=cpu["native"], widescreen=run["game_widescreen"],
                executable=run["executable_sha256"], matched_oracle=oracle.name if oracle else None,
                screenshots=len(pictures), native_replies=inputs["native_replies"],
                dma=transfers["dma_commands"], card_calls=saves["calls"], captures=hashes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("course", choices=COURSES)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--oracle", type=Path)
    args = parser.parse_args()
    print(json.dumps(check(args.course, args.trace, args.oracle), indent=2))
