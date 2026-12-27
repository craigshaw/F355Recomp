"""Discover offline race entry points from the verified US menu and screen records."""
import argparse
from collections import deque
from functools import partial
from pathlib import Path
import struct
import tempfile

from expand import generate, literal_load
from proactive import OUTPUT as PREVIOUS, find_roots, preserves
from roots import physical, read
from save_expansion import DISCOVERY, STATIC, clone
from sh4 import decode
from track_expansion import sources

WORK = STATIC / "championship-v1"
OUTPUT = WORK / "generated"
PROOF = "series-candidates.json"
OBJECTS = "object-candidates.json"
LABELS = (b"ARCADE", b"CHAMPIONSHIP", b"SINGLE PLAY")


def data(reader, address, size):
    if address is None:
        return
    region = reader.region(address, size)
    if region and region["id"] == "main":
        offset = address - region["physical"] + region["file_offset"]
        return reader.image[offset:offset + size]


def menu_rows(reader, base):
    """Only the three adjacent offline choices that share the Arcade state."""
    if base is None or base % 4:
        return
    rows = data(reader, base, 20 * len(LABELS))
    if not rows:
        return
    targets = []
    for name, (label, state, callback, flags, _) in zip(LABELS, struct.iter_unpack("<5I", rows)):
        if (state != 11 or flags or data(reader, physical(label), len(name) + 1) != name + b"\0"
                or not callback or callback % 32 or not data(reader, physical(callback), 2)):
            return
        targets.append(physical(callback))
    if len(set(targets)) == len(LABELS):
        return targets


def menu_dispatch(reader, nodes, code, slots, pc):
    # MUL.L by the 20-byte stride, STS MACL,R0. Two PC loads fetch the
    # same base, for the state at +4 and the optional function at +8.
    if (tuple(code.get(pc + i) for i in (-6, -4, -2, 2, 4, 6, 10, 12, 14, 16, 18)) !=
            (0xe314, 0x0237, 0x001a, 0x7104, 0x011e, 0x2812, 0x7708, 0x017e, 0x2118, 0x8901, 0x410b)
            or code.get(pc, 0) >> 8 != 0xd1 or code.get(pc + 8, 0) >> 8 != 0xd7
            or slots.get(pc + 20) != 9):
        return
    first = literal_load(reader, pc, nodes[pc])
    second = literal_load(reader, pc + 8, nodes[pc + 8])
    if not first or not second or first["target"] != second["target"]:
        return
    base = first["target"]
    targets = menu_rows(reader, base)
    if targets and targets[0] in code:
        for index in (1, 2):
            yield dict(kind="menu", reader=pc, call=pc + 18, table=base, index=index,
                       slot=base + index * 20 + 8, target=targets[index])


def screen_record(reader, base, code):
    """Screen descriptor with a mapped update function and a display callback."""
    if base is None or base % 4:
        return
    raw = data(reader, base, 32)
    if not raw:
        return
    state, _, update, draw, first, second, flag, config = struct.unpack("<8I", raw)
    if (not physical(state) or physical(update) not in code or flag not in (0, 1)
            or not all(data(reader, physical(p), 2) for p in (first, second, config, draw))):
        return
    return physical(update), physical(draw)


def option_rows(reader, base, count):
    """Decode only the declared run of 12-byte menu options, including null callbacks."""
    if base is None or base % 4 or not 2 <= count <= 8:
        return
    raw = data(reader, base, count * 12)
    if not raw:
        return
    targets = []
    for index, (picture, callback, state) in enumerate(struct.iter_unpack("<3I", raw)):
        if state > 31 or not data(reader, physical(picture), 12):
            return
        if callback:
            target = physical(callback)
            if callback % 32 or not data(reader, target, 2):
                return
            targets.append((index, target))
    return targets


def options(reader, code, slots, pc, base):
    # MOV.L R1,@(12,R9) stores the options. The BRA delay slot sets the
    # count in R1 for the shared MOV.L R1,@(16,R9) at the destination.
    if code[pc] >> 8 != 0xd1 or code.get(pc + 2) != 0x1913 or code.get(pc + 4, 0) >> 12 != 10:
        return
    tail = decode(pc + 4, code[pc + 4]).target
    if code.get(tail) != 0x1914 or slots.get(pc + 6, 0) >> 8 != 0xe1:
        return
    count = slots[pc + 6] & 255
    for index, target in option_rows(reader, base, count) or ():
        yield dict(kind="option", reader=pc, table=base, count=count, index=index,
                   slot=base + index * 12 + 4, target=target)


