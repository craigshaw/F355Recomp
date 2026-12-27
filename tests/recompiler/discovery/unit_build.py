"""Incremental MSVC builds for the generated CPU comparisons."""
from concurrent.futures import ThreadPoolExecutor
from functools import lru_cache
import json
import os
from pathlib import Path
import re
import subprocess

from region_check import CPU, GEN, HEADERS, RELEASE, ROOT, digest, read, require

BUILD = ROOT / "build/F355-Unit"
GENERATED = BUILD / "generated"
OBJECTS = BUILD / "comparison"
ADAPTER = ROOT / "src/runtime/flycast/debug/f355_fast_unit.cpp"
GRAPH_ADAPTER = ADAPTER.with_name("f355_guarded_unit.cpp")
DREAM = ROOT / "third_party/dream-recomp/runtime"


CORE = [CPU / "engine.cpp", CPU / "kernels.cpp"]
HOST = [GRAPH_ADAPTER, ADAPTER.with_name("f355_fast.cpp"), ADAPTER.with_name("f355_executor.cpp"),
        ADAPTER.with_name("f355_machine.cpp"), ADAPTER.with_name("f355_snapshot.cpp"),
        ADAPTER.with_name("f355_window.cpp"), CPU.parent / "app/host.cpp",
        ADAPTER.with_name("f355_trace.cpp"), ADAPTER.with_name("f355_session.cpp"),
        ADAPTER.with_name("f355_mappings.cpp"),
        ADAPTER.with_name("f355_static.cpp"),
        ADAPTER.with_name("f355_arrays.cpp"), CPU.parent / "app/quick.cpp"]


# The oracle still links the full reference. Keep the native game's exclusions
# in one list for MSBuild and this relinker. MSVC qualifies colliding stems.
FLYCAST = ROOT / "third_party/flycast/core"


def excluded_sources():
    for line in (CPU.parent / "flycast/offline-exclusions.txt").read_text().splitlines():
        folder, *names = line.split()
        for name in names:
            yield FLYCAST / folder / name


EXCLUDED = tuple(excluded_sources())
EXCLUDED_OBJECTS = tuple((p.name if p.stem.lower() in {"alloc", "md5"} else p.stem).lower() + ".obj"
                         for p in EXCLUDED)
OFFLINE_LIBS = ("chdr-static.lib", "lzma.lib", "dream_pico_port_api.lib", "libusb-1.0.lib",
                "juice-static.lib", "libminiupnpc.lib", "zip.lib", "tinygettext.lib", "elf.lib",
                "flycast-resources.lib", "Spout_static.lib", "SpoutDX_static.lib")
RENDERER = FLYCAST / "hw/pvr/Renderer_if.cpp"
CLIENTS = [ADAPTER.with_name(f"f355_{name}.cpp") for name in (
    "aspect", "audio_dma", "audio_registers", "boot", "coverage", "control_registers", "device_bus", "dma", "files",
    "graphics_dma", "interrupts", "maple", "menu", "region", "scheduler", "timers",
    "system_bus", "controller", "saves")]
HOOKS = {RENDERER: "renderer"}
# Recompile the presentation clients with the private AV headers
# ahead of the host includes. Reusing release objects would mix two ABIs.
AV = [FLYCAST / folder / (name + ".cpp") for folder, names in (
    ("audio", "audiobackend_directsound audiobackend_sdl2 audiobackend_null audiostream"),
    ("hw/aica", "aica aica_if aica_mem sgc_if dsp dsp_arm32 dsp_arm64 dsp_interp dsp_x64 dsp_x86"),
    ("rend/norend", "norend"),
    ("hw/pvr", "pvr pvr_mem pvr_regs Renderer_if spg ta ta_ctx ta_util ta_vtx"),
    ("wsi", "context switcher gl_context sdl"),
    ("rend", "osd sorter TexCache texconv transform_matrix"),
    ("rend/gl4", "abuffer gldraw gles gl4naomi2"),
    ("rend/gles", "gldraw gles gltex quad postprocess naomi2 opengl_driver"),
    ("rend/dx11", "dx11_overlay dx11_renderer dx11_renderstate dx11_shaders dx11_texture dx11context dx11_naomi2"),
    ("rend/dx11/oit", "dx11_oitrenderer dx11_oitshaders"),
) for name in names.split()]
OFFLINE = ADAPTER.parent.parent / "offline"
APPLICATION = CPU.parent / "app/application.cpp"


def object_stem(source):
    if source in AV and source.stem in ("sdl", "gles", "gldraw"):
        return source.parent.name + "_" + source.stem
    return source.stem


