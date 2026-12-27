// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../machine/memory.h"
#endif
#include "f355_device.h"
#include "f355_coverage.h"
#include "f355_coverage_core.h"
#include "f355_trace.h"
#ifndef F355_MACHINE
#include "hw/sh4/dyna/blockmanager.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_sched.h"
#include "hw/sh4/modules/mmu.h"
#endif
#include <nowide/cstdio.hpp>
#include <nowide/cstdlib.hpp>
#include <chrono>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace f355coverage {
namespace {
constexpr u32 blockCap = 100000, edgeCap = 500000, eventCap = 1000000;
constexpr u64 byteCap = 64 * 1024 * 1024;
std::once_flag once;
FILE *out = nullptr;
std::string directory, runDirectory;
std::unique_ptr<Tracker> tracker;
std::unordered_map<RuntimeBlockInfo*, u32> live;
u32 compiled = 0;
u64 compileDrops = 0, sourceBytes = 0, missingSources = 0, sourceDrops = 0;
u64 frames = 0, discReads = 0, exceptions = 0, discDrops = 0, exceptionDrops = 0;
u64 discSectors = 0, discHash = UINT64_C(14695981039346656037);
size_t emittedBlocks = 0, emittedEdges = 0, emittedPrefix = 0;
bool closed = false, entryCaptured = false, snapshotFailed = false;
std::chrono::steady_clock::time_point firstFrame, lastFrame;
char fileBuffer[1024 * 1024];

void init() {
    std::call_once(once, [] {
        if (const char *p = nowide::getenv("F355_RUN_DIR")) runDirectory = p;
        const char *p = nowide::getenv("F355_COVERAGE_DIR");
        if (!p || !*p) return;
        directory = p;
        tracker = std::make_unique<Tracker>(blockCap, 1 << 20, edgeCap);
        live.reserve(blockCap);
        out = nowide::fopen((directory + "/coverage-events.jsonl").c_str(), "wbx");
        if (!out) throw f355::Error("Cannot create F355 coverage recording");
        setvbuf(out, fileBuffer, _IOFBF, sizeof(fileBuffer));
        fprintf(out, "{\"type\":\"header\",\"schema\":2,\"mode\":\"dynarec_block_entry\",\"backend\":\"x64\",\"upstream\":\"5aa091fde632fb332c8d8c34e280d62dc951954c\",\"block_cap\":%u,\"edge_cap\":%u,\"source_byte_cap\":%llu}\n", blockCap, edgeCap, byteCap);
    });
}

void flushObservations() {
    while (emittedBlocks < tracker->firstBlocks.size()) {
        const u32 id = tracker->firstBlocks[emittedBlocks++];
        const auto& b = tracker->blocks[id];
        fprintf(out, "{\"type\":\"entered\",\"id\":%u,\"pc\":%u,\"sequence\":%llu}\n", id, b.firstPc, b.firstSequence);
    }
    while (emittedEdges < tracker->occupied.size()) {
        const auto& f = tracker->flows[tracker->occupied[emittedEdges++]];
        fprintf(out, "{\"type\":\"edge\",\"from_id\":%u,\"from_pc\":%u,\"to_id\":%u,\"to_pc\":%u,\"kind\":%u,\"sequence\":%llu}\n",
            u32(f.from >> 32), u32(f.from), u32(f.to >> 32), u32(f.to), f.kind, f.firstSequence);
    }
    while (emittedPrefix < tracker->prefix.size()) {
        const auto& e = tracker->prefix[emittedPrefix++];
        fprintf(out, "{\"type\":\"entry_prefix\",\"id\":%u,\"pc\":%u,\"sequence\":%llu}\n", e.id, e.pc, e.sequence);
    }
}
}

bool enabled() { init(); return out && !closed; }

#ifndef F355_MACHINE
u32 compile(RuntimeBlockInfo *b) {
    if (!enabled()) return 0;
    if (compiled == blockCap) { ++compileDrops; return 0; }
    const u32 id = ++compiled;
    live[b] = id;
    const bool mmu = f355::device::translated();
    const bool direct = mmu || (b->vaddr >> 29) < 6;
    const long long physical = direct ? b->addr & 0x1fffffff : -1LL;
    // Side-effect-free RAM access, using the translation already resolved by Flycast.
    // This is the source span at compilation, not a claim that each instruction retired.
    const u8 *bytes = physical < 0 ? nullptr : GetMemPtr(b->addr, b->sh4_code_size);
    std::string hex;
    if (bytes && b->sh4_code_size <= 8192 && sourceBytes + b->sh4_code_size <= byteCap) {
        static const char digits[] = "0123456789abcdef";
        hex.reserve(b->sh4_code_size * 2);
        for (u32 i = 0; i < b->sh4_code_size; ++i) {
            hex += digits[bytes[i] >> 4]; hex += digits[bytes[i] & 15];
        }
        sourceBytes += b->sh4_code_size;
    } else if (bytes) ++sourceDrops;
    else ++missingSources;
    fprintf(out, "{\"type\":\"compiled\",\"id\":%u,\"pc\":%u,\"physical\":%lld,\"size\":%u,\"guest_opcodes\":%u,\"guest_cycles\":%u,\"end_type\":%u,\"branch\":%u,\"next\":%u,\"fpscr\":%u,\"mmu\":%s,\"source_hex\":\"%s\",\"frame\":%llu}\n",
        id, b->vaddr, physical, b->sh4_code_size, b->guest_opcodes, b->guest_cycles,
        unsigned(b->BlockType), b->BranchBlock, b->NextBlock, b->fpu_cfg.full, mmu ? "true" : "false", hex.c_str(), frames);
    return id;
}
#endif

