"""Create and audit offline Championship, Single Play, Options and Driving Data input plans."""
import argparse
import json
from pathlib import Path
import struct

import championship_edges as edges
from check_files import PRIVATE, digest, load, require
from check_saves import SERIES_SOURCES, profile
from check_tracks import audit

STATIC = PRIVATE / "recomp/static-v1"
OUT = STATIC / "championship-v1"
MOTEGI = STATIC / "race-cycle/sdl-startup-correctness-20261011/input-plan.bin"
SUZUKA = STATIC / "suzuka-finish-v1/advance.bin"
FRAMES = {"grid": 3690, "pause": 5380, "testrun": 8360, "offcourse": 8360, "championship": 21500,
          "single": 7200, "driving": 7200, "race": 21500, "setup": 6630, "options": 4300,
          "data": 4500, "menu": 4180, "devices": 8370, **edges.FRAMES}
RESTORE_FRAMES = 6170
SETUP_PAYLOAD = "638a53d8277bd015507fec15c82d8b82aa4e8ad74061b8b328c71b53407c13d5"
OVERWRITE_PAYLOAD = "bcb75e1980e1ae07736c2ef4f2eba646896ef4af31926523e222afa9fc358d78"
HEADER = b"F355MN02"
ROW = struct.Struct("<IIIiII")

