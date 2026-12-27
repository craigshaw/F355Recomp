"""Compare driving entries and the guarded graph against the retained release."""
import argparse
import gzip
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import time

from region_check import (ROOT, HERE, CPU, BASE, GEN, build_env, checkpoints, digest,
                          host_flags, link_host, read, require)
from unit_build import (BUILD, GENERATED, OBJECTS, OFFLINE, OFFLINE_LIBS, audit_clients, build_objects,
                        game_objects, includes, replaced)
import native_unit as unit
import native_graph
import guarded_check

WORK = BASE / "unit-check"
DREAM = ROOT / "third_party/dream-recomp/runtime"


def audit(plan):
    """Require full coverage of the retained manifest and the separate base FP input."""
    sources = read(GEN / "sources.json")["files"]
    originals = {Path(f["path"]).name for f in sources}
    require(len(originals) == len(sources) == len(plan["originals"])
            and originals == set(plan["originals"]), "Incomplete static replacement")
    require(not plan["host"] and len(set(plan["cpu"])) == len(sources) + 1
            and "base_fp" in plan, "Unexpected generated CPU source set")
    host = ROOT / "third_party/flycast"
    leaked = []
    for source in plan["cpu"]:
        deps = includes(OBJECTS / Path(source).with_suffix(".deps.json"))
        require(deps, f"Missing compiler dependencies for {source}")
        if any(p.is_relative_to(host) for p in deps):
            leaked.append(source)
    print(f'Units with Flycast includes: {len(leaked)} of {len(plan["cpu"])}')
    require(not leaked, f"Unexpected host includes: {leaked}")


def compare_devices(tmp, game):
    # Exercise the normal mount path with a single synthetic extent.
    (tmp / "sector.bin").write_bytes(b"X")
    (tmp / "test.files").write_text(f"F355-USA-1\n45150 1 {hashlib.sha256(b'X').hexdigest()} sector.bin\n")
    env = dict(os.environ, F355_FILE_INDEX="test.files", F355_RUN_DIR=str(tmp),
               F355_FILE_MODE="native", F355_FILE_AUDIT="0", F355_RUNTIME_DIR=str(tmp),
               F355_RTC_SEED="0x905f0000")
    seed = ROOT / "private/F355/game/system/console-flash.bin"
    flash = tmp / "data/dc_nvmem.bin"
    flash.parent.mkdir(exist_ok=True)
    records = []
    results = []
    for name, flags, replacement in (("ports-release", [], None),
                                     ("ports-native", [f"/I{OFFLINE}", "/DF355_NATIVE_DEVICES=1"], game)):
        subprocess.run(["cl.exe", *flags, "@reference.rsp", HERE / "devices.cpp"], cwd=tmp, check=True)
        link_host(tmp, name, harness="devices.obj", replace=replacement,
                  omit_libraries=OFFLINE_LIBS if replacement else ())
        shutil.copyfile(seed, flash)
        output = subprocess.check_output([tmp / (name + ".exe")], cwd=tmp, timeout=30, env=env)
        records.append(((tmp / "firmware.bin").read_bytes(), flash.read_bytes()))
        prefixes = (b"PORT ", b"FIFO ", b"MEDIA ", b"DESKTOP ", b"GAIN ")
        results.append([line for line in output.splitlines() if line.startswith(prefixes)])
    require(len(records[0][0]) == 0x220000 + 11 * (12 + 0x20000) and len(records[0][1]) == 0x20000,
            "Incomplete firmware trace")
    require(records[0] == records[1], "Changed boot ROM, seeded flash, snapshot or working file")
    print("Matched 2 MiB boot ROM, 128 KiB flash, 11 command snapshots and working file")
    # A damaged working image must fail before a reset can publish it.
    damaged = bytearray(seed.read_bytes())
    damaged[-1] ^= 1
    flash.write_bytes(damaged)
    rejected = subprocess.run([tmp / "ports-native.exe"], cwd=tmp, timeout=30, env=env, capture_output=True)
    require(rejected.returncode and b"Wrong F355 console flash seed" in rejected.stderr
            and flash.read_bytes() == damaged, "Damaged working flash was accepted or changed")
    for trace in results:
        require(len(trace) == 1069 + 9 * 64 + 7 + 102 and trace[0].startswith(b"DESKTOP ")
                and sum(line.startswith(b"GAIN ") for line in trace) == 101, "Incomplete device trace")
    for baseline, native in zip(*results):
        require(baseline == native, f"Device mismatch: {baseline!r} vs {native!r}")
    print(f"Matched {len(results[0])} desktop, gain, register, FIFO and media observations, verified RAM and queue aliases")


