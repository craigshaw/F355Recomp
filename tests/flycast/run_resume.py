"""Cache and replay strict Championship checks from the round-two menu."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

import run_quick
from championship_edges import car_settings
from check_files import PRIVATE, digest, load, require
from check_series import SETUP_PAYLOAD, STATIC, encode, profile, setup_profile
from run_series import EXE, GAME, stage

CACHE = STATIC / "resume-recording-v1"
CASES = ("race", "setup")


def route(case):
    if case == "race":
        return run_quick.plans()[1], 1760
    # The round-two menu is ready immediately after the restore. Reuse
    # the reviewed Setup route through the confirmation of the A1 save.
    taps = {f - 2780: b for f, b in car_settings("setup").items() if f <= 5540}
    plan = {f: [button, 0, 0, 0, 0] for f, button in taps.items()}
    plan.update({f + 8: [0]*5 for f in taps})
    return encode(plan), 3020


def recipe(case):
    plan, frames = route(case)
    return hashlib.sha256(run_quick.plans()[0] + plan + str(frames).encode()).hexdigest()


def capture(home, case, saved):
    plan, frames = route(case)
    loaded = run_quick.play(home, case, plan, frames, "record@150", changed=case == "setup")
    require(all(loaded[k] == saved[k] for k in ("pc", "cycles")), "Wrong snapshot origin")
    trace = home / "checks" / ("run-" + case)
    if case == "race":
        run_quick.check_short(home, trace)
    else:
        setup_profile(trace, load(trace / "run.json"), "round2save")
    path = trace / "resume.f355rec"
    return path, dict(recipe=recipe(case), sha256=digest(path), pc=saved["pc"],
                      cycles=saved["cycles"], frames=frames - loaded["frame"])


def replay(case, source, expected):
    require(expected["recipe"] == recipe(case), "Route changed. Refresh the fixture with --refresh.")
    require(digest(source) == expected["sha256"], "Changed regression recording")
    with tempfile.TemporaryDirectory(prefix="replay-", dir=PRIVATE) as temp:
        home = Path(temp)
        stage(home, GAME, EXE)
        (home / "recordings").mkdir()
        shutil.copyfile(source, home / "recordings" / (case + ".f355rec"))
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
        start = time.monotonic()
        run = home / "checks" / ("run-" + case)
        try:
            proc = subprocess.run([home / "F355.exe", "--replay", case, case], cwd=home,
                                  startupinfo=startup, timeout=60 + expected["frames"] / 30)
            seconds = round(time.monotonic() - start, 2)
            require(proc.returncode == 0, f"{case} replay failed with exit code {proc.returncode}")
            result = load(run / "replay-result.json")
            op, origin, pc, cycles, _ = (run / "quick-result.txt").read_text().splitlines()[0].split()
            require(op == "load" and int(pc) == expected["pc"] and int(cycles) == expected["cycles"],
                    "Wrong restored CPU or clock")
            total = load(run / "metrics.json")["frames"]
            require(result["match"] and result["frames"] == expected["frames"] == total - int(origin)
                    and result["recorded"]["snapshot_bytes"] > 0, "Different replay")
            cpu = load(run / "static-report.json")
            require(cpu["complete"] and cpu["armed"] and cpu["policy"] == "strict" and cpu["native"]
                    and not (cpu["stop"] or cpu["stale"] or cpu["declined"]), "Incomplete native run")
            inputs = load(run / "input-report.json")
            files, saves = (load(run / (s + "-report.json")) for s in ("file", "save"))
            require(inputs["mode"] == files["mode"] == saves["mode"] == "native"
                    and not (inputs["host_polls"] or inputs["live_polls"] or files["host_calls"]
                             or saves["host_calls"]) and inputs["native_replies"], "Unexpected host input or I/O")
            require(not (home / "saves").exists() and not (run.parent / "saves").exists(),
                    "Playback published a profile")
            require(saves["blocks"] == ([16, 0] if case == "setup" else [0, 0]), "Unexpected card writes")
            if case == "setup":
                card = profile.check(profile.cards(run / "cards"))[0]
                require(card["F355DATA.SYS"]["payload_sha256"] == SETUP_PAYLOAD, "Wrong saved settings")
            return dict(frames=result["frames"], seconds=seconds, native=cpu["native"],
                        fingerprint=result["fingerprint"], blocks=saves["blocks"])
        except Exception:
            if run.exists():
                failed = Path(tempfile.mkdtemp(prefix="failed-replay-", dir=PRIVATE))
                run.rename(failed / run.name)
                print(f"Evidence saved in {failed}", file=sys.stderr)
            raise


def publish(case, source, expected):
    # Replace the previous fixture only after a successful independent replay.
    result = replay(case, source, expected)
    source.replace(CACHE / (case + ".f355rec"))
    pending = source.parent / "fixture.json"
    pending.write_text(json.dumps(expected, indent=2) + "\n")
    pending.replace(CACHE / (case + ".json"))
    return result


def run(cases, refresh=False):
    CACHE.mkdir(parents=True, exist_ok=True)
    results, missing = {}, []
    for case in cases:
        path = CACHE / (case + ".f355rec")
        meta = path.with_suffix(".json")
        if refresh or not (path.exists() or meta.exists()):
            missing.append(case)
        else:
            results[case] = replay(case, path, load(meta))
    if missing:
        with tempfile.TemporaryDirectory(prefix="round-two-", dir=PRIVATE) as temp:
            home = Path(temp)
            stage(home, GAME, EXE)
            saved = run_quick.seed(home)
            # Race leaves the cards alone. Setup changes A1, so it runs last.
            for case in CASES:
                if case not in missing:
                    continue
                source, expected = capture(home, case, saved)
                results[case] = publish(case, source, expected)
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", choices=(*CASES, "all"), default="all", nargs="?")
    parser.add_argument("--exe", type=Path, default=EXE, help="Stage a candidate F355.exe in the temporary home")
    parser.add_argument("--refresh", action="store_true", help="Recreate local fixtures from clean cards")
    args = parser.parse_args()
    EXE = args.exe.resolve(strict=True)
    print(json.dumps(run(CASES if args.case == "all" else [args.case], args.refresh), indent=2))
