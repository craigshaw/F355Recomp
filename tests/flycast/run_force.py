"""Check virtual steering forces on scripted Motegi runs, with no hardware input or output."""
import csv
import math
from pathlib import Path
import struct
import tempfile

from run_wheel import EXE, GAME, PRIVATE, require, run, stage


CASES = (("force-right", "wheel-fine", [4645, 4714]),
         ("force-left", "wheel-fine", [4676]),
         ("sweep", "wheel-fine", []),
         ("wall", "pad-vib", [4508, 4577, 4660]),
         ("force-pause", "wheel-fine", []))


def verify_force(folder, case, hits):
    with (folder / "virtual-force.csv").open() as stream:
        rows = [{k: v if k == "state" else float(v) for k, v in r.items()}
                for r in csv.DictReader(stream)]
    with (folder / "wheel-events.csv").open() as stream:
        wheel = list(csv.DictReader(stream))
    require(len(rows) == len(wheel) + 1 and rows[-1]["state"] == "end", "Incomplete force trace")
    require([r["frame"] for r in rows if r["hit"]] == hits, "Unexpected impact edges")
    previous = 0
    protected_until = 0
    for frame, r in enumerate(rows, 1):
        require(r["frame"] == frame and all(math.isfinite(v) for k, v in r.items() if k != "state"),
                f"Bad force sample at {frame}")
        expected = "inactive" if frame < 3420 else "prime" if frame == 3420 else "active"
        if case == "force-pause" and 4462 <= frame <= 4562:
            expected = "prime" if frame == 4562 else "inactive"
        if frame == len(rows):
            expected = "end"
        require(r["state"] == expected, f"Unexpected state at {frame}: {r['state']}")
        require(bool(r["controlled"]) == (expected == "active" and case != "wall"),
                f"Unexpected Precision command witness at {frame}")
        if expected != "active":
            require(r["output"] == r["target"] == 0, f"Nonzero stop at {frame}")
        else:
            w = wheel[frame - 1]
            require((r["tick"], r["steering"], r["kph"]) == tuple(int(w[k]) for k in ("tick", "car", "kph")),
                    f"Wrong command at {frame}")
            for i in (0, 1):
                key = f"lateral{i}"
                require(struct.pack("<f", r[key]) == struct.pack("<I", int(w[key])),
                        f"Wrong front tyre at {frame}")
            target = sum(r[k] for k in ("tyre", "centre", "damping", "impact"))
            require(abs(r["target"] - target) < 1e-6 and not r["clipped"] and abs(r["guarded"]) <= 1,
                    f"Clipped or incorrect mix at {frame}")
            if r["hit"] or rows[frame-2]["kph"] - r["kph"] >= 15:
                protected_until = frame + 12
            protected = frame < protected_until
            require(protected == bool(r["collision"]), f"Incorrect protection window at {frame}")
            if protected and abs(target) > .24:
                excess = abs(target) - .24
                target = math.copysign(.24 + .06 * excess / (.06 + excess), target)
            require(abs(target - r["guarded"]) < 1e-6, f"Incorrect collision guard at {frame}")
            step = .12 if protected else .375
            output = max(previous - step, min(previous + step, target))
            if protected:
                output = 0 if output * target <= 0 else max(-.30, min(.30, output))
            require(abs(r["output"] - output) < 1e-6, f"Unexpected slew at {frame}")
            require(0 <= r["relief"] <= .25, f"Excessive understeer relief at {frame}")
            require(bool(r["impact"]) == any(h <= frame < h + 4 for h in hits),
                    f"Unexpected impact duration at {frame}")
            if r["hit"]:
                require(r["impact"] * r["angle"] < 0 and abs(r["impact"]) <= .150001,
                        f"Invalid wall pulse at {frame}")
            if r["load0"] + r["load1"] == 0:
                require(r["tyre"] == 0, f"Unloaded axle spike at {frame}")
        previous = r["output"]

    def output(frame):
        return rows[frame - 1]["output"]

    if case in ("force-right", "force-left"):
        sign = 1 if case == "force-right" else -1
        require(sign * output(3972) < sign * output(3973) < 0 < sign * output(4012),
                "Low speed steering resistance")
        require(sign * output(4452) < -.15 and sign * output(4472) > .25
                and sign * output(4512) < -.25, "Turn-in or reversal")
        require(sign * output(4532) > .1 and abs(output(4552)) < .01, "Release or recovery")
        require(sign * output(4603) < -.50 and -.25 < sign * output(4625) < -.18
                and rows[4602]["relief"] == 0 and rows[4639]["relief"] > .20
                and -.20 < sign * output(4640) < -.15,
                "Expected steering to lighten with front slip")
    if case == "force-pause":
        require(output(4461) < 0 and output(4563) < 0, "Missing resistance either side of pause")
    peak = max(abs(r["output"]) for r in rows)
    print(f"{case}: peak {peak:.3f}, slew limited {sum(int(r['limited']) for r in rows)}, hits {hits}")


if __name__ == "__main__":
    results = PRIVATE / "recomp/static-v1"
    results.mkdir(parents=True, exist_ok=True)
    dest = Path(tempfile.mkdtemp(dir=results, prefix="virtual-force-"))
    print(dest, flush=True)
    with tempfile.TemporaryDirectory(dir=PRIVATE, prefix="force-check-") as temp:
        home = Path(temp)
        stage(home, GAME, EXE, copy=True)
        (home / "checks").mkdir()
        for case, port, hits in CASES:
            run(home, dest, case, port, "original", force=True)
            verify_force(dest / (case + "-" + port), case, hits)
