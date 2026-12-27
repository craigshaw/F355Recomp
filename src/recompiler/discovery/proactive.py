"""Find callback and bounded switch candidates without a stop report."""
import argparse
from functools import partial
from pathlib import Path
import struct
import tempfile

from expand import generate, literal_load
from roots import ROOT, digest, identity, physical, read
from save_expansion import DISCOVERY, STATIC, clone, write
from suzuka_expansion import OUTPUT as CURRENT
from track_expansion import sources
from sh4 import decode

WORK = STATIC / "proactive-v1"
OUTPUT = WORK / "generated"


def preserves(op, reg):
    """Whitelist integer instructions known to leave this register intact."""
    if op is None:
        return False
    i = decode(0, op)
    if i.kind in ("nop", "tst", "eq", "hi", "hs", "ge", "gt", "mull"):
        return True
    return i.n != reg and i.kind in (
        "mov", "movi", "pcload", "load", "dispload", "indexload", "add", "addi",
        "sub", "extub", "extuw", "extsb", "extsw", "shll2", "shll8", "shll16", "sts_macl")


def call_use(pc, reg, code, slots, *, fp_moves=False):
    """Follow one short setup, including a possible shared call tail."""
    stack = branch = None
    address = pc + 2
    for _ in range(20):
        if address not in code:
            break
        op = code[address]
        i = decode(address, op)
        slot = slots.get(address + 2)
        if i.kind == "jsr" and slot is not None:
            if stack is not None and preserves(slot, 15):
                return dict(kind="stack_callback", call=address, store=stack)
            if stack is None and reg == i.n:
                return dict(kind="direct_call", call=address, branch=branch)
            delay = decode(address + 2, slot)
            if stack is None and delay.kind == "mov" and delay.m == reg and 4 <= delay.n <= 7:
                return dict(kind="argument_copy", call=address, register=delay.n)
            if stack is None and 4 <= reg <= 7 and preserves(slot, reg):
                return dict(kind="argument", call=address)
            break
        if i.flow == "branch" and branch is None and op >> 12 == 10 and preserves(slot, reg) and stack is None:
            branch = address
            address = i.target
            continue
        if i.flow == "conditional" and stack is None:
            if i.delayed and not preserves(slot, reg):
                break
            address += 4 if i.delayed else 2
            continue
        if i.kind == "dispstore" and i.width == 4 and i.n == 15 and i.m == reg and stack is None:
            stack = address
        elif fp_moves and op & 0xf00f == 0xf00c:
            # FMOV FRm,FRn can prepare a float argument without changing
            # an integer function pointer, including at a shared call site.
            pass
        elif not preserves(op, 15 if stack is not None else reg):
            break
        address += 2
    return None


def delayed_bound(entry, reg, code, slots):
    """Find a bound set on the incoming edge of a compare or its index load."""
    # Require a single known predecessor. Include backward branches and
    # BRA/BSR across the entire signed 12-bit displacement range.
    incoming = set()
    if entry - 2 in code:
        return 0
    if entry - 2 in slots:
        incoming.add(entry - 4)
    for pc in range(entry - 4098, entry + 4094, 2):
        op = code.get(pc, 0)
        if op >> 12 in (0xa, 0xb) or op >> 8 in (0x89, 0x8b, 0x8d, 0x8f):
            if decode(pc, op).target == entry:
                incoming.add(pc)
    if len(incoming) != 1:
        return 0
    pc = incoming.pop()
    slot = slots.get(pc + 2, 0)
    if code.get(pc, 0) >> 8 in (0x8d, 0x8f) and slot >> 8 == 0xe0 + reg:
        return slot
    return 0


def copied_guard(mova, index, code, slots):
    """Return the compare and original register for an in-range index copy."""
    branch = code.get(mova - 8, 0)
    if (branch == 0x8f02 and code.get(mova - 4, 0) >> 12 == 0xa
            and slots.get(mova - 2) == 0x0009):
        # BF/S executes the copy in its delay slot before jumping to MOVA.
        copy = slots.get(mova - 6, 0)
        compare = mova - 10
    elif code.get(mova - 6, 0) >> 8 == 0x8d:
        # BT/S branches to the default. The copy is on the fallthrough.
        copy = code.get(mova - 2, 0)
        compare = mova - 8
        if not preserves(slots.get(mova - 4), (copy >> 4) & 15):
            return
    else:
        return
    if copy & 0xff0f == 0x6003 + 256 * index:
        return compare, (copy >> 4) & 15


