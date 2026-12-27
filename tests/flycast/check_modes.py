"""Write or verify the two non-race Arcade plans and the unattended title sequence."""
import argparse
import json
from pathlib import Path
import struct

from check_files import PRIVATE, load, require
from check_saves import MODE_SOURCES
from check_tracks import audit
from track_plans import COURSES

OUT = PRIVATE / "recomp/static-v1/proactive-v1"
FRAMES = {"training": 7420, "driving": 7420, "idle": 6950}
IDLE_IMAGES = (2160, 2240, 2370, 2540, 2730, 3000, 3290, 3650, 4100, 4520, 5050, 5700, 6300, 6900)
IDLE_STATES = (2370, 4520)
IMAGES = (2370, 2540, 2990, 3350, 3650, 4110, 4520, 5100, 6000, 6800, 7400)
STATES = (3650, 5100, 7400)

# Reviewed mode selection and 16:9 attract footage on the reference renderer.
REVIEWED = {
    "training": (3350, "f945df972f42b09076c983430db684e6685bccd39568b78392d9869e4e0ae2b1"),
    "driving": (3350, "3d743de705bb189388703007e370ecf1ef69157eb209d0cf2cb6eb03a903da60"),
    "idle": (6900, "786fce9cf41b423800ec7c7dbbcd952e1910c93ab8335735e26a3c536eb86772"),
}


def route(name, course="motegi"):
    if name == "idle":
        require(course == "motegi", "The title demonstration has no course selection")
        rows = [(1800, 8, 0, 0, 0, 0), (1808, 0, 0, 0, 0, 0)]
        rows.extend((f, 0, 3 if f in IDLE_STATES else 1, 0, 0, 0) for f in IDLE_IMAGES)
    else:
        actions = {1800: 8, 2180: 8, 2400: 4, 2820: 4, 3120: 4, 3400: 4}
        for index in range(COURSES.index(course)):
            actions[2550 + index * 40] = 128
        if name == "driving":
            actions[3300] = 128
        elif name != "training":
            raise ValueError(name)
        frames = set(actions) | {f + 8 for f in actions} | set(IMAGES) | {4150, 7300}
        rows = [(f, actions.get(f, 0), 3 if f in STATES else int(f in IMAGES),
                 0, 65535 if 4150 <= f < 7300 else 0, 0) for f in sorted(frames)]
    return b"F355MN02" + struct.pack("<I", len(rows)) + b"".join(
        struct.pack("<IIIiII", *row) for row in rows)


def check(name, trace, oracle=None, course="motegi"):
    run = load(trace / "run.json")
    require(run["static_source_sha256"] in MODE_SOURCES and run["frame_limit"] == FRAMES[name],
            "Unexpected mode build or frame limit")
    controls = route(name, course)
    images, states = IMAGES, STATES
    if name == "idle":
        course, images, states = (None, IDLE_IMAGES, IDLE_STATES)
    result = audit(course, trace, run, controls, list(images), states, oracle)
    frame, expected = REVIEWED[name]
    require(result["captures"][f"menu-{frame}.png"] == expected, f"Unexpected {name} screen")
    return dict(result, scenario=name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scenario", choices=FRAMES)
    parser.add_argument("trace", type=Path, nargs="?", help="Omit to write the input plan")
    parser.add_argument("--oracle", type=Path)
    parser.add_argument("--course", choices=COURSES, default="motegi")
    args = parser.parse_args()
    if args.trace:
        print(json.dumps(check(args.scenario, args.trace, args.oracle, args.course), indent=2))
    else:
        if args.oracle:
            parser.error("--oracle requires a trace")
        OUT.mkdir(parents=True, exist_ok=True)
        suffix = "" if args.course == "motegi" else "-" + args.course
        path = OUT / (args.scenario + suffix + ".bin")
        data = route(args.scenario, args.course)
        if path.exists():
            require(path.read_bytes() == data, f"Existing plan differs at {path}")
        else:
            with path.open("xb") as stream:
                stream.write(data)
        print(path)
