// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_types.h"
#ifdef F355_MACHINE
#include "f355_controller.h"
#include "../../machine/clock.h"
#include "../../machine/registers.h"
#include "../../input/wheel_windows.h"
#endif
#include "f355_device.h"
#include "f355_trace.h"
#include "f355_hardware.h"
#include "f355_coverage.h"
#include "f355_region.h"
#ifndef F355_STANDALONE
#include "f355_aot.h"
#endif
#include "f355_static.h"
#include "f355_menu.h"
#ifdef F355_STANDALONE
#ifdef F355_NATIVE_DEVICES
#include "f355_executor.h"
#else
#include "emulator.h"
#endif
#include "../../input/replay.h"
#include "../../presentation/offline_menu.h"
#include "../../presentation/wide_menu.h"
#endif
#include "f355_audio.h"
#ifdef F355_NATIVE_SAVES
void f355FinishSaves();
#endif
#ifdef F355_NATIVE_FILES
void f355FinishFiles();
#endif
#ifdef F355_GAME_WIDESCREEN
#ifdef F355_MACHINE
#include "../../av/graphics.h"
#include "../../presentation/aspect.h"
#include "../../presentation/look_behind.h"
#else
void f355SelectAspect();
#endif
#endif
#ifndef F355_MACHINE
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_sched.h"
#include "hw/sh4/sh4_mmr.h"
#include "hw/sh4/modules/mmu.h"
#endif
#include <nowide/cstdio.hpp>
#include <nowide/cstdlib.hpp>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace f355trace {
namespace {
std::once_flag once;
std::atomic<bool> initialized{false};
FILE *out = nullptr;
std::string directory;
std::vector<u32> ramSeen;
std::unordered_set<u64> otherSeen, edges;
constexpr size_t cap = 1000000;
u64 instructions = 0, observations = 0, edgeDrops = 0, fetchDrops = 0;
u64 frames = 0, maxFrames = 0, startup = 0, exceptions = 0;
std::atomic<u64> reads{0};
std::atomic<bool> stop{false};
u32 previousPc = 0;
bool havePrevious = false, entered = false, finished = false;
FILE* timingOut=nullptr;
std::chrono::steady_clock::time_point timingStart;

void init()
{
    if (initialized.load(std::memory_order_acquire)) return;
    std::call_once(once, [] {
        if (const char *limit = nowide::getenv("F355_MAX_FRAMES"))
            maxFrames = std::strtoull(limit, nullptr, 10);
        const char* run=nowide::getenv("F355_RUN_DIR");
#ifdef F355_STANDALONE
        // Only --check needs a timing row per scanout. --replay compares in memory.
        if (!maxFrames || f355::input::liveReplay.verifying()) run=nullptr;
#endif
        if (run && *run) {
            timingOut=nowide::fopen((std::string(run)+"/frame-timing.jsonl").c_str(),"wbx");
            if (!timingOut) throw f355::Error("Cannot create frame timing record");
            setvbuf(timingOut,nullptr,_IOFBF,65536);
            fprintf(timingOut,"{\"type\":\"header\",\"clock_hz\":%u,\"semantics\":\"video_scanout_not_unique_images\"}\n",unsigned(SH4_MAIN_CLOCK));
        }
        const char *path = nowide::getenv("F355_TRACE_DIR");
        if (path == nullptr || *path == 0)
            return;
        directory = path;
        out = nowide::fopen((directory + "/events.jsonl").c_str(), "wbx");
        if (out == nullptr)
            throw f355::Error("Cannot create a new F355 trace file");
        ramSeen.resize(16 * 1024 * 1024 / 2);
        fprintf(out, "{\"type\":\"header\",\"schema\":1,\"upstream\":\"5aa091fde632fb332c8d8c34e280d62dc951954c\",\"semantics\":\"interpreter_fetch\",\"cpu_ratio\":1,\"unique_cap\":1000000}\n");
        fflush(out);
    });
    initialized.store(true,std::memory_order_release);
}

void snapshotImpl(const std::string& directory, FILE *out, const char *name, f355::Registers& c, u32 pc)
{
    const std::string base = directory + "/" + name;
    FILE *ram = nowide::fopen((base + ".ram.bin").c_str(), "wbx");
    if (!ram)
        throw f355::Error("Cannot create F355 RAM snapshot");
    const size_t written = fwrite(f355::device::ram(), 1, RAM_SIZE, ram);
    const int closeResult = fclose(ram);
    if (written != RAM_SIZE || closeResult != 0)
        throw f355::Error("Cannot write F355 RAM snapshot");
    FILE *cpu = nowide::fopen((base + ".cpu.json").c_str(), "wbx");
    if (!cpu)
        throw f355::Error("Cannot create F355 CPU snapshot");
    fprintf(cpu, "{\"pc\":%u,\"sr\":%u,\"fpscr\":%u,\"pr\":%u,\"gbr\":%u,\"vbr\":%u,\"ssr\":%u,\"spc\":%u,\"sgr\":%u,\"dbr\":%u,\"fpul\":%u,\"mach\":%u,\"macl\":%u,\"guest_cycles\":%llu,\"ram_size\":%u,\"r\":[",
        pc, c.sr.getFull(), c.fpscr.full, c.pr, c.gbr, c.vbr, c.ssr, c.spc,
        c.sgr, c.dbr, c.fpul, c.mac.h, c.mac.l, sh4_sched_now64(), RAM_SIZE);
    for (int i = 0; i < 16; ++i) fprintf(cpu, "%s%u", i ? "," : "", c.r[i]);
    fprintf(cpu, "],\"r_bank\":[");
    for (int i = 0; i < 8; ++i) fprintf(cpu, "%s%u", i ? "," : "", c.r_bank[i]);
    for (int bank = 0; bank < 2; ++bank) {
        fprintf(cpu, "],\"%s_bits\":[", bank ? "xf" : "fr");
        for (int i = 0; i < 16; ++i) {
            u32 bits;
            memcpy(&bits, bank ? &c.xf[i] : &c.fr[i], sizeof(bits));
            fprintf(cpu, "%s%u", i ? "," : "", bits);
        }
    }
    fprintf(cpu, "],\"cycle_counter\":%d,\"ccr\":%u,\"mmucr\":%u,\"startup_hardware\":[",
        c.cycle_counter,CCN_CCR.reg_data,CCN_MMUCR.reg_data);
    const auto hardware=f355hw::snapshot();
    for (size_t i=0;i<hardware.size();++i) fprintf(cpu,"%s%u",i?",":"",hardware[i]);
    fprintf(cpu,"],\"store_queues\":[");
    const auto queues=f355hw::queues(c);
    for (size_t i=0;i<queues.size();++i) fprintf(cpu,"%s%u",i?",":"",queues[i]);
    fprintf(cpu,"]}\n");
    const bool failed = ferror(cpu) != 0;
    if (fclose(cpu) != 0 || failed)
        throw f355::Error("Cannot write F355 CPU snapshot");
    fprintf(out, "{\"type\":\"snapshot\",\"name\":\"%s\",\"pc\":%u,\"frame\":%llu}\n", name, pc, frames);
}
}

