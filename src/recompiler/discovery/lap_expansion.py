"""Extend Driving Data to saved lap formatting, Data Analysis and Replay."""
import argparse
from functools import partial
from pathlib import Path
import tempfile

from driving_data_expansion import OUTPUT as PREVIOUS, callbacks
from expand import generate
from proactive import find_roots
from roots import read
from save_expansion import DISCOVERY, STATIC, clone
from track_expansion import sources

WORK = STATIC / "saved-lap-v1"
OUTPUT = WORK / "generated"
PROOF = "lap-candidates.json"


def build(output):
    before = read(PREVIOUS / "expansion.json")
    clone(output, PREVIOUS)
    previous = dict(before["locations"])
    scanner = partial(find_roots, copied_index=True, stored_index=True, indexed_load=True,
                      split_paths=True, edge_guards=True, wide_switches=True, fp_moves=True,
                      extra_candidates=partial(callbacks, previous=previous), passes=6, proof_name=PROOF)
    generate(DISCOVERY, output, [], 32768, fp_kernels=True, candidate_scan=scanner)
    batch = read(output / "expansion.json")
    after = dict(batch["locations"])
    rounds = read(output / PROOF)["rounds"]
    roots = {p for step in rounds for p in step["roots"]}
    if (batch["pending"] or not roots <= after.keys() or not {0x0c106240, 0x0c105860, 0x0c0cad60, 0x0c0cae00} <= roots
            or not previous.items() <= after.items() or before["gaps"] != batch["gaps"]):
        raise ValueError("Incomplete saved lap expansion or changed baseline")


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
                raise ValueError("Saved lap generation differs")
            print(f"Matched {len(expected)} source hashes and candidate evidence")
    else:
        build(OUTPUT)
