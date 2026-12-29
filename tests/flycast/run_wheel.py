"""Cold-start, scripted USA controller experiments. Never read a physical controller."""
import argparse
import csv
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from run_series import EXE, GAME, PRIVATE, stage
from check_series import controls, encode, ROW
from hybrid_check import load, require

# Signed 16-bit samples. At 540 degrees, 61, 121 and 243 are about
# 0.5, 1 and 2 degrees. Include both sides of the centre bin boundaries.
FINE = (0, -257, -256, -255, -243, -121, -61, -1, 0, 1, 61, 121, 243, 255, 256, 257, 0)


def route(name):
    if name == "devices":
        data, _, _ = controls("devices")
        return data, 8370
    # First Championship race. Keep the known intro pulse and menu sequence.
    data, _, _ = controls("intermediate" if name == "shift" else "grid")
    actions = {f: [button, 0, x, gas, brake]
               for f, button, _, x, gas, brake in ROW.iter_unpack(data[12:]) if f < 3500}
    if name == "force-pause":
        actions[4184] = [0, 0, 0, 65535, 0]
        for f in (4450, 4460, 4468, 4560, 4568):
            actions[f] = [8 if f in (4460, 4560) else 0, 0, 8192, 65535, 0]
        actions[4600] = [0, 0, 0, 65535, 0]
        return encode(actions), 4650
    if name in ("force-right", "force-left"):
        sign = 1 if name == "force-right" else -1
        for f, value in ((3950, 0), (3970, 8192), (3990, 16384), (4010, 0), (4184, 0),
                         (4450, 8192), (4470, -8192), (4510, 8192), (4530, 0),
                         (4600, 32767), (4720, 0)):
            actions[f] = [0, 0, sign * value, 65535 if f >= 4184 else 0, 0]
        return encode(actions), 4780
    if name in ("straight", "wall"):
        for f in (4184, 4450, 4510, 4540, 4570, 4600, 4650, 4700):
            turn = 32767 if name == "wall" and f >= 4450 else 0
            actions[f] = [0, int(f >= 4450), turn, 65535, 0]
        return encode(actions), 4720
    if name == "fine":
        for i, value in enumerate(FINE):
            actions[3960 + 8*i] = [0, 0, value, 0, 0]
        actions[4100] = [0, 0, 0, 65535, 0]
        for i, value in enumerate((32767, -32768, 0)):
            actions[4190 + 10*i] = [0, 0, value, 65535, 0]
        for i, value in enumerate(FINE):
            actions[4390 + 8*i] = [0, 0, value, 65535, 0]
        return encode(actions), 4550
    if name == "shift":
        for frame, button in ((4300, 0), (4650, 4), (4780, 4), (4900, 2),
                              (5020, 16), (5080, 32), (5140, 512), (5200, 1024)):
            actions[frame] = [button, 0, 0, 65535, 0]
            actions[frame+8] = [0, 0, 0, 65535, 0]
        for f in (2870, 4500, 4760, 4880, 5000, 5070, 5130, 5250):
            actions[f] = [0, 1, 0, 65535 if f >= 4300 else 0, 0]
        return encode(actions), 5280
    # Steps are Maple bytes. Deliver the exact low endpoint of each bin.
    def set_axes(frame, axis, gas=0, brake=0):
        actions[frame] = [0, 0, (axis-128)*256, gas*257, brake*257]

    for i, axis in enumerate((128, 127, 129, 64, 63, 190, 191, 0, 255, 128)):
        set_axes(3960 + 16*i, axis)
    for i, (gas, brake) in enumerate(((127, 0), (0, 255), (255, 127), (0, 0), (255, 0))):
        set_axes(4120 + 16*i, 128, gas, brake)
    for frame in (4450, 4970):
        for i, axis in enumerate((129, 128, 127, 128, 136, 120, 128, 160, 96, 128, 255, 0, 128)):
            set_axes(frame + 10*i, axis, 255)
    for f in (3950, 4400, 4960, 5160):
        actions[f] = [0, 1, 0, 65535 if f >= 4400 else 0, 0]
    if name in ("left", "right"):
        # Options -> Game Settings -> Steering. Move from 3 to 0 or 6.
        taps = {1800: 8, 2180: 8, **{2400+i*24: 32 for i in range(5)},
                2650: 4, 2950: 4, 3210: 4,
                **{3300+i*32: 64 if name == "left" else 128 for i in range(3)},
                3460: 4, 3570: 2, 3830: 2, **{4110+i*32: 16 for i in range(4)}}
        shifted = {f+1800: a for f, a in actions.items() if f >= 2540}
        for frame, button in taps.items():
            shifted[frame] = [button, 0, 0, 0, 0]
            shifted[frame+8] = [0]*5
        for frame in (3190, 3280, 3430, 3770, 4060, 4310, 4920):
            shifted[frame] = [0, 1, 0, 0, 0]
        return encode(shifted), 6990
    return encode(actions), 5190