void saveSnapshot(const std::string& directory, FILE *out, const char *name, f355::Registers& ctx, u32 pc)
{
    snapshotImpl(directory, out, name, ctx, pc);
}

void fetch(f355::Registers& ctx, u32 pc, u16 op, bool delaySlot)
{
    f355region::fetch(ctx, pc, op, delaySlot);
    init();
    if (!out || finished) return;
    ++instructions;
    const bool mmu = f355::device::translated();
    const u32 area = pc >> 29;
    const u32 physical = pc & 0x1fffffff;
    // P1/P2 are direct mapped. Low addresses are direct only with the MMU off.
    const bool direct = area == 4 || area == 5 || (!mmu && area < 4);
    const bool ram = direct && physical >= 0x0c000000 && physical < 0x0d000000;
    bool fresh = false, changed = false;
    if (ram) {
        u32& value = ramSeen[(physical - 0x0c000000) / 2];
        const u32 alias = 1u << (16 + area);
        fresh = !(value & alias) || (value & 0xffff) != op;
        changed = value != 0 && (value & 0xffff) != op;
        value = (value & 0xffff0000) | alias | op;
    } else {
        const u64 key = (u64(pc) << 16) | op;
        if (otherSeen.size() < cap) fresh = otherSeen.insert(key).second;
        else ++fetchDrops;
    }
    if (fresh) {
        if (observations < cap) {
            fprintf(out, "{\"type\":\"fetch\",\"pc\":%u,\"op\":%u,\"physical\":%lld,\"mmu\":%s,\"delay_slot\":%s,\"changed\":%s,\"sequence\":%llu}\n",
                pc, unsigned(op), direct ? static_cast<long long>(physical) : -1LL,
                mmu ? "true" : "false", delaySlot ? "true" : "false",
                changed ? "true" : "false", instructions);
            ++observations;
        } else ++fetchDrops;
    }
    if (havePrevious && pc != previousPc + 2) {
        const u64 edge = (u64(previousPc) << 32) | pc;
        if (edges.size() < cap) {
            if (edges.insert(edge).second)
                fprintf(out, "{\"type\":\"flow\",\"from\":%u,\"to\":%u}\n", previousPc, pc);
        } else ++edgeDrops;
    }
    previousPc = pc;
    havePrevious = true;
    if (!entered && ram && physical == 0x0c010000) {
        entered = true;
        saveSnapshot(directory, out, "entry", ctx, pc);
    }
    if (entered && startup < 128) {
        fprintf(out, "{\"type\":\"startup\",\"pc\":%u,\"op\":%u,\"r0\":%u,\"r1\":%u,\"r2\":%u,\"r15\":%u,\"sr\":%u,\"delay_slot\":%s}\n",
            pc, unsigned(op), ctx.r[0], ctx.r[1], ctx.r[2], ctx.r[15], ctx.sr.getFull(), delaySlot ? "true" : "false");
        ++startup;
    }
}

