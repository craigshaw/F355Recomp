"""Check the actual Ninja inputs and MSVC include records of the game and all substitution tests."""
import argparse
from functools import lru_cache
import json
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
FLYCAST = ROOT / "third_party/flycast"
VENDORS = ("sdl/", "nowide/", "libchdr/deps/zstd-1.5.6/", "stb/", "json/", "xxhash/")
DISC = ("libchdr/src/", "libchdr/include/", "libchdr/deps/lzma-24.05/", "libchdr/deps/zlib-1.3.1/")
GRAPHICS = ("hw/pvr/", "rend/", "wsi/")
SOUND = ("hw/aica/", "hw/arm7/", "audio/")
PLATFORM = {"build.h", "types.h", "stdclass.h", "log/log.h", "oslib/oslib.h", "oslib/i18n.h",
            "hw/holly/holly_intc.h", "hw/maple/maple_cfg.h"}
LIBRARIES = {
    "game_hash.lib", "sdl2-static.lib", "nowide.lib", "zstd_static.lib",
    "chdr-static.lib", "lzma.lib", "zlibstatic.lib",
    "advapi32.lib", "bcrypt.lib", "comdlg32.lib", "crypt32.lib", "dinput8.lib", "gdi32.lib",
    "gdiplus.lib", "imm32.lib", "kernel32.lib", "ole32.lib", "oleaut32.lib", "setupapi.lib",
    "shell32.lib", "shlwapi.lib", "user32.lib", "uuid.lib", "version.lib", "winmm.lib",
    "winspool.lib", "xinput9_1_0.lib",
}
OBJECT = re.compile(r"/(game_\w+|\w+_test)\.dir/")
MACHINE = {"game_cpu", "game_machine", "game_media"}
AV = {"game_graphics", "game_sound", "game_av_platform"}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def audit(build):
    cache = dict(re.findall(r"^(\w+):\w+=(.*)$", (build / "CMakeCache.txt").read_text(), re.MULTILINE))
    ninja = cache["CMAKE_MAKE_PROGRAM"]
    deps = Path(cache["F355_DEPS"]).resolve()
    manifest = json.loads((build / "generated/candidate.json").read_text())
    require(not manifest["host"] and manifest["cpu"], "Incomplete generated CPU")

    def run(*args):
        result = subprocess.check_output([ninja, "-C", build, "-t", *args], text=True)
        return result.replace("\\", "/").lower()

    @lru_cache(None)
    def absolute(name):
        return (build / name).resolve()

    @lru_cache(None)
    def allowed(name, group):
        path = absolute(name)
        if path.is_relative_to(deps):
            vendor = path.relative_to(deps).as_posix().lower()
            return (group in AV or vendor.startswith(VENDORS)
                    or (group == "game_media" and vendor.startswith("libchdr/include/"))
                    or (group == "machine_test" and vendor.startswith(DISC)))
        if path.is_relative_to(FLYCAST):
            core = FLYCAST / "core"
            if group not in AV or not path.is_relative_to(core):
                return False
            item = path.relative_to(core).as_posix().lower()
            if group == "game_av_platform":
                return item in PLATFORM
            if item == "hw/aica/aica_if.cpp":
                return False  # Includes the old external G2 handlers.
            if item.startswith(GRAPHICS):
                return group == "game_graphics"
            if item.startswith(SOUND) or item == "windows/unwind_info.cpp":
                return group == "game_sound"
            # Common declarations used transitively by the pinned devices.
            return path.suffix == ".h"
        return group in AV or not path.is_relative_to(ROOT / "src/runtime/flycast/offline")

    records = {}
    for record in run("deps").split("\n\n"):
        header, _, files = record.partition("\n")
        name, _, status = header.partition(": #deps")
        if status.endswith("(valid)"):
            records[name] = {line.strip() for line in files.splitlines() if line.strip()}

    # Check the source of each object using its actual owner. A game-wide
    # allowlist alone would let a machine object compile an AV source.
    # Expand MSVC response files too. System libraries can be absent from
    # Ninja's file inputs and the linker also names an output import library.
    sources, links = {}, {}
    for entry in json.loads(subprocess.check_output([ninja, "-C", build, "-t", "compdb", "-x"], text=True)):
        output = entry["output"].replace("\\", "/").lower()
        if output.endswith(".obj"):
            sources[output] = entry["file"]
        elif output.endswith(".exe") and entry["command"]:
            links[Path(output).stem] = entry["command"].lower()

    def inspect(target, *devices):
        groups = MACHINE.union(devices)
        libraries = LIBRARIES.copy()
        link = links[target.lower()]
        if devices:
            groups.add("game_av_platform")
            libraries.update({"cfgmgr32.lib", "psapi.lib", "wininet.lib", "ws2_32.lib"})
        if "game_graphics" in devices:
            libraries.update({"freetype.lib", "d3d11.lib", "d3dcompiler.lib", "dxgi.lib"})
        if "game_sound" in devices:
            libraries.add("dsound.lib")
        if target == "F355":
            libraries.add("sdl2main.lib")
        else:
            groups.add(target)
            require("/opt:noref" in link and "/opt:ref" not in link, f"Linker pruning enabled for {target}")
        args = re.sub(r"/implib:\S+", "", link)
        linked = set(re.findall(r"[\w.-]+\.lib\b", args))
        require("game_hash.lib" in linked, f"Unexpanded link command for {target}")
        require(linked <= libraries, f"Unexpected libraries in {target}: {linked - libraries}")

        objects = {}
        for name in run("inputs", target).splitlines():
            if not devices:
                require(allowed(name, target), f"Unexpected {target} input {name}")
            if name.endswith(".lib"):
                require(Path(name).name in libraries, f"Unexpected library {name} in {target}")
            if not name.endswith(".obj"):
                continue
            if "/vendor/" in name or "/game_hash.dir/" in name or "/zlibstatic.dir/" in name:
                source = absolute(sources[name])
                require(source.is_relative_to(deps), f"Unexpected vendor source {source}")
                continue
            match = OBJECT.search(name)
            require(match and match[1] in groups, f"Foreign object {name} in {target}")
            group = match[1]
            require(name in records and records[name], f"No current compiler dependencies for {name}")
            require(name in sources, f"Missing source for {name}")
            for item in records[name] | {sources[name]}:
                require(allowed(item, group), f"Unexpected dependency in {name}: {item}")
            if group == "game_av_platform":
                require(absolute(sources[name]) == ROOT / "src/runtime/flycast/debug/f355_platform.cpp",
                        f"Unexpected shared AV source {sources[name]}")
            objects.setdefault(group, set()).add(name)
        require(objects.keys() == groups, f"Missing {groups - objects.keys()} in {target}")
        print(target, {k: len(v) for k, v in sorted(objects.items())})
        return objects

    independent = inspect("machine_test")
    files = {Path(name).stem for name in independent["game_cpu"]}
    require(all(name.lower() in files for name in manifest["cpu"]), "Missing generated object")
    if cache["F355_WITH_FLYCAST"] == "ON":
        game = inspect("F355", "game_graphics", "game_sound")
        graphics = inspect("graphics_test", "game_graphics")
        sound = inspect("sound_test", "game_sound")
        for objects in (independent, graphics, sound):
            for group in game.keys() & objects.keys():
                require(objects[group] == game[group], f"Game and test use different {group} objects")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build/Game")
    audit(parser.parse_args().build.resolve(strict=True))
