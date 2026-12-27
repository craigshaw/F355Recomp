"""Compare completed coverage runs by addresses, never by run-local compilation IDs."""
import argparse
import json
from pathlib import Path

from analyze_coverage import analyze, lines


def observations(events, binary):
    blocks, entered, transitions = {}, set(), set()
    for event in events:
        if event["type"] == "compiled":
            blocks[event["id"]] = event
        elif event["type"] == "entered":
            entered.add(event["id"])
        elif event["type"] == "edge":
            # Address-level comparison deliberately merges source versions/FPSCR contexts.
            transitions.add((event["from_pc"], event["to_pc"], event["kind"]))
    starts, candidates, main_matches = set(), set(), set()
    for block_id in entered:
        block = blocks[block_id]
        physical = block["physical"]
        if physical < 0:
            continue
        starts.add(physical)
        source = bytes.fromhex(block["source_hex"])
        for offset in range(0, len(source), 2):
            address = physical + offset
            candidates.add(address)
            image_offset = address - 0x0c010000
            if 0 <= image_offset < len(binary) - 1 and source[offset:offset+2] == binary[image_offset:image_offset+2]:
                main_matches.add(address)
    return {"physical_block_starts": starts, "candidate_halfword_addresses": candidates,
            "main_matching_halfword_addresses": main_matches,
            "virtual_address_transitions": transitions}


def differences(baseline, current):
    return {"baseline": len(baseline), "current": len(current),
            "shared": len(baseline & current), "added": len(current - baseline),
            "baseline_only": len(baseline - current), "union": len(baseline | current)}


def ranges(addresses):
    result = []
    for address in sorted(addresses):
        if result and result[-1][1] == address:
            result[-1][1] = address + 2
        else:
            result.append([address, address + 2])
    return [{"start": f"0x{start:08x}", "end_exclusive": f"0x{end:08x}",
             "halfwords": (end - start) // 2} for start, end in result]


def compare(baseline, current, binary_path):
    binary = binary_path.read_bytes()
    inputs, evidence = [], []
    for directory in (baseline, current):
        report = analyze(directory, binary_path)
        if not report["complete"] or report["caps_reached"] or report["recording_error"]:
            raise ValueError(f"Cannot compare incomplete, capped or failed capture: {directory}")
        manifest_path = directory / "run.json"
        manifest = json.loads(manifest_path.read_text(encoding="utf-8-sig")) if manifest_path.exists() else {}
        metrics_path = directory / "metrics.json"
        metrics = json.loads(metrics_path.read_text(encoding="utf-8-sig")) if metrics_path.exists() else None
        inputs.append({"directory": str(directory.resolve()), "trace_sha256": report["trace_sha256"],
                       "disc_sha256": manifest.get("disc_sha256"),
                       "executable_sha256": manifest.get("executable_sha256"), "metrics": metrics,
                       "source_mismatching_main_halfwords": report["candidate_main_mismatching_halfwords"]})
        evidence.append(observations((json.loads(line) for line in lines(directory / "coverage-events.jsonl")), binary))
    if inputs[0]["disc_sha256"] and inputs[1]["disc_sha256"] and inputs[0]["disc_sha256"] != inputs[1]["disc_sha256"]:
        raise ValueError("Run manifests identify different disc images")
    old, new = evidence
    return {"schema": 1, "baseline": inputs[0], "current": inputs[1],
            "sets": {name: differences(old[name], new[name]) for name in old},
            "new_main_matching_ranges": ranges(new["main_matching_halfword_addresses"] - old["main_matching_halfword_addresses"]),
            "limits": [
                "Source spans are candidate code; block entry does not prove instruction retirement.",
                "Physical address sets merge aliases, recompilations and source versions.",
                "Virtual transitions retain actual entry PCs and interrupt/exception kind, but merge source versions and CPU contexts.",
                "A new address was absent from this baseline; its first observed session does not identify its gameplay purpose.",
                "This is visited-path overlap, not a whole-game coverage percentage or deterministic replay comparison.",
            ]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("current", type=Path)
    parser.add_argument("--binary", type=Path, default=Path(__file__).resolve().parents[2] / "private/files/1ST_READ.BIN")
    parser.add_argument("--output", type=Path, help="Default: current/coverage-comparison.json")
    args = parser.parse_args()
    report = compare(args.baseline, args.current, args.binary)
    output = args.output or args.current / "coverage-comparison.json"
    output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report["sets"], indent=2))
    print(f"Full report: {output}")


if __name__ == "__main__":
    main()