def switch_table(pc, code, slots, image, main, *, copied_index=False, stored_index=False, indexed_load=False,
                 split_paths=False, edge_guards=False, wide_switches=False):
    """Recover MOVA/BRAF case offsets only behind a local unsigned bound."""
    jump = code.get(pc, 0)
    reg = (jump >> 8) & 15
    unsigned = code.get(pc - 2, 0) & 0xfffe == 0x600c + 0x110 * reg
    load_pc = pc - (4 if unsigned else 2)
    load = code.get(load_pc, 0)
    if unsigned and (code[pc - 2] ^ load) & 1:
        return
    if jump & 0xf0ff != 0x0023 or load & 0xf00e != 0x000c or (jump ^ load) & 0xf00:
        return
    index = (load >> 4) & 15
    width = 1 + (load & 1)
    if not index or (width == 2 and code.get(load_pc - 2) != 0x300c + 0x110 * index):
        return
    mova = load_pc - 2 * width
    op = code.get(mova, 0)
    if op >> 8 != 0xc7:
        return
    # BT default or BF in_range followed by BRA default. Only allow delayed
    # forms when the slot preserves the index on the dispatch path.
    slot = slots.get(mova - 2)
    # MOV.L Rindex,@(disp,Rn) saves the index without changing it.
    saves_index = stored_index and slot is not None and slot & 0xf0f0 == 0x1000 + 16 * index
    copied = copied_guard(mova, index, code, slots) if edge_guards else None
    if copied:
        compare, index = copied
    elif edge_guards and code.get(mova - 4, 0) >> 8 == 0x8d and slot is not None and slot & 0xf0ff == 0xf08d:
        compare = mova - 6  # FLDI0 only changes a floating-point register.
    elif code.get(mova - 2, 0) >> 8 == 0x89:
        compare = mova - 4
    elif code.get(mova - 4, 0) >> 8 == 0x8d and (preserves(slot, index) or saves_index):
        compare = mova - 6
    elif code.get(mova - 4, 0) >> 12 == 0xa and code.get(mova - 6) == 0x8b01:
        compare = mova - 8
    elif (wide_switches and code.get(mova - 8) == 0x8b02 and code.get(mova - 4, 0) >> 12 == 0xa
          and code.get(mova - 6, 0) & 0xf00f == 0x3008 and slot is not None
          and slot & 0xff0f == 0x6003 and (slot >> 4 & 15) == (code[mova - 6] >> 8 & 15)):
        # The floating-point formatter returns a length (SUB, BRA, MOV to
        # R0) on the default path. BF bypasses all three and lands on MOVA.
        compare = mova - 10
    elif (split_paths and code.get(mova - 8) == 0x8b02 and code.get(mova - 6) == 0xe000 + 256 * index
          and code.get(mova - 4, 0) >> 12 == 0xa and slot == 0x0009):
        # BF jumps directly to MOVA. Only the default path clears the index.
        compare = mova - 10
    elif (code.get(mova - 4, 0) >> 12 == 0xa and code.get(mova - 8) == 0x8f02
          and preserves(slots.get(mova - 6), index)):
        compare = mova - 10
    else:
        return
    cmp = code.get(compare, 0)
    if cmp & 0xff0f != 0x3006 + 256 * index:
        return
    bound_reg = (cmp >> 4) & 15
    start = compare - 2
    if code.get(start, 0) >> 8 == 0x70 + index:  # optional add #-first,index
        start -= 2
    if copied_index and code.get(start, 0) & 0xff0f == 0x6003 + 256 * index:
        start -= 2  # mov Rm,index cannot overwrite the separate bound register
    bound = code.get(start, 0)
    # An indexed byte/word/long input can be loaded between the bound
    # and CMP/HI. MOV.W loads the displacement into R0. Neither instruction
    # may overwrite the bound, which may be set in a conditional delay slot.
    if (indexed_load and bound_reg != 0 and bound & 0xff0f in
            (0x000c + 256 * index, 0x000d + 256 * index, 0x000e + 256 * index)
            and code.get(start - 2, 0) >> 8 == 0x90):
        bound = code.get(start - 4, 0)
        if code.get(start - 6, 0) >> 8 in (0x8d, 0x8f):
            bound = slots.get(start - 4, 0)
    if (split_paths and bound & 0xff00 == 0x5000 + 256 * index
            and code.get(start - 8) == 0x8d02 and code.get(start - 4, 0) >> 12 == 0xa):
        # BT/S skips the BRA and its slot, landing on MOV.L @(disp,Rm),Rindex.
        # The conditional's own slot sets the bound on both paths.
        bound = slots.get(start - 6, 0)
    if edge_guards and bound >> 8 != 0xe0 + bound_reg:
        if bound & 0xff0f == 0x3008 + 256 * index:
            # SUB Rm,Rindex precedes the unsigned comparison. The comparison
            # bounds the adjusted index, regardless of its original value.
            bound = code.get(start - 2, 0)
        elif bound & 0xff00 == 0x5000 + 256 * index:
            bound = delayed_bound(start, bound_reg, code, slots)
        elif not bound and start not in code:
            bound = delayed_bound(start + 2, bound_reg, code, slots)
    if bound_reg == index or bound >> 8 != 0xe0 + bound_reg:
        return
    count = (bound & 255) + 1
    address = ((mova + 4) & ~3) + (op & 255) * 4
    offset = address - main["physical"]
    # MOV #imm sign-extends the byte. A positive upper bound can cover
    # up to 128 cases, including the format character switch used by laps.
    limit = 128 if wide_switches else 64
    if not 2 <= count <= limit or offset < 0 or offset + count * width > main["size"]:
        return
    fmt = "bh"[width - 1]
    offsets = struct.unpack_from("<" + str(count) + (fmt.upper() if unsigned else fmt),
                                 image, main["file_offset"] + offset)
    targets = [pc + 4 + displacement for displacement in offsets]
    if any(t & 1 or not main["physical"] <= t < main["physical"] + main["size"]
           or address <= t < address + count*width for t in targets):
        return
    return dict(kind="switch", reader=mova, jump=pc, table=address, width=width, unsigned=unsigned, targets=targets)


