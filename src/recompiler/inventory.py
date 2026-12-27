"""Build a provenance-preserving inventory from validated Flycast coverage captures."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import sys

from sh4 import decode, block, signed

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/flycast"))
from analyze_coverage import analyze, lines

TABLE_HASH = "69ab57e165b3dab53ded5837191535d39b83d40026f9a0e93c66120ec37b1ae7"


def opcode_table(path):
    raw = path.read_bytes()
    if hashlib.sha256(raw).hexdigest() != TABLE_HASH:
        raise ValueError("Unexpected Flycast opcode table; review the pinned source first")
    text = raw.decode()
    masks = {name: int(value, 16) for name, value in re.findall(r"#define (Mask_\w+) (0x[0-9A-Fa-f]+)", text)}
    rows = re.findall(r',\s*(Mask_\w+)\s*,\s*(0x[0-9A-Fa-f]+)\s*,\s*(\w+)\s*,\s*"([^"]*)"', text)
    if len(rows) < 150:
        raise ValueError("Incomplete opcode-table parse")
    table = [None] * 65536
    for mask, value, flags, name in rows:
        mask, value = masks[mask], int(value, 16)
        # Iterate the free bits, matching the pinned table's overwrite order.
        free = [bit for bit in range(16) if not (mask >> bit) & 1]
        for combination in range(1 << len(free)):
            op = value
            for j, bit in enumerate(free):
                op |= ((combination >> j) & 1) << bit
            table[op] = (name, flags)
    return table


def describe(pc, op, table):
    result = decode(pc, op).json()
    name, flags = table[op] or ("unknown", "Invalid")
    result["format"] = name
    result["flycast_flags"] = flags
    result["aot_supported"] = result["kind"] != "unsupported"
    result["delay_slot"] = False
    if op >> 12 in (10, 11):
        result.update(target=(pc + 4 + signed(op & 4095, 12)*2) & 0xffffffff,
                      flow="call" if op >> 12 == 11 else "branch", delayed=True)
    elif op & 0xff00 in (0x8900, 0x8b00, 0x8d00, 0x8f00):
        delayed = bool(op & 0x0400)
        result.update(target=(pc+4+signed(op & 255, 8)*2) & 0xffffffff,
                      flow="conditional", delayed=delayed,
                      fallthrough=(pc+(4 if delayed else 2)) & 0xffffffff)
    elif op in (0x000b, 0x002b):
        result.update(flow="return" if op == 11 else "exception_return", delayed=True)
    elif op & 0xf0ff in (0x400b, 0x0003, 0x402b, 0x0023):
        result.update(flow="indirect_call" if op & 0xf0ff in (0x400b, 0x0003) else "indirect", delayed=True)
    elif "Branch" in flags or "RWPC" in flags or "ReadWritePC" in flags:
        result["flow"] = "special"
    return result


def build(captures, binary_path, output):
    output.mkdir(parents=True, exist_ok=False)
    table = opcode_table(ROOT / "third_party/flycast/core/hw/sh4/sh4_opcode_list.cpp")
    variants, records, summaries = {}, [], []
    transitions = set()
    for run_index, directory in enumerate(captures):
        summary = analyze(directory, binary_path)
        if not summary["complete"] or summary["caps_reached"] or summary["recording_error"]:
            raise ValueError(f"Invalid capture: {directory}")
        summaries.append({"directory": str(directory.resolve()), "sha256": summary["trace_sha256"]})
        compiled, entered, edges = {}, {}, []
        for line in lines(directory / "coverage-events.jsonl"):
            e = json.loads(line)
            if e["type"] == "compiled": compiled[e["id"]] = e
            elif e["type"] == "entered": entered[e["id"]] = e
            elif e["type"] == "edge": edges.append(e)
        ids = {}
        for local_id, entry in entered.items():
            b = compiled[local_id]
            key = tuple(b[k] for k in ("pc", "physical", "fpscr", "mmu", "source_hex", "size", "end_type", "branch", "next"))
            if key not in variants:
                variants[key] = len(records)
                row = {k: b[k] for k in ("pc", "physical", "fpscr", "mmu", "source_hex", "size", "end_type", "branch", "next")}
                row.update(id=len(records), observations=[], first_entry_aliases=[])
                records.append(row)
            identity = ids[local_id] = variants[key]
            row = records[identity]
            row["observations"].append([run_index, local_id])
            if entry["pc"] not in row["first_entry_aliases"]: row["first_entry_aliases"].append(entry["pc"])
        for e in edges:
            transitions.add((ids[e["from_id"]], e["from_pc"], ids[e["to_id"]], e["to_pc"], e["kind"]))
    forms, unsupported = Counter(), Counter()
    eligible = known = total = 0
    binary = binary_path.read_bytes()
    for row in records:
        source = bytes.fromhex(row["source_hex"])
        offset = row["physical"] - 0x0c010000
        row["origin"] = "main_image_match" if source and 0 <= offset and offset+len(source) <= len(binary) and binary[offset:offset+len(source)] == source else "unclassified"
        row["instructions"] = [describe(row["pc"]+i, int.from_bytes(source[i:i+2], "little"), table) for i in range(0,len(source),2)]
        previous_delayed = False
        for instruction in row["instructions"]:
            instruction["delay_slot"] = previous_delayed
            previous_delayed = instruction["delayed"]
            total += 1
            forms[instruction["format"]] += 1
            known += instruction["format"] != "unknown"
            if not instruction["aot_supported"]: unsupported[instruction["format"]] += 1
        try:
            if row["mmu"]: raise ValueError("MMU-enabled context")
            block(row["pc"],source)
            row["aot_block_eligible"] = True
            eligible += 1
        except ValueError as error:
            row.update(aot_block_eligible=False, aot_rejection=str(error))
    with (output / "blocks.jsonl").open("w", encoding="utf-8") as stream:
        for row in records: stream.write(json.dumps(row, separators=(",",":"))+"\n")
    with (output / "transitions.jsonl").open("w", encoding="utf-8") as stream:
        for values in sorted(transitions):
            stream.write(json.dumps(dict(zip(("from_id","from_pc","to_id","to_pc","kind"),values)))+"\n")
    report = {"schema":1, "captures":summaries, "main_image_sha256":hashlib.sha256(binary).hexdigest(),
              "opcode_table_sha256":TABLE_HASH, "block_variants":len(records), "transitions":len(transitions),
              "candidate_instruction_occurrences":total, "recognized_occurrences":known,
              "aot_eligible_block_variants":eligible, "forms":dict(forms.most_common()), "unsupported_forms":dict(unsupported.most_common()),
              "limits":["Source spans are candidates, not instruction retirement or recovered functions.",
                        "Variant keys retain virtual/physical addresses, FPSCR, MMU, bytes and block-exit metadata.",
                        "Eligibility is a syntactic subset check, not proof that runtime memory accesses are supported.",
                        "Non-main-image bytes remain unclassified; code/data separation outside observed spans is unknown.",
                        "Opcode names describe pinned Flycast forms; FP register interpretation also depends on FPSCR."]}
    (output / "inventory.json").write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
    print(json.dumps({k:report[k] for k in ("block_variants","transitions","candidate_instruction_occurrences","recognized_occurrences","aot_eligible_block_variants")},indent=2))


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures",nargs="+",type=Path)
    parser.add_argument("--binary",type=Path,default=ROOT/"private/files/1ST_READ.BIN")
    parser.add_argument("--output",type=Path,required=True)
    args=parser.parse_args()
    build(args.captures,args.binary,args.output)
