"""Rebuild the isolated two-batch Save Game expansion from private discovery inputs."""
import argparse
import json
from pathlib import Path
import shutil
import tempfile

from expand import checked_coverage, discover_frontier, generate, validate_constant_image
from map import decoder, exact_constants
from roots import ROOT, BASE, identity, jsonl, physical, read, verify_build

STATIC = ROOT / "private/recomp/static-v1"
DISCOVERY = STATIC / "race-cycle/bootstrap-host-discovery"
OUTPUT = STATIC / "native-saves-v1/generated"
TRACES = ROOT / "private/traces"
STOP = TRACES / "20261223T185839278Z-baseline-saves-menuA/static-report.json"
COVERAGE = TRACES / "20261223T190120893Z-coverage-saves-covB/coverage-events.jsonl"
XTRCT = [0x0c104e0e, 0x0c104e16]


def write(path, record):
    path.write_text(json.dumps(record, indent=2) + "\n")


def clone(output, source=STATIC / "feasibility/generated"):
    shutil.copytree(source, output)
    for file in ("sources.json", "expansion.json"):
        record = read(output / file)
        entries = record["files"] if file == "sources.json" else [
            record[k] for k in ("graph", "extra_map", "supplemental_fp")]
        for entry in entries:
            copied = identity(output / Path(entry["path"]).name)
            if copied["sha256"] != entry["sha256"]:
                raise ValueError("Changed retained generation input")
            entry.update(copied)
        write(output / file, record)


def unmapped(events, nodes, image, size):
    """Unmapped halfwords in byte-matched main-image blocks."""
    unseen = set()
    for event in events:
        if event["type"] != "compiled" or event["mmu"]:
            continue
        pc = physical(event["pc"])
        chunk = bytes.fromhex(event["source_hex"])
        if pc is None or pc < BASE or pc + len(chunk) > BASE + size:
            continue
        if len(chunk) % 2 or image[pc-BASE:pc-BASE+len(chunk)] != chunk:
            continue
        unseen.update(k for k in range(pc, pc + len(chunk), 2) if k not in nodes)
    return unseen


def candidates(nodes, image, size):
    """First halfword of each unmapped span in byte-matched main-image blocks."""
    unseen = unmapped(checked_coverage(jsonl(COVERAGE)), nodes, image, size)
    roots = sorted(pc for pc in unseen if pc-2 not in unseen)
    if len(roots) != 199 or len(unseen) > 8192:
        raise ValueError("Unexpected save discovery capture")
    return roots


def supplement(output, find_roots=candidates, stop_path=STOP, coverage=COVERAGE):
    inputs = read(DISCOVERY / "manifest.json")
    helper = ROOT / "build/recomp/static-analysis/Release/f355_analysis.exe"
    meta = verify_build(DISCOVERY / "f355_analysis-build.json", helper)
    if meta["upstream"] != read(DISCOVERY / "map-summary.json")["upstream"]:
        raise ValueError("Decoder revision differs")
    mapping = inputs["constant_mapping"]
    main, constants = (ROOT / e["path"] for e in (inputs["image"], mapping["image"]))
    if identity(main) != inputs["image"] or identity(constants) != mapping["image"]:
        raise ValueError("Changed discovery image")
    image = main.read_bytes()
    regions = validate_constant_image(image, inputs["regions"], constants.read_bytes(), mapping["physical"])
    record = read(output / "expansion.json")
    path = output / "expansion-map.json"
    supplement = read(path)
    extra = {n["pc"]: n for n in supplement["nodes"]}
    nodes = {n["pc"]: n for n in jsonl(DISCOVERY / "code-map.jsonl.gz")}
    nodes.update(extra)
    roots = find_roots(nodes, image, inputs["regions"][0]["size"])
    report = read(stop_path)
    stop = report["stop"]
    if (report["policy"] != "strict" or not report["armed"] or report["declined"] or report["stale"]
            or physical(stop["pc"]) != roots[0]):
        raise ValueError("Expected strict native frontier")
    prior = [pc for e in supplement["evidence"] for pc in [e["root"], *e.get("candidate_roots", [])]]
    prior.extend(e["target"] for e in supplement["literal_candidates"])
    literals = {p for row in jsonl(DISCOVERY / "literals.jsonl")
                for p in range(row["pc"], row["pc"] + row["size"], 2)}
    # These seeds were corroborated by the closed coverage run. The manual
    # frontier candidate limit still applies to caller-supplied addresses.
    added, gaps = discover_frontier(nodes, image, inputs["regions"], decoder(helper), stop, literals,
        limit=16384, supplemental=extra, prior_roots=prior + roots[1:], constant_regions=regions,
        constants=lambda queries: exact_constants(helper, constants, queries, mapping["physical"]))
    extra.update(added)
    supplement["nodes"] = [extra[p] for p in sorted(extra)]
    supplement["evidence"].append(dict(report=identity(stop_path), root=roots[0], opcode=stop["opcode"],
        candidate_roots=roots[1:], helper=identity(helper), coverage=identity(coverage), gaps=gaps))
    write(path, supplement)
    record["extra_map"] = identity(path)
    write(output / "expansion.json", record)
    return roots


def build(output):
    clone(output)
    roots = supplement(output)
    # Keep graph indices identical to the tested build, which gained XTRCT
    # after the first 5,947 locations had already been compiled.
    generate(DISCOVERY, output, roots, 16384, coverage_path=COVERAGE, fp_kernels=True, deferred=XTRCT)
    generate(DISCOVERY, output, XTRCT, 8192, coverage_path=COVERAGE, fp_kernels=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verify", action="store_true", help="Regenerate separately and compare every source")
    args = parser.parse_args()
    if args.verify:
        with tempfile.TemporaryDirectory(dir=OUTPUT.parent) as temp:
            staging = Path(temp) / "generated"
            build(staging)
            def sources(folder):
                return [(Path(e["path"]).name, e["sha256"]) for e in read(folder / "sources.json")["files"]]
            if sources(staging) != sources(OUTPUT):
                raise ValueError("Save generation differs")
            print(f"Matched {len(sources(OUTPUT))} source hashes")
    else:
        build(OUTPUT)
