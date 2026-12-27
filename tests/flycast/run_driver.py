"""Round-trip A1 driver details and a car setup through the game's two save menus."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from check_files import PRIVATE, ROOT, digest, load, require
from check_series import profile
from check_tracks import audit
from run_lap import menu
from run_series import EXE, GAME, stage

NATIVE = ROOT / "build/checks/tests/flycast/Release"
# Reviewed on the standalone renderer. Check what the game displays as
# well as what the card contains so a symmetric mapping error cannot pass.
CAR = {
    2890: "d3ac06d98436c2db32f899957aa2517f63b497d6a69435e6acba5308797b586c",  # No Name, red 1
    3830: "7d691b751c00302a8ab93e067b8459db0caa23c908307532b888a628b8ee4a21",  # PIT in A1 list
    5450: "213b7530da23f07a56e4f129b2cac312be5ec90eabec73274a6b0be3e606ba54",  # loaded yellow 27
    6190: "06f21c350b2cb5e9238d4119a4cd5b8d57f68c27e08f5699cba8f4ddffe4c679",  # edited grey 28
    7050: "31dfb308185be719ee5e06beeede775bec395f1023eb899f92e3ab36af202840",  # overwrite prompt
    7890: "333f00669dbb53f65293623764788ecba166171438d02faea2e000649f06667d",  # data saved
}
DRIVER = {
    3170: "8b9d7d953ada9c1d5de3709a6e2a08f9f199a265d20e27edf24007b1c0403137",  # CRAIG / CA at boot
    4230: "73ef98fc0eb5bc5032d2c89cdb5dd0a0087e5cc5fa947a1cba37385a47e28052",  # CRAIGABC / MX
    6250: "8b2e128d7700241298425be6c31a95a4c84b9fcbd7f890d6cbb08d17580115ac",  # data saved
}


def plan(identity):
    up, down, left, right, accept, back = 16, 32, 64, 128, 4, 2

    def taps(first, gap, buttons):
        return {first + i * gap: b for i, b in enumerate(buttons)}

    if identity:
        # Options -> Game Settings. Append ABC and select MX, then Save Game on A1.
        actions = {1800: 8, 2180: 8, 2650: accept, 2950: accept} | taps(2400, 24, [down]*5)
        actions.update(taps(3230, 27, [down]*8))
        actions.update(taps(3500, 46, [accept, accept, right, accept, right, accept, 8]))
        actions.update(taps(3940, 54, [down, accept, right, accept]))
        actions.update({4320: back, 4598: back, 4898: down, 5018: accept, 5298: accept,
                        5518: left, 5608: accept, 6368: accept})
        return menu(actions, DRIVER)

    # Main menu -> Car Settings -> Load -> A1 -> PIT -> Yes. Exit card browser.
    actions = {1800: 8, 2180: 8, 2610: accept} | taps(2400, 26, [down]*3)
    actions.update(taps(2920, 27, [down]*10 + [left]*4))
    actions.update({3350: accept, 3640: accept, 3900: accept, 4140: left, 4220: accept,
                    4570: accept, 4930: back, 5190: accept})
    # Increment both fields, then Save -> A1 -> overwrite.
    actions.update(taps(5520, 26, [up]*9))
    actions.update(taps(5850, 46, [accept, right, accept, down, accept, right, accept]))
    actions.update(taps(6240, 27, [down]*8 + [left]*3))
    actions.update({6600: accept, 6900: accept, 7160: left, 7240: accept, 7980: accept})
    return menu(actions, CAR)


def mapping(op, card):
    return subprocess.check_output([NATIVE / "profile_test.exe", op], input=card, timeout=10)


def verify(home, before, controls, table):
    save = home / "checks/saves/player-driver.sav"
    trace = home / "checks/run-driver"
    screens = DRIVER if table else CAR
    result = audit(None, trace, load(trace / "run.json"), controls, list(screens), (),
                   settings_writes=int(not table), game_save=bool(table))
    for frame, expected in screens.items():
        require(result["captures"][f"menu-{frame}.png"] == expected, f"Unexpected screen at {frame}")
    require(save.with_suffix(".previous").read_bytes() == before, "Wrong previous profile")
    require(digest(save) == load(trace / "profile-result.json")["revision"], "Unpublished profile")
    old, new = profile.decode(before), profile.decode(save.read_bytes())
    require(new == profile.cards(trace / "cards") and new[1] == old[1], "Wrong card pair")
    files = profile.check(new)
    if table:
        require(mapping("identify", new[0] + table) == b"CRAIGABC/MX\n", "Wrong driver readback")
        require(mapping("list", new[0]) == b"PIT #27 Yellow\n", "Save Game changed the saved setup")
        require(files[0]["F355DATA.PLY"]["payload_sha256"] ==
                "ddf696214a11e0020696201484b17e5a9d45d5bb8f07c8e51bb61da9e24f236a", "Wrong player data")
        print(f'{result["executable"]} / {result["frames"]} frames / CRAIG CA -> CRAIGABC MX')
        return
    require(mapping("list", new[0]) == b"PIT #28 Dark grey\n", "Wrong profile readback")
    require(files[0]["F355DATA.PLY"] == profile.check(old)[0]["F355DATA.PLY"] and
            files[0]["F355DATA.SYS"]["payload_sha256"] ==
            "67efd189ef1259de36cc8032af4f6464867952fb38e357256633278ef3f55c69", "Unexpected save data")
    print(f'{result["executable"]} / {result["frames"]} frames / PIT #27 Yellow -> PIT #28 Dark grey')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", choices=["identity", "car"])
    identity = parser.parse_args().case == "identity"
    with tempfile.TemporaryDirectory(prefix="driver-", dir=PRIVATE) as temp:
        home = Path(temp)
        stage(home, GAME, EXE)
        checks = home / "checks"
        (checks / "saves").mkdir(parents=True)
        a1, a2 = profile.cards(home / "game/system")
        table = b""
        if identity:
            subprocess.run([NATIVE / "standalone_start.exe", home / "F355.exe", "driver"],
                           timeout=25, check=True)
            first, second = profile.decode((home / "saves/player-craig.sav").read_bytes())
            binary = home / "game/1ST_READ.BIN"
            require(digest(binary) == "bf4d89d5ad20db276bd58c24e9f7c6b874d53b18ae000aaed75845fe3ace6a20",
                    "Wrong USA executable")
            table = binary.read_bytes()[0x1571cc:0x1571cc+64]
            require(mapping("identify", first + table) == b"CRAIG/CA\n" and
                    first == mapping("name", a1 + table) and second == a2, "Wrong starting driver")
            a1 = first
        prepared = mapping("prepare", a1)
        require(mapping("list", prepared) == b"PIT #27 Yellow\n", "Invalid starting setup")
        before = profile.encode((prepared, a2))
        (checks / "saves/player-driver.sav").write_bytes(before)
        controls = plan(identity)
        (checks / "driver.bin").write_bytes(controls)
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
        frames = 6618 if identity else 8168
        subprocess.run([home / "F355.exe", "--check", "driver", "driver", str(frames), "driver", "wide"],
                       cwd=home, startupinfo=startup, timeout=60 + frames / 30, check=True)
        verify(home, before, controls, table)


if __name__ == "__main__":
    main()
