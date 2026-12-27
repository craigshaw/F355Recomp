"""Recreate the isolated F355 save/restart inputs from the accepted Motegi capture."""
import hashlib
import struct

from check_files import PRIVATE, REFERENCE, require, rows

OUT = PRIVATE / "recomp/static-v1/native-saves-v1"
HASHES = {
    "menu-b": "c84ae9137fe502c82d989e113fd04867c73c14b334d3b885db0a42cf8e3a3bdb",
    "progress": "e7e3fa5ece8291a3e012cfd93fdcbcba5573158be424f3536985d6bf89dc7d43",
    "restart": "5035690f0170b98a9afbf0ef5fe1695ccedb0b6bb6acfb14ce3001fddae650dd",
}
# Up twice, Save Game, A1, move left to Yes, confirm, dismiss.
SAVE = [(2370, 16), (2410, 16), (2490, 4), (2770, 4), (2970, 64), (3030, 4), (3790, 4)]


def plan(name, through, buttons, images, memory):
    actions = {e["frame"]: [e["buttons"], 0, e["steering"], e["throttle"], e["brake"]]
               for e in rows(REFERENCE / "menu-events.jsonl")
               if e["type"] == "action" and e["frame"] <= through}
    for frame, button in buttons:
        actions[frame] = [button, 0, 0, 0, 0]
        actions[frame + 8] = [0] * 5
    for frame in set(images + memory):
        actions.setdefault(frame, [0] * 5)[1] = int(frame in images) + 2 * int(frame in memory)
    data = bytearray(b"F355MN02" + struct.pack("<I", len(actions)))
    for frame, fields in sorted(actions.items()):
        data.extend(struct.pack("<IIIiII", frame, *fields))
    require(hashlib.sha256(data).hexdigest() == HASHES[name], f"Changed input plan for {name}")
    path = OUT / (name + ".bin")
    if path.exists():
        require(path.read_bytes() == data, f"Existing plan differs at {path}")
    else:
        with path.open("xb") as stream:
            stream.write(data)
    print(path)


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    plan("menu-b", 0, [(1800, 8), (2180, 8)] + SAVE,
         [2470, 2710, 2950, 3010, 3170, 3380, 3610, 3750, 4050], [2350, 3750])
    plan("restart", 3508, [], [2350, 2600, 2950, 3440, 3590, 3640, 3690, 3760, 3830], [2350, 3640])
    plan("progress", 21908, [(frame + 19720, button) for frame, button in SAVE],
         [22100, 22190, 22430, 22670, 22730, 22890, 23100, 23330, 23470, 23770], [22100, 23470])
