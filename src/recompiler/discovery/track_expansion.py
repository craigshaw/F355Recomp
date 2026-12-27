"""Extend the native save generation using closed US Arcade course traces."""
import argparse
from pathlib import Path
import tempfile

from expand import captured_seeds, checked_coverage, generate
from roots import ROOT, digest, identity, jsonl, physical, read
from save_expansion import DISCOVERY, OUTPUT as SAVES, STATIC, TRACES, clone, supplement, unmapped, write

WORK = STATIC / "native-tracks-v1"
OUTPUT = WORK / "generated"
STOP = TRACES / "20261223T202522Z-standalone-stop-0c09dbc0/static-report.json"
COURSES = {
    "short": "20261223T205230233Z",
    "monza": "20261223T205259489Z",
    "sugo": "20261223T205340322Z",
    "suzuka": "20261223T205339896Z",
    "beach": "20261223T205301172Z",
}
DRIVES = {
    "short-drive": "20261223T210430176Z",
    "monza-drive": "20261223T210429794Z",
    "sugo-drive": "20261223T210430454Z",
    "suzuka-drive": "20261223T210429929Z",
    "beach-drive": "20261223T210429247Z",
}


def course_roots(unseen, stop):
    if stop not in unseen or len(unseen) > 8192:
        raise ValueError("Missing track stop or excessive discovery span")
    starts = sorted(p for p in unseen if p != stop and p - 2 not in unseen)
    return [stop, *starts]


def capture(name, stamp, frames):
    trace = TRACES / (stamp + "-coverage-track-" + name)
    run = read(trace / "run.json")
    path = trace / "coverage-events.jsonl"
    events = checked_coverage(jsonl(path))
    if (read(trace / "process-exit.json")["exit_code"] != 0
            or run["menu_plan_sha256"] != identity(WORK / (name + ".bin"))["sha256"]
            or run["frame_limit"] != frames or events[-1]["frames"] not in (frames, frames+1)):
        raise ValueError(f"Incomplete or unexpected course capture for {name}")
    return events, identity(path)


def extend(output, runs, stop, frames, manifest):
    evidence = output / manifest
    mapped = set()

    def candidates(nodes, image, size):
        base = read(ROOT / read(SAVES / "generation.json")["original_generation"]["path"])
        admitted = dict(base["locations"]).keys() | dict(read(output / "expansion.json")["locations"]).keys()
        unseen = set()
        captures = {}
        for name, stamp in runs.items():
            events, captures[name] = capture(name, stamp, frames)
            unseen.update(unmapped(events, nodes, image, size))
            mapped.update(captured_seeds(events, nodes, admitted))
        roots = course_roots(unseen, physical(read(stop)["stop"]["pc"]))
        write(evidence, dict(captures=captures, unmapped=len(unseen), starts=len(roots)))
        return roots

    roots = supplement(output, candidates, stop, evidence)
    generate(DISCOVERY, output, roots + sorted(mapped), 16384, fp_kernels=True)
    record = read(output / "expansion.json")
    if record["pending"] or roots[0] not in dict(record["locations"]):
        raise ValueError("Track generation failed to cover the observed stop")


def build(output):
    clone(output, SAVES)
    extend(output, COURSES, STOP, 5120, "course-captures.json")
    extend(output, DRIVES, WORK / "drive-stop.json", 8360, "drive-captures.json")
    # The strict Sugo route reached a different branch from its discovery
    # capture. Verify the unfetched opcode against the executable before
    # following connected edges from the actual stop.
    generate(DISCOVERY, output, [0x0c05df20], 8192, frontier=WORK / "sugo-stop.json", fp_kernels=True)
    record = read(output / "expansion.json")
    if record["pending"] or 0x0c05df20 not in dict(record["locations"]):
        raise ValueError("Unresolved Sugo stop")


def sources(folder):
    manifest = read(folder / "sources.json")["files"]
    for entry in manifest:
        if digest(folder / Path(entry["path"]).name) != entry["sha256"]:
            raise ValueError(f"Changed source {entry['path']}")
    return [(Path(e["path"]).name, e["sha256"]) for e in manifest]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    if args.verify:
        with tempfile.TemporaryDirectory(dir=WORK) as temp:
            staging = Path(temp) / "generated"
            build(staging)

            expected = sources(OUTPUT)
            if sources(staging) != expected:
                raise ValueError("Track generation differs")
            print(f"Matched {len(expected)} source hashes")
    else:
        build(OUTPUT)