void enter(u32 id) noexcept {
    // Called after code-validity checks and before guest-register allocation.
    // No I/O or allocation on the normal path. One entry snapshot is exceptional.
    const u32 pc = f355::device::pc();
    tracker->enter(id, pc);
    if (!entryCaptured && (pc == 0xac010000 || pc == 0x8c010000 || pc == 0x0c010000)) {
        entryCaptured = true;
        try { f355trace::saveSnapshot(directory, out, "entry", f355::device::registers(), pc); }
        catch (...) { snapshotFailed = true; } // Never unwind through generated code.
    }
}

void discard(RuntimeBlockInfo *b) {
    if (!out || closed) return;
    const auto found = live.find(b);
    if (found == live.end()) return;
    fprintf(out, "{\"type\":\"discarded\",\"id\":%u,\"frame\":%llu}\n", found->second, frames);
    live.erase(found);
}
void cacheReset() {
    if (out && !closed) fprintf(out, "{\"type\":\"cache_reset\",\"frame\":%llu}\n", frames);
}
void checkFail(u32 pc) {
    if (out && !closed) fprintf(out, "{\"type\":\"code_check_failed\",\"pc\":%u,\"frame\":%llu}\n", pc, frames);
}

void frame() {
    init();
    lastFrame = std::chrono::steady_clock::now();
    if (frames++ == 0) firstFrame = lastFrame;
    if (out && !closed && (frames == 1 || frames % 60 == 0)) {
        flushObservations();
        fprintf(out, "{\"type\":\"frame\",\"frame\":%llu,\"guest_cycles\":%llu,\"entries\":%llu,\"compiled\":%u,\"entered\":%zu,\"edges\":%zu,\"wall_seconds\":%.6f}\n",
            frames, sh4_sched_now64(), tracker->entries, compiled, tracker->firstBlocks.size(), tracker->occupied.size(),
            std::chrono::duration<double>(lastFrame - firstFrame).count());
        fflush(out);
    }
}
void discRead(u32 fad, u32 requested, u32 size, u32 returned) {
    init();
    ++discReads;
    discSectors += returned;
    for (u32 field : {fad, requested, size, returned}) { discHash ^= field; discHash *= UINT64_C(1099511628211); }
    if (out && !closed) {
        if (discReads <= eventCap) fprintf(out, "{\"type\":\"disc_read\",\"fad\":%u,\"requested\":%u,\"sector_size\":%u,\"returned\":%u}\n", fad, requested, size, returned);
        else ++discDrops;
    }
}
void exception(u32 pc, u32 event, bool interrupt) {
    if (!out || closed) return;
    tracker->event(interrupt);
    if (++exceptions <= eventCap)
        fprintf(out, "{\"type\":\"%s\",\"pc\":%u,\"event\":%u,\"entries\":%llu}\n", interrupt ? "interrupt" : "exception", pc, event, tracker->entries);
    else ++exceptionDrops;
}
void finish() {
    if (closed) return;
    closed = true;
    if (!runDirectory.empty()) {
        FILE *metrics = nowide::fopen((runDirectory + "/metrics.json").c_str(), "wbx");
        if (!metrics) throw f355::Error("Cannot create F355 run metrics");
        const double seconds = frames > 1 ? std::chrono::duration<double>(lastFrame - firstFrame).count() : 0.;
        fprintf(metrics, "{\"frames\":%llu,\"wall_seconds\":%.6f,\"emulated_fps\":%.4f,\"disc_reads\":%llu,\"disc_sectors\":%llu,\"disc_request_fingerprint\":\"%016llx\"}\n",
            frames, seconds, seconds > 0 ? (frames - 1) / seconds : 0., discReads, discSectors, discHash);
        const bool error = ferror(metrics) != 0;
        if (fclose(metrics) != 0 || error) throw f355::Error("Cannot write F355 run metrics");
    }
    if (!out) return;
    flushObservations();
    f355trace::saveSnapshot(directory, out, "exit", f355::device::registers(), f355::device::pc());
    for (u32 id : tracker->firstBlocks)
        fprintf(out, "{\"type\":\"block_hits\",\"id\":%u,\"hits\":%llu}\n", id, tracker->blocks[id].hits);
    for (u32 index : tracker->occupied) {
        const auto& f = tracker->flows[index];
        fprintf(out, "{\"type\":\"edge_hits\",\"from_id\":%u,\"from_pc\":%u,\"to_id\":%u,\"to_pc\":%u,\"kind\":%u,\"hits\":%llu}\n",
            u32(f.from >> 32), u32(f.from), u32(f.to >> 32), u32(f.to), f.kind, f.hits);
    }
    fprintf(out, "{\"type\":\"end\",\"frames\":%llu,\"compiled\":%u,\"entered\":%zu,\"entries\":%llu,\"edges\":%zu,\"compile_drops\":%llu,\"edge_drops\":%llu,\"untracked_entries\":%llu,\"source_drops\":%llu,\"missing_source_blocks\":%llu,\"disc_drops\":%llu,\"exception_drops\":%llu,\"snapshot_failed\":%s}\n",
        frames, compiled, tracker->firstBlocks.size(), tracker->entries, tracker->occupied.size(), compileDrops, tracker->edgeDrops,
        tracker->untrackedEntries, sourceDrops, missingSources, discDrops, exceptionDrops, snapshotFailed ? "true" : "false");
    const bool error = ferror(out) != 0;
    const int closeResult = fclose(out); out = nullptr;
    if (closeResult != 0 || error) throw f355::Error("Cannot finish F355 coverage recording");
}
}
