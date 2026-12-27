"""Check out a pair of VMU images and publish a complete F355 save on clean exit."""
import argparse
import binascii
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import tempfile

ROOT = Path(__file__).resolve().parents[2]
PROFILES = ROOT / "private/profiles"
NAMES = ("MK-0100_vmu_save_A1.bin", "vmu_save_A2.bin")
SIZE = 256 * 512
MAGIC = b"F355VM01"
LAP_NAMES = {b"F355DATA." + code for code in b"MTG SZS MNZ SGO SZK LNG MRN ATL NUR LAG SEP FIO".split()}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def load(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def record(path, result):
    with path.open("x", encoding="utf-8") as stream:
        json.dump(result, stream, indent=2)


def inspect_card(data, write_chains=None):
    """Check F355's directory, FAT chains and VMS checksums without changing game bytes."""
    require(len(data) == SIZE and data[-512:-496] == b"\x55" * 16, "Invalid memory card")
    require(struct.unpack_from("<7H", data, SIZE - 448) == (255, 0, 255, 254, 1, 253, 13),
            "Unsupported memory card geometry")
    fat = struct.unpack_from("<256H", data, 254 * 512)
    seen = set()
    files, chains = {}, {}
    for pos in range(241 * 512, 254 * 512, 32):
        if data[pos] == 0:
            continue
        name = bytes(data[pos+4:pos+16])
        lap = name in LAP_NAMES
        if not lap and name not in (b"F355DATA.SYS", b"F355DATA.PLY"):
            continue
        key = name.decode("ascii")
        require(key not in files and data[pos] == 0x33, "Invalid F355 directory entry")
        block = struct.unpack_from("<H", data, pos + 2)[0]
        length = struct.unpack_from("<H", data, pos + 24)[0]
        valid = 2 <= length <= 200 if lap else length == (8 if key.endswith("PLY") else 14)
        require(valid, "Unexpected F355 file size")
        content = bytearray()
        chain = []
        for _ in range(length):
            require(block < 200 and block not in seen, "Corrupt F355 block chain")
            seen.add(block)
            chain.append(block)
            content.extend(data[block*512:(block+1)*512])
            block = fat[block]
        require(block == 0xfffa, "Unterminated F355 file")
        chains[key] = chain + [pos // 512, 254]  # Directory and FAT follow each file.
        icons, _, picture, crc, size = struct.unpack_from("<4HI", content, 64)
        start = 128 + 512 * icons
        require(icons == 1 and not picture and 0 < size <= len(content) - start, "Invalid VMS header")
        content[70:72] = bytes(2)
        require(binascii.crc_hqx(content[:start+size], 0) == crc, f"Invalid {key} checksum")
        files[key] = dict(payload_sha256=digest(content[start:start+size]),
                          description=content[:16].decode("ascii", "replace").strip())
    require(("F355DATA.PLY" in files) == ("F355DATA.SYS" in files), "Incomplete F355 file pair")
    if write_chains is not None:
        write_chains.update(chains)
    return files


def cards(directory):
    return tuple((directory / name).read_bytes() for name in NAMES)


def check(images):
    info = [inspect_card(data) for data in images]
    require("F355DATA.PLY" in info[0], "Expected initialized F355 player and system files on A1")
    return info


def audit(trace, report, images):
    """Validate every phase and commit, including the boundary between PLY and SYS."""
    writes = [[], []]
    reads = [0, 0]
    calls = last = 0
    with (trace / "save-events.csv").open(encoding="ascii") as stream:
        for calls, line in enumerate(stream, 1):
            fields = line.strip().split(",")
            require(len(fields) == 9 and all(re.fullmatch("[0-9a-f]{16}", s) for s in fields[-2:]),
                    "Malformed card audit")
            tick, slot, cmd, fn, addr, request, reply = map(int, fields[:7])
            require(tick >= last and slot in (0, 1), "Invalid card event")
            last = tick
            if fn != 0x02000000:
                continue
            if cmd == 11:
                require((request, reply) == (12, 524), "Malformed block read")
                reads[slot] += 1
            elif cmd in (12, 13):
                require((request, reply) == (140 if cmd == 12 else 12, 4), "Malformed block write")
                writes[slot].append((cmd, addr))
    require(calls == report["calls"] > 0 and reads == report["reads"] and all(reads)
            and report["idle"] and report["writes"] == [4*n for n in report["blocks"]],
            "Incomplete card audit")
    for slot, events in enumerate(writes):
        chains = {}
        inspect_card(images[slot], chains)
        # A lap and SYS may each be written alone. PLY must also complete SYS.
        if "F355DATA.PLY" in chains:
            chains["F355DATA.PLY"] += chains["F355DATA.SYS"]
        orders = {chain[0] << 24: chain for chain in chains.values()}
        offset = 0
        while offset < len(events):
            order = orders.get(events[offset][1])
            require(order, "Unrecognised card write")
            expected = [(12 if phase < 4 else 13, block << 24 | phase << 8)
                        for block in order for phase in range(5)]
            require(events[offset:offset+len(expected)] == expected, "Wrong or incomplete save sequence")
            offset += len(expected)
        require(len(events) == 5 * report["blocks"][slot], "Missing block commits")


def encode(images):
    payload = b"".join(images)
    return MAGIC + hashlib.sha256(payload).digest() + payload


def decode(raw):
    require(len(raw) == 40 + SIZE * 2 and raw[:8] == MAGIC and
            raw[8:40] == hashlib.sha256(raw[40:]).digest(), "Damaged save profile")
    return raw[40:40+SIZE], raw[40+SIZE:]


def profile_path(name):
    require(re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_-]{0,47}", name), "Invalid save profile name")
    PROFILES.mkdir(parents=True, exist_ok=True)
    return PROFILES / ("player-" + name.lower() + ".sav")


@contextmanager
def publication_lock(path):
    # Lock only during compare-and-replace. A slow or aborted game holds no lock.
    with path.with_suffix(".lock").open("a+b") as handle:
        if os.name == "nt":
            import msvcrt
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


def atomic_write(path, data):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as file:
        tmp = Path(file.name)
        try:
            file.write(data)
            file.flush()
            os.fsync(file.fileno())
        except BaseException:
            file.close()
            tmp.unlink(missing_ok=True)
            raise
    try:
        os.replace(tmp, path)
    finally:
        tmp.unlink(missing_ok=True)


def checkout(name, trace, working):
    require(trace.resolve().parent == (ROOT / "private/traces").resolve()
            and working.resolve() == ROOT / "private/flycast" / trace.name / "data"
            and not any(trace.iterdir()), "Checkout needs a fresh isolated run")
    path = profile_path(name)
    previous = path.read_bytes() if path.exists() else None
    images = decode(previous) if previous is not None else cards(working)
    info = check(images)
    if previous is not None:
        for filename, data in zip(NAMES, images):
            atomic_write(working / filename, data)
    record(trace / "profile.json", dict(name=name, revision=digest(previous) if previous is not None else None,
                                        initial=[digest(data) for data in images], files=info))


def publish(name, trace):
    path = profile_path(name)
    initial = load(trace / "profile.json")
    run = load(trace / "run.json")
    cpu = load(trace / "static-report.json")
    report = load(trace / "save-report.json")
    require(initial["name"] == run["profile_name"] == name and
            load(trace / "process-exit.json")["exit_code"] == 0 and cpu["policy"] == "strict"
            and cpu["mode"] == "host" and cpu["armed"] and cpu["complete"] and cpu["native"] > 0
            and not any(cpu[k] for k in ("stop", "declined", "stale")),
            "Unclean run, profile unchanged")
    require(run["save_mode"] == report["mode"] == "native" and run["save_audit"]
            and not report["host_calls"], "Unexpected VMU path")
    seeds = {entry["name"]: entry["sha256"] for entry in run["initial_vmus"]}
    require(initial["initial"] == [seeds[n] for n in NAMES], "Wrong starting cards")
    images = cards(trace / "cards")
    info = check(images)
    audit(trace, report, images)
    final = [digest(data) for data in images]
    for i, h in enumerate(final):
        if h != initial["initial"][i]:
            require(report["blocks"][i] > 0 and info[i], "Unexpected card changes")
    result = encode(images)
    with publication_lock(path):
        old = path.read_bytes() if path.exists() else None
        require((digest(old) if old is not None else None) == initial["revision"],
                "Profile changed in another session, refusing to overwrite")
        if old != result:
            if old is not None:
                atomic_write(path.with_suffix(".previous"), old)
            atomic_write(path, result)
    record(trace / "profile-result.json", dict(revision=digest(result), cards=final, files=info,
                                               changed=final != initial["initial"]))
    print(f"Profile {name} verified at {path}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("operation", choices=["checkout", "publish"])
    parser.add_argument("name")
    parser.add_argument("trace", type=Path)
    parser.add_argument("working", type=Path, nargs="?")
    args = parser.parse_args()
    if args.operation == "checkout":
        if args.working is None:
            parser.error("checkout needs a private working directory")
        checkout(args.name, args.trace, args.working)
    else:
        publish(args.name, args.trace)
