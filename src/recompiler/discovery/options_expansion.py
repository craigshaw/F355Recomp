"""Extend the strict generation from mapped Options menu state tables."""
import argparse
from functools import partial
from pathlib import Path
import struct
import tempfile

from edge_expansion import OUTPUT as PREVIOUS, events
from expand import generate, literal_load
from proactive import find_roots
from roots import read
from save_expansion import DISCOVERY, STATIC, clone
from series_expansion import data
from track_expansion import sources

WORK = STATIC / "options-v1"
OUTPUT = WORK / "generated"
PROOF = "options-candidates.json"


def menu_states(reader, rows, table, initial, functions):
    """Read only explicitly named states. The regular menu skips state five."""
    if not rows or not table or rows % 4 or table % 4:
        return
    first = data(reader, table, 4)
    if not first or int.from_bytes(first, "little") != initial:
        return
    states = {}
    for i in range(7):
        raw = data(reader, rows + 12*i, 12)
        if not raw:
            return
        label, state, picture = struct.unpack("<III", raw)
        if state == 0xffffffff:
            if not label and not picture and tuple(states) in ((1, 2, 3, 4, 6), (1, 2, 3, 4, 5, 6)):
                return states
            return
        if not 1 <= state <= 6 or state in states or not data(reader, picture, 12):
            return
        name = data(reader, label, 32)
        if not name or not name[0] or b"\0" not in name:
            return
        name = name.split(b"\0", 1)[0]
        if (state == 1 and name != b"GAME SETTINGS") or (state == 6 and name != b"EXIT"):
            return
        entry = data(reader, table + 4*state, 4)
        if not entry:
            return
        target = int.from_bytes(entry, "little")
        if (target % 32 or functions.get(target) not in ("pointer", "call")
                or not data(reader, target, 2)):
            return
        states[state] = target


def setting_rows(reader, base, count, functions):
    """Check complete 24-byte rows before accepting any non-null callback."""
    if not base or base % 4 or count != 11:
        return
    raw = data(reader, base, count * 24)
    if not raw:
        return
    result = []
    for i, (label, picture, _, enter, edit, draw) in enumerate(struct.iter_unpack("<6I", raw)):
        if not data(reader, label, 1) or not data(reader, picture, 12):
            return
        if i == count - 1:
            if data(reader, label, 5) != b"EXIT\0" or enter or edit or draw:
                return
        elif not edit or not draw:
            return
        for offset, target in ((12, enter), (16, edit), (20, draw)):
            if not target:
                continue
            if (target % 32 or functions.get(target) not in ("pointer", "call")
                    or not data(reader, target, 2)):
                return
            result.append((i, offset, target))
    return result


def settings(reader, nodes, code, slots, functions):
    # Each column has its own null-checked JSR. The drawing loop gives
    # the row count. All three readers must use the same table and stride.
    readers = {}
    for pc, op in code.items():
        if (op >> 8 not in (0xd2, 0xd3) or code.get(pc - 2) != 0x001a
                or code.get(pc + 6) != 0x2118 or code.get(pc + 8) != 0x8901
                or code.get(pc + 10) != 0x410b or slots.get(pc + 12) != 0x6493):
            continue
        if op >> 8 == 0xd2:
            if (code.get(pc - 6) != 0xe318 or code.get(pc - 4) != 0x0a37
                    or code.get(pc + 2) != 0x7214 or code.get(pc + 4) != 0x012e
                    or code.get(pc + 14) != 0x7a01 or code.get(pc + 16) != 0xe10b
                    or code.get(pc + 18) != 0x3a13 or code.get(pc + 20) != 0x8bd1):
                continue
            offset = 20
        else:
            if (code.get(pc - 6, slots.get(pc - 6)) != 0xe718 or code.get(pc - 4) != 0x0277
                    or code.get(pc + 2) not in (0x730c, 0x7310) or code.get(pc + 4) != 0x013e):
                continue
            offset = code[pc + 2] & 255
        ref = literal_load(reader, pc, nodes[pc])
        if ref:
            readers.setdefault(ref["target"], {})[offset] = pc
    for table, columns in readers.items():
        if len(columns) != 3:
            continue
        count = code[columns[20] + 16] & 255
        for i, offset, target in setting_rows(reader, table, count, functions) or ():
            pc = columns[offset]
            yield dict(kind="setting", reader=pc, call=pc + 10, table=table, row=i,
                       offset=offset, slot=table + i*24 + offset, target=target)


