"""Save a Motegi best lap through Single Play and check it after a restart."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from check_files import PRIVATE, digest, load, require
from check_series import ROW, STATIC, controls, encode, profile
from check_tracks import audit
from run_series import EXE, GAME, stage

CACHE = STATIC / "saved-lap-v1/motegi.sav"
LAP = "F355DATA.MTG"
PAYLOAD = "c147a1e2acc413cda35320820f21a1acfb70a8ee41dd4eae2edc07f8370611a2"
WRITE_FRAMES = 19450
READ_FRAMES = 8660
WRITE_IMAGES = [5000, 11000, 14800, 15250, 17440, 17680, 17960, 18220, 18360,
                18530, 18810, 18940, 19150, 19390]
WRITE_REVIEWED = {
    15250: "91798091eb8d52559bf411735d21691233fe41ed66a42c18ee49f12545e0a992",
    17680: "01f4f7ac94b4ecbf77ad707761e2a83ccca18277499e06a21841763e3dea18dc",
    18360: "56c8a928e14ecd05121436bcb43d07ea43c9869bb46777c7fc65f871ed6238ed",
    18810: "7c50f03f9976418622a918871a3a2a33f1e81b61002ac4171886807ddcfdd7bb",
}
READ_REVIEWED = {
    3710: "077845bc6ebbade7cb2089ca2bbc50a32820b4832cb2e842f742092b5524b7d1",
    4010: "1e59c94f5fc9481d44dce6d2c0a94367cdb19e4f852e15a4de298283422150b2",
    4580: "c5255f15d60e3b621da4f4bae6a4a53ecab70b88c0fc0c5cadd5a0efa50f1e1f",
    5350: "ba8588e1308ab09aa8e60ee8d40f3f2a194636baef10dc6036aad81d3d2e2b36",
    5500: "ddb354d18ad00a36790909fc22da4729ba1c69c53cb1dc121fd35e22b2a53f6a",
    5850: "0ea177e41261ca50773a99daedfbc18cd4a6a80417655e7636d6e64d781c3d60",
    6150: "bbe99b9fa0ccff2b5e2e0d1e7c1d7d0fa7a0e93d0ad3e3d2f21bfcbe436400a9",
    6440: "37505918c7acc10b0374e7b643d15b21b30a49e3ef17cf5b82abab75a582aa2d",
    6700: "ddb354d18ad00a36790909fc22da4729ba1c69c53cb1dc121fd35e22b2a53f6a",
    6860: "b7d545fdca0b645daad7f59db19eb67efc9c100f020b889db3b7297584104c8c",
    7320: "e99908d94e4f3df771537b0acc574381a7c8519f74b1a739a4294c8b1f7fd491",
    7510: "ff12f447648360d399218fbd5c1d85cc1c7b090f6c4284fa729dae34c840d5b2",
    7750: "bb6d09df684cc5604e341e503de6c27750c24a05c30aef852e2022dbd81bc484",
    7980: "7d87fc6b9389344e5b1db57046a5a4912f12bde7622202d0d324ffe75c302b36",
    8280: "b7d545fdca0b645daad7f59db19eb67efc9c100f020b889db3b7297584104c8c",
    8610: "61e0def6ffb58782dbe0e4a388cb9f965dc074ba2df34f5e2efd9c636265c5e1",
}


def menu(taps, images, actions=None):
    actions = {} if actions is None else actions
    for frame, button in taps.items():
        actions[frame] = [button, 0, 0, 0, 0]
        actions[frame + 8] = [0]*5
    for frame in images:
        actions.setdefault(frame, [0]*5)[1] = 1
    return encode(actions)


def write_plan():
    # Keep the accepted Single Play drive. After name entry move right
    # twice to Save Driving Data, choose A1 and change No to Yes.
    race = controls("race")[0]
    actions = {f: [b, 0, x, gas, brake] for f, b, _, x, gas, brake in ROW.iter_unpack(race[12:])
               if f < 15300}
    taps = {f: 4 for f in range(15300, 17101, 300)}
    taps.update({17530: 128, 17600: 128, 17730: 4, 18050: 4, 18310: 64, 18390: 4, 19010: 4})
    return menu(taps, WRITE_IMAGES, actions)


def read_plan():
    # Select the single A1 lap and Data Area 1. Confirm Yes, dismiss the
    # message and exit the card browser. Then move the graph marker,
    # change replay camera, pause, resume and back out to the main menu.
    taps = {1800: 8, 2180: 8, **{2400 + i*24: 32 for i in range(4)}, 2650: 4,
            3200: 4, 3500: 4, 3800: 4, 4100: 4, 4340: 64, 4420: 4, 4760: 4,
            4960: 2, 5160: 4, 5420: 32, 5550: 4, 5960: 132, 6050: 132, 6190: 128,
            6310: 4, 6510: 2, 6790: 32, 6910: 4, 7420: 16, 7600: 8, 7810: 8,
            8080: 2, 8370: 2}
    return menu(taps, READ_REVIEWED)


def check_lap(raw, seeds):
    # The game must write the lap alongside the original pair on A1.
    images = profile.decode(raw)
    info = profile.check(images)
    files = dict(info[0])
    lap = files.pop(LAP, None)
    require(lap and lap["payload_sha256"] == PAYLOAD, "Wrong Motegi best lap")
    require(files == profile.inspect_card(seeds[0]) and images[1] == seeds[1],
            "A player file, system file or second card changed")
    return lap


def verify(trace, writing):
    run = load(trace / "run.json")
    if writing:
        plan, frames, images, reviewed = write_plan(), WRITE_FRAMES, WRITE_IMAGES, WRITE_REVIEWED
        track = "motegi"
    else:
        plan, frames, images, reviewed = read_plan(), READ_FRAMES, list(READ_REVIEWED), READ_REVIEWED
        track = None
    require(run["frame_limit"] == frames and run["game_widescreen"], "Wrong lap run configuration")
    result = audit(track, trace, run, plan, images, (), lap_save=writing)
    for frame, expected in reviewed.items():
        require(result["captures"][f"menu-{frame}.png"] == expected, f"Unexpected lap screen at {frame}")
    before, after = load(trace / "profile.json"), load(trace / "profile-result.json")
    save = trace.parent / "saves" / ("player-" + run["profile_name"] + ".sav")
    require(after["changed"] == writing and digest(save) == after["revision"]
            and profile.decode(save.read_bytes()) == profile.cards(trace / "cards"), "Wrong profile publication")
    require((before["revision"] is None if writing else before["revision"] == after["revision"]),
            "Unexpected starting profile")
    result["lap"] = check_lap(save.read_bytes(), profile.cards(GAME / "game/system"))
    return result


def run(home, writing):
    key = "write" if writing else "read"
    checks = home / "checks"
    plan, frames = (write_plan(), WRITE_FRAMES) if writing else (read_plan(), READ_FRAMES)
    (checks / (key + ".bin")).write_bytes(plan)
    print(f"{key} / {frames:,} frames (~{frames/60:.0f}s)", flush=True)
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    subprocess.run([home / "F355.exe", "--check", key, key, str(frames), "lap", "wide"],
                   cwd=home, startupinfo=startup, timeout=60 + frames / 30, check=True)
    return verify(checks / ("run-" + key), writing)


def check(refresh=False):
    results = {}
    with tempfile.TemporaryDirectory(prefix="lap-", dir=PRIVATE) as temp:
        home = Path(temp)
        stage(home, GAME, EXE)
        checks = home / "checks"
        (checks / "saves").mkdir(parents=True)
        save = checks / "saves/player-lap.sav"
        try:
            if refresh or not CACHE.exists():
                results["write"] = run(home, True)
            else:
                check_lap(CACHE.read_bytes(), profile.cards(home / "game/system"))
                shutil.copyfile(CACHE, save)
            # Only the ordinary profile is shared between the two processes.
            results["read"] = run(home, False)
            if "write" in results:
                CACHE.parent.mkdir(parents=True, exist_ok=True)
                save.replace(CACHE)
        except Exception:
            failed = Path(tempfile.mkdtemp(prefix="failed-lap-", dir=PRIVATE))
            checks.rename(failed / "checks")
            print(f"Lap evidence saved in {failed}", file=sys.stderr)
            raise
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--refresh", action="store_true", help="Drive four Motegi laps again to replace the test save")
    args = parser.parse_args()
    print(json.dumps(check(args.refresh), indent=2))