DEVICES = [*HOST, *CLIENTS, *AV, APPLICATION, *(
    ADAPTER.with_name(f"f355_{name}.cpp") for name in ("console", "transfers", "av_windows", "legacy",
                                                        "serial", "peripherals", "media", "desktop", "firmware", "platform"))]


def replaced(plan):
    names = [Path(name).with_suffix(".obj").name for name in plan["originals"]]
    if "base_fp" in plan:
        names.extend(["fp-generated.obj", "f355_fp.obj", "f355_fast.obj", "f355_executor.obj",
                      "f355_trace.obj", "host.obj", "mainui.obj", "nullDC.obj",
                      "addrspace.obj", "emulator.obj", "sh4_core_regs.obj", "quick.obj",
                      "f355_static.obj", "f355_arrays.obj"])
    return names


def game_objects(replacement, devices):
    old, new = replacement
    extra = ["f355_timing", "sh4_cycles", "f355_cpu_state", "f355_store_queues", "f355_oracle",
             "sh4_mem", "sh4_mmr", "mmu", "fastmmu", "serialize", "mem_watch", "win_vmem",
             "fault_handler", "multiboard", "elan", "sb_mem", "sh4_rom", "bsc", "cpg", "rtc",
             "ubc", "serial"]
    extra.extend(p.stem for p in [*CLIENTS, APPLICATION])
    extra.extend(p.name if p.stem in ("sdl", "gles", "gldraw") else p.stem for p in AV)
    omit = {p.stem for p in [*HOST, ADAPTER]}
    return [*old, *EXCLUDED_OBJECTS, *(name + ".obj" for name in extra)], [
        *(o for o in new if o.stem not in omit), *devices]


@lru_cache(maxsize=None)
def resolved_header(name):
    return Path(name).resolve()


def includes(report):
    return {resolved_header(p) for p in read(report)["Data"]["Includes"]}


