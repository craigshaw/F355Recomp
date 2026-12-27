"""Extend the pause generation with bounded switches used by Setup and card menus."""
import argparse
from functools import partial
from pathlib import Path
import tempfile

from expand import generate
from pause_expansion import OUTPUT as PREVIOUS
from proactive import find_roots
from roots import read
from save_expansion import DISCOVERY, STATIC, clone
from track_expansion import sources

WORK = STATIC / "setup-v1"
OUTPUT = WORK / "generated"
PROOF = "setup-candidates.json"


def build(output):
    clone(output, PREVIOUS)
    before = read(output / "expansion.json")
    scanner = partial(find_roots, copied_index=True, stored_index=True, indexed_load=True,
                      split_paths=True, passes=3, proof_name=PROOF)
    generate(DISCOVERY, output, [], 8192, fp_kernels=True, candidate_scan=scanner)
    batch = read(output / "expansion.json")
    after = dict(batch["locations"])
    rounds = read(output / PROOF)["rounds"]
    roots = {p for step in rounds for p in step["roots"]}
    if (batch["pending"] or not roots <= after.keys() or 0x0c091a40 not in roots
            or not dict(before["locations"]).items() <= after.items() or before["gaps"] != batch["gaps"]):
        raise ValueError("Incomplete Setup expansion or changed baseline")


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
                raise ValueError("Setup generation differs")
            print(f"Matched {len(expected)} source hashes and candidate evidence")
    else:
        build(OUTPUT)
