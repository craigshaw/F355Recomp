"""Prepare the verified USA files and standalone CPU sources for a local game build."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/disc"))
import native_files
from audit_gdi import parse_gdi

COMPILER = ROOT / "src/recompiler"
SELECTION = ROOT / "build/recomp/usa/selection.json"
HELPERS = ("tools/recomp/discovery/build.ps1", "tools/recomp/dream_live/build_emitter.ps1")


def fingerprint(paths, base):
    result = hashlib.sha256()
    for path in sorted(paths):
        result.update(path.relative_to(base).as_posix().encode() + b"\0")
        result.update(bytes.fromhex(native_files.digest(path)))
    return result.hexdigest()


def disc_hash(image):
    if image.suffix.lower() == ".gdi":
        tracks = {image.parent / t["file"] for t in parse_gdi(image)}
        return fingerprint({image, *tracks}, image.parent)
    return native_files.digest(image)


def inputs(pins):
    # Only generator sources and settings belong here. Ninja tracks runtime
    # changes separately. The pinned index covers every verified input file.
    files = [ROOT / name for name in (*HELPERS, "tools/cmake-cache.ps1",
             "tools/flycast/prepare_game.py", "config/usa-selection.toml", "config/usa-driving.toml")]
    files.extend(p for p in COMPILER.rglob("*") if p.suffix in (".py", ".cpp") or p.name == "CMakeLists.txt")
    return dict(schema=1, index=native_files.INDEX_HASH, revisions=pins,
                python=list(sys.version_info[:2]), generator=fingerprint(files, ROOT))


def outputs(generated):
    files = [generated / "candidate.json", generated / "guarded_kernels.inc", *generated.glob("*.cpp")]
    return dict(selection=native_files.digest(SELECTION), sources=fingerprint(files, generated))


def cached(path):
    try:
        record = json.loads(path.read_text(encoding="utf-8"))
        return record if isinstance(record, dict) else {}
    except (FileNotFoundError, ValueError):
        return {}


def generate(generated):
    for script in HELPERS:
        subprocess.run(["pwsh", "-NoProfile", "-File", ROOT / script], check=True)
    python = [sys.executable, "-B"]
    discovery = COMPILER / "discovery"
    subprocess.run([*python, discovery / "selection.py", "--files", native_files.FILES], check=True)
    # Publish only completed files that changed, preserving Ninja's timestamps.
    with TemporaryDirectory(dir=generated.parent) as temp:
        subprocess.run([*python, discovery / "standalone.py", "--selection", SELECTION,
                        "--output", temp], check=True)
        generated.mkdir(exist_ok=True)
        for source in Path(temp).iterdir():
            dest = generated / source.name
            if not dest.exists() or native_files.digest(dest) != native_files.digest(source):
                source.replace(dest)


def prepare(image, directory, pins):
    marker = directory / "generation.json"
    record = cached(marker)
    if image is None and not native_files.FILES.exists():
        raise ValueError("Supply -DiscPath with your USA MK-0100 CHD or GDI for the first build.")
    disc = disc_hash(image) if image is not None else record.get("disc")
    if image is not None and (disc != record.get("disc") or not native_files.FILES.exists()):
        native_files.prepare(image, bootstrap=True)
    else:
        native_files.verify(native_files.FILES)

    generated = directory / "generated"
    key = inputs(pins)
    try:
        hit = key == record.get("inputs") and outputs(generated) == record.get("outputs")
    except FileNotFoundError:
        hit = False
    if hit:
        print("Using verified generated C++.", flush=True)
        hashes = record["outputs"]
    else:
        print("Generating standalone C++ from the USA disc files.", flush=True)
        generate(generated)
        hashes = outputs(generated)
    updated = dict(disc=disc, inputs=key, outputs=hashes)
    if updated != record:
        marker.write_text(json.dumps(updated, sort_keys=True, indent=2) + "\n", encoding="utf-8")
    return json.loads((generated / "candidate.json").read_text())["kernel_sha256"]
