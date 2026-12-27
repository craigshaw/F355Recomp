"""Check both installation paths using the local USA disc, without an installed game."""
import argparse
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/disc"))
import native_files
from audit_gdi import DataTrack, parse_gdi

TEST = ROOT / "build/Game/src/runtime/media_test.exe"
CHDMAN = ROOT / ".tools/mame-0.289/chdman.exe"


def require(ok, message):
    if not ok:
        raise AssertionError(message)


def run(home, image, mode="check", error=None):
    result = subprocess.run([TEST, mode, home, image], capture_output=True, timeout=45)
    detail = result.stderr.decode("utf-8", errors="replace")
    require(result.returncode == int(error is not None) and (not error or error in detail),
            f"{mode} {image.name} expected {error or 'success'}, got {result.returncode}: {detail}")
    require(not list(home.glob("game-import-*")), "Temporary import left behind")
    print(mode, image.name, error or "passed", flush=True)


def discjuggler(track, version):
    # Synthetic single-track DiscJuggler table around the original MODE1 data.
    frames = track.stat().st_size // 2352
    marker = bytes.fromhex("000001000000ffffffff")
    header = (struct.pack("<HH", 1, 1) + bytes(4) + marker*2 + bytes(30)
              + struct.pack("<II6xI12xII16xI29x", 0, frames, 1, 45000, frames, 2))
    header += bytes(12 if version == 4 else 22)
    offset = len(header)+8 if version == 6 else track.stat().st_size
    return header + struct.pack("<II", 0x80000000 + version, offset)


