"""Create reproducible US arcade course choices from the accepted Motegi controls."""
import struct

from check_files import PRIVATE, REFERENCE, require, rows

OUT = PRIVATE / "recomp/static-v1/native-tracks-v1"
COURSES = ("motegi", "short", "monza", "sugo", "suzuka", "beach")


def plan(index, extended=False):
    actions = {}
    # Leave room for five distinct taps before accepting the highlighted course.
    for event in rows(REFERENCE / "menu-events.jsonl"):
        if event["type"] != "action" or event["frame"] > (8220 if extended else 5000):
            continue
        frame = event["frame"]
        if frame >= 2700:
            frame += 120
        actions[frame] = [event["buttons"], 0, event["steering"], event["throttle"], event["brake"]]
    for i in range(index):
        frame = 2550 + i * 40
        actions[frame] = [128, 0, 0, 0, 0]
        actions[frame + 8] = [0] * 5
    captures = [2540, 2590, 2790, 3070, 3540, 3760, 4080, 4580, 5090]
    for frame in captures + ([6000, 7300, 8340] if extended else []):
        # A capture marker must never release a held control.
        previous = max(k for k in actions if k <= frame)
        actions.setdefault(frame, actions[previous].copy())[1] = 3 if frame in (3760, 4580) else 1
    data = bytearray(b"F355MN02" + struct.pack("<I", len(actions)))
    for frame, fields in sorted(actions.items()):
        data.extend(struct.pack("<IIIiII", frame, *fields))
    return bytes(data)


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    for index, name in enumerate(COURSES):
        for suffix in ("", "-drive"):
            data = plan(index, extended=bool(suffix))
            path = OUT / (name + suffix + ".bin")
            if path.exists():
                require(path.read_bytes() == data, f"Existing plan differs at {path}")
            else:
                with path.open("xb") as stream:
                    stream.write(data)
            print(path)