def sound_screen(reader, nodes, code, slots, functions):
    # The inclusive loop starts at zero in a delay slot and compares the
    # incremented index with six. Do not scan into the string after it.
    body = (0xea06, 0x6083, 0x4008, 0x01be, 0x2118, 0x8901, 0x410b,
            None, 0x6183, 0x7101, 0x681c, 0x38a6, 0x8ff4)
    for pc, op in code.items():
        if (op >> 8 != 0xdb or slots.get(pc - 2) != 0xe800 or slots.get(pc + 16) != 0x6493
                or slots.get(pc + 28) != 0x6083
                or any(code.get(pc + 2*i) != v for i, v in enumerate(body, 1) if v is not None)):
            continue
        ref = literal_load(reader, pc, nodes[pc])
        if not ref or not ref["target"] or ref["target"] % 4:
            continue
        table = ref["target"]
        raw = data(reader, table, 7 * 4)
        if not raw:
            continue
        targets = struct.unpack("<7I", raw)
        if all(t % 32 == 0 and functions.get(t) in ("pointer", "call")
               and data(reader, t, 2) for t in targets):
            for i, target in enumerate(targets):
                yield dict(kind="sound_screen", reader=pc, call=pc + 14, table=table,
                           slot=table + 4*i, target=target)


def callbacks(reader, nodes, code, slots, functions):
    # R9 starts at the menu task. If its state changes, the loop fetches
    # R9 from (*R11)[state], waits one tick and calls R9 again.
    loop = {6: 0x490b, 10: 0x6282, 12: 0x5181, 14: 0x3210, 16: 0x8903,
            18: 0x61b2, 20: 0x6023, 22: 0x4008, 24: 0x091e, 26: 0x4a0b, 30: 0xaff2}

    def load(pc, reg):
        if code.get(pc, 0) >> 8 == 0xd0 + reg:
            ref = literal_load(reader, pc, nodes[pc])
            if ref:
                return ref["target"]

    for pc, op in code.items():
        if (op >> 8 != 0xd9 or any(code.get(pc + n) != v for n, v in loop.items())
                or slots.get(pc + 8) != 0x6483 or slots.get(pc + 28) != 0xe401
                or slots.get(pc + 32) != 9 or not load(pc + 4, 10)):
            continue
        initial, cell = load(pc, 9), load(pc + 2, 11)
        if initial not in code or not cell:
            continue
        # Both menu variants store the row list through R2 and the function
        # table through R3. One stores the table in a branch delay slot.
        for p in range(initial, initial + 256, 2):
            if (code.get(p + 4) != 0x2212 or not load(p + 2, 2) or load(p + 8, 3) != cell
                    or not (code.get(p + 10) == 0x2312
                            or code.get(p + 10, 0) >> 12 == 10 and slots.get(p + 12) == 0x2312)):
                continue
            rows, table = load(p, 1), load(p + 6, 1)
            states = menu_states(reader, rows, table, initial, functions)
            if states:
                for state, target in states.items():
                    yield dict(kind="options", reader=p, call=pc + 6, cell=cell, rows=rows,
                               table=table, state=state, slot=table + 4*state, target=target)
    yield from settings(reader, nodes, code, slots, functions)
    yield from sound_screen(reader, nodes, code, slots, functions)
    yield from events(reader, nodes, code, slots, functions)


def build(output):
    before = read(PREVIOUS / "expansion.json")
    clone(output, PREVIOUS)
    scanner = partial(find_roots, copied_index=True, stored_index=True, indexed_load=True,
                      split_paths=True, edge_guards=True, extra_candidates=callbacks, passes=5, proof_name=PROOF)
    generate(DISCOVERY, output, [], 32768, fp_kernels=True, candidate_scan=scanner)
    batch = read(output / "expansion.json")
    after = dict(batch["locations"])
    rounds = read(output / PROOF)["rounds"]
    roots = {p for step in rounds for p in step["roots"]}
    groups = {kind: {e["target"] for step in rounds for e in step["candidates"] if e["kind"] == kind}
              for kind in ("options", "setting", "sound_screen")}
    if (batch["pending"] or not roots <= after.keys()
            or tuple(map(len, groups.values())) != (6, 21, 7)
            or 0x0c0aa3c0 not in groups["options"] or 0x0c0a9aa0 not in groups["setting"]
            or not dict(before["locations"]).items() <= after.items() or before["gaps"] != batch["gaps"]):
        raise ValueError("Incomplete Options expansion or changed baseline")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    WORK.mkdir(parents=True, exist_ok=True)
    if args.verify:
        with tempfile.TemporaryDirectory(dir=WORK) as temp:
            staging = Path(temp) / "generated"
            build(staging)
            expected = sources(OUTPUT)
            if sources(staging) != expected or read(OUTPUT / PROOF) != read(staging / PROOF):
                raise ValueError("Options generation differs")
            print(f"Matched {len(expected)} source hashes and candidate evidence")
    else:
        build(OUTPUT)