# Reviewed results, round change, name entry, retry and mode screens on the test renderer.
REVIEWED = {
    **edges.REVIEWED,
    "devices": {
        3350: "02beb9feedec9848746a80727f3ff90a613630dd3548a86f49a451b8ec9ddb7f",
        3650: "1e6732c0f783b92b320b00aecfb4d88988c061094d18e0675bbb82966b579dbe",
        3900: "3d46b1c0a6cc16216e8b494e953a961b80cbd7a6292b5bc314559b5871777c55",
        4750: "9c9454f093d91f079b5a4f802722b6e9d3d925bb16d805e2669f0b2da21e53aa",
        5020: "5d81f62021ad1319b28ce6109dfa30fe3ae4873f130258f1ada9de4264648532",
        5750: "eb10e0a0d73f4e3cc47ab0fbbad29670e59dcb2b5652107f2dd2d50cf6d3b745",
        6120: "828e41c5c19df9064dce244c7ab16e78872607d58135eacf3b3090583ff958b5",
        6350: "ef27cefd799837459360215efcb6e7abdd38d9388e121471c989517f93fbfb3c",
        6550: "1c26ca6f42134b6e9f9f107e222ffffe87c3c51a4c535d9c005298df4da360c9",
        6670: "b413372064196700ac7b1d9df196f587c9ebb16a9661e07d955e8a459cdad159",
        6760: "30575eefb51f3962eb76ae70803f20ff6e277eea321f057056776dcd615e4081",
        6960: "8b3f6237116529063c7a2f79ccd959ac5a0cf2065edb53927dcf8ac998ddfa18",
        7180: "c81e058a278fd2cb9a503ec0c7186f5af0825592421fa5a6744465edf2fd2ef7",
        8200: "c56bafe5957c8212464a85c757674ae65c7018a319182983d1afe15b239aa334",
    },
    "menu": {
        2360: "2021dc7450516342229c3f346dabd86b1cd656a953bf55532695d28ec1b57876",
        2450: "6671d52693b1ad48786898ba8686e2c98c196d265ef64cbafb401384e03c05ff",
        2538: "9b8c0477bcea0510a98dac6fc17660c3c5c8c511fc2b5909d8954bfdb8852bde",
        2626: "0676ba41b1b559a538ef68b5a4283987320f08f36ef4270cf1fdd7e4e712d694",
        2714: "7296455848bab89a1ebbc620c539c10fe86a74d7b232058453acac43109cf917",
        2802: "aa780fdb23587674d57473c2cb1c4e154da2070dd2edf30312a4dda6f84651c0",
        2890: "63f2b5511ecb1ebd5b668d9f220951227bf344bae0fa488419efcc50f6ace7c1",
        2978: "92ef1a2f9e9aed45b80cde2587118a22ac3597f1ca3b50b986874baf90c08542",
        3066: "c337382cf41f89f535518d8673a149a1c65830b057059fd9c97a593f295f876f",
        3250: "92ef1a2f9e9aed45b80cde2587118a22ac3597f1ca3b50b986874baf90c08542",
        3338: "63f2b5511ecb1ebd5b668d9f220951227bf344bae0fa488419efcc50f6ace7c1",
        3426: "aa780fdb23587674d57473c2cb1c4e154da2070dd2edf30312a4dda6f84651c0",
        3514: "7296455848bab89a1ebbc620c539c10fe86a74d7b232058453acac43109cf917",
        3602: "0676ba41b1b559a538ef68b5a4283987320f08f36ef4270cf1fdd7e4e712d694",
        3690: "9b8c0477bcea0510a98dac6fc17660c3c5c8c511fc2b5909d8954bfdb8852bde",
        3778: "6671d52693b1ad48786898ba8686e2c98c196d265ef64cbafb401384e03c05ff",
        3866: "c337382cf41f89f535518d8673a149a1c65830b057059fd9c97a593f295f876f",
        4090: "709baf012f2c9eaf088cb1518e0d0d988886947599e502dd4d433d1a763773d2",
    },
    "data": {
        3070: "4a986f38606e269581145e5a5b7d9ae09bbbbf77c4a10a93ef9e89ff4786a105",
        3590: "0cd76350230ca22783de517dc584fe1cb186ace15ff3bd31a32dbbd302c1e9b4",
        3850: "fef7512b4fafd1ba8afe4f436da428a96a10e6eb179b73a8c3d35159b8fc54ac",
        4140: "0097d97056f5d0333f24cdc0065ae9a4155ae89ff1871be57a1f54c379c770bb",
        4460: "6e476cd3031245cc0c51f37e4f53a4238937f4739b3731a6909ec9a7d17f368b",
    },
    "options": {
        3180: "8d178f9e2038d47f19de4ce7c18476dcfd007101f94aae83ba0af4386f42c3d4",
        3410: "d25159f40cf97d867368f99e7861f55aa8b9eef447c407451b8058babc9367a7",
        3710: "a50cf952ca9a1205bfee741958f1f1835ec576195f820652240177191b2343e5",
        3960: "06b76055672736dab31367d41df38ae46ca0828a42b2a5e764f24f118c145cf6",
        4240: "546961fa910ce75d9d38adef7d24e3375124b9dfbd6b5ba8d343d446f1995ffc",
    },
    "grid": {
        2740: "7c0ddfa385575c9041e27e4e1e86392cb5f159716fb8e10bff4f6236e806846c",
        3660: "4f3f06a36d2b484e5f19ce7c94b1ab3586f52a51ace0c25e48d751a2e0751a18",
    },
    "setup": {
        3550: "d3ac06d98436c2db32f899957aa2517f63b497d6a69435e6acba5308797b586c",
        3810: "6bed8276b4112901e0d4d27a53e82b3c12dd3f75ed2f39bed0a1b4e1907071ce",
        4210: "a6051bedf6962395d0b78b3bf7cea19b1175c1a8b5ca193a8c4aa6099d33be93",
        4380: "fd56a956060c949eb1291c0cf5b8a8f591f91201339c9834f989dbea2e89d29a",
        4760: "bb4866dcede54396114d8a7a685af40b79ba17766c3b4170e756a8e6e63e1004",
        5440: "c4a3016095d0cdf16c838de9081666d4944b0b927509e572e8619de9a77c193e",
    },
    "pause": {
        3660: "4f3f06a36d2b484e5f19ce7c94b1ab3586f52a51ace0c25e48d751a2e0751a18",
        4830: "77b8a177ccfea2a77095cd72465513805ed38bab7d0e5783a657f8c9f631efeb",
        4930: "0f798c3f191fdb93c71d3e5483909448a4647c7e3635618615a789e7af3ff18a",
        5070: "0bbe3a5aff88f620b2cde18dd8442d945578b7befa06fecbeba39959c4e265e3",
        5190: "8b2be458f9fc879715d4c655c692f5aa0085c52c4cab562dff81ab20ed98a182",
        5350: "016f0aae1e3434a39cc31056146b044c1e5532b25d7cc110fd5f913fd3b8e2cf",
    },
    "championship": {
        15400: "624fa0e9f0c43802e004e23c83dcdd6667de01153675a3f0ae4be74cc4205967",
        15700: "f5f9c40dd56015ea42660f1ac88697e479601dfe687cbb5b6ae33224ff32f33b",
        17200: "b992d9ecdc224e4e485f371f227282708253de22d0114e5a969c3bf5fde41a13",
    },
    "race": {
        15100: "9ef0dd4a33d743e3296b1d027b18cec79e349f20b15bf0ad9cd2ea6ef834e849",
        16900: "b51bc12cc5b5725da7a61d4cbed186c8c838a5973defa2ae1c011ff360ebef8d",
        17500: "9d68847a941759238f86554cebbb54b7d2767ff871538a3f2dcfe08611b14087",
        18400: "bf4c8bbb523af250eb2b5961bc408e2c10df3e3f45900760d3ecb8d5da800472",
    },
    "testrun": {
        3660: "5e98b6d33e163c33d89dc6f5c1849d39b518c0c8c2a063534085ce36d95e1feb",
    },
    "offcourse": {
        7840: "4e0acc93fa0983cec4c298001848755ce2296b09adfc7f2dd9996a45f3e41261",
    },
    "single": {
        3660: "785c41f96bf44efd5a5e5548a6c06f3378b835fb93021f5f2ecec19f5d628ced",
        5300: "9f7184810db9e034c6be405b1afe91eff04130a046f3f5f172eac2b6ea008fdb",
    },
    "driving": {
        3660: "ec0a147f49296e3f98cc2afb5077fac2387608505e10f8d638a55e2e224bdab2",
        5300: "1167741b8802a0b1bdb734437a041a8e85f1999277fe589d16abdcd54aaadff2",
    },
}