def scan(reader, nodes, admitted, functions, switches, literals, *, copied_index=False,
         stored_index=False, indexed_load=False, split_paths=False, edge_guards=False,
         wide_switches=False, fp_moves=False, extra_candidates=None):
    main = next(region for region in reader.regions if region["id"] == "main")
    code, slots = {}, {}
    occupied = set(literals)
    for pc, op in admitted.items():
        n = nodes.get(pc)
        if not n or n["region"] != "main" or n.get("classification"):
            continue
        decoded = reader.decode(pc)
        if op != n["opcode"] or not decoded or decoded["opcode"] != op:
            raise ValueError(f"Changed mapped reader at {pc:#x}")
        if decoded["target_kind"] in (2, 3):
            occupied.add(decoded["target"])
            if decoded["target_kind"] == 3:
                occupied.add(decoded["target"] + 2)
        if n["slots"]:
            slots[pc] = op
        elif n["normal_entry"]:
            code[pc] = op
    tables = []
    for pc in sorted(p for p, op in code.items() if op & 0xf0ff == 0x0023):
        tab = switch_table(pc, code, slots, reader.image, main, copied_index=copied_index,
                           stored_index=stored_index, indexed_load=indexed_load, split_paths=split_paths,
                           edge_guards=edge_guards, wide_switches=wide_switches)
        if tab:
            tab["hint"] = pc in switches
            first = tab["table"]
            extent = set(range(first, first + tab["width"] * len(tab["targets"]), 2))
            if nodes.keys().isdisjoint(extent):
                tables.append(tab)
                occupied.update(extent)
    candidates = []
    referenced = set()
    for pc in sorted(code):
        ref = literal_load(reader, pc, nodes[pc])
        if not ref or ref["target"] not in functions:
            continue
        target = ref["target"]
        if target is None or target in admitted:
            continue
        if not main["physical"] <= target < main["physical"] + main["size"]:
            continue
        referenced.add(target)
        # Use the observed 32-byte function alignment as a conservative
        # filter. A pointer hint or an aligned address alone is insufficient.
        if target in occupied or target % 32 or functions[target] not in ("pointer", "call"):
            continue
        use = call_use(pc, (code[pc] >> 8) & 15, code, slots, fp_moves=fp_moves)
        if use:
            candidates.append(dict(**ref, **use))
    for tab in tables:
        for target in sorted(set(tab["targets"]) - admitted.keys() - occupied):
            candidates.append(dict(**tab, target=target))
    if extra_candidates:
        for item in extra_candidates(reader, nodes, code, slots, functions):
            target = item["target"]
            if (target not in admitted and target not in occupied and target % 32 == 0
                    and main["physical"] <= target < main["physical"] + main["size"]
                    and functions.get(target) in ("pointer", "call")):
                candidates.append(item)
    return dict(candidates=candidates, bounded_tables=tables, referenced=len(referenced))