def check_drive(out, case, port, samples):
    # Scanout F precedes poll F. In this stretch there is one list and
    # one advancing game tick per frame. Establish those facts first.
    wheel = port.startswith("wheel")
    offset = 1800 if case in ("left", "right") else 0
    setting = {"left": 0, "right": 6}.get(case, 3)
    by_frame = {s["frame"] - offset: s for s in samples}
    drive = samples[3950 + offset:]
    if case == "force-pause":
        drive = samples[3950:4460]  # only require continuous physics before Start
    require(all(s["setting"] == setting for s in drive), "Unexpected Steering setting")
    require(max(s["kph"] for s in drive) > 60, "Car did not get moving")
    with (out / "input-events.csv").open() as stream:
        events = list(csv.reader(stream))
    polls = {int(r[2]): (int(r[1]), int(r[3]), int(r[5])) for r in events if r[0] == "P"}
    packets = {int(r[1]): int(r[-1]) & 255 for r in events if r[0] == "C"}
    for sample in drive:
        frame = sample["frame"]
        number, cycles, raw = polls[frame - 2]
        delivered = samples[frame - 2]  # index of scanout F-1
        axis = (raw + 32768) >> 8
        require(delivered["list"] == number and cycles < delivered["delivery"] <= delivered["cycles"]
                and sample["tick"] == delivered["tick"] + 1 and packets[number] == axis,
                f"Unexpected poll, delivery or tick at {frame}")
        if wheel:
            signed = max(-127, axis - 128)
            command = signed * 258
            if port == "wheel-fine":
                span = 32768 if raw < 0 else 32767
                command = (1 if raw >= 0 else -1) * ((abs(raw) * 32766 + span//2) // span)
            require((sample["axis"], sample["steer"], sample["car"]) == (axis, signed, command),
                    f"Unexpected Racing Controller response at {frame}")

    if case == "shift":
        changes = [(b["frame"], b["gear1"]) for a, b in zip(drive, drive[1:]) if a["gear1"] != b["gear1"]]
        expected = [(5022, 2), (5082, 1)] if wheel else [(4652, 2), (4782, 3), (5202, 2)]
        require(drive[0]["gear1"] == 1 and changes == expected, f"Unexpected gear sequence {changes}")
        return {"shifts": changes}
    if case == "fine":
        result = {}
        for start in (3960, 4390):
            frames = [start + 8*i for i in range(len(FINE))]
            require(tuple(polls[f][2] for f in frames) == FINE, "Lost sub-byte input in plan")
            result[str(start)] = [by_frame[f+2]["car"] for f in frames]
        return {"fine_commands": result}
    if case in ("straight", "wall", "force-right", "force-left", "force-pause"):
        return {"retriggers": [(b["frame"], b["vib_id"]) for a, b in zip(drive, drive[1:])
                               if b["cooldown"] > a["cooldown"]]}

    # Overlap both pedals, then release both in one poll.
    for i in range(9):
        row = by_frame[4169+i]
        expected = (255 >> i, 127 >> i)
        require((row["gas"], row["brake"]) == (row["car_gas"], row["car_brake"]) == expected,
                f"Unexpected pedal release at {row['frame']}")
    if wheel:
        require([by_frame[f]["keys"] & 0x60000 for f in (4010, 4026, 4042, 4058)]
                == [0, 0x20000, 0, 0x40000], "Wheel direction thresholds changed")
    else:
        require(by_frame[4562]["car"] > 0, "Expected the pad to ramp through the reversal")
    return {"setting": setting, "reversal": [by_frame[f]["car"] for f in range(4561, 4573)],
            "quarter_step": [by_frame[f]["car"] for f in range(4522, 4529)]}


def check_vibration(out, case, samples):
    # The title also vibrates the pack. Only compare messages on track.
    with (out / "vibration-events.csv").open() as stream:
        writes = [r for r in csv.DictReader(stream) if r["request"].startswith("0200020e 00010000 ")]
    require(writes and all(r["reply"] == "00020007" for r in writes), "Missing Jump Pack response")
    first = samples[3950]["list"]
    drive = [r["request"].split()[-1] for r in writes if int(r["poll"]) >= first]
    if case == "straight":
        require(not drive, "Unexpected vibration on the straight")
    elif case == "wall":
        impact = ["000f7010", "000f0710", "000f0010"]
        lower_speed = ["000f5010", "000f0510", "000f0010"]
        require(drive == impact + 2 * lower_speed, "Unexpected wall vibration")
    elif case == "sweep":
        require(drive == ["000f5010", "000f0010"] * 21, "Unexpected sweep vibration")
    return len(drive)


def verify(out, case, port, frames):
    inputs = load(out / "input-report.json")
    require(inputs.get("wheel_probe", "pad") == port and inputs["live_polls"] == inputs["host_polls"] == 0,
            f"Wrong input source in {out.name}")
    bus = inputs["native_maple"]
    require(bus["lists"] == bus["delivered"] == inputs["polls"] and not bus["aborted"],
            "Incomplete Maple delivery")
    with (out / "wheel-events.csv").open() as stream:
        samples = [{k: int(v) for k, v in row.items()} for row in csv.DictReader(stream)]
    require([s["frame"] for s in samples] == list(range(1, frames+1)), "Incomplete wheel trace")
    require(all(s["cycles"] >= s["delivery"] for s in samples), "Invalid Maple completion time")
    identity = 2 if port.startswith("wheel") else 1
    require(all(s["type"] == identity for s in samples[3950:]), "Wrong in-game device type")
    summary = {"type": identity, "peak_kph": max(s["kph"] for s in samples[-1000:])}
    if case != "devices":
        summary.update(check_drive(out, case, port, samples))
    if port == "pad-vib" and case != "devices":
        summary["driving_vibration_writes"] = check_vibration(out, case, samples)
    return summary


def run(home, dest, case, port, aspect, *, force=False):
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    data, frames = route(case)
    checks = home / "checks"
    key = case + "-" + port
    (checks / (key + ".bin")).write_bytes(data)
    print(key, frames, flush=True)
    result = subprocess.run([home / "F355.exe", "--check", key, key, str(frames), "-", aspect],
                            cwd=home, startupinfo=startup, timeout=90+frames/24,
                            env=dict(os.environ, F355_WHEEL_PROBE=port,
                                     F355_VIRTUAL_FORCE="1" if force else "0"))
    source = checks / ("run-" + key)
    out = dest / key
    out.mkdir()
    evidence = {"static-report.json", "input-report.json", "save-report.json", "wheel-events.csv",
                "input-events.csv", "vibration-events.csv", "run.json", "process-exit.json"}
    if force:
        evidence.add("virtual-force.csv")
    else:
        require(not (source / "virtual-force.csv").exists(), "Unexpected force trace")
    for p in source.iterdir():
        if p.name in evidence or p.suffix == ".png":
            shutil.copyfile(p, out / p.name)
    report = load(out / "static-report.json")
    require(result.returncode == 0 and report["complete"] and report["policy"] == "strict"
            and report["native"] > 0 and not (report["stop"] or report["stale"] or report["declined"]),
            f"Failed {key} ({result.returncode}): {report.get('stop')}")
    print(key, json.dumps(verify(out, case, port, frames)), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", choices=("sweep", "fine", "devices", "shift", "left", "right",
                                         "straight", "wall"))
    parser.add_argument("ports", choices=("pad", "wheel", "wheel-fine", "wheel-a1", "pad-vib"), nargs="+")
    parser.add_argument("--wide", action="store_true", help="Match the launcher default view")
    args = parser.parse_args()
    results = PRIVATE / "recomp/static-v1"
    results.mkdir(parents=True, exist_ok=True)
    dest = Path(tempfile.mkdtemp(dir=results, prefix="wheel-"))
    print(dest, flush=True)
    with tempfile.TemporaryDirectory(dir=PRIVATE, prefix="wheel-") as temp:
        home = Path(temp)
        stage(home, GAME, EXE, copy=True)
        (home / "checks").mkdir()
        for port in dict.fromkeys(args.ports):
            run(home, dest, args.case, port, "wide" if args.wide else "original")
