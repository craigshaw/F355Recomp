"""Extend native coverage for Championship pause, sound and task suspension."""
import argparse
from pathlib import Path
import struct
import tempfile

from expand import generate
from roots import BASE, ROOT, digest, physical, read
from save_expansion import DISCOVERY, STATIC, clone
from series_expansion import OUTPUT as PREVIOUS
from track_expansion import sources

WORK = STATIC / "pause-v1"
OUTPUT = WORK / "generated"
STOP = WORK / "stop.json"
CALL = 0x0c10ce52
TABLE = 0x0c19695c
FRONTIER = 0x0c10e2e2


def sound_methods(image, code, stop, hints):
    # mov.l @(56,r14),r2 ... mov.l @r2,r3 / mov.l @(r0,r3),r1 /
    # jsr @r1 / mov r2,r4. The retained stop is before the first fetch.
    ops = (0x52ee, 0xe054, 0x55ec, 0x66f3, 0x1f22, 0x6322, 0x013e, 0x410b, 0x6423)
    state = stop["state"]
    if (tuple(code.get(CALL + 2*i) for i in range(len(ops))) != ops
            or state[-11] != CALL + 2*len(ops) or state[2] != state[4]
            or state[0] != 0x54 or state[3] != TABLE
            or state[1] != FRONTIER or stop["pc"] != FRONTIER):
        raise ValueError("Unexpected pause dispatch")
    # The constructor loads this table from its literal pool and stores it
    # through r14. Limit the scan to its 20 method slots after the null header.
    ctor = 0x0c10d7dc
    load, zero, store = struct.unpack_from("<3H", image, ctor - BASE)
    literal = ((ctor + 4) & ~3) + 4 * (load & 255)
    if ((load >> 8, zero, store) != (0xd3, 0xed00, 0x2e32)
            or struct.unpack_from("<I", image, literal - BASE)[0] != TABLE):
        raise ValueError("Unexpected sound object constructor")
    table = struct.unpack_from("<23I", image, TABLE - BASE)
    methods = table[3:]
    if (any(table[:3]) or table[state[0] // 4] != FRONTIER or len(set(methods)) != 20
            or any(p % 2 or not BASE <= p < BASE + len(image) - 1 or p not in hints for p in methods)):
        raise ValueError("Unexpected sound method table")
    return methods


def pause_callbacks(image, code, hints):
    """The four menu pointers in the pause selector's literal pool."""
    menus = []
    for pc in (0x0c03748a, 0x0c037490, 0x0c0374aa, 0x0c0374b0):
        op = code.get(pc)
        if op is None or op >> 8 != 0xda:
            raise ValueError("Expected menu pointer load into r10")
        literal = ((pc + 4) & ~3) + 4 * (op & 255)
        menus.append(struct.unpack_from("<I", image, literal - BASE)[0])
    layouts = ((b"BGM", b"RETIRE"), (b"BGM", b"RETIRE", b"QUIT"),
               (b"RETRY", b"QUIT"), (b"BGM ", b"RETRY", b"QUIT"))
    callbacks = {}
    for menu, labels in zip(menus, layouts):
        if menu % 4 or not BASE <= menu <= BASE + len(image) - 12 * len(labels):
            raise ValueError("Invalid pause menu")
        for i, expected in enumerate(labels):
            name, draw, action = struct.unpack_from("<3I", image, menu - BASE + 12*i)
            if (name < BASE or not image.startswith(expected + b"\0", name - BASE)
                    or bool(draw) != expected.startswith(b"BGM") or not action):
                raise ValueError("Unexpected pause row")
            if callbacks.setdefault(expected.rstrip(), (draw, action)) != (draw, action):
                raise ValueError("Inconsistent pause callbacks")
    result = {p for pair in callbacks.values() for p in pair if p}
    if len(result) != 5 or any(p % 2 or not BASE <= p < BASE + len(image) - 1 or p not in hints
                               for p in result):
        raise ValueError("Unexpected pause callbacks")
    return sorted(result)


def paused_task(image, code, hints):
    # While paused, the task loop saves each current callback and installs
    # a shared idle routine in r5. Unpausing reinstalls the saved callbacks.
    pc = 0x0c020e88
    ops = (0xd512, 0x3050, 0x890b, 0x1806, 0x4a0b, 0x5481)
    if tuple(code.get(pc + 2*i) for i in range(len(ops))) != ops:
        raise ValueError("Unexpected task suspension")
    literal = ((pc + 4) & ~3) + 4 * (ops[0] & 255)
    target, = struct.unpack_from("<I", image, literal - BASE)
    if target != 0x0c020ee0 or target not in hints:
        raise ValueError("Unexpected paused task")
    return target


def verified(meta):
    path = ROOT / meta["path"]
    if digest(path) != meta["sha256"]:
        raise ValueError(f"Changed discovery input {path}")
    return path


def build(output):
    report = read(WORK / "report.json")
    if (report["execution"] != read(STOP) or report["kernel_sha256"] != digest(PREVIOUS / "kernel.inc")
            or report["input_plan_sha256"] != digest(WORK / "input-plan.bin")
            or report["initial_profile_sha256"] != digest(WORK / "initial.sav")):
        raise ValueError("Mismatched pause recording")
    manifest = read(DISCOVERY / "manifest.json")
    image = verified(manifest["image"]).read_bytes()
    main = manifest["regions"][0]
    if main["id"] != "main" or main["physical"] != BASE or main["file_offset"] != 0:
        raise ValueError("Unexpected main executable mapping")
    ref = verified(read(DISCOVERY / "map-summary.json")["heuristic_reference"])
    hints = {physical(int(f["entry"], 16)) for f in read(ref)["functions"] if f["origin"] == "pointer"}
    before = read(PREVIOUS / "expansion.json")
    code = dict(before["locations"])
    image = image[:main["size"]]
    original = read(PREVIOUS / "generation.json")["original_generation"]
    base = dict(read(verified(original))["locations"])
    methods = sound_methods(image, code, report["execution"]["stop"], hints)
    candidates = set(methods) | set(pause_callbacks(image, code, hints))
    candidates.add(paused_task(image, base | code, hints))
    roots = sorted(candidates - base.keys() - code.keys())
    clone(output, PREVIOUS)
    generate(DISCOVERY, output, roots, 8192, frontier=STOP, fp_kernels=True)
    batch = read(output / "expansion.json")
    after = dict(batch["locations"])
    if (batch["pending"] or not set(roots) <= after.keys()
            or not code.items() <= after.items() or before["gaps"] != batch["gaps"]):
        raise ValueError("Incomplete pause batch or changed baseline")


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
                raise ValueError("Pause generation differs")
            print(f"Matched {len(expected)} source hashes")
    else:
        build(OUTPUT)