def inputs(tmp, plan):
    image = checkpoints(tmp)[0]
    data = image.read_bytes()
    startup = bytearray(data)
    game = ROOT / "private/F355/game"
    for offset, name, size in [(0x8000, "IP.BIN", 32768), (0x10000, "1ST_READ.BIN", 1601268)]:
        content = (game / name).read_bytes()
        require(len(content) == size, f"Unexpected length for {name}")
        startup[offset:offset+size] = content
    record = read(GEN / "driving-fast.json")
    ops = dict(record["opcodes"])
    native = unit.partition(record)[0]
    codes, boot, scenarios, matrix = set(), [], [], []
    devices = {pc: profile for key, profile in zip(unit.SPECIAL, ("Local", "Video", "Poll", "Counter"))
               for pc in record[key]}
    require(len(native) == plan["migrated"], "Changed migration plan")
    for region in native:
        addresses = unit.addresses(region)
        expected = b"".join(struct.pack("<H", ops[p]) for p in addresses)
        codes.update(ops[p] for p in addresses)
        fp = any(unit.decode(p, ops[p], host=True).kind in unit.FLOAT for p in addresses)
        pc = region["entry"]
        profile = devices.get(pc, "Floating" if fp else "Basic")
        count = {"Basic": 12, "Floating": 20}.get(profile, 15)
        scenarios.append(f"{{{profile}, {count}}},")
        matrix.append((pc, count))
        start = region["entry"] & 0xffffff
        span = slice(start, start + len(expected))
        if data[span] != expected:
            require(startup[span] == expected, f"No matching code image at {region['entry']:#x}")
            boot.append(region["entry"])
    (tmp / "startup.bin").write_bytes(startup)
    (tmp / "scenarios.inc").write_text("\n".join(scenarios))
    (tmp / "startup.inc").write_text("".join(f"0x{pc:x},\n" for pc in boot))
    (tmp / "opcodes.inc").write_text(",".join(map(str, sorted(codes))))
    print(f"Verified {len(native)-len(boot)} checkpoint spans and {len(boot)} startup spans", flush=True)
    hashes = {p.name: digest(p) for p in [image, tmp / "fast.bin", tmp / "startup.bin", tmp / "startup.inc",
              GENERATED / "fast_entries.inc", tmp / "opcodes.inc", HERE / "unit.cpp", HERE / "host_state.h",
              HERE / "cases.h", HERE / "watched_ram.h", tmp / "scenarios.inc", GEN / "sources.json"]}
    return image, hashes, matrix


