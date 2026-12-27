"""Add capture markers to a recorded finish and optionally exercise post-race controls."""
import hashlib
import struct
from pathlib import Path

WORK = Path(__file__).resolve().parents[2] / "private/recomp/static-v1/suzuka-finish-v1"
INPUT_HASH = "d2060a2fe4e55a5a17335e35aca7579871980da5bdc72b386489f7ab5b94aa8c"
IMAGES = (2540, 4000, 8000, 13000, 14500, 15080, 15250, 15580, 15630, 15678, 15688,
          15700, 15750, 15880, 16050, 16250, 16500, 16800, 17200, 17600, 18000)
STATES = (4000, 15080, 15688, 15750, 16250, 18000)
CAPTURES = {
    "marked": IMAGES,
    "ending": IMAGES + (18600, 19200, 19800, 20400, 21000, 21600, 21900),
    "advance": tuple(sorted(IMAGES + (16600, 16900, 17150, 17450, 17800, 18100, 18450, 18700, 18900))),
}


def markers(data, route="marked"):
    if hashlib.sha256(data).hexdigest() != INPUT_HASH:
        raise ValueError("Expected the retained Suzuka Short session")
    changes = {f: [buttons, flags, x, rt, lt] for f, buttons, flags, x, rt, lt in
               struct.iter_unpack("<IIIiII", data[12:])}
    if route == "advance":
        # A presses and Start for a separate test after the recorded finish.
        for frame in (16100, 16400, 16700, 17000, 17300, 17650, 17900, 18200, 18500):
            changes[frame] = [4 if frame < 18200 else 8, 0, 0, 0, 0]
            changes[frame + 10] = [0] * 5
    for frame in CAPTURES[route]:
        previous = max(f for f in changes if f <= frame)
        row = changes.setdefault(frame, changes[previous].copy())
        row[1] = 3 if frame in STATES else 1
    return b"F355MN02" + struct.pack("<I", len(changes)) + b"".join(
        struct.pack("<IIIiII", f, *row) for f, row in sorted(changes.items()))


def write_plan(name):
    plan = markers((WORK / "live/input-plan.bin").read_bytes(), name)
    path = WORK / (name + ".bin")
    if path.exists():
        if path.read_bytes() != plan:
            raise ValueError("Existing plan differs")
    else:
        with path.open("xb") as stream:
            stream.write(plan)
    print(path)


if __name__ == "__main__":
    for name in CAPTURES:
        write_plan(name)