void frame()
{
    f355coverage::frame();
    init();
    ++frames;
    if (timingOut) {
        const auto now=std::chrono::steady_clock::now();
        if (frames==1) timingStart=now;
        if (f355audio::enabled) f355audio::frame(frames,std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());
        fprintf(timingOut,"{\"frame\":%llu,\"cycles\":%llu,\"wall_seconds\":%.9f}\n",frames,sh4_sched_now64(),std::chrono::duration<double>(now-timingStart).count());
    }
    f355region::frame(frames);
#ifdef F355_STANDALONE
    f355::presentation::offlineMenu(f355::device::ram(), RAM_SIZE);
#ifdef F355_MACHINE
    using namespace f355::presentation;
    requestedView = f355::input::liveReplay.viewAtScanout(requestedView);
    if (appliedView != requestedView && switchView(f355::device::ram(), RAM_SIZE, requestedView, drivingCamera)) {
        appliedView = requestedView;
        if (lockWideMenu && appliedView == View::original)
            setWideRowLocked(f355::device::ram(), RAM_SIZE, false);
        lockWideMenu = localMenus && appliedView != View::original;
    }
#endif
    if (f355::presentation::lockWideMenu)
        f355::presentation::setWideRowLocked(f355::device::ram(), RAM_SIZE, true);
#endif
#ifdef F355_GAME_WIDESCREEN
#ifdef F355_MACHINE
    auto* ram = f355::device::ram();
    const auto view = appliedView == View::original ? View::original
        : selectView(ram, RAM_SIZE, appliedView == View::superwide ? &drivingCamera : nullptr);
    // A one-scanout change at a camera handoff can fall between captures.
    if (cameraCheckHeight && timingOut) {
        static View previous = View::original;
        if (view != previous) {
            fprintf(timingOut, "{\"type\":\"view\",\"frame\":%llu,\"view\":%d,\"scene\":%u}\n",
                    frames, int(view), sceneNumber(ram, RAM_SIZE));
            previous = view;
        }
    }
    const auto look = f355pad::lookButtons();
    const bool driving = (look || headLook.yaw) && canLookAround(ram, RAM_SIZE);
    const int side = int(bool(look & f355::input::LookLeft)) - int(bool(look & f355::input::LookRight));
    f355::graphics::aspect(view, headLook.scanout(driving, look & f355::input::LookBehind, side, view));
#else
    f355SelectAspect();
#endif
#endif
    f355menu::frame(frames);
    if (out && !finished && (frames == 1 || frames % 60 == 0)) {
        fprintf(out, "{\"type\":\"frame\",\"frame\":%llu,\"guest_cycles\":%llu,\"pc\":%u,\"fetches\":%llu}\n",
            frames, sh4_sched_now64(), f355::device::pc(), instructions);
        fflush(out);
    }
    if (maxFrames && frames >= maxFrames) {
#ifdef F355_STANDALONE
        // End bounded execution on the emulation thread at this scanout.
        // The render loop can observe the stop a full frame later.
        // The native executor owns its run flag outside the register file.
#ifdef F355_NATIVE_DEVICES
        f355::execution::stop();
#else
        emu.getSh4Executor()->Stop();
#endif
#endif
        requestStop();
    }
}