def find_roots(reader, nodes, admitted, literals, summary, output, walk, *, copied_index,
               proof_name=None, passes=None, **options):
    heuristic = summary["heuristic_reference"]
    path = ROOT / heuristic["path"]
    if digest(path) != heuristic["sha256"]:
        raise ValueError("Changed dream-recomp function candidates")
    hints = read(path)
    functions = {physical(int(f["entry"], 16)): f["origin"] for f in hints["functions"]}
    switches = {physical(int(p, 16)) for p in hints["switch_sites"]}
    roots = []
    rounds = []
    stats = dict(mapped=len(nodes), compiled=len(admitted), candidate_entries=len(functions),
                 compiled_entries=len(functions.keys() & admitted.keys()), switch_sites=len(switches))
    # Revisit the combined roots so the existing constant pass sees new ingress.
    # New map entries supply readers for discovery, not execution evidence.
    readers = dict(admitted)
    for i in range(passes if passes is not None else (2 if copied_index else 6)):
        result = scan(reader, nodes, readers, functions, switches, literals, copied_index=copied_index, **options)
        seeds = sorted({e["target"] for e in result["candidates"]} - set(roots))
        if not seeds:
            break
        roots.extend(seeds)
        new, gaps = walk(roots)
        rounds.append(dict(roots=seeds, mapped=len(new), **result))
        print(dict(round=i+1, roots=len(seeds), mapped=len(new)), flush=True)
        readers.update((p, nodes[p]["opcode"]) for p in new)
    if not rounds:
        raise ValueError("No proactive candidates")
    proof = output / (proof_name or ("index-candidates.json" if copied_index else "candidates.json"))
    write(proof, dict(stats=stats, heuristic=identity(path), rounds=rounds))
    return roots, proof, gaps


def build_batch(output, copied_index=False):
    # Keep the first batch's graph indices stable when appending the wider
    # switch search. Each batch has its own immutable discovery evidence.
    scan_roots = partial(find_roots, copied_index=copied_index)
    before = read(output / "expansion.json")
    generate(DISCOVERY, output, [], 8192 if copied_index else 40960,
             fp_kernels=True, candidate_scan=scan_roots)
    batch = read(output / "expansion.json")
    proof = "index-candidates.json" if copied_index else "candidates.json"
    seeds = {p for step in read(output / proof)["rounds"] for p in step["roots"]}
    after = dict(batch["locations"])
    if (batch["pending"] or not batch["added"] or not seeds <= after.keys()
            or not dict(before["locations"]).items() <= after.items() or batch["gaps"] != before["gaps"]):
        raise ValueError("Incomplete proactive batch or changed baseline gaps")


def build(output):
    clone(output, CURRENT)
    build_batch(output)
    build_batch(output, copied_index=True)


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
            if sources(staging) != expected or any(
                    read(OUTPUT / name) != read(staging / name)
                    for name in ("candidates.json", "index-candidates.json")):
                raise ValueError("Proactive generation differs")
            print(f"Matched {len(expected)} source hashes and candidate evidence")
    else:
        build(OUTPUT)