RESTORED = {
    3520: REVIEWED["setup"][3550],  # Initial car 1
    4500: "bc4d6dfaabd2e13816db5a32250369652f47aee7475c3e3c32fddb123627d0e0",
    5010: "32f591099dd984add11a21c696e2cdb5b77e8f55e1d2b341523e05cf9fc1856c",
    6140: "7523081ee0f3b846a4be6096267604c3c1617ed26cd8287bab631e6f6d16cdc1",  # Loaded car 2
}


def recording(path, expected):
    require(digest(path) == expected, f"Changed driving inputs in {path}")
    data = path.read_bytes()
    count, = struct.unpack_from("<I", data, 8)
    require(data[:8] == HEADER and len(data) == 12 + count * ROW.size, "Invalid input plan")
    return ROW.iter_unpack(data[12:])


def frame_limit(name, *, quick=False):
    # Allow the last image and associated controller poll to complete before shutdown.
    # Test Run retirement and the Options exit read files after the last
    # image. Keep their idle boundaries when skipping exploratory images.
    if not quick or name in ("testretire", "devices"):
        return FRAMES[name]
    return min(FRAMES[name], max(REVIEWED[name]) + 30)


def encode(actions):
    return HEADER + struct.pack("<I", len(actions)) + b"".join(
        ROW.pack(f, *actions[f]) for f in sorted(actions))


