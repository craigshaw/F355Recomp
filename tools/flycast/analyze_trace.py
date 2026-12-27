"""Summarize a research trace; match observed halfwords to the audited main image.

Coverage is evidence from one run, never proof that unobserved bytes are data.
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path


def ranges(addresses):
    result = []
    for address in sorted(addresses):
        if result and address == result[-1][1]:
            result[-1][1] += 2
        else:
            result.append([address, address + 2])
    return [[f"0x{start:08x}", f"0x{end:08x}"] for start, end in result]


def analyze(events_path, binary_path):
    binary = binary_path.read_bytes()
    counts, aliases = Counter(), Counter()
    pcs, physical, matching, mismatching, outside = set(), set(), set(), set(), set()
    changed, startup, edges = [], [], []
    mmu_count = unmapped = 0
    header = end = None
    with events_path.open(encoding="utf-8") as stream:
        for line_number, line in enumerate(stream, 1):
            try:
                event = json.loads(line)
            except ValueError as error:
                raise ValueError(f"Invalid/incomplete JSON at line {line_number}") from error
            kind = event["type"]
            counts[kind] += 1
            if kind == "header":
                if line_number != 1 or event.get("schema") != 1:
                    raise ValueError("Unsupported/misplaced trace header")
                header = event
            elif kind == "end":
                end = event
            elif end is not None:
                raise ValueError("Events after end marker")
            elif kind == "startup":
                startup.append({**event, "pc": f"0x{event['pc']:08x}", "op": f"0x{event['op']:04x}"})
            elif kind == "flow":
                edges.append([event["from"], event["to"]])
            elif kind == "fetch":
                pc, op, phys = event["pc"], event["op"], event["physical"]
                if pc & 1 or not 0 <= op <= 65535:
                    raise ValueError(f"Invalid instruction at line {line_number}")
                pcs.add(pc)
                aliases[{4: "P1_cached", 5: "P2_uncached", 6: "P3", 7: "P4"}.get(pc >> 29, f"low-area-{pc >> 29}")] += 1
                mmu_count += bool(event["mmu"])
                if event["changed"]:
                    changed.append({"pc": f"0x{pc:08x}", "op": f"0x{op:04x}", "sequence": event["sequence"]})
                if phys < 0:
                    unmapped += 1
                    continue
                physical.add(phys)
                offset = phys - 0x0c010000
                if 0 <= offset < len(binary) - 1:
                    expected = int.from_bytes(binary[offset:offset + 2], "little")
                    (matching if op == expected else mismatching).add(phys)
                else:
                    outside.add(phys)
    if header is None:
        raise ValueError("Missing trace header")
    caps = bool(end and (end["fetch_drops"] or end["edge_drops"] or end["disc_reads"] > header["unique_cap"] or end["exceptions_and_interrupts"] > header["unique_cap"]))
    snapshot_info = {}
    for path in sorted(events_path.parent.glob("*.ram.bin")):
        data = path.read_bytes()
        snapshot_info[path.name] = {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}
    return {
        "trace": str(events_path.resolve()), "trace_sha256": hashlib.sha256(events_path.read_bytes()).hexdigest(),
        "main_image_sha256": hashlib.sha256(binary).hexdigest(), "header": header,
        "complete": end is not None, "end": end, "caps_reached": caps, "record_counts": dict(counts),
        "unique_virtual_pcs": len(pcs), "unique_direct_physical_pcs": len(physical),
        "alias_observations": dict(aliases), "mmu_enabled_observations": mmu_count,
        "unresolved_physical_observations": unmapped,
        "main_matching_halfword_addresses": len(matching), "main_mismatching_halfword_addresses": len(mismatching),
        "outside_main_halfword_addresses": len(outside),
        "main_matching_ranges_end_exclusive": ranges(matching),
        "main_mismatching_ranges_end_exclusive": ranges(mismatching),
        "outside_main_ranges_end_exclusive": ranges(outside),
        "observed_opcode_changes": changed,
        "uncached_startup_target_seen": 0xac010018 in pcs,
        "observed_main_entry_pc": startup[0]["pc"] if startup else None,
        "uncached_startup_flow_seen": any([source, 0xac010018] in edges for source in (0x8c01000c, 0xac01000c)),
        "startup": startup, "snapshots": snapshot_info,
        "limits": [
            "Interpreter fetches, including delay slots and instructions that may subsequently fault; not retirement counts.",
            "Flow records connect successive nonsequential fetches; they are not a recovered call graph.",
            "Main-image matching assumes physical load address 0x0c010000. Unobserved bytes remain unclassified.",
            "Opcode changes detect fetched differences only, not every memory write or overlay load.",
            "RAM/architectural-register snapshots omit devices, cache state and TLBs; they are not save states.",
            "HLE BIOS execution is an emulator reference, not a hardware correctness proof.",
        ],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace_directory", type=Path)
    parser.add_argument("--binary", type=Path, default=Path(__file__).resolve().parents[2] / "private/files/1ST_READ.BIN")
    args = parser.parse_args()
    report = analyze(args.trace_directory / "events.jsonl", args.binary)
    output = args.trace_directory / "coverage.json"
    output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    brief = {key: report[key] for key in ("complete", "caps_reached", "unique_virtual_pcs", "main_matching_halfword_addresses", "main_mismatching_halfword_addresses", "outside_main_halfword_addresses", "uncached_startup_target_seen", "uncached_startup_flow_seen")}
    print(json.dumps(brief, indent=2))
    print(f"Full report: {output}")


if __name__ == "__main__":
    main()
