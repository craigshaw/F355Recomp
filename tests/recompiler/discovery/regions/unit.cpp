// SPDX-License-Identifier: GPL-2.0-or-later
// Same cases in three links: retained release unit, adapted unit and CPU-only unit.
#include "cases.h"
#include <algorithm>
#include <float.h>
#include "onchip.h"
#include "video/memory.h"
#ifdef F355_REFERENCE
#include "debug/f355_fast_impl.h"
#include "hw/sh4/modules/ccn.h"
#include "host_state.h"
#include "debug/f355_onchip.h"
#include "debug/f355_system_bus.h"
#include "hw/pvr/pvr_mem.h"
#include "hw/holly/sb.h"
namespace f355fast::driving {
#define F355_REGION(pc, size) u32 region_##pc(Sh4Context&, Sh4Cycles&, u32, u64);
#include "fast_entries.inc"
#undef F355_REGION
}
#else
#include "registers.h"
#include "costs.h"
namespace f355::cpu::fast {
#define F355_REGION(pc, size) u32 region_##pc(Context&, u32, u64);
#include "fast_entries.inc"
#undef F355_REGION
}
#endif

#include "watched_ram.h"

namespace {
using namespace cases;
#ifdef F355_REFERENCE
namespace target = f355fast::driving;
using Handler = u32 (*)(Sh4Context&, Sh4Cycles&, u32, u64);
using Clock = Sh4Cycles;
#else
namespace target = f355::cpu::fast;
using Handler = target::Handler;
const Costs costs;
#endif
struct Entry { Word pc, length; Handler handler; };
const Entry entries[] = {
#define F355_REGION(pc, size) {0x##pc, size, target::region_##pc},
#include "fast_entries.inc"
#undef F355_REGION
};

enum Profile { Basic, Floating, Local, Video, Poll, Counter };
struct Scenario { Profile profile; int count; };
constexpr Scenario scenarios[] = {
#include "scenarios.inc"
};
static_assert(std::size(entries) == std::size(scenarios));

struct Test {
    Words r;
    std::array<Word,16> queues{};
    Word budget = 64, limit = 64, area = 3;
    int cycles = 500, ratio = 1, unit = 0, memory = 0;
    Word oldFpscr = 0;
    bool enabled = false, oix = false;
    Word interrupt = 0;
    Word steps = 0, checks = 0, rejected = 0, slots = 0, traceLength = 0;
    std::array<Word,6> callback{};
    void flush(Word address, Word pc, int counter, int u, int m) {
        if (callback[0]) throw std::runtime_error("Multiple flushes in one region");
        callback = {address, pc, Word(counter), Word(u), Word(m), area};
    }
};

Test* current;
Word statusReads;
Word poll(Word address) {
    if ((address & 0x1fffffffu) != 0x005f6900u) throw std::runtime_error("Wrong status read");
    ++statusReads;
    return current->interrupt;
}
#ifdef F355_REFERENCE
auto& local = f355::onChip::bytes;
Clock* active;
void DYNACALL observe(u32 address, Sh4Context* c) {
    const auto state = active->aotPipeline();
    current->flush(address, c->pc, c->cycle_counter, int(state.unit), state.memoryOps);
}

void execute(Handler handler, Test& t, WatchedRam& ram) {
    Sh4Context c{};
    load(c, t.r);
    c.old_fpscr.full = c.fpscr.full;
    c.restoreHostRoundingMode();
    CCN_CCR.ORA = t.enabled;
    CCN_CCR.OIX = t.oix;
    c.cycle_counter = t.cycles;
    std::memcpy(&c.sq_buffer, t.queues.data(), sizeof(c.sq_buffer));
    CCN_QACR0.Area = t.area;
    c.doSqWrite = observe;
    mem_b.setRegion(ram.data(), ram.size());
    Clock clock(t.ratio);
    clock.init(&c);
    clock.aotPipeline({sh4_eu(t.unit), t.memory});
    active = &clock;
    namespace h = f355static::detail;
    namespace f = f355fast;
    h::native = h::slots = f::codeChecks = f::rejected = 0;
    f::traces = f::instructions = f::traceInstructions = 0;
    t.steps = handler(c, clock, t.budget, t.limit);
    save(c, t.r);
    t.oldFpscr = c.old_fpscr.full;
    std::memcpy(t.queues.data(), &c.sq_buffer, sizeof(c.sq_buffer));
    t.unit = int(clock.aotPipeline().unit);
    t.memory = clock.aotPipeline().memoryOps;
    t.cycles = c.cycle_counter;
    t.checks = Word(f::codeChecks);
    t.rejected = Word(f::rejected);
    t.slots = Word(h::slots);
    t.traceLength = Word(f::traceInstructions);
    if (h::native != h::slots || f::instructions != h::slots || f::traces != h::slots)
        throw std::runtime_error("Wrong delayed instruction accounting");
}
#else
f355::cpu::onChip::Storage local{};
Byte* pixels;
bool dirty;
std::uint64_t readDevice(Word address, Word size) {
    if ((address & 0x1fffffffu) == 0x005f6900u) return poll(address);
    return f355::video::Memory{pixels,0,0,dirty}.read(f355::video::Layout::banked,address,size);
}
void writeDevice(Word address, std::uint64_t value, Word size) {
    f355::video::Memory{pixels,0,0,dirty}.write(f355::video::Layout::banked,address,value,size);
}
target::Transition issue(target::Pipeline state, target::u16 op) {
    return costs.issue(state, op);
}

void execute(Handler handler, Test& t, WatchedRam& ram) {
    auto& r = t.r;
    Banks banks(r);
    _controlfp((r[66] & 3) == 1 ? _RC_CHOP : _RC_NEAR, _MCW_RC);
    _controlfp((r[66] & 0x40000) ? _DN_FLUSH : _DN_SAVE, _MCW_DN);
    Word condition = r[57] & 1;
    target::Pipeline state{t.unit, t.memory};
    target::Context ctx{
        {r.data(), r[56], r[58], condition, t.cycles, state, ram.data()},
        banks.view(), {local, t.enabled, t.oix, readDevice, writeDevice},
        reinterpret_cast<Byte*>(&t.queues), t.area, t.ratio, issue, &t,
        [](void* device, Word address, target::Pipeline& p) {
            auto& test = *static_cast<Test*>(device);
            test.flush(address, test.r[56], test.cycles, p.unit, p.memoryOps);
        }
    };
    t.steps = handler(ctx, t.budget, t.limit);
    banks.save();
    t.oldFpscr = banks.oldFpscr;
    r[57] = ctx.regs.status() | condition;
    t.unit = state.unit;
    t.memory = state.memoryOps;
    t.checks = ctx.checked;
    t.rejected = ctx.rejected;
    t.traceLength = ctx.delayed;
    t.slots = ctx.delayed != 0;
    if (ctx.retired != t.steps + t.slots) throw std::runtime_error("Wrong retirement count");
}
#endif

void report(const Entry& e, int id, const Test& t, WatchedRam& ram, WatchedRam& video, Profile profile) {
    std::printf("CASE %08x %02d %u %u %u %u %u %d %d %d", e.pc, id, t.steps, t.checks,
                t.rejected, t.slots, t.traceLength, t.cycles, t.unit, t.memory);
    for (Word w : t.callback) std::printf(" %08x", w);
    for (Word w : t.r) std::printf(" %08x", w);
    for (Word w : t.queues) std::printf(" %08x", w);
    std::printf(" old=%08x poll=%u", t.oldFpscr, statusReads);
    if (profile == Local || profile == Counter) {
        for (Word i = 0; i < local.size(); ++i)
            if (local[i]) std::printf(" L%x=%02x", i, unsigned(local[i]));
    }
    if (profile == Video) {
        std::printf(" VRAM");
        video.reportAndRestore();
    }
    std::printf(" RAM");
    ram.reportAndRestore();
    std::puts("");
}
}