def restore_controls():
    # A fresh Championship defaults to car 1. Select Load and apply car 2.
    taps = {1800: 8, 2180: 8, 2400: 32, 2540: 4, 2900: 4, 3120: 128, 3180: 128, 3320: 4}
    taps.update({3570 + i*24: 32 for i in range(10)})
    taps.update({3860: 64, 3900: 64, 3940: 64, 3980: 64, 4050: 4, 4330: 4, 4590: 4,
                 4800: 64, 4880: 4, 5190: 4, 5570: 2, 5820: 4})
    actions = {f: [button, 0, 0, 0, 0] for f, button in taps.items()}
    actions.update({f + 8: [0] * 5 for f in taps})
    actions.update({f: [0, 1, 0, 0, 0] for f in RESTORED})
    return encode(actions)


def controls(name, *, quick=False):
    if name not in FRAMES:
        raise ValueError(name)
    taps = {1800: 8, 2180: 8, 2400: 32, 2540: 4, 2900: 4, 3200: 4}
    if name == "menu":
        # Walk all eight local rows in each direction, including wraparound.
        taps = {1800: 8, 2180: 8, **{2400 + i*88: 32 for i in range(8)},
                **{3200 + i*88: 16 for i in range(8)}}
        images = list(REVIEWED[name])
        states = ()
    elif name == "data":
        # Driving Data skips disabled entries on empty cards. Open Records,
        # switch the course from Motegi to Suzuka Short and return to Main.
        taps = {1800: 8, 2180: 8, **{2400 + i*24: 32 for i in range(4)},
                2650: 4, 3220: 32, 3350: 4, 3650: 128, 3740: 32, 3930: 2, 4210: 2}
        images = [2570, 3070, 3290, 3590, 3850, 4140, 4460]
        states = ()
    elif name == "devices":
        # Options -> Analog Calibration. Visit the stick and both triggers.
        taps = {1800: 8, 2180: 8, **{2400 + i*24: 32 for i in range(5)}, 2650: 4,
                2950: 32, 3030: 32, 3130: 4, 3480: 4, 3590: 32, 3710: 4,
                3830: 32, 3950: 4, 4070: 32, 4210: 4}
        # Device Settings -> Type B. On Sound & Screen, walk from Default
        # to Adjust and back across the disabled Wide row, then open Adjust.
        taps.update({4480: 16, 4620: 4, 4790: 128, 4920: 4, 5110: 2,
                     5380: 32, 5460: 32, 5580: 4, 5860: 128, 5950: 32, 6040: 128,
                     6130: 32, 6220: 128, 6310: 32, 6400: 4, 6510: 32, 6590: 16,
                     6710: 32, 6800: 4, 7010: 128, 7090: 32, 7280: 2, 7510: 2,
                     7770: 32, 7910: 4})
        images = [3350, 3650, 3900, 4140, 4390, 4750, 5020, 5300, 5750, 6120,
                  6350, 6470, 6550, 6670, 6760, 6960, 7180, 7430, 7680, 7860, 8200]
        states = ()
    elif name == "options":
        # Enter Game Settings, switch Ghost Car from Off to On, then
        # back out through Options to the main menu without saving.
        taps = {1800: 8, 2180: 8, **{2400 + i*24: 32 for i in range(5)},
                2650: 4, 2950: 4, **{3210 + i*30: 32 for i in range(6)},
                3470: 4, 3560: 128, 3660: 4, 3770: 2, 4030: 2}
        images = [2860, 3180, 3410, 3520, 3620, 3710, 3960, 4240]
        states = ()
    elif name in ("grid", "pause"):
        # The first Championship race needs only menu taps and clean cards.
        if name == "pause":
            # Start, A on BGM, resume, check the setting again, resume.
            taps.update({4760: 8, 4860: 4, 4960: 8, 5120: 8, 5220: 8})
        images = list(REVIEWED[name])
        states = ()
    elif name == "setup" or name in edges.FRAMES:
        del taps[3200]
        taps.update(edges.buttons(name))
        images = [*REVIEWED[name], 6040, 6380, 6600] if name == "setup" else edges.IMAGES[name]
        states = ()
    elif name == "testrun":
        taps.update({3110: 128, 3540: 4, 3840: 4})
        images = [2510, 2740, 3060, 3180, 3360, 3660, 3960, 4260, 4560, 5100, 6000, 7150, 8310]
        states = (3180, 5100, 8310)
    elif name in ("single", "driving"):
        taps[2440] = 32
        if name == "driving":
            taps[3390] = 128
        taps.update({f: 4 for f in (3500, 3800, 4100, 4400, 4700, 5000)})
        images = [2510, 2740, 3060, 3360, 3660, 3960, 4260, 4560, 4860, 5300, 5850, 6500, 7170]
        states = ()
    else:
        images = [2510, 2740, 3060, 3360, 3470, 3660, 3960, 4260, 4560, 5000, 6100,
                  7400, 9200, 11000, 12800, 13900, 14400, 14800, 15100]
        states = (3060, 5000, 15100, 21400)
        if name == "race":
            taps.update({2440: 32, 3390: 128, 3430: 128, 3500: 4, 3800: 4})
            taps.update({f: 4 for f in range(15300, 19400, 300)})
            images += [*range(15400, 19700, 300), 19900, 20500, 21400]
        elif name == "offcourse":
            images = [f for f in images if f <= 7400] + [7840, 8310]
            states = (3060, 5000, 8310)
        else:
            taps.update({15300: 4, 15600: 4, 15900: 4})
            images += [15400, 15700, 16000, 16300, 16600, 16900, 17200, 17800, 18400,
                       19000, 19600, 19900, 20500, 21400]

    actions = {f: [button, 0, 0, 0, 0] for f, button in taps.items()}
    actions.update({f + 8: [0] * 5 for f in taps})
    if name in ("race", "championship", "offcourse"):
        # Align by elapsed race time. Preserve the accepted controls exactly
        # and supply new menu inputs only after the original driving section.
        # Steering six frames early reaches a different indexed switch after
        # wall contact. Keep the exact inputs leading to that regression.
        offset = {"race": 304, "championship": -359, "offcourse": -365}[name]
        for f, button, _, x, gas, brake in recording(
                MOTEGI, "b7d1c263b705ccf11695b194b6542a9351975080ad8bd92e7ef78f1714e8a2f0"):
            if 3961 <= f < 15500 and f + offset < FRAMES[name]:
                actions[f + offset] = [button, 0, x, gas, brake]
        if name != "offcourse":
            actions[15500 + offset] = [0] * 5
        if name == "championship":
            for f, button, _, x, gas, brake in recording(
                    SUZUKA, "fda05f20874bc2a3c54f88ea862f4abd1737d65b3b7ebab8f80242ef1d63287d"):
                if 3837 <= f < 8950:
                    actions[f + 12477] = [button, 0, x, gas, brake]
    elif name in ("testrun", "single", "driving"):
        start, end = (3690, 8140) if name == "testrun" else (4950, 7100)
        actions[start] = [0] * 5
        actions[end] = [0] * 5
        for f in actions:
            if start <= f < end:
                actions[f][3] = 65535
    if quick:
        # Keep the same inputs through the last reviewed screen. Skip the
        # exploratory images and CPU/RAM dumps reserved for the full route.
        images = sorted(REVIEWED[name])
        states = ()
        limit = frame_limit(name, quick=True)
        actions = {f: state for f, state in actions.items() if f < limit}
    for f in images:
        previous = max(k for k in actions if k <= f)
        actions.setdefault(f, actions[previous].copy())[1] = 3 if f in states else 1
    return encode(actions), images, states


