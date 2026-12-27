"""Extend the Options generation from the Driving Data task dispatcher."""
import argparse
from functools import partial
from pathlib import Path
import struct
import tempfile

from expand import generate, literal_load
from options_expansion import OUTPUT as PREVIOUS
from proactive import find_roots
from roots import read
from save_expansion import DISCOVERY, STATIC, clone
from series_expansion import data, saved_call
from track_expansion import sources

WORK = STATIC / "driving-data-v1"
OUTPUT = WORK / "generated"
PROOF = "driving-data-candidates.json"


def task_rows(reader, table, functions):
    """Three 72-byte records followed by a vector pointing back to each row."""
    if not table or table % 4:
        return
    rows = data(reader, table, 3*72 + 12)
    if not rows:
        return
    result = []
    for i in range(3):
        record = table + i*72
        if struct.unpack_from("<I", rows, 3*72 + 4*i)[0] != record:
            return
        callback = struct.unpack_from("<I", rows, i*72 + 68)[0]
        if (callback % 32 or functions.get(callback) not in ("pointer", "call")
                or not data(reader, callback, 2)):
            return
        result.append(callback)
    return result


def task_reader(reader, nodes, code, slots, pc):
    # The two states have separate readers. Each computes R4 * 72, checks
    # the delay counter at +60 and calls the function at +64 + 4 with R5.
    ops = (0xe148, 0x0417, 0x021a, None, 0x321c, 0x512f, 0x4115, 0x8f03,
           None, 0x71ff, 0xa005, None, 0x6123, 0x7140, 0x5111, 0x410b)
    if (not pc or any(code.get(pc + 4 + i*2) != op for i, op in enumerate(ops) if op is not None)
            or code.get(pc + 10, 0) >> 8 != 0xd1 or slots.get(pc + 20) != 0x6ef3
            or slots.get(pc + 26) != 0x121f or slots.get(pc + 36) != 0x6453):
        return
    ref = literal_load(reader, pc + 10, nodes[pc + 10])
    if ref:
        return ref["target"]


def tasks(reader, nodes, code, slots, functions):
    # R8 runs from zero to two inclusive. R11 addresses the state column
    # at +64. State 2 calls R13, state 3 calls R12.
    pattern = {-4: 0xe800, -2: 0xe202, 8: 0xe148, 10: 0x0817, 12: 0x001a,
               14: 0x00be, 16: 0x8802, 18: 0x8d29, 22: 0x8d07, 40: 0x8d2e,
               108: 0x6483, 110: 0x4d0b, 136: 0x4c0b, 140: 0x7801, 142: 0xe202,
               144: 0x3827, 146: 0x8fba}
    delays = {20: 0x3026, 24: 0x8803, 42: 0x6483, 112: 0x6593, 138: 0x6593, 148: 0xe148}
    for pc, op in code.items():
        if (op >> 8 != 0xdb or code.get(pc + 4, 0) >> 8 != 0xdd or code.get(pc + 6, 0) >> 8 != 0xdc
                or any(code.get(pc + n) != v for n, v in pattern.items())
                or any(slots.get(pc + n) != v for n, v in delays.items())):
            continue
        refs = [literal_load(reader, p, nodes[p]) for p in (pc, pc + 4, pc + 6)]
        if not all(refs):
            continue
        state, first, second = (ref["target"] for ref in refs)
        table = task_reader(reader, nodes, code, slots, first)
        if not table or table + 64 != state or task_reader(reader, nodes, code, slots, second) != table:
            continue
        for i, target in enumerate(task_rows(reader, table, functions) or ()):
            yield dict(kind="driving_data", reader=pc, calls=[first+34, second+34],
                       table=table, row=i, slot=table + i*72 + 68, target=target)


def callbacks(reader, nodes, code, slots, functions, *, previous):
    yield from tasks(reader, nodes, code, slots, functions)
    # Follow callee-saved function pointers only on newly connected paths.
    for pc, op in code.items():
        if pc in previous or op >> 12 != 13 or not 8 <= (op >> 8 & 15) <= 14:
            continue
        ref = literal_load(reader, pc, nodes[pc])
        if not ref or ref["target"] in code or functions.get(ref["target"]) not in ("pointer", "call"):
            continue
        reg = op >> 8 & 15
        call = saved_call(pc, reg, code, slots, nodes, allow_and=True)
        if call is not None:
            yield dict(kind="saved_call", **ref, call=call, register=reg)


def build(output):
    before = read(PREVIOUS / "expansion.json")
    clone(output, PREVIOUS)
    extra = partial(callbacks, previous=dict(before["locations"]))
    scanner = partial(find_roots, copied_index=True, stored_index=True, indexed_load=True,
                      split_paths=True, edge_guards=True, extra_candidates=extra, passes=6, proof_name=PROOF)
    generate(DISCOVERY, output, [], 32768, fp_kernels=True, candidate_scan=scanner)
    batch = read(output / "expansion.json")
    after = dict(batch["locations"])
    rounds = read(output / PROOF)["rounds"]
    roots = {p for step in rounds for p in step["roots"]}
    direct = {e["target"] for step in rounds for e in step["candidates"] if e["kind"] == "driving_data"}
    if (batch["pending"] or not roots <= after.keys() or len(direct) != 3 or 0x0c096960 not in direct
            or not dict(before["locations"]).items() <= after.items() or before["gaps"] != batch["gaps"]):
        raise ValueError("Incomplete Driving Data expansion or changed baseline")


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
                raise ValueError("Driving Data generation differs")
            print(f"Matched {len(expected)} source hashes and candidate evidence")
    else:
        build(OUTPUT)
