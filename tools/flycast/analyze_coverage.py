"""Validate and summarize schema-2 dynarec block-entry coverage.

An entered block's source span is candidate code, not an instruction-retirement trace.
"""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
from pathlib import Path


def lines(path):
    with path.open(encoding="utf-8") as stream:
        yield from stream


def analyze(directory, binary_path, reference=None):
    event_path = directory / "coverage-events.jsonl"
    binary = binary_path.read_bytes()
    blocks, entered, hits, edges, edge_hits, prefix = {}, {}, {}, {}, {}, []
    counts = Counter()
    header = end = None
    last_frame = None
    for number, line in enumerate(lines(event_path), 1):
        try:
            event = json.loads(line)
        except ValueError as error:
            raise ValueError(f"Invalid/incomplete JSON at line {number}") from error
        if end is not None:
            raise ValueError("Data after end marker")
        kind = event["type"]
        if number == 1 and (kind != "header" or event.get("schema") != 2 or event.get("mode") != "dynarec_block_entry"):
            raise ValueError("Unsupported coverage header")
        counts[kind] += 1
        if kind == "header":
            if header is not None:
                raise ValueError("Repeated header")
            header = event
        elif kind == "compiled":
            if event["id"] in blocks or event["id"] <= 0:
                raise ValueError("Repeated/invalid compilation ID")
            source = bytes.fromhex(event["source_hex"])
            if event["size"] & 1 or (source and len(source) != event["size"]):
                raise ValueError("Invalid block source size")
            blocks[event["id"]] = event
        elif kind in ("entered", "block_hits", "entry_prefix"):
            if event["id"] not in blocks:
                raise ValueError("Unknown compilation ID")
            if kind == "entry_prefix":
                prefix.append(event)
            else:
                collection = entered if kind == "entered" else hits
                if event["id"] in collection:
                    raise ValueError(f"Repeated {kind} record")
                collection[event["id"]] = event
        elif kind in ("edge", "edge_hits"):
            if event["from_id"] not in blocks or event["to_id"] not in blocks or event["kind"] not in (0, 1, 2):
                raise ValueError("Invalid edge")
            key = tuple(event[k] for k in ("from_id", "from_pc", "to_id", "to_pc", "kind"))
            collection = edges if kind == "edge" else edge_hits
            if key in collection:
                raise ValueError(f"Repeated {kind}")
            collection[key] = event
        elif kind == "frame":
            last_frame = event
        elif kind == "end":
            end = event
    if header is None:
        raise ValueError("Missing header")
    if end is not None:
        if len(blocks) != end["compiled"] or len(entered) != end["entered"] or len(edges) != end["edges"]:
            raise ValueError("Final counts disagree with records")
        if set(hits) != set(entered) or set(edges) != set(edge_hits):
            raise ValueError("Missing/extra final hit counts")
        if sum(e["hits"] for e in hits.values()) + end["untracked_entries"] != end["entries"]:
            raise ValueError("Entry counts disagree")
    for key in edges:
        if key[0] not in entered or key[2] not in entered:
            raise ValueError("Edge endpoint was not entered")

    matched, mismatched, outside, candidate, start_addresses = set(), set(), set(), set(), set()
    aliases = Counter()
    versions = defaultdict(set)
    dynamic_edges = 0
    for key in edges:
        if key[4] == 0 and (blocks[key[0]]["end_type"] >> 3) == 1:
            dynamic_edges += 1
    for id, entry in entered.items():
        b = blocks[id]
        source = bytes.fromhex(b["source_hex"])
        versions[b["pc"]].add((b["size"], hashlib.sha256(source).hexdigest()))
        aliases[{4: "P1_cached", 5: "P2_uncached", 6: "P3", 7: "P4"}.get(entry["pc"] >> 29, "low") ] += 1
        physical = b["physical"]
        if physical < 0:
            continue
        start_addresses.add(physical)
        for offset in range(0, len(source), 2):
            address = physical + offset
            candidate.add(address)
            image_offset = address - 0x0c010000
            if 0 <= image_offset < len(binary) - 1:
                (matched if source[offset:offset+2] == binary[image_offset:image_offset+2] else mismatched).add(address)
            else:
                outside.add(address)
    comparisons = None
    if reference is not None:
        observed = set()
        for line in lines(reference):
            e = json.loads(line)
            if e["type"] == "fetch" and e["physical"] >= 0:
                observed.add(e["physical"])
        comparisons = {
            "interpreter_unique_physical_fetches": len(observed),
            "interpreter_fetches_within_entered_source_spans": len(observed & candidate),
            "interpreter_fetches_outside_entered_source_spans": len(observed - candidate),
            "note": "Runs may visit different paths; overlap is corroboration, not equivalence or retirement proof.",
        }
    log_path = directory / "flycast.log"
    emulator_errors = [line for line in lines(log_path) if "Flycast has stopped:" in line] if log_path.exists() else []
    return {
        "schema": 2, "complete": end is not None,
        "caps_reached": bool(end and any(end[k] for k in ("compile_drops", "edge_drops", "untracked_entries", "source_drops", "disc_drops", "exception_drops"))),
        "recording_error": bool(emulator_errors or (end and end["snapshot_failed"])),
        "emulator_stop_errors": emulator_errors,
        "trace_sha256": hashlib.sha256(event_path.read_bytes()).hexdigest(),
        "main_image_sha256": hashlib.sha256(binary).hexdigest(),
        "compiled_versions": len(blocks), "entered_versions": len(entered),
        "compiled_but_not_entered_versions": len(set(blocks) - set(entered)),
        "unique_transitions": len(edges), "dynamic_exit_transitions": dynamic_edges,
        "interrupt_transitions": sum(k[4] == 1 for k in edges),
        "exception_transitions": sum(k[4] == 2 for k in edges),
        "unique_physical_block_starts": len(start_addresses),
        "candidate_halfword_addresses": len(candidate),
        "candidate_main_matching_halfwords": len(matched),
        "candidate_main_mismatching_halfwords": len(mismatched),
        "candidate_outside_main_halfwords": len(outside),
        "first_entry_alias_counts": dict(aliases),
        "addresses_with_multiple_source_variants": {f"0x{pc:08x}": len(v) for pc, v in versions.items() if len(v) > 1},
        "record_counts": dict(counts), "last_frame": last_frame, "end": end,
        "entry_prefix": [{"id": p["id"], "pc": f"0x{p['pc']:08x}", "sequence": p["sequence"]} for p in prefix[:32]],
        "interpreter_comparison": comparisons,
        "limits": [
            "An entry does not establish that every instruction in the block completed.",
            "Source bytes are side-effect-free RAM reads at compilation; non-RAM bytes may be unavailable.",
            "Each compilation has a fresh ID, including identical recompilations after a cache reset.",
            "Multiple source variants at one address can reflect different block extents; they do not alone prove modified code.",
            "Edges connect observed block entries and retain actual virtual PCs; kind labels an intervening interrupt or exception.",
            "Only the x64 Flycast backend is instrumented. Controller replay and a full-race completeness proof are not provided.",
        ],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace_directory", type=Path)
    parser.add_argument("--binary", type=Path, default=Path(__file__).resolve().parents[2] / "private/files/1ST_READ.BIN")
    parser.add_argument("--interpreter-trace", type=Path)
    args = parser.parse_args()
    report = analyze(args.trace_directory, args.binary, args.interpreter_trace)
    output = args.trace_directory / "coverage-summary.json"
    output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({k: report[k] for k in ("complete", "caps_reached", "recording_error", "compiled_versions", "entered_versions", "unique_transitions", "dynamic_exit_transitions", "candidate_main_matching_halfwords", "candidate_main_mismatching_halfwords")}, indent=2))
    print(f"Full report: {output}")


if __name__ == "__main__":
    main()