def check_restore(saved, trace):
    run = load(trace / "run.json")
    written = load(saved / "profile-result.json")
    current = load(trace / "profile.json")
    end = load(trace / "profile-result.json")
    require(run["frame_limit"] == RESTORE_FRAMES and run["game_widescreen"]
            and run["executable_sha256"] == load(saved / "run.json")["executable_sha256"]
            and written["revision"] == current["revision"] == end["revision"]
            and written["cards"] == current["initial"] == end["cards"] and not end["changed"],
            "Expected a fresh process using the saved setup")
    result = audit(None, trace, run, restore_controls(), list(RESTORED), ())
    for frame, expected in RESTORED.items():
        require(result["captures"][f"menu-{frame}.png"] == expected, f"Unexpected reload at {frame}")
    return result


def setup_profile(trace, run, scenario):
    """Verify the published profile as well as the in-game confirmation."""
    before = load(trace / "profile.json")
    after = load(trace / "profile-result.json")
    name = run["profile_name"]
    require(name and name == before["name"] and name.isascii() and name.isalnum(), "Expected a test profile")
    path = trace.parent / "saves" / f"player-{name}.sav"
    images = profile.decode(path.read_bytes())
    require(after["changed"] and digest(path) == after["revision"] and images == profile.cards(trace / "cards"),
            "Car settings did not reach the profile")
    initial, saved = before["files"][0], profile.check(images)[0]
    # Delete restores the empty settings payload. The card metadata can
    # still differ, so compare the files inside the published profile.
    start = initial["F355DATA.SYS"]["payload_sha256"]
    expected = {"setup": SETUP_PAYLOAD, "round2save": SETUP_PAYLOAD,
                "overwrite": OVERWRITE_PAYLOAD, "delete": start}
    require(initial["F355DATA.PLY"] == saved["F355DATA.PLY"]
            and start not in (SETUP_PAYLOAD, OVERWRITE_PAYLOAD)
            and saved["F355DATA.SYS"]["payload_sha256"] == expected[scenario],
            "Unexpected player data or saved car settings")


