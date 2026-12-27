"""Check the USA Motegi task, car, archive and projection hypotheses offline."""
import argparse
import hashlib
import json
import math
import struct
from collections import Counter
from pathlib import Path

PRIVATE = Path(__file__).resolve().parents[2] / "private"
REFERENCE = PRIVATE / "traces/20261011T181513482Z-baseline-driving-native"
DRIVING = {4460, 12000, 14500, 24600, 25300}
TRACK = DRIVING | {15150, 15500, 16000, 17400}
ARCHIVES = ("F355", "ADX_BGM", "ADX_DJ", "ADX_TR", "CS", "OBJ", "SPRITE")
CAR, STRIDE = 0x2A40E0, 0x624
PHYSICS, PHYSICS_STRIDE = 0x2BC46C, 0x6D8
CAMERA = 0x1A3BE0


def require(ok, message):
    if not ok:
        raise ValueError(message)


def load(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def rows(path):
    with path.open(encoding="utf-8-sig") as stream:
        for line in stream:
            yield json.loads(line)


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def u16(data, offset):
    return struct.unpack_from("<H", data, offset)[0]


def pointer(data, offset):
    addr = u32(data, offset) - 0x0C000000
    require(0 <= addr < len(data), f"bad RAM pointer at {offset:#x}")
    return addr


def name_at(data, offset):
    return data[offset:data.index(b"\0", offset, offset + 128)].decode("ascii")


def check_archives(data, audit, sample=None):
    # Registration order is significant. A basename alone is ambiguous.
    total = 0
    for slot, stem in enumerate(ARCHIVES):
        record = pointer(data, 0x242744 + slot * 4)
        names = pointer(data, 0x1EF574 + slot * 28)
        name = stem + ".AFS"
        members = audit[name]
        require(name_at(data, record + 16) == name, f"wrong archive in slot {slot}")
        require(u32(data, record + 8) == u32(data, record + 12) == len(members), name)
        sector = u16(data, record + 60)
        for i, member in enumerate(members):
            length = u16(data, record + 62 + i * 2)
            require(member["index"] == i and member["offset"] == sector * 2048
                    and (member["bytes"] + 2047) // 2048 == length
                    and name_at(data, names + u32(data, names + i * 4)) == member["name"],
                    f"archive member mismatch at {name}[{i}]")
            if slot == 0 and sample is not None:
                # Use the game's sector, trim padding using the exact size
                # from the AFS header, then compare with the disc audit.
                size = u32(sample, 12 + 8 * i)
                payload = sample[sector * 2048:sector * 2048 + size]
                require(size == member["bytes"] and hashlib.sha256(payload).hexdigest() == member["sha256"],
                        f"offline read failed at {name}[{i}]")
            sector += length
        total += len(members)
    require(total == 443, "unexpected member count")


def disc_profile(audit):
    # Separate dynarec coverage recording, including repeat reads. Disc FAD
    # is LBA + 150. The replacement BIOS's initial load is outside this log.
    folder = PRIVATE / "traces/20261009T200514511Z-coverage-recorded-cycle-coverage"
    sectors = Counter()
    requests = 0
    for event in rows(folder / "coverage-events.jsonl"):
        if event["type"] != "disc_read":
            continue
        require(event["sector_size"] == 2048, "unexpected sector format")
        start = event["fad"] - 150
        sectors.update(range(start, start + event["returned"]))
        requests += 1
    files = {f["path"]: f for f in load(PRIVATE / "audit/disc.json")["files"]}
    by_archive = {}
    covered = 0
    for stem in ARCHIVES:
        for suffix in (".TBL", ".AFS"):
            entry = files[stem + suffix]
            base = entry["extent_lba"]
            covered += sum(count for lba, count in sectors.items()
                           if 0 <= (lba - base) * 2048 < entry["bytes"])
        archive_base = files[stem + ".AFS"]["extent_lba"]
        hits = []
        for member in audit[stem + ".AFS"]:
            start = archive_base + member["offset"] // 2048
            length = (member["bytes"] + 2047) // 2048
            hits.append(sum(sectors[lba] for lba in range(start, start + length)))
        by_archive[stem] = dict(members=sum(bool(n) for n in hits), sectors=sum(hits))
    return dict(source=folder.name, requests=requests, returned_sectors=sum(sectors.values()),
                archive_and_table_sectors=covered, unique_lbas=len(sectors),
                member_sectors=sum(v["sectors"] for v in by_archive.values()),
                members_touched=sum(v["members"] for v in by_archive.values()), payloads=by_archive)


def check_tasks(data, frame):
    count = u32(data, 0x2B9BD0)
    require(0 < count < 256, f"unexpected task count at {frame}")
    slots = (0x2BBDE4 + i * 4 for i in range(1, count))
    tasks = [pointer(data, slot) for slot in slots if u32(data, slot)]
    callbacks = {u32(data, t + 44) for t in tasks}
    on_track = {0x0C055EC0, 0x0C05AB60, 0x0C049D60} <= callbacks
    require(on_track == (frame in TRACK), f"track task mismatch at {frame}")
    players = [pointer(data, t + 16) for t in tasks if u32(data, t + 44) == 0x0C03D420]
    if frame not in DRIVING:
        require(not players, f"unexpected player at {frame}")
        return
    require(players == [CAR] and sum(u32(data, t + 44) == 0x0C04B900 for t in tasks) == 7,
            f"unexpected driver tasks at {frame}")
    for i in range(8):
        car = CAR + i * STRIDE
        body = PHYSICS + i * PHYSICS_STRIDE
        velocity = struct.unpack_from("<3f", data, car + 0x24)
        speed = struct.unpack_from("<f", data, car + 0xC8)[0]
        require(data[car + 5] == i and abs(speed - math.hypot(*velocity)) < 0.00002
                and abs(u16(data, car + 0xE0) - speed * 216) <= 1, f"car {i} at {frame}")
        for wheel in range(4):
            require(pointer(data, body + 0x100 + wheel * 4) == body + 0x110 + wheel * 0xF8,
                    f"wheel {wheel} of car {i} at {frame}")
    # This equality is specific to the sampled steering states, before saturation.
    steering = struct.unpack_from("<i", data, 0x2A9358 + 0x34)[0]
    require(struct.unpack_from("<h", data, CAR + 0xEA)[0] == steering * 258,
            f"steering at {frame}")


def projection(data):
    aspect, left, right, _, _, near, far, angle = struct.unpack_from("<7fH", data, CAMERA)
    return angle * 360 / 65536, right - left, aspect, near, far


def driving_check(a, b, frame, horizontal_scale=4/3):
    angle, width, ratio, near, far = projection(a)
    wide_angle, wide_width, wide_ratio, wide_near, wide_far = projection(b)
    require(a[0x2A8AAE] == 0 and b[0x2A8AAE] == 1 and (near, far) == (wide_near, wide_far)
            and abs(wide_ratio / ratio - horizontal_scale) < 0.00001
            and abs(wide_width / width - horizontal_scale) < 0.001
            and abs(wide_angle - math.degrees(2 * math.atan(math.tan(math.radians(angle / 2)) * horizontal_scale))) < 0.03,
            f"projection at {frame}")
    require(u32(a, 0x2A8A84) == u32(b, 0x2A8A84), f"game tick at {frame}")
    for i in range(8):
        car = CAR + i * STRIDE
        for offset, size in ((0x10, 12), (0x24, 12), (0xC8, 4), (0xE0, 2), (0x148, 3)):
            start = car + offset
            require(a[start:start + size] == b[start:start + size], f"car {i} +{offset:#x} at {frame}")
    end = PHYSICS + 8 * PHYSICS_STRIDE
    require(a[CAR:CAR+STRIDE] == b[CAR:CAR+STRIDE] and a[PHYSICS:end] == b[PHYSICS:end],
            f"player or physics data changed at {frame}")
    return dict(frame=frame, angle_degrees=[round(angle, 3), round(wide_angle, 3)],
                vertical_span_change_percent=round(100 * (wide_width / wide_ratio / (width / ratio) - 1), 4),
                place=u16(b, CAR + 0x148) + 1, lap=b[CAR + 0x14A] + 1,
                player_equal=a[CAR:CAR+STRIDE] == b[CAR:CAR+STRIDE],
                physics_equal=a[PHYSICS:end] == b[PHYSICS:end],
                differing_car_bytes=sum(x != y for x, y in zip(a[CAR:CAR+8*STRIDE], b[CAR:CAR+8*STRIDE])))


def check_route(folder):
    config = load(folder / "run.json")
    report = load(folder / "static-report.json")
    require(config["menu_plan_sha256"] == "b7d1c263b705ccf11695b194b6542a9351975080ad8bd92e7ef78f1714e8a2f0"
            and config["frame_limit"] == 25310 and load(folder / "process-exit.json")["exit_code"] == 0,
            "expected the complete accepted Motegi input plan")
    require(report["mode"] == "host" and report["policy"] == "strict" and report["armed"]
            and report["start_pc"] == 0xAC008300 and report["complete"] and report["native"] > 0
            and not (report["stop"] or report["declined"] or report["stale"]), "strict execution failed")
    clocks = [(r["frame"], r["cycles"]) for r in rows(folder / "frame-timing.jsonl") if "cycles" in r]
    events = list(rows(folder / "menu-events.jsonl"))
    markers = [{k: v for k, v in row.items() if k != "pc"} for row in events
               if row["type"] in ("action", "input")]
    require([frame for frame, _ in clocks] == list(range(1, 25311)) and len(markers) == 9172
            and events[-1]["type"] == "end" and events[-1]["complete"], "truncated clocks or inputs")
    images = {}
    for event in events:
        if event["type"] == "image":
            frame = event["requested_frame"]
            require(event["ok"] and event["captured_frame"] == frame, f"missed capture at {frame}")
            with (folder / f"menu-{frame}.png").open("rb") as png:
                size = struct.unpack_from(">II", png.read(24), 16)
            require(size == (event["width"], event["height"]), f"wrong PNG dimensions at {frame}")
            images[frame] = size
    require(len(images) == 46, "missing images")
    return config, report, clocks, markers, images


def check(wide, profile=False):
    audit = {a["archive"]: a["members"] for a in load(PRIVATE / "audit/archives.json")["archives"]}
    config, reference, clocks, markers, images = check_route(REFERENCE)
    snapshots = sorted(int(p.name.split(".")[0][5:]) for p in REFERENCE.glob("menu-*.ram.bin"))
    require(len(snapshots) == 14 and DRIVING.issubset(snapshots), "incomplete reference")
    result = dict(reference=REFERENCE.name, snapshots=len(snapshots), members_per_snapshot=443,
                  driving_frames=sorted(DRIVING))
    sample = None
    if profile:
        sample = (PRIVATE / "files/F355.AFS").read_bytes()
        result["disc"] = disc_profile(audit)
        result["verified_payloads"] = len(audit["F355.AFS"])
    if wide:
        run, report, timing, inputs, captures = check_route(wide)
        require(run["game_widescreen"] and run["disc_sha256"] == config["disc_sha256"]
                and run["rtc_seed"] == config["rtc_seed"] and run["flash_seed_sha256"] == config["flash_seed_sha256"]
                and report["identity"] == reference["identity"], "wrong widescreen run")
        require(clocks == timing and inputs == markers, "scanout or input divergence")
        require(captures.keys() == images.keys(), "different capture points")
        # These ranges describe only this fixed test route. The runtime
        # classifies scenes from tasks and camera state, never frame numbers.
        menus = [n for n in images if 18000 <= n <= 23500]
        for frame in images:
            expected = images[frame] if frame in menus else (640, 360)
            require(captures[frame] == expected, f"wrong output aspect at {frame}")
        changed = []
        for frame in menus:
            png = f"menu-{frame}.png"
            if (wide / png).read_bytes() != (REFERENCE / png).read_bytes():
                changed.append(frame)
        result.update(wide=wide.name, executable=run["executable_sha256"], native=report["native"],
                      matching_clocks=len(clocks), matching_markers=len(markers),
                      matching_menu_images=len(menus) - len(changed), changed_menu_frames=changed,
                      wide_images=[n for n, size in captures.items() if size == (640, 360)],
                      driving=[])
    for frame in snapshots:
        name = f"menu-{frame}.ram.bin"
        before = (REFERENCE / name).read_bytes()
        check_tasks(before, frame)
        check_archives(before, audit, sample if frame == 4460 else None)
        if wide:
            after = (wide / name).read_bytes()
            require(after[0x2A8AAE] == int(frame in TRACK), f"wrong game screen option at {frame}")
            check_tasks(after, frame)
            check_archives(after, audit)
            if frame in DRIVING:
                result["driving"].append(driving_check(before, after, frame))
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wide", type=Path, help="completed 25,310-frame -GameWidescreen trace directory")
    parser.add_argument("--disc-profile", action="store_true", help="map separate coverage reads and check F355.AFS payloads")
    args = parser.parse_args()
    print(json.dumps(check(args.wide, args.disc_profile), indent=2))