def build_objects(plan, *, isolated=False, jobs=8, devices=False):
    """Cache only successful compiles, keyed on source, options and compiler-reported headers."""
    OBJECTS.mkdir(parents=True, exist_ok=True)
    cpu = set(plan["cpu"])
    sources = [GENERATED / name for name in plan["cpu"]]
    if "base_fp" in plan:
        sources.extend(CORE)
        cpu.update(p.name for p in CORE)
    if not isolated:
        sources.extend(GENERATED / name for name in plan["host"])
        sources.append(ADAPTER)
        if "guarded" in plan:
            sources.extend(HOST)
    directory = OBJECTS
    if devices:
        require("guarded" in plan and not isolated, "Devices need the generated CPU")
        directory = OBJECTS / "devices"
        directory.mkdir(exist_ok=True)
        sources = DEVICES
    require(len({object_stem(p).lower() for p in sources}) == len(sources), "Duplicate CPU object names")
    flags = OBJECTS / "reference.rsp"
    compiler = subprocess.check_output(["where.exe", "cl.exe"], text=True).splitlines()[0]
    env = [compiler, str(os.stat(compiler).st_mtime_ns), os.environ.get("INCLUDE", "")]

    # A new offline header can shadow a previous include before the old
    # dependency report sees it. Invalidate that cache when the set changes.
    overlay = sorted(str(p.relative_to(OFFLINE)) for p in OFFLINE.rglob("*.h")) if devices else []

    @lru_cache(maxsize=None)
    def fingerprint(path):
        return digest(path)

    def compile_one(source):
        obj = directory / (object_stem(source) + ".obj")
        deps = obj.with_suffix(".deps.json")
        stamp = obj.with_suffix(".stamp.json")
        options = ["/nologo", "/c", "/O2", "/MD", "/std:c++20", "/EHsc",
                   "/fp:strict", "/fp:except-", f"/I{CPU}"]
        kernel = source.name in ("cpu-extra.cpp", "cpu-kernels.cpp")
        if source in CORE:
            options += [f"/I{GENERATED}", f"/I{DREAM / 'include'}"]
        if kernel:
            options.append(f"/I{DREAM / 'include'}")
        if source.name not in cpu:
            options = ["@" + str(flags), f"/I{GENERATED}"]
            if source in HOST:
                options.append("/DF355_NATIVE_CPU=1")
                if source.name == "f355_trace.cpp":
                    options += ["/DF355_GAME_WIDESCREEN=1", "/DF355_NATIVE_FILES=1", "/DF355_NATIVE_SAVES=1"]
                if source.name == "f355_static.cpp":
                    options.append("/DF355_STATIC_GENERATED=1")
            elif devices:
                if source in HOOKS:
                    options.append(f"/FIdebug/f355_{HOOKS[source]}.h")
                if source.name == "f355_menu.cpp":
                    options.append("/DF355_NATIVE_INPUT=1")
            elif source != ADAPTER:
                options += ["/std:c++20", "/fp:strict", "/fp:except-"]
        if devices:
            options.insert(0, f"/I{OFFLINE}")
            options += ["/UVIDEO_ROUTING", f"/Fo{obj.name}"]
            if source not in AV:
                options.append("/DF355_NATIVE_DEVICES=1")
            if source == APPLICATION:
                options.append(f'/DF355_KERNEL_SHA256="{fingerprint(GEN / "kernel.inc")}"')
            if source.name == "dx11_renderer.cpp":
                options += ["/Dta_parse=f355Parse", "/DgetOutputFramebufferAspectRatio=f355OutputAspect"]
        cmd = [compiler, *options, "/bigobj", "/sourceDependencies", deps.name, str(source)]
        signature = [*env, *cmd, *overlay, fingerprint(source)]
        if source.name not in cpu:
            signature.append(fingerprint(flags))

        def key():
            headers = includes(deps)
            require(headers, f"Missing dependencies for {source.name}")
            if source.name in cpu:
                local = {p for p in headers if p.is_relative_to(ROOT)}
                allowed = {CPU / name for name in HEADERS}
                if source in CORE:
                    allowed = {p for p in local if p.is_relative_to(CPU) or
                               p.is_relative_to(DREAM / "include") or p == GENERATED / "guarded_kernels.inc"}
                    require(CPU / "engine.h" in allowed, "Missing engine headers")
                elif kernel:
                    allowed = {p for p in local if p.is_relative_to(DREAM / "include")}
                    require(allowed, "Missing pinned FP headers")
                elif source.name in ("cpu-fast.cpp", "cpu-fast-dispatch.cpp"):
                    allowed.add(CPU / "dispatch.h")
                elif not source.name.startswith("cpu-driving-"):
                    allowed.add(CPU / "guarded.h")
                require(local == allowed and
                        not any("flycast" in str(p).lower() for p in headers),
                        f"Host dependency in {source.name}")
            return [signature, {str(p): fingerprint(p) for p in headers}, digest(obj)]

        if stamp.exists() and obj.exists() and deps.exists():
            try:
                if read(stamp) == key():
                    return False
            except (FileNotFoundError, ValueError):
                pass
        result = subprocess.run(cmd, cwd=directory, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, errors="replace")
        require(result.returncode == 0, f"{source.name} failed\n{result.stdout[:2000]}")
        stamp.write_text(json.dumps(key()))
        return True

    compiled = 0
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for index, changed in enumerate(pool.map(compile_one, sources), 1):
            compiled += changed
            if index % 20 == 0 or index == len(sources):
                print(f"Checked {index}/{len(sources)} objects, compiled {compiled}", flush=True)
    return [directory / (object_stem(src) + ".obj") for src in sources]