def compare(tmp, image, name, entries, expected=None):
    # Bound memory and keep only a digest of each full CPU/queue/RAM delta record.
    start = time.monotonic()
    log = tmp / ("original.txt" if name == "reference" else "results.txt")
    matrix = ((pc, i) for pc, count in entries for i in range(count))
    with log.open("wb") as output:
        subprocess.run([tmp / f"{name}.exe", image], cwd=tmp, stdout=output, check=True, timeout=180)
    cases, executed = [], set()
    with log.open("rb") as results:
        for line in results:
            if not line.startswith(b"CASE "):
                continue
            _, pc, case, steps, _ = line.split(maxsplit=4)
            pc, case = int(pc, 16), int(case)
            index = len(cases)
            require(next(matrix, None) == (pc, case),
                    f"Unexpected case {pc:#x}/{case}")
            if int(steps):
                executed.add(pc)
            value = hashlib.sha256(line).hexdigest()
            if expected is not None:
                if value != expected[index]:
                    original = tmp / "original.txt"
                    changes = []
                    if original.exists():
                        with original.open("rb") as records:
                            row = next(row for n, row in enumerate(l for l in records if l.startswith(b"CASE ")) if n == index)
                        changes = [(i, a, b) for i, (a,b) in enumerate(zip(row.split(),line.split())) if a != b]
                    raise ValueError(f"{name} differs at {pc:#x}, case {case}: {changes[:10]}")
            cases.append(value)
    require(next(matrix, None) is None, "Incomplete matrix")
    missing = sorted(set(dict(entries))-executed)
    require(not missing, f"{len(missing)} entries never retired, first PCs: {list(map(hex,missing[:12]))}")
    print(f"{name}: {len(cases)} cases across {len(executed)} entries in {time.monotonic()-start:.2f}s", flush=True)
    return cases


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--audit", action="store_true", help="Measure dependencies across the candidate generation")
    parser.add_argument("--isolated", action="store_true", help="Reuse host measurements without a Flycast checkout")
    parser.add_argument("--graph", action="store_true", help="Compare the guarded graph and handoff only")
    parser.add_argument("--candidate", action="store_true", help="Also link a separate test F355.exe")
    parser.add_argument("--jobs", type=int, default=6)
    args = parser.parse_args()
    if args.isolated and (args.audit or args.candidate or args.graph):
        parser.error("Graph comparison, audit and game linking need the host")
    if not 1 <= args.jobs <= 32:
        parser.error("Use between 1 and 32 compiler processes")
    build_env()
    WORK.mkdir(exist_ok=True)
    reference = WORK / "batch.json.gz"
    plan = unit.generate(GEN, GENERATED)
    print(f'{plan["migrated"]} migrated, {plan["retained"]} retained: {plan["reasons"]}', flush=True)
    driving_files = len(plan["cpu"])
    if args.graph or args.candidate or args.audit:
        plan = native_graph.migrate(GEN, GENERATED, plan)
        print(plan["guarded"], flush=True)
    OBJECTS.mkdir(parents=True, exist_ok=True)
    if not args.isolated:
        release = host_flags(OBJECTS)
    objects = build_objects(plan, isolated=args.isolated, jobs=args.jobs)
    with tempfile.TemporaryDirectory(dir=WORK) as directory:
        tmp = Path(directory)
        coefficients = [] if args.graph else [DREAM / "src/sh4/fsca.cpp"]
        subprocess.run(["cl.exe", "/nologo", "/c", "/O2", "/MD", "/EHsc", "/std:c++20",
                        f"/I{DREAM / 'include'}", CPU / "fast_angles.cpp", *coefficients],
                       cwd=tmp, check=True)
        if not args.isolated:
            shutil.copyfile(OBJECTS / "reference.rsp", tmp / "reference.rsp")
            replacement = replaced(plan), [*objects, tmp / "fast_angles.obj"]
        if not args.graph:
            image, hashes, entries = inputs(tmp, plan)
            cpu_objects = objects[:driving_files]
            common = ["/I.", f"/I{CPU}", f"/I{CPU.parent}", f"/I{GENERATED}", "/bigobj"]
            subprocess.run(["cl.exe", "/nologo", "/O2", "/MD", "/EHsc", "/std:c++20", *common,
                            HERE / "unit.cpp", *cpu_objects, "fast_angles.obj", "fsca.obj", "/Feisolated.exe"],
                           cwd=tmp, check=True)
            if args.isolated:
                with gzip.open(reference, "rt") as f:
                    record = json.load(f)
                require(hashes == record["inputs"], "Host inputs changed, repeat comparison")
                (tmp / "costs.txt").write_text(record["costs"])
            else:
                subprocess.run(["cl.exe", "@reference.rsp", *common, "/DF355_REFERENCE",
                                "/Fohost.obj", HERE / "unit.cpp"], cwd=tmp, check=True)
                link_host(tmp, "reference", harness="host.obj")
                results = compare(tmp, image, "reference", entries)
                record = dict(inputs=hashes, release=release, cases=results, costs=(tmp / "costs.txt").read_text())
                link_host(tmp, "adapted", harness="host.obj", replace=replacement)
                compare(tmp, image, "adapted", entries, results)
            compare(tmp, image, "isolated", entries, record["cases"])
            if not args.isolated:
                with gzip.open(tmp / reference.name, "wt", compresslevel=1) as f:
                    json.dump(record, f)
                (tmp / reference.name).replace(reference)
        if "guarded" in plan:
            guarded_check.compare(tmp, plan, replacement)
        if args.audit or args.candidate:
            devices = build_objects(plan, jobs=args.jobs, devices=True)
        if args.audit:
            audit(plan)
            audit_clients(plan, tmp, devices)
            compare_devices(tmp, game_objects(replacement, devices))
        if args.candidate:
            link_host(tmp, "F355", replace=game_objects(replacement, devices), omit_libraries=OFFLINE_LIBS)
            exe = BUILD / "Release/F355.exe"
            exe.parent.mkdir(parents=True, exist_ok=True)
            (tmp / "F355.exe").replace(exe)
            print(exe, digest(exe), flush=True)


if __name__ == "__main__":
    main()