void discRead(u32 fad, u32 requested, u32 size, u32 returned)
{
    f355coverage::discRead(fad, requested, size, returned);
    init();
    if (!out || finished) return;
    if (++reads <= cap)
        fprintf(out, "{\"type\":\"disc_read\",\"fad\":%u,\"requested\":%u,\"sector_size\":%u,\"returned\":%u}\n", fad, requested, size, returned);
}

void exception(u32 pc, u32 event, bool interrupt)
{
    f355region::event(interrupt ? "interrupt" : "exception", pc, event);
    f355coverage::exception(pc, event, interrupt);
    init();
    if (!out || finished) return;
    if (++exceptions <= cap)
        fprintf(out, "{\"type\":\"%s\",\"pc\":%u,\"event\":%u,\"sequence\":%llu}\n", interrupt ? "interrupt" : "exception", pc, event, instructions);
}

bool stopRequested() { return stop.load(); }
void requestStop() {
#ifdef F355_MACHINE
    f355::wheel::suspendFeedback();
#endif
    stop.store(true);
}
// Called with the emulation thread stopped after restoring a replay.
void endAfter(u64 count) { maxFrames = frames + count; }

bool rtcSeed(u32& value) {
    // Explicit hardware input for independent, reproducible boot comparisons.
    // The emulated clock advances only through scheduled callbacks.
    const char* text=nowide::getenv("F355_RTC_SEED");
    if (!text || !*text) return false;
    char* end=nullptr;
    const auto seed=std::strtoull(text,&end,0);
    if (*text=='-' || !end || *end || seed>0xffffffffull)
        throw f355::Error("Invalid F355 RTC seed");
    value=static_cast<u32>(seed); return true;
}

void finish()
{
#ifdef F355_NATIVE_SAVES
    f355FinishSaves();
#endif
#ifdef F355_NATIVE_FILES
    f355FinishFiles();
#endif
    f355audio::finish();
    if (timingOut) {
        fprintf(timingOut,"{\"type\":\"end\",\"frames\":%llu}\n",frames);
        const bool bad=ferror(timingOut)!=0;const int result=fclose(timingOut);timingOut=nullptr;
        if (bad || result) throw f355::Error("Cannot finish frame timing record");
    }
    f355menu::finish();
    f355static::finish();
#ifndef F355_STANDALONE
    f355aot::finish();
#endif
    f355region::finish();
    f355coverage::finish();
    if (!out || finished) return;
    saveSnapshot(directory, out, "exit", f355::device::registers(), f355::device::pc());
    fprintf(out, "{\"type\":\"end\",\"frames\":%llu,\"fetches\":%llu,\"observations\":%llu,\"edges\":%zu,\"fetch_drops\":%llu,\"edge_drops\":%llu,\"disc_reads\":%llu,\"exceptions_and_interrupts\":%llu,\"entered_main\":%s}\n",
        frames, instructions, observations, edges.size(), fetchDrops, edgeDrops,
        reads.load(), exceptions, entered ? "true" : "false");
    const bool failed = ferror(out) != 0;
    const int result = fclose(out);
    out = nullptr;
    finished = true;
    if (failed || result != 0) throw f355::Error("Cannot finish F355 trace");
}
}