def exercise(home):
    setup = home / "setup"
    game = home / "game"
    source = home / "files"
    native_files.prepare(native_files.CHD, source)
    setup.mkdir()
    shutil.copyfile(source / "F355.files", setup / "F355.files")
    saves = home / "saves"
    saves.mkdir()
    sentinel = saves / "player-test.sav"
    sentinel.write_bytes(b"existing profile")

    run(home, native_files.CHD, "identify")
    require(not game.exists(), "Selecting a disc wrote an installation before confirmation")
    region = home / "region.iso"
    region.write_bytes(b"SEGA SEGAKATANA ".ljust(48) + b"  E     " + bytes(32768-56))
    run(home, region, "identify", "another region")
    run(home, native_files.CHD, "cancel", "cancelled")
    require(not game.exists(), "Cancelled installation published a game folder")
    for name, data, reason in (
        ("bad.chd", b"invalid", "CHD v5"),
        ("bad.cdi", bytes(20), "CDI footer"),
        ("bad.gdi", b"1\n1 45000 4 2352 missing.bin 0", "Missing"),
        ("bad.cue", b'FILE "../outside.bin" BINARY', "relative track path"),
        ("bad.iso", bytes(32768), "original USA disc"),
        ("bad.bin", bytes(2048), "Select a CHD"),
    ):
        path = home / name
        path.write_bytes(data)
        run(home, path, "install", reason)
        require(not game.exists(), "Invalid import published a game folder")
    run(home, native_files.CHD, "install")
    native_files.verify(game)
    run(home, native_files.CHD, "install", "already exists")
    run(home, source, "files", "already exists")
    local = home / "developer"
    local.mkdir()
    run(local, source, "files")
    native_files.verify(local / "game")
    system = game / "system"
    other = local / "game/system"
    run(home, system, "verify")
    for name in ("console-flash.bin", "MK-0100_vmu_save_A1.bin", "vmu_save_A2.bin"):
        data = (system / name).read_bytes()
        require(len(data) == 131072 and data == (other / name).read_bytes(), f"Different {name}")
        if name != "console-flash.bin":
            require(struct.unpack_from("<12H", data, 255 * 512 + 64) ==
                    (255, 0, 255, 254, 1, 253, 13, 5, 200, 31, 0, 128), "Wrong Maple geometry")
        (other / name).write_bytes(bytes([data[0] ^ 1]) + data[1:])
        run(local, other, "verify", "Wrong console flash" if name == "console-flash.bin" else "Wrong initial")
        (other / name).write_bytes(data)
    run(local, other, "verify")
    broken = home / "broken"
    broken.mkdir()
    with (source / "1ST_READ.BIN").open("r+b") as stream:
        byte = stream.read(1)
        stream.seek(0)
        stream.write(bytes([byte[0] ^ 1]))
    run(broken, source, "files", "1ST_READ.BIN")
    require(not (broken / "game").exists(), "Published an incomplete installation")

    def convert(op, path, *args):
        subprocess.run([CHDMAN, op, "-i", native_files.CHD, "-o", path, *args],
                       check=True, timeout=180, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)

    repack = home / "repacked.chd"
    convert("copy", repack, "-c", "cdzl", "-hs", "19584", "-np", "3")
    require(native_files.digest(repack) != native_files.CHD_HASH, "Expected different compression")
    run(home, repack)
    native_files.prepare(repack, home / "repacked-files")

    gdi = home / "disc.gdi"
    convert("extractcd", gdi)
    run(home, gdi)
    native_files.prepare(gdi, home / "gdi-files")
    tracks = parse_gdi(gdi)
    raw = home / tracks[2]["file"]
    cue = home / "disc.CUE"
    cue.write_text("".join(f'FILE "{track["file"]}" BINARY\n  TRACK {track["number"]:02} '
                           f'{"MODE1/2352" if track["kind"] else "AUDIO"}\n    INDEX 01 00:00:00\n'
                           for track in tracks), encoding="utf-8-sig")
    run(home, cue)
    cooked = home / "Track 03 – test.iso"
    reader = DataTrack(gdi, tracks[2])
    try:
        with cooked.open("xb") as out:
            for chunk in reader.chunks(0, tracks[2]["sectors"] * 2048):
                out.write(chunk)
    finally:
        reader.stream.close()
    run(home, cooked)
    gdi.write_text(f'1\n1 45000 4 2048 "{cooked.name}" 0\n', encoding="utf-8")
    run(home, gdi)
    # Exercise the offset conventions of a shared BIN and a GDI track
    # starting after a stored pregap. Reuse the temporary cooked image.
    combined = home / "shared.bin"
    with combined.open("xb") as out, cooked.open("rb") as src:
        out.write(bytes(150 * 2048))
        shutil.copyfileobj(src, out)
    cue.write_text('FILE "shared.bin" BINARY\n TRACK 01 MODE1/2048\n INDEX 01 00:00:00\n'
                   ' TRACK 02 MODE1/2048\n INDEX 00 00:01:00\n INDEX 01 00:02:00\n')
    run(home, cue)
    gdi.write_text("1\n1 45000 4 2048 shared.bin 307200\n")
    run(home, gdi)

    cdi = raw.rename(home / "container.cdi")
    size = cdi.stat().st_size
    for version in (4, 5, 6):
        with cdi.open("r+b") as f:
            f.truncate(size)
            f.seek(size)
            f.write(discjuggler(cdi, version))
        run(home, cdi)

    # Corrupt the final payload after all preceding checks, exercising rollback.
    bad = home / "damaged"
    shutil.copytree(setup, bad / "setup")
    run(bad, cooked, "identify")
    with cooked.open("r+b") as f:
        f.seek((548368 - 45150) * 2048)
        byte = f.read(1)
        f.seek(-1, 1)
        f.write(bytes([byte[0] ^ 1]))
    run(bad, cooked, "identify", "1ST_READ.BIN")
    run(bad, cooked, "install", "1ST_READ.BIN")
    require(not (bad / "game").exists(), "Partial install after a late failure")
    require(sentinel.read_bytes() == b"existing profile", "Save changed")
    native_files.verify(game)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, default=TEST)
    TEST = parser.parse_args().exe.resolve(strict=True)
    require(native_files.digest(CHDMAN) == "8a74468e3b0879698835b57c3b58e88e5a51e4de73bee6ef755c28530b5b040f",
            "Use the pinned chdman for test conversions")
    require(native_files.digest(native_files.CHD) == native_files.CHD_HASH, "Expected the retained USA CHD")
    with TemporaryDirectory(prefix="media-", dir=ROOT / "private") as tmp:
        exercise(Path(tmp))
