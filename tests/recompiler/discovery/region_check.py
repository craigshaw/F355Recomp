"""Compare two production regions with the linked standalone host and an isolated C++ build."""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).parent / "regions"
CPU = ROOT / "src/runtime/cpu"
HEADERS = {"fast_region.h", "fast_fp.h", "region.h", "ram.h", "store_queues.h", "onchip.h"}
BASE = ROOT / "private/recomp/static-v1"
GEN = BASE / "saved-lap-v1/generated"
TRACE = ROOT / "private/traces/20261011T181513482Z-baseline-driving-native"
RELEASE = ROOT / "build/F355-Arrays/Release"
WORK = BASE / "region-check"
FAST, GUARDED = 0x0c0f66e0, 0x0c0f188c
sys.path[:0] = [str(ROOT / "src/recompiler/discovery"), str(ROOT / "src/recompiler")]
from driving_fast import operation, region_source
from live import emit_control
from live_pilot import emit_static
from isolated import emit_regions


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def build_env():
    if not shutil.which("cl.exe"):
        where = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
        vs = subprocess.check_output([where, "-latest", "-products", "*", "-requires",
                                      "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                                      "-property", "installationPath"], text=True).strip()
        setup = Path(vs) / "Common7/Tools/VsDevCmd.bat"
        env = subprocess.check_output(f'call "{setup}" -arch=x64 -host_arch=x64 >nul && set',
                                      shell=True, text=True)
        os.environ.update(line.split("=", 1) for line in env.splitlines()
                          if "=" in line and not line.startswith("="))
    for key in ("CL", "_CL_", "LINK", "_LINK_"):
        os.environ.pop(key, None)
    for key in ("INCLUDE", "EXTERNAL_INCLUDE", "LIB"):
        require("flycast" not in os.environ.get(key, "").lower(), f"Host path in {key}")


def checkpoints(tmp):
    images = []
    for pc, name, frame in [(FAST, "fast", 14500), (GUARDED, "guarded", 4460)]:
        capture = read(TRACE / f"menu-{frame}.cpu.json")
        image = TRACE / f"menu-{frame}.ram.bin"
        images.append(image)
        require(capture["pc"] == pc and image.stat().st_size == 1 << 24, "Wrong checkpoint")
        words = (capture["r"] + capture["r_bank"] + capture["fr_bits"] + capture["xf_bits"] +
                 [capture[k] for k in "pc sr pr gbr vbr ssr spc sgr dbr fpul fpscr mach macl".split()])
        (tmp / f"{name}.bin").write_bytes(struct.pack("<69Ii", *words, capture["cycle_counter"]))
    return images


def fixtures(tmp, images):
    approved = read(GEN / "generation.json")
    require(digest(GEN / "sources.json") == approved["manifest"]["sha256"], "Source manifest changed")
    hashes = {Path(f["path"]).name: f["sha256"] for f in read(GEN / "sources.json")["files"]}
    record = read(GEN / "driving-fast.json")
    ops = dict(record["opcodes"])
    regions = {r["entry"]: r for r in record["regions"]}
    selected = {}
    for pc, image, shard in [(FAST, images[0], "driving-fast-109.cpp"),
                             (GUARDED, images[1], "units-022.cpp")]:
        require(digest(GEN / shard) == hashes[shard], f"Changed {shard}")
        source = (GEN / shard).read_text()
        region = regions[pc]
        addresses = region["linear"] + [region["branch"]] + ([region["slot"]] if region["slot"] else [])
        require(len(addresses) == (5 if pc == FAST else 7), "Review changed region shape")
        ram = image.read_bytes()
        for address in addresses:
            opcode = ops[address]
            require(struct.unpack_from("<H", ram, address & 0xffffff)[0] == opcode, "Stale checkpoint")
            emit = emit_control if address == region["branch"] else operation if pc == FAST else emit_static
            require(emit(opcode) in source, f"Emitter differs at {address:#x}")
            if pc == GUARDED:
                require(re.search(fr"L{address:x}: .*0x{opcode:04x}u,", source), "Guarded graph differs")
            selected[address] = opcode
        if pc == FAST:
            require("\n".join(region_source(region, ops)) in source, "Fast region differs from production")
    declarations = f"""
namespace f355static::detail {{
    template<bool Direct,bool Linked> u32 unit_2903(Execution&);
}}
namespace f355fast::driving {{
    u32 region_{FAST:x}(Sh4Context&,Sh4Cycles&,u32,u64);
}}
constexpr auto referenceFast = &f355fast::driving::region_{FAST:x};
// Direct selects the guarded RAM-only path, bypassing fast hooks.
constexpr auto referenceGuarded = &f355static::detail::unit_2903<true,true>;
constexpr u32 guardedEntry = {GUARDED};
constexpr u16 regionOpcodes[] = {{{','.join(map(str, sorted(set(selected.values()))))}}};
"""
    (tmp / "entries.h").write_text(declarations)
    return dict(fast=regions[FAST], guarded=regions[GUARDED], ops=sorted(selected.items()),
                manifest=approved["manifest"]["sha256"])


def host_flags(tmp):
    release = read(BASE / "arrays-v1/link.json")["release"]
    require(digest(ROOT / "build/F355/Release/F355.exe") == release, "Review the release link inputs")
    compile_flags, output, _ = (RELEASE / "f355_executor.rsp").read_text().partition('/Fo"')
    require(output and "f355_executor.cpp" not in compile_flags, "Unexpected compiler response file")
    (tmp / "reference.rsp").write_text(compile_flags.replace("/D GDB_SERVER ", ""))
    return release


def link_host(tmp, name, *, harness=None, replace=None, omit_libraries=()):
    # Preserve the order of retained release inputs. Never overwrite release outputs.
    link = (RELEASE / "link.rsp").read_text()
    require("/SUBSYSTEM:WINDOWS" in link, "Unexpected release entry point")
    for key, ext in (("OUT", "exe"), ("PDB", "pdb"), ("IMPLIB", "lib")):
        pattern = fr'/{key}:"[^"]+"'
        link, count = re.subn(pattern, lambda _: f'/{key}:"{tmp / (name + "." + ext)}"', link)
        require(count == 1, f"Unexpected release link option {key}")
    for library in omit_libraries:
        pattern = r'(?<!\S)"?[^"\s]*[\\/]' + re.escape(library) + r'"?(?!\S)'
        link, count = re.subn(pattern, "", link, flags=re.I)
        require(count == 1, f"Missing or repeated release library {library}")
    if replace:
        originals, objects = replace
        names = Counter(name.lower() for name in originals)
        found = Counter()

        def swap(match):
            name = Path(match.group(1) or match.group(2)).name.lower()
            if name not in names:
                return match.group()
            # The two excluded Alloc.c files have distinct paths but the same basename.
            first = not found
            found[name] += 1
            return ' '.join(f'"{obj}"' for obj in objects) if first else ''

        link = re.sub(r'"([^"\n]+\.obj)"|^([^"\s]+\.obj)$', swap, link, flags=re.I | re.M)
        require(found == names, f"Release object mismatch: missing {names-found}, extra {found-names}")
    if harness:
        link = link.replace("/SUBSYSTEM:WINDOWS", "/SUBSYSTEM:CONSOLE")
        for obj in ([harness] if isinstance(harness, str) else harness):
            link += f'\n"{tmp / obj}"\n'
    (tmp / "link.rsp").write_text(link)
    subprocess.run(["link.exe", "@" + str(tmp / "link.rsp")], cwd=ROOT / "build/flycast", check=True)


def compile_host(tmp):
    release = host_flags(tmp)
    subprocess.run(["cl.exe", "@reference.rsp", "/I.", f"/I{CPU}", HERE / "reference.cpp"],
                   cwd=tmp, check=True)
    link_host(tmp, "reference", harness="reference.obj")
    return release


def compile_isolated(tmp, fast, guarded, ops):
    # No build tree, response file, precompiled header, host objects or include paths.
    for source in (*(CPU / name for name in HEADERS), HERE / "cases.h", HERE / "costs.h",
                   HERE / "registers.h", HERE / "isolated.cpp"):
        shutil.copyfile(source, tmp / source.name)
    (tmp / "regions.inc").write_text(emit_regions(fast, guarded, ops))
    subprocess.run(["cl.exe", "/nologo", "/std:c++17", "/EHsc", "/W4", "/WX", "/O2",
                    "/sourceDependencies", "deps.json", "isolated.cpp"], cwd=tmp, check=True)
    includes = [Path(p).resolve() for p in read(tmp / "deps.json")["Data"]["Includes"]]
    local = {p.name for p in includes if p.parent == tmp}
    require(local == HEADERS | {"cases.h", "costs.h", "registers.h", "regions.inc"}, "Wrong isolated headers")
    for path in includes:
        require("flycast" not in str(path).lower() and
                (path.parent == tmp or not path.is_relative_to(ROOT)), f"Leaked dependency: {path}")


def execute(tmp, name, images):
    result = subprocess.run([tmp / name, *images], cwd=tmp, check=True, timeout=30,
                            stdout=subprocess.PIPE, text=True)
    records = {}
    for line in result.stdout.splitlines():
        if not line.startswith("RESULT "):
            continue
        _, case, reason, steps, retired, slots, cycles, unit, memory, stack, *words = line.split()
        require(len(words) == 69 and case not in records, "Malformed CPU result")
        records[case] = dict(reason=reason, steps=int(steps), retired=int(retired), slots=int(slots),
                             cycles=int(cycles), unit=int(unit), memory=int(memory), stack=stack,
                             registers=words)
    require(len(records) == 12, "Incomplete execution")
    require(records["stack"]["stack"] == "2468ace0" and
            records["stack"]["registers"][14] == "2468ace0", "Stack round trip failed")
    require(records["guarded"]["registers"][56] != records["taken"]["registers"][56],
            "Expected both conditional exits")
    require(records["fast"]["slots"] == 1 and records["before-slot"]["slots"] == 0,
            "Expected an atomic delayed return")
    require(records["guarded-stale"]["reason"] == "changed-opcode" and
            records["fast-stale"]["reason"] == "code-guard", "Code guards were not exercised")
    return records


def compare(expected, actual):
    require(expected.keys() == actual.keys(), "Missing comparison case")
    for name, ref in expected.items():
        for key, value in ref.items():
            got = actual[name][key]
            require(got == value, f"{name}: {key} got {got}, expected {value}")
        print(f"{name:19} {ref['reason']:18} {ref['retired']:2} retired, "
              f"{ref['cycles']:2} cycles -> {ref['registers'][56]}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--isolated", action="store_true", help="Reuse a previously matched host reference")
    args = parser.parse_args()
    build_env()
    WORK.mkdir(exist_ok=True)
    reference = WORK / "reference.json"
    with tempfile.TemporaryDirectory(dir=WORK) as temp:
        tmp = Path(temp)
        images = checkpoints(tmp)
        inputs = {p.name: digest(p) for p in [*images, *tmp.glob("*.bin"), HERE / "cases.h"]}
        if args.isolated:
            record = read(reference)
            require(record["inputs"] == inputs, "Changed inputs, rerun the host comparison")
        else:
            selection = fixtures(tmp, images)
            release = compile_host(tmp)
            expected = execute(tmp, "reference.exe", images)
            record = dict(inputs=inputs, selection=selection, release=release,
                          results=expected, costs=(tmp / "costs.txt").read_text())
        selection = record["selection"]
        with tempfile.TemporaryDirectory(dir=WORK) as clean:
            isolated = Path(clean)
            compile_isolated(isolated, selection["fast"], selection["guarded"], dict(selection["ops"]))
            for name in ("fast.bin", "guarded.bin"):
                shutil.copyfile(tmp / name, isolated / name)
            (isolated / "costs.txt").write_text(record["costs"])
            compare(record["results"], execute(isolated, "isolated.exe", images))
        if not args.isolated:
            (tmp / "reference.json").write_text(json.dumps(record, indent=2))
            (tmp / "reference.json").replace(reference)


if __name__ == "__main__":
    main()
