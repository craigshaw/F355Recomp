"""Re-emit eligible driving regions by capability without changing the retained generation."""
import argparse
from collections import Counter
import json
import re
from pathlib import Path

from roots import digest, read
from driving_fast import BRANCHES, driving_unit
from sh4 import decode

WIDTH = 128
INTEGER = set("""
    mov pcload movi postload addi prestore indexload dispstore indexstore store load
    dispload add shll2 and or sts_macl andi mull tst gt eqi pref shll8 hi pop_pr
    shlr16 shlr8 push_pr eq nop stc_sr shar negc shll16 shlr2 shld sub movt neg ori
    addc clrt cmpstr div0s div0u div1 dmulu dt extsb extsw extub extuw gbrstore ge hs
    ldc_dbr ldc_gbr ldc_spc ldc_ssr lds_mach lds_macl lds_pr mova mulsw muluw not pl
    pop_bank pop_dbr pop_gbr pop_mach pop_macl pop_spc pop_ssr pop_vbr push_gbr
    push_mach push_macl push_sgr push_spc push_sr push_ssr push_vbr pz rotcl rotcr
    rotr sett shad shll shlr stc_gbr stc_sgr stc_vbr sts_mach sts_pr subc swapb swapw tas tsti xor xori
""".split())


def addresses(region):
    return region["linear"] + [p for p in (region["branch"], region["slot"]) if p is not None]


def emit(group, ops, *, native, specials=None):
    for region in group:
        pc = region["entry"]
        span = addresses(region)
        if (not span or pc & 1 or pc < 0x0c000000 or span[-1] >= 0x0d000000 or
                span != list(range(pc, pc + 2*len(span), 2))):
            raise ValueError(f"Non-contiguous or invalid code span at {pc:#x}")
        for p in span:
            instruction = decode(p, ops[p], host=True)
            kind = instruction.kind
            if p == region["branch"]:
                if kind not in BRANCHES or instruction.delayed != (region["slot"] is not None):
                    raise ValueError(f"Bad terminal branch at {p:#x}")
            elif kind in BRANCHES and (p == region["slot"] or kind not in {"bt", "bf", "bts", "bfs"}):
                raise ValueError(f"Unexpected control transfer at {p:#x}")
            if kind not in SUPPORTED:
                raise ValueError(f"Unsupported operation {kind} at {p:#x}")
    return driving_unit(group, ops, *(specials or [set() for _ in SPECIAL]), native=native)


SPECIAL = ("onchip_entries", "vram_entries", "poll_entries", "batched_counters")
FLOAT = {"frchg", "fschg", "pop_fpul", "push_fpscr", "sts_fpscr", "external_fp",
         "fmov_indexload", "fmov_indexstore", "fmov_load", "fmov_post", "fmov_pre", "fmov_store"}
SUPPORTED = INTEGER | BRANCHES | FLOAT


def batches(regions):
    for i in range(0, len(regions), WIDTH):
        yield regions[i:i+WIDTH]


def partition(record):
    """Keep connected regions intact. Each dispatch PC has exactly one owner."""
    ops = dict(record["opcodes"])
    special = set().union(*(record[key] for key in SPECIAL))
    native, host, seen = [], [], set()
    reasons, missing = Counter(), Counter()
    for region in record["regions"]:
        pc = region["entry"]
        if pc in seen:
            raise ValueError(f"Duplicate driving entry {pc:#x}")
        seen.add(pc)
        kinds = {decode(p, ops[p], host=True).kind for p in addresses(region)}
        unsupported = kinds - SUPPORTED
        if not unsupported:
            native.append(region)
            continue
        reason = "unsupported"
        host.append(region)
        reasons[reason] += 1
        missing.update(unsupported)
    if special - seen:
        raise ValueError("Specialisation absent from driving regions")
    onchip, vram, poll, counters = [set(record[key]) for key in SPECIAL]
    if onchip & vram or poll & (onchip | vram) or not counters <= onchip:
        raise ValueError("Conflicting driving specialisations")
    return native, host, dict(reasons), dict(sorted(missing.items()))


def publish(path, text):
    if not path.exists() or path.read_text() != text:
        path.write_text(text)


def generate(source, output):
    if source.resolve() == output.resolve():
        raise ValueError("Keep the retained generation intact")
    manifest = source / "sources.json"
    if digest(manifest) != read(source / "generation.json")["manifest"]["sha256"]:
        raise ValueError("Changed AOT manifest")
    hashes = {Path(f["path"]).name: f["sha256"] for f in read(manifest)["files"]}
    record = read(source / "driving-fast.json")
    native, host, reasons, missing = partition(record)
    ops = dict(record["opcodes"])
    specials = [set(record[key]) for key in SPECIAL]

    # Reproduce every original file before moving any region across files.
    originals = []
    for i, group in enumerate(batches(record["regions"])):
        original = source / f"driving-fast-{i:03}.cpp"
        if (hashes.get(original.name) != digest(original) or
                driving_unit(group, ops, *specials) != original.read_text()):
            raise ValueError(f"Retained lowering differs in {original.name}")
        originals.append(original.name)
    if set(originals) != {n for n in hashes if re.fullmatch(r"driving-fast-\d+\.cpp", n)}:
        raise ValueError("Incomplete original driving manifest")

    output.mkdir(parents=True, exist_ok=True)
    cpu_files, host_files = [], []
    for i, group in enumerate(batches(native)):
        name = f"cpu-driving-{i:03}.cpp"
        publish(output / name, emit(group, ops, native=True, specials=specials))
        cpu_files.append(name)
    for i, group in enumerate(batches(host)):
        name = f"host-driving-{i:03}.cpp"
        publish(output / name, driving_unit(group, ops, *specials))
        host_files.append(name)
    declarations = "".join(f'F355_REGION({r["entry"]:x}, {len(addresses(r))})\n' for r in native)
    publish(output / "fast_entries.inc", declarations)
    plan = dict(originals=originals, cpu=cpu_files, host=host_files, migrated=len(native),
                retained=len(host), reasons=reasons, missing=missing, manifest=digest(manifest))
    publish(output / "units.json", json.dumps(plan, indent=2, sort_keys=True) + "\n")
    return plan


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    plan = generate(args.source, args.output)
    print(f'{plan["migrated"]} F355 regions in {len(plan["cpu"])} units, '
          f'{plan["retained"]} host regions in {len(plan["host"])} units')
    print(plan["reasons"])
