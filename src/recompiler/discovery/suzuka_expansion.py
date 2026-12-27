"""Extend the native Arcade generation at the retained Suzuka Short stop."""
import argparse
import struct
import tempfile
from pathlib import Path

from expand import generate
from roots import BASE, ROOT, digest, read
from save_expansion import DISCOVERY, STATIC, clone
from track_expansion import OUTPUT as TRACKS, sources

WORK = STATIC / "suzuka-finish-v1"
OUTPUT = WORK / "generated"
STOP = WORK / "live/static-report.json"
FRONTIER = 0x0c05c8e0


def callbacks(image):
    # Each site loads a callback into r5 and the same registration routine
    # into r1 before jsr @r1. Only the first target is the live frontier.
    def literal(pc, op):
        address = ((pc + 4) & ~3) + 4 * (op & 255)
        return struct.unpack_from("<I", image, address - BASE)[0]

    result = []
    for pc in (0x0c05c860, 0x0c05da8a, 0x0c05e16c):
        arg, fn, call = struct.unpack_from("<HHH", image, pc - BASE)
        if (arg >> 8 != 0xd5 or fn >> 8 != 0xd1 or call != 0x410b
                or literal(pc + 2, fn) != 0x0c02a760):
            raise ValueError("Unexpected callback registration")
        result.append(literal(pc, arg))
    if result != [FRONTIER, 0x0c05dbe0, 0x0c05e6a0]:
        raise ValueError("Changed callback candidates")
    return result


def build(output):
    report = read(WORK / "live/report.json")
    if (report["execution"] != read(STOP) or report["execution"]["stop"]["pc"] != FRONTIER
            or report["kernel_sha256"] != digest(TRACKS / "kernel.inc")
            or report["input_plan_sha256"] != digest(WORK / "live/input-plan.bin")):
        raise ValueError("Unexpected stop or mismatched replay")
    meta = read(DISCOVERY / "manifest.json")["image"]
    image = ROOT / meta["path"]
    if digest(image) != meta["sha256"]:
        raise ValueError("Changed main executable image")
    roots = callbacks(image.read_bytes())
    clone(output, TRACKS)
    generate(DISCOVERY, output, roots, 8192, frontier=STOP, fp_kernels=True)
    expansion = read(output / "expansion.json")
    if expansion["pending"] or not set(roots) <= dict(expansion["locations"]).keys():
        raise ValueError("Incomplete callback expansion")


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
                raise ValueError("Suzuka generation differs")
            print(f"Matched {len(expected)} source hashes")
    else:
        build(OUTPUT)