Word runningPc;
int runningCase;

int main(int argc, char** argv) try {
    const bool scan = argc == 3 && !std::strcmp(argv[2], "--full-scan");
    if (argc != 2 && !scan) return 2;
    Input input("fast.bin", argv[1]);
    const Ram initialVideo(f355::video::ramSize, 0x5a);
    WatchedRam video(initialVideo, scan);
#ifdef F355_REFERENCE
    constexpr u16 opcodes[] = {
#include "opcodes.inc"
    };
    VRAM_SIZE = f355::video::ramSize;
    vram.setRegion(video.data(), video.size());
    f355::bus::registers.bind<SB_ISTNRM_addr>(poll, +[](Word, Word) { throw std::runtime_error("Status write"); });
    saveCosts(opcodes);
    const int reset = int(CO);
#else
    pixels = video.data();
    const int reset = costs.reset;
#endif
    // The racing checkpoint has overwritten a small number of bootstrap PCs.
    // Keep its image pristine for all other entries.
    Input startup("fast.bin", "startup.bin");
    WatchedRam raceRam(input.ram, scan), bootRam(startup.ram, scan);
    constexpr Word bootEntries[] = {
#include "startup.inc"
        0 // no entry PC can be zero
    };
    for (const auto& e : entries) {
        auto& ram = std::find(std::begin(bootEntries), std::end(bootEntries), e.pc)
            == std::end(bootEntries) ? raceRam : bootRam;
        bool executed = false;
        const auto [profile, count] = scenarios[&e-entries];
        for (int id = 0; id < count; ++id) {
            runningPc = e.pc;
            runningCase = id;
            Test t{input.cpu};
            auto& r = t.r;
            r[56] = e.pc;
            t.unit = id % 6;
            t.memory = id - 5;
            if (id == 0) {
                // Only the captured entry is a recorded CPU state. The other
                // entries reuse those registers with a synthetic start PC.
                t.unit = reset;
                t.memory = 0;
                t.cycles = input.cycles;
            } else {
                std::fill_n(r.begin(), 16, 0x0ce00080u);
                r[0] = 0;
                r[57] = (r[57] & ~1u) | (id & 1);
                for (Word i = 0; i < 16; ++i) t.queues[i] = 0x12340000u + i;
                switch (id) {
                case 1: r[56] |= 0x80000000u; break;
                case 2: r[56] |= 0xa0000000u; r[0] = 0x0ce00080u; t.ratio = 2; break;
                case 3: t.budget = 1; break;
                case 4: t.limit = e.length - 1; break;
                case 5: t.cycles = 1; break;
                case 6: ram.data()[(e.pc & 0xffffff) + 2*e.length-1] ^= 1; break;
                case 7: std::fill_n(r.begin(), 16, e.pc); break;
                case 8: std::fill_n(r.begin(), 16, 0x10000001u); break;
                case 9: case 10: case 11:
                    t.area = id - 7;
                    std::fill_n(r.begin(), 16, id == 10 ? 0xe000003cu : 0xe0000080u);
                    break;
                }
            }
            if (id != 0) r[57] = (r[57] & ~0x300u) | ((id & 3) << 8);
            if (profile == Floating && id >= 12) {
                // Distinct banks, signalling/quiet NaNs, infinities, signed
                // zeros, denormals and values on the FTRC saturation edges.
                constexpr Word samples[] = {0x7fa01234,0xffc0abcd,0x7f800000,0xff800000,
                    0,0x80000000,1,0x807fffff,0x4f000000,0xcf000000,0x3f800001,0x3f7fffff,
                    0x7f7fffff,0x80000001,0x3f000000,0xc1200000};
                for (unsigned i = 0; i < 32; ++i)
                    r[24+i] = samples[(i+id+(i/16)*5)&15];
                r[65] = 0x7fffffff - id*257;
                r[66] = 0;
                switch (id) {
                case 12: r[57] |= 0x8000u; break; // FD
                case 13: r[66] = 0x80000; break; // PR
                case 14: r[66] = 2; break; // reserved RM
                case 15: r[66] = 0x100000; std::fill_n(r.begin(),16,0xe000003cu); break;
                case 16: break; // nearest
                case 17: r[66] = 1; break; // chop
                case 18: r[66] = 0x140001; break; // paired, DN and chop
                case 19: r[66] = 0x240000; break; // other bank, DN
                }
            }
            if (profile == Local || profile == Counter) {
                local.fill(0);
                if (id >= 12) {
                    t.enabled = id != 12;
                    t.oix = id == 14;
                    std::fill_n(r.begin(),16,0x7c002080u);
                    r[0] = 0;
                    t.memory = 5;
                }
            }
            if (profile == Video && id >= 12) {
                // R4 is the first copy's source and the second copy's destination.
                r[4] = id == 12 ? 0x05000080u : id == 13 ? 0x85400080u : 0xa5000001u;
                r[1] = r[5] = 0x0ce00080u;
                if (id == 13) { r[1] = r[4]+16; r[5] = r[4]+16; }
            }
            current = &t;
            statusReads = 0;
            t.interrupt = id & 1 ? 0xc0000008u : 0;
            execute(e.handler, t, ram);
            if (profile == Poll && id >= 12 && statusReads != 1)
                throw std::runtime_error("Missed interrupt status poll");
            if (profile == Counter && id >= 13 && t.steps <= 7)
                throw std::runtime_error("Missed counter batching");
            executed |= t.steps != 0;
            if (id == 6 && (t.steps || !t.checks)) throw std::runtime_error("Missed code mutation");
            report(e, id, t, ram, video, profile);
        }
        if (!executed) std::fprintf(stderr, "Entry %08x only rejected\n", e.pc);
    }
} catch (const std::exception& error) {
    std::fprintf(stderr, "Entry %08x case %d: %s\n", runningPc, runningCase, error.what());
    return 1;
}