def saved_call(pc, reg, code, slots, nodes, *, allow_and=False):
    """Look for a reachable JSR through a callee-saved register in the same routine."""
    if not 8 <= reg <= 14:
        return

    def intact(op):
        if op is None:
            return False
        # Driving Data masks characters in a separate register while
        # retaining its renderer in a callee-saved register.
        if allow_and and op & 0xf00f == 0x2009:  # AND Rm,Rn
            return ((op >> 8) & 15) != reg
        # MOVA changes only R0. Allow register-only floating point operations
        # and plain FP loads but exclude auto-increment and pre-decrement.
        return (preserves(op, reg) or op >> 8 in (0x88, 0xc7, 0xc8, 0xc9, 0xca, 0xcb)
                or op >> 12 == 15 and op & 15 in (0, 1, 2, 3, 4, 5, 6, 7, 8, 12)
                or op & 0xf0ff in (0xf00d, 0xf08d, 0xf09d))

    pending = deque([pc + 2])
    seen = set()
    while pending and len(seen) < 96:
        p = pending.popleft()
        if p in seen or p not in code or not pc < p <= pc + 160:
            continue
        seen.add(p)
        i = decode(p, code[p])
        if i.kind == "jsr" and i.n == reg and p + 2 in slots:
            return p
        if i.delayed and not intact(slots.get(p + 2)):
            continue
        if i.flow == "linear" and not intact(i.op):
            continue
        # Follow the caller's continuation, never the called routine itself.
        for kind, target, _ in nodes[p]["edges"]:
            if kind in ("fallthrough", "branch", "conditional", "call_continuation") and target is not None:
                pending.append(target)


def candidates(reader, nodes, code, slots, functions):
    # The screen controller loads a descriptor from +16 and calls its +12 field.
    calls = [pc for pc, op in code.items() if op == 0x410b and slots.get(pc + 2) == 0x6483
             and code.get(pc - 4) == 0x5184 and code.get(pc - 2) == 0x5113]
    for pc in sorted(p for p, op in code.items() if op >> 12 == 13):
        if code.get(pc - 6) == 0xe314:
            yield from menu_dispatch(reader, nodes, code, slots, pc)
        ref = literal_load(reader, pc, nodes[pc])
        if not ref or ref["target"] is None:
            continue
        base = ref["target"]
        yield from options(reader, code, slots, pc, base)
        reg = (code[pc] >> 8) & 15
        if calls and code.get(pc + 2, 0) & 0xf0ff == 0x1004 + 16 * reg:
            record = screen_record(reader, base, code)
            if record:
                update, target = record
                yield dict(kind="screen", reader=pc, record=base, update=update,
                           calls=sorted(calls), target=target)
        if base in code or base % 32 or functions.get(base) not in ("pointer", "call"):
            continue
        call = saved_call(pc, reg, code, slots, nodes)
        if call is not None:
            yield dict(kind="saved_call", **ref, call=call, register=reg)


def object_callbacks(reader, nodes, code, slots, functions):
    """Match callback fields stored before consecutive initialisers of the +8 payload."""
    calls = []
    for pc, op in code.items():
        if (op == 0x6142 and code.get(pc + 2) == 0x2118
                and code.get(pc + 4, 0) >> 8 == 0x8b):
            call = decode(pc + 4, code[pc + 4]).target
            if code.get(call) == 0x410b and slots.get(call + 2) == 0x7408:
                calls.append(call)
    if not calls:
        return
    for pc in sorted(p for p, op in code.items() if op >> 8 == 0xd1 and code.get(p + 2) == 0x2812):
        # The function pointer is at offset zero. R8 then advances to the
        # payload, which is passed in R4 to two mapped setup routines.
        if code.get(pc + 4) != 0x7808:
            continue
        setup = []
        for p in (pc + 6, pc + 12):
            if code.get(p, 0) >> 8 != 0xd1 or code.get(p + 2) != 0x410b or slots.get(p + 4) != 0x6483:
                break
            ref = literal_load(reader, p, nodes[p])
            if not ref or ref["target"] not in code:
                break
            setup.append(ref["target"])
        if len(setup) == 2:
            ref = literal_load(reader, pc, nodes[pc])
            if ref:
                yield dict(kind="object", **ref, setup=setup, calls=sorted(calls))


def extend(output, finder, proof, passes, limit, *, indexed_load=False):
    before = read(output / "expansion.json")
    scanner = partial(find_roots, copied_index=True, stored_index=True, extra_candidates=finder,
                      indexed_load=indexed_load, passes=passes, proof_name=proof)
    generate(DISCOVERY, output, [], limit, fp_kernels=True, candidate_scan=scanner)
    batch = read(output / "expansion.json")
    after = dict(batch["locations"])
    rounds = read(output / proof)["rounds"]
    roots = {p for step in rounds for p in step["roots"]}
    if (batch["pending"] or not batch["added"] or not roots <= after.keys()
            or not dict(before["locations"]).items() <= after.items() or before["gaps"] != batch["gaps"]):
        raise ValueError("Incomplete series batch or changed baseline")


def build(output):
    clone(output, PREVIOUS)
    extend(output, candidates, PROOF, 4, 24576)
    extend(output, object_callbacks, OBJECTS, 2, 8192, indexed_load=True)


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
            if sources(staging) != expected or any(
                    read(OUTPUT / p) != read(staging / p) for p in (PROOF, OBJECTS)):
                raise ValueError("Series generation differs")
            print(f"Matched {len(expected)} source hashes and candidate evidence")
    else:
        build(OUTPUT)
