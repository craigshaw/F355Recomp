"""Extract the USA release from CHD or GDI, or check an existing extraction."""
import argparse
import hashlib
import re
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

from audit_gdi import DataTrack, audit, parse_gdi
from inventory_afs import inventory

ROOT = Path(__file__).resolve().parents[2]
CHD = ROOT / "chd/F355 Challenge - Passione Rossa (USA).chd"
# Historical trace identity only. Installation checks the sectors and files.
CHD_HASH = "c12c97d60cb6f34f24ad457353b4ca6ce7a0e897ea1bf91aeb6cb0ee22689c05"
BOOT_HASH = "f5c602f7d85346f79043a7baa56a1925c18aa53212447b268654a98b2a8a7131"
INDEX_HASH = "7c47c68617342e6d5589352cf6313acdedbd9304187214768136952165442acd"
FILES = ROOT / "private/native-files/usa-v1"
INDEX = "F355.files"
ARCHIVES = ("F355", "ADX_BGM", "ADX_DJ", "ADX_TR", "CS", "OBJ", "SPRITE")
SECTOR = 2048


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def verify(directory):
    index = directory / INDEX
    if digest(index) != INDEX_HASH:
        raise ValueError("Wrong USA file index")
    lines = index.read_text(encoding="ascii").splitlines()
    for row in lines[1:]:
        _, length, expected, name = row.split()
        file = directory / name
        if file.stat().st_size != int(length) or digest(file) != expected:
            raise ValueError(f"Missing or changed native file {name}")
    print(f"Verified {len(lines)-1} files in {directory}")


def usa_track(gdi):
    tracks = [t for t in parse_gdi(gdi) if t["kind"] == 4 and t["lba"] == 45000]
    if len(tracks) != 1:
        raise ValueError("Expected one USA high-density data track at LBA 45000")
    source = DataTrack(gdi, tracks[0])
    try:
        # Pin IP.BIN and ISO.ROOT before following directory entries. The
        # complete index and every exported file are checked before publishing.
        if hashlib.sha256(source.read(0, 21 * SECTOR)).hexdigest() != BOOT_HASH:
            raise ValueError("Expected the original USA MK-0100 bootstrap and directory")
        return tracks[0]
    finally:
        source.stream.close()


def export(gdi, dest):
    # Keep the ISO bootstrap and root directory. Only the registered AFS
    # archives, their name tables and the main executable are in scope.
    track = usa_track(gdi)
    iso = dest.parent / "iso"
    disc = audit(gdi, iso)
    source = DataTrack(gdi, track)
    files = {f["path"]: f for f in disc["files"]}
    entries = []
    dest.mkdir()

    def emit(lba, name, data, length=None):
        if length is None:
            length = len(data)
        if (not re.fullmatch(r"[A-Za-z0-9_.-]+", name) or not 0 < length <= len(data)
                or len(data) % SECTOR or len(data) - length >= SECTOR or any(data[length:])):
            raise ValueError(f"Unexpected name, length or nonzero sector padding at {name}")
        with (dest / name).open("xb") as output:
            output.write(data[:length])
        entries.append((lba + 150, length, digest(dest / name), name))

    try:
        emit(45000, "IP.BIN", source.read(0, 16 * SECTOR))
        emit(45016, "ISO.ROOT", source.read(16, 5 * SECTOR))
        for name in ["1ST_READ.BIN", *(a + ".TBL" for a in ARCHIVES)]:
            entry = files[name]
            lba, length = entry["extent_lba"], entry["bytes"]
            emit(lba, name, source.read(lba - track["lba"], (length + 2047) // SECTOR * SECTOR), length)
        count = 0
        for stem in ARCHIVES:
            archive = iso / (stem + ".AFS")
            base = files[archive.name]["extent_lba"]
            members = inventory(archive)["members"]
            with archive.open("rb") as stream:
                emit(base, stem + ".header", stream.read(members[0]["offset"]))
                for member in members:
                    offset, length = member["offset"], member["bytes"]
                    if stream.tell() != offset or offset % SECTOR:
                        raise ValueError(f"Unaligned member or gap in {stem}")
                    name = f"{stem}.{member['index']:03}.{member['name']}"
                    emit(base + offset // SECTOR, name, stream.read((length + 2047) // SECTOR * SECTOR), length)
                    count += 1
                tail = stream.tell()
                if tail < archive.stat().st_size:
                    emit(base + tail // SECTOR, stem + ".tail", stream.read())
        if count != 443:
            raise ValueError("Unexpected member count")
    finally:
        source.stream.close()
    with (dest / INDEX).open("x", encoding="ascii", newline="\n") as index:
        print("F355-USA-1", file=index)
        for row in sorted(entries):
            print(*row, file=index)


def unpack(image, directory, *, bootstrap=False):
    if image.suffix.lower() == ".gdi":
        return image
    with image.open("rb") as stream:
        if stream.read(16) != b"MComprHD\0\0\0|\0\0\0\x05":
            raise ValueError("Expected a CHD v5 or GDI image of the audited USA MK-0100 disc")
    chdman = ROOT / ".tools/mame-0.289/chdman.exe"
    if bootstrap and not chdman.exists():
        subprocess.run(["pwsh", "-NoProfile", "-File", ROOT / "tools/bootstrap_chdman.ps1"], check=True)
    if digest(chdman) != "8a74468e3b0879698835b57c3b58e88e5a51e4de73bee6ef755c28530b5b040f":
        raise ValueError("Use the pinned chdman from tools/bootstrap_chdman.ps1")
    gdi = directory / "disc.gdi"
    subprocess.run([chdman, "extractcd", "-i", image, "-o", gdi], check=True)
    return gdi


def prepare(image=None, directory=None, *, bootstrap=False):
    directory = directory or FILES
    if directory.exists():
        verify(directory)
        if image is None:
            return
    directory.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=directory.parent) as tmp:
        gdi = unpack(image or CHD, Path(tmp), bootstrap=bootstrap)
        dest = Path(tmp) / "files"
        export(gdi, dest)
        verify(dest)
        print("Index", digest(dest / INDEX))
        if not directory.exists():
            dest.rename(directory)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("operation", choices=["prepare", "verify"])
    parser.add_argument("--disc", "--chd", type=Path, help="Check this USA CHD or GDI even if files exist")
    parser.add_argument("--files", type=Path, default=FILES, help="Directory for the verified files")
    args = parser.parse_args()
    if args.operation == "prepare":
        prepare(args.disc, args.files)
    else:
        verify(args.files)