def audit_clients(plan, tmp, devices):
    """Find remaining CPU register and memory aliases across the actual game link inputs."""
    # The generated CPU and engine link independently. Check the remaining
    # game objects, including the adapters but excluding comparison fixtures.
    old, adapters = game_objects((replaced(plan), []), devices)
    removed = {p.lower() for p in old}
    lines = (RELEASE / "link.rsp").read_text()
    paths = [ROOT / "build/flycast" / m.strip('"') for m in
             re.findall(r'"[^"\n]+\.obj"|^[^"\s]+\.obj$', lines, re.I | re.M)]
    require(removed <= {p.name.lower() for p in paths}, "Unexpected release link list")
    paths = [p for p in paths if p.name.lower() not in removed] + adapters
    rsp = tmp / "clients.rsp"
    rsp.write_text("".join(f'"{p}"\n' for p in paths))
    forbidden = {"p_sh4rcb", "mem_b", "mmuOn", "mmuAddressLUT", "UTLB", "ITLB", "IReadMem16"}
    forbidden.update({"os_DoEvents", "get_writable_data_path", "get_readonly_data_path",
                      "get_writable_config_path", "get_readonly_config_path", "storage@hostfs",
                      "getTextureLoadPath@hostfs", "getTextureDumpPath@hostfs"})
    forbidden.update({"bios_loaded", "reios_set_flash", "reios_reset", "findFlash@hostfs",
                      "getFlashSavePath@hostfs", "getArcadeFlashPath@hostfs"})
    forbidden.update(f"{op}Mem{bits}" for op in ("Read", "Write") for bits in (8, 16, 32, 64))
    banks = {"CCN", "UBC", "BSC", "DMAC", "CPG", "RTC", "INTC", "TMU", "SCI", "SCIF"}
    # Shared device APIs still in use. Keep them visible without counting
    # dormant link inputs as calls made by the running game.
    allowed = {
        "sb_regs": {"aica", "aica_if", "pvr_mem", "spg"},
        "sh4_sched_register": {"aica", "spg"},
        "sh4_sched_now64": {"renderer_if", "spg"},
    }
    # Include unchanged first-party clients such as f355_onchip.obj, which
    # is reused from the release and does not need a second compilation.
    owned = {p.stem.lower() for p in ADAPTER.parent.glob("f355_*.cpp")}
    owned.update(p.stem.lower() for p in DEVICES if p.parent == CPU.parent / "app")
    banned = {p.name for p in paths if p.name.lower() in EXCLUDED_OBJECTS}
    require(not banned, f"Offline game still links excluded objects: {sorted(banned)}")
    # The AV clients may include our small compatibility headers. None may
    # compile against the original session, event or state-stream classes.
    host_interfaces = {FLYCAST / "emulator.h", FLYCAST / "serialize.h"}
    # Report transitive exposure separately from actual engine imports.
    shared = ("types.h", "hw/sh4/sh4_if.h", "hw/sh4/sh4_interpreter.h")
    exposure = []
    for obj in devices:
        deps = includes(obj.with_suffix(".deps.json"))
        if obj.stem.lower() in owned:
            exposure.append(deps)
        foreign = [p.name for p in deps if p.is_relative_to(FLYCAST / "hw/flashrom") or
                   p.is_relative_to(FLYCAST / "cfg") or p in host_interfaces]
        require(not foreign, f"Unexpected Flycast service headers in {obj.name}: {foreign}")
        if obj.stem == "quick":
            require(not any(p.name in {"emulator.h", "serialize.h", "sh4_if.h"} for p in deps),
                    "Quick slots must use the F355 session and whole-image interface")
    leaks = set()
    imports = {k: set() for k in allowed}
    seen = set()
    with subprocess.Popen(["dumpbin.exe", "/nologo", "/symbols", "@clients.rsp"], cwd=tmp,
                          stdout=subprocess.PIPE, text=True, errors="replace") as proc:
        for line in proc.stdout:
            if line.startswith("Dump of file "):
                path = Path(line.removeprefix("Dump of file ").strip())
                seen.add(path)
            if "External" not in line:
                continue
            symbol = line.partition(" | ?")[2].partition("@@")[0]
            client = path.stem.lower()
            # Check definitions too. A reused object can carry a different
            # inline implementation even when the linker drops that function.
            if (symbol in {"Get_Sh4Interpreter", "Get_Sh4Recompiler", "dc_serialize", "dc_deserialize"} or
                    any(name in line for name in ("?emu@@", "Emulator@@", "Sh4Executor@@",
                                                  "ThreadRunner@@", "SerializeBase@@")) or
                    ("@EventManager@@" in line and symbol not in {"listen@EventManager", "unlisten@EventManager"})):
                leaks.add((client, symbol))
            if "UNDEF" not in line:
                continue
            if (symbol in forbidden or "Sh4Context" in line or " f355WindowsHost" in line or
                    any(name in line for name in ("@nvmem@@", "@DCFlashChip@@", "@MemChip@@", "@WritableChip@@",
                                                  "@LogManager@@", "@Settings@config@@", "?$Option@"))):
                leaks.add((client, symbol))
            if client not in owned:
                if symbol in banks or ("@device@f355@@" in line and symbol != "restoreRounding@device@f355"):
                    leaks.add((client, symbol))
                if symbol in allowed:
                    imports[symbol].add(client)
                    if client not in allowed[symbol]:
                        leaks.add((client, symbol))
    require(proc.returncode == 0 and seen == set(paths), "Could not audit host objects")
    require(not leaks, f"Unexpected host service, CPU, memory, register or scheduler imports: {sorted(leaks)}")
    print(f"Excluded {len(EXCLUDED)} offline sources")
    print(f"Audited {len(paths)} link inputs. No host session, executor, stream base, forbidden services or CPU/RAM aliases")
    for header in shared:
        count = sum(FLYCAST / header in deps for deps in exposure)
        print(f"Flycast {header} included by {count}/{len(exposure)} recompiled F355 clients")
    for name, users in sorted(imports.items()):
        print(f"Host imports of {name} ({len(users)}): {', '.join(sorted(users))}")
