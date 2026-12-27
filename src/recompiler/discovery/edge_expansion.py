"""Scan additional bounded SH-4 switch patterns for Championship edge cases."""
import argparse
from functools import partial
from pathlib import Path
import struct
import tempfile

from expand import generate, literal_load
from proactive import find_roots
from roots import read
from save_expansion import DISCOVERY, STATIC, clone
from series_expansion import data
from setup_expansion import OUTPUT as PREVIOUS
from track_expansion import sources

WORK = STATIC / "championship-edges-v1"
OUTPUT = WORK / "generated"
PROOF = "edge-candidates.json"


def event_rows(reader, base, functions):
    """Read pairs of event numbers and callbacks through the null terminator."""
    if base is None or base % 4:
        return
    rows = {}
    for i in range(32):
        pair = data(reader, base + 8*i, 8)
        if not pair:
            return
        key, callback = struct.unpack("<II", pair)
        if not callback:
            return rows if not key and len(rows) >= 2 else None
        if (key in rows or callback % 32 or not data(reader, callback, 2)
                or functions.get(callback) not in ("pointer", "call")):
            return
        rows[key] = callback


def events(reader, nodes, code, slots, functions):
    # Two adjacent literal loads address the key and callback columns.
    # The loop multiplies by eight, stops at a null callback and calls a
    # matching row through r2. Check the loop branch and both delay slots.
    pattern = (0xe300, 0x6033, 0x4008, 0x300c, 0x027e, 0x2228, 0x8905,
               0x016e, 0x3140, 0x8ff6)
    for pc, op in code.items():
        if op >> 8 != 0xd6 or code.get(pc + 2, 0) >> 8 != 0xd7:
            continue
        if (any(code.get(pc + 4 + i*2) != expected for i, expected in enumerate(pattern))
                or slots.get(pc + 24) != 0x7301 or code.get(pc + 26) != 0x420b
                or slots.get(pc + 28) != 0x6453):
            continue
        keys = literal_load(reader, pc, nodes[pc])
        callbacks = literal_load(reader, pc + 2, nodes[pc + 2])
        if not keys or not callbacks or keys["target"] is None or callbacks["target"] != keys["target"] + 4:
            continue
        table = event_rows(reader, keys["target"], functions)
        if table:
            for key, target in table.items():
                yield dict(kind="event", reader=pc, table=keys["target"], key=key,
                           call=pc + 26, target=target)


def build(output):
    before = read(PREVIOUS / "expansion.json")
    clone(output, PREVIOUS)
    scanner = partial(find_roots, copied_index=True, stored_index=True, indexed_load=True,
                      split_paths=True, edge_guards=True, extra_candidates=events, passes=4, proof_name=PROOF)
    generate(DISCOVERY, output, [], 16384, fp_kernels=True, candidate_scan=scanner)
    batch = read(output / "expansion.json")
    after = dict(batch["locations"])
    rounds = read(output / PROOF)["rounds"]
    roots = {p for step in rounds for p in step["roots"]}
    if (batch["pending"] or not roots <= after.keys() or 0x0c0a0f40 not in roots
            or not dict(before["locations"]).items() <= after.items() or before["gaps"] != batch["gaps"]):
        raise ValueError("Incomplete edge expansion or changed baseline")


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
                raise ValueError("Edge generation differs")
            print(f"Matched {len(expected)} source hashes and candidate evidence")
    else:
        build(OUTPUT)
