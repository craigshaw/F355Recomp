"""Append the USA opening and demonstration tasks to the retained graph."""
import argparse
from pathlib import Path
import struct
import tempfile
import tomllib

from expand import generate, literal_load
from lap_expansion import OUTPUT as PREVIOUS
from proactive import switch_table
from roots import read
from save_expansion import DISCOVERY, STATIC, clone, write
from selection import HINTS
from track_expansion import sources

WORK = STATIC / "intro-v1"
OUTPUT = WORK / "generated"
PROOF = "intro-candidates.json"


def demonstration(reader, nodes, code, slots):
    # Both calls select the first word of the same 20-byte record.
    # The null record with a -1 duration ends the list.
    table = 0x0c15ecd4
    for pc in (0x0c07c660, 0x0c07c6f0):
        load = literal_load(reader, pc, nodes[pc])
        if not load or load["target"] != table:
            raise ValueError("Changed demonstration table")
    region = reader.region(table, 13 * 20)
    if not region:
        raise ValueError("Missing demonstration table")
    start = region["file_offset"] + table - region["physical"]
    rows = list(struct.iter_unpack("<IiIII", reader.image[start:start + 13 * 20]))
    if rows[-1] != (0, -1, 0xffffffff, 0, 0) or any(
            not target or target % 32 or duration <= 0 for target, duration, *_ in rows[:-1]):
        raise ValueError("Changed demonstration callbacks")
    # BF/S sets R1 = 3 before jumping back to CMP/HI R1,R8.
    # BT/S takes the default, otherwise R8 is copied to the table index.
    switch = [code[0x0c07bea0 + i] for i in (0, 2, 6, 8, 10, 12)]
    if (code[0x0c07bf3c] != 0x8fb0 or slots[0x0c07bf3e] != 0xe103
            or slots[0x0c07bea4] != 0xe3ff
            or switch != [0x3816, 0x8d2e, 0x6283, 0xc701, 0x012c, 0x0123]):
        raise ValueError("Changed demonstration argument switch")
    base = 0x0c07beb0
    region = reader.region(base, 4)
    if not region:
        raise ValueError("Missing demonstration switch")
    offsets = struct.unpack_from("<4b", reader.image, region["file_offset"] + base - region["physical"])
    return dict(table=table, callbacks=[row[0] for row in rows[:-1]],
                jump=base - 4, targets=[base + n for n in offsets])


def opening(reader, nodes, admitted, literals, summary, output, walk):
    # The scene passes the callback in R5 to the task registrar. The
    # heuristic function list missed this entry, observed at scanout 5955.
    load = 0x0c02d830
    callback = literal_load(reader, load, nodes[load])
    registrar = literal_load(reader, load + 2, nodes[load + 2])
    if (not callback or not registrar or registrar["target"] != 0x0c020d00 or
            [admitted[load + i*2] for i in range(5)] != [0xd52f, 0xd130, 0xd430, 0x410b, 0xe601]):
        raise ValueError("Changed opening task registration")
    with HINTS.open("rb") as source:
        roots = tomllib.load(source)["entry"]["intro"]
    new, gaps = walk(roots)
    code = {p: nodes[p]["opcode"] for p in new if not nodes[p]["slots"]}
    slots = {p: nodes[p]["opcode"] for p in new if nodes[p]["slots"]}
    tables = [switch_table(pc, code, slots, reader.image, reader.regions[0])
              for pc in (0x0c039048, 0x0c038ef6)]
    demo = demonstration(reader, nodes, code, slots)
    if (not all(tables) or roots != [callback["target"], *tables[0]["targets"], *tables[1]["targets"],
                                     *demo["callbacks"], *demo["targets"]]
            or not set(roots) <= new or new & literals):
        raise ValueError("Opening candidates differ from the task and switch tables")
    proof = output / PROOF
    write(proof, dict(callback=callback, registrar=registrar, switches=tables, demo=demo, mapped=len(new)))
    return roots, proof, gaps


def build(output):
    clone(output, PREVIOUS)
    before = read(PREVIOUS / "expansion.json")
    generate(DISCOVERY, output, [], 4096, fp_kernels=True, candidate_scan=opening,
             helper_build=STATIC / "f355_analysis-build.json")
    after = read(output / "expansion.json")
    if (after["pending"] or after["added"] != 2288 or after["gaps"] != before["gaps"]
            or not dict(before["locations"]).items() <= dict(after["locations"]).items()):
        raise ValueError("Incomplete opening expansion or changed baseline")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    WORK.mkdir(parents=True, exist_ok=True)
    if args.verify:
        with tempfile.TemporaryDirectory(dir=WORK) as temp:
            staging = Path(temp) / "generated"
            build(staging)
            if sources(staging) != sources(OUTPUT) or read(staging / PROOF) != read(OUTPUT / PROOF):
                raise ValueError("Opening generation differs")
            print("Matched opening sources and candidate evidence")
    else:
        build(OUTPUT)