def check(name, trace, oracle=None, *, quick=False):
    require(not (quick and oracle), "Reference comparison requires a full route")
    run = load(trace / "run.json")
    require(run["static_source_sha256"] in SERIES_SOURCES
            and run["frame_limit"] == frame_limit(name, quick=quick),
            "Unexpected series build or frame limit")
    plan, images, states = controls(name, quick=quick)
    courses = "motegi"
    if name in ("menu", "options", "devices", "data") or name in edges.CAR_SETTINGS:
        courses = None
    elif name in ("championship", "intermediate"):
        courses = ("motegi", "short")
    elif name == "final":
        courses = edges.ALL_COURSES
    writes = edges.SETTINGS_WRITES.get(name, 0)
    result = audit(courses, trace, run, plan, images, states, oracle, settings_writes=writes)
    if writes:
        setup_profile(trace, run, name)
    if name in ("setup", "round2save") and not quick:
        last = "menu-6600.png" if name == "setup" else "menu-8470.png"
        require(result["captures"][last] == REVIEWED["setup"][4210],
                "Failed to return to the changed car")
    for frame, expected in REVIEWED[name].items():
        require(result["captures"][f"menu-{frame}.png"] == expected,
                f"Unexpected {name} screen at frame {frame}")
    return dict(result, scenario=name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scenario", choices=FRAMES)
    parser.add_argument("trace", type=Path, nargs="?", help="Omit to create an input plan")
    parser.add_argument("--oracle", type=Path)
    args = parser.parse_args()
    if args.trace:
        print(json.dumps(check(args.scenario, args.trace, args.oracle), indent=2))
    else:
        if args.oracle:
            parser.error("--oracle requires a trace")
        OUT.mkdir(parents=True, exist_ok=True)
        path = OUT / (args.scenario + ".bin")
        data, _, _ = controls(args.scenario)
        if path.exists():
            require(path.read_bytes() == data, f"Existing plan differs at {path}")
        else:
            with path.open("xb") as stream:
                stream.write(data)
        print(path)
