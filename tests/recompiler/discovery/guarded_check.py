"""Guarded graph comparisons for unit_check.py, using the retained release link."""
from itertools import zip_longest
import re
import struct
import subprocess

from region_check import (ROOT, GEN, CPU, HERE, checkpoints, digest, fixtures,
                          link_host, read, require)
from sh4 import decode


def probes(tmp, plan):
    """Exercise each retained PC, with stale guards for machine-only operations."""
    base = read(GEN / "generation.json")["original_generation"]
    require(digest(ROOT / base["path"]) == base["sha256"], "Changed original generation")
    graph = read(ROOT / base["path"])
    expansion = read(GEN / "expansion.json")
    pairs = graph["locations"] + expansion["locations"]
    require(len(pairs) == len(dict(pairs)) == plan["guarded"]["locations"], "Incomplete graph map")
    # Only BIOS calls need flash and disc services. Test their fetch guards.
    ops = dict(pairs)
    changed = 0
    with (tmp / "probes.bin").open("wb") as stream:
        for pc, opcode in sorted(pairs):
            insn = decode(pc, opcode, host=True)
            access = decode(pc+2, ops[pc+2], host=True) if insn.delayed else insn
            flag = 1 if insn.kind == "hle_service" else 2 if access.kind == "external_fp" else 0
            if "index" in access.kind:
                base_register = access.m if "load" in access.kind else access.n
                flag |= 8 if base_register else 16
            changed += bool(flag & 1)
            stream.write(struct.pack("<IHH", pc, opcode, flag))
        for pc, opcode in expansion["variants"]:
            stream.write(struct.pack("<IHH", pc, opcode, 4))
    print(f"{len(pairs)} addresses, {changed} guarded at BIOS entries", flush=True)
    return len(pairs) + len(expansion["variants"]) + 14


def records(path):
    with path.open("rb") as stream:
        yield from (line for line in stream if line.startswith((b"PROBE ", b"RESULT ", b"FAST ")))


def compare(tmp, plan, replacement):
    images = checkpoints(tmp)
    fixtures(tmp, images)
    count = probes(tmp, plan)
    helpers = re.findall(r"u32 block_([0-9a-f]+)\(", (GEN / "fast.cpp").read_text())
    require(len(helpers) == len(set(helpers)) == 91, "Review changed fast helper set")
    (tmp / "helpers.inc").write_text("".join(f"0x{pc},\n" for pc in helpers))
    subprocess.run(["cl.exe", "@reference.rsp", "/I.", f"/I{CPU}", "/DF355_GRAPH",
                    HERE / "reference.cpp", HERE / "graph.cpp", HERE / "clock.cpp"], cwd=tmp, check=True)
    reports = []
    for name, objects in (("baseline", None), ("graph", replacement)):
        harness = ["reference.obj", "graph.obj"]
        if objects:
            harness.append("clock.obj")
        link_host(tmp, name, harness=harness, replace=objects)
        report = tmp / (name + ".txt")
        with report.open("wb") as out:
            subprocess.run([tmp / (name + ".exe"), *images], cwd=tmp, stdout=out,
                           timeout=120, check=True)
        reports.append(report)

    # Compare the complete register files, counts and RAM deltas without
    # holding hundreds of megabytes in memory or retaining per-case logs.
    results = runs = fast = 0
    callbacks = 0
    retired = set()
    for expected, actual in zip_longest(*map(records, reports)):
        if expected != actual:
            require(expected and actual, "Mismatched graph record count")
            fields = zip_longest(expected.split(), actual.split())
            changes = [(i, a, b) for i, (a, b) in enumerate(fields) if a != b]
            raise ValueError(f"Graph mismatch at {expected.split()[1]!r}: {changes[:10]}")
        if expected.startswith(b"FAST "):
            fields = expected.split(maxsplit=11)
            if fast < 3 * len(helpers) and fast % 3 == 0 and int(fields[2]):
                retired.add(int(fields[1], 16))
            if fast >= 3 * len(helpers):
                callbacks = max(callbacks, int(fields[8]))
            fast += 1
        results += expected.startswith(b"RESULT ")
        runs += expected.startswith(b"PROBE ")
    require(fast == len(helpers)*3 + 300, "Incomplete fast dispatch matrix")
    require(retired == {int(pc, 16) for pc in helpers} and callbacks > 19,
            "Expected all fast helpers to retire and the callback loop to repeat")
    require(results == 12 and runs == count, "Incomplete guarded comparison")
    print(f"Matched {runs} graph probes, {fast} fast dispatches and {results} handoff fixture cases", flush=True)
