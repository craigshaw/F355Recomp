// SPDX-License-Identifier: GPL-2.0-or-later
// The same console object runs against the original and substituted graph.
// The synthetic image is an address/opcode fixture, never a bootable state.
#include "debug/f355_static_impl.h"
#include "host_state.h"
#include "debug/f355_fast_impl.h"
#include "watched_ram.h"
#include "timing.h"
#include "writeback.h"
#include <memory>

namespace f355static::detail {
extern const char* stopReason;
extern bool halted;
extern u64 slots;
}
namespace {
namespace host = f355static::detail;
using namespace cases;
struct Probe {
    Word pc;
    u16 op, flags;
};
enum : u16 { Changed = 1, Floating = 2, Variant = 4, Indexed = 8, DoubleR0 = 16 };
constexpr Word scratch = 0x0cdf0000;
constexpr Word fpLoad = 0x0c0093ae, delayedReturn = 0x0c0bff6a;
constexpr Word rte = 0x0c0041c2, fpStore = 0x0c021336;

struct Trial {
    Sh4Context& cpu = Sh4cntx;
    Sh4Cycles clock;
    Trial(Word pc) {
        cpu = {};
        CCN_TRA = CCN_EXPEVT = 0;
        clock.init(&cpu);
        cpu.pc = pc;
        cpu.pr = 0x8c0f188c;
        cpu.gbr = scratch;
        cpu.vbr = rte - 0x100;
        cpu.spc = cpu.pr;
        cpu.ssr = 0x60000001;
        cpu.cycle_counter = 500;
        cpu.sr.setFull(0x40000301);
        cpu.old_sr.status = cpu.sr.status;
        cpu.fpscr.full = 0x40000;
        cpu.old_fpscr = cpu.fpscr;
        for (unsigned i = 0; i < 16; ++i) {
            cpu.r[i] = scratch + 0x100 + i*32;
            cpu.fr[i] = float(i+1);
            cpu.xf[i] = float(32-i);
        }
        cpu.restoreHostRoundingMode();
    }

    const char* run(unsigned budget, bool direct, unsigned limit = 100) {
        host::mode = direct ? 2 : 1;
        host::strict = true;
        host::halted = false;
        host::limit = limit;
        host::native = host::slots = host::stale = host::declined = 0;
        host::reads = host::writes = host::controlReads = host::controlWrites = 0;
        host::budgets = host::deadlines = host::directLinks = host::dispatches = 0;
        host::callSites.clear();
        host::returnSites.clear();
        const Word start = cpu.pc;
        host::Execution b{cpu, clock, budget};
        const char* reason = "ok";
        try {
            host::generatedDispatch(b, direct);
        } catch (const FlycastException&) {
            if (!host::halted) throw;
            reason = host::stopReason;
        } catch (const SH4ThrownException& fault) {
            if (fault.epc != start) throw;
            if (fault.expEvn == Sh4Ex_FpuDisabled) reason = "fd";
            else if (fault.expEvn == Sh4Ex_SlotFpuDisabled) reason = "slot-fd";
            else throw;
        }
        if (host::activeSlot) throw std::runtime_error("Delay scope leaked");
        Words words;
        save(cpu, words);
        const auto pipe = clock.aotPipeline();
        std::printf("PROBE %08x %s %u %llu %llu %d %d %d", start, reason, b.done,
            host::native, host::slots, cpu.cycle_counter, int(pipe.unit), pipe.memoryOps);
        for (auto value : {host::stale, host::declined, host::reads, host::writes,
                           host::controlReads, host::controlWrites, host::budgets,
                           host::deadlines, host::directLinks, host::dispatches})
            std::printf(" %llu", value);
        for (auto [pc, count] : host::callSites) std::printf(" c%x=%llu", pc, count);
        for (auto [pc, count] : host::returnSites) std::printf(" r%x=%llu", pc, count);
        for (Word value : words) std::printf(" %x", value);
        std::printf(" %x %x", u32(CCN_TRA), u32(CCN_EXPEVT));
        Word queues[16];
        std::memcpy(queues, cpu.sq_buffer, sizeof(queues));
        for (Word value : queues) std::printf(" %x", value);
        return reason;
    }
};
}

namespace {
// Both the retained host and the F355 map must expose the same RAM aliases,
// DMA pointers, little-endian device words and unmapped reads.
u32 words[2];
u32 DYNACALL readDevice(u32 address) { return words[(address >> 2) & 1]; }
void DYNACALL writeDevice(u32 address, u32 value) { words[(address >> 2) & 1] = value; }
void checkWindows() {
    alignas(4096) u8 ram[4096]{};
    addrspace::init();
    addrspace::mapBlock(ram, 0x0c, 0x0c, 4095);
    addrspace::mirrorMapping(0x8c, 0x0c, 1);
    addrspace::write32(0x0c000044, 0xaabbccdd);
    addrspace::write8(0x8c001047, 0x33);
    bool direct = false;
    if (addrspace::read16(0x8c000046) != 0x33bb || addrspace::read32(0x0c000044) != 0x33bbccdd ||
        addrspace::writeConst(0x8c000044, direct, 4) != ram+0x44 || !direct)
        throw std::runtime_error("Memory alias or DMA pointer differs");

    auto id = addrspace::registerHandler(nullptr, nullptr, readDevice, nullptr, nullptr, writeDevice);
    addrspace::mapHandler(id, 5, 5);
    addrspace::mirrorMapping(7, 5, 1);
    addrspace::write64(0x05000000, 0x1122334455667788ULL);
    addrspace::readConst(0x07000000, direct, 4);
    if (direct || words[0] != 0x55667788 || words[1] != 0x11223344 ||
        addrspace::read64(0x07000000) != 0x1122334455667788ULL ||
        addrspace::read16(0x07000000) || addrspace::read8(0x01000000))
        throw std::runtime_error("Device window differs");
    addrspace::init();
    if (addrspace::read32(0x07000000)) throw std::runtime_error("Device survived reinitialization");
    addrspace::term();
}
}

void checkGraph() {
    checkWindows();
    // Compare the hosted timing oracle with the independent rule table,
    // including issue pairing, memory thresholds and the signed wrap edge.
    for (unsigned op = 0; op < 65536; ++op) {
        if (OpDesc[op]->IsFloatingPoint() != f355::cpu::timing::opcodes[op].floating)
            throw std::runtime_error("FPU classification differs");
        for (int unit = 0; unit < 6; ++unit) {
            for (int memory : {-1, 0, 2, 3, INT_MAX}) {
                Sh4Cycles oracle;
                oracle.aotPipeline({sh4_eu(unit), memory});
                const auto cost = f355::cpu::timing::issue({unit, memory}, u16(op));
                if (oracle.countCycles(u16(op)) != cost.cycles ||
                    oracle.aotPipeline().unit != cost.next.unit ||
                    oracle.aotPipeline().memoryOps != cost.next.memoryOps)
                    throw std::runtime_error("SH-4 issue timing differs");
            }
        }
    }
    settings.platform.system = DC_PLATFORM_DREAMCAST;
    settings.platform.flash_size = 128_KB;
    Sh4Cycles bus;
    for (u32 area = 0; area < 8; ++area) {
        // Probe each 256-byte register window and region alias.
        for (u32 offset = 0; offset < 0x20000000; offset += 256) {
            const u32 address = (area << 29) | offset;
            if (bus.writeAccessCycles(address, 32) !=
                f355::cpu::writebackCycles(address, settings.platform.flash_size))
                throw std::runtime_error("Cache writeback timing differs");
        }
    }
    // Status changes, exceptions and the original queue handlers all refer
    // to the executor's active bank. No graphics, flash or disc is attached.
    std::unique_ptr<Sh4RCB> machine(new Sh4RCB);
    p_sh4rcb = machine.get();
    std::ifstream file("probes.bin", std::ios::binary);
    Ram image(f355::cpu::mainRamSize);
    std::vector<Probe> probes;
    Probe p;
    while (file.read(reinterpret_cast<char*>(&p), sizeof(p))) {
        probes.push_back(p);
        if (!(p.flags & Variant)) f355::cpu::storeRam(image.data(), p.pc, p.op);
    }
    if (probes.empty()) throw std::runtime_error("Missing graph fixture");
    WatchedRam ram(image, false);
    mem_b.setRegion(ram.data(), ram.size());
    auto finish = [&] { ram.reportAndRestore(); std::puts(""); };
    auto expect = [](const char* actual, const char* wanted) {
        if (std::strcmp(actual, wanted)) throw std::runtime_error("Unexpected graph exit");
    };
    for (const auto& probe : probes) {
        Trial t(probe.pc);
        if (probe.flags & Indexed) t.cpu.r[0] = 0;
        if (probe.flags & DoubleR0) t.cpu.r[0] = scratch/2;
        if (probe.pc == 0x0c021a32) t.cpu.r[10] = 0x0c021ae0;
        if (!host::contains(probe.pc)) throw std::runtime_error("Address missing from dispatch");
        if (probe.flags & Changed) f355::cpu::storeRam<u16>(ram.data(), probe.pc, 0xffff);
        if (probe.flags & Variant) f355::cpu::storeRam(ram.data(), probe.pc, probe.op);
        const auto result = t.run(1, !(probe.flags & Floating));
        if (probe.flags & Changed) expect(result, "changed_opcode");
        else if (std::strcmp(result, "ok") || !host::native || host::stale || host::declined) {
            std::fprintf(stderr, "Unexpected %s at %08x\n", result, probe.pc);
            throw std::runtime_error("Guard failed or no retirement");
        }
        finish();
    }
    // Deliver a fault as the executor does. Model a handler clearing FD,
    // return through a real RTE and its delay slot, then retry on the same pipeline.
    for (Word pc : {fpLoad, delayedReturn}) {
        Trial t(pc);
        t.cpu.sr.FD = 1;
        expect(t.run(1, false), pc == fpLoad ? "fd" : "slot-fd");
        if (host::native || host::slots) throw std::runtime_error("Fault retired");
        finish();
        Do_Exception(pc, pc == fpLoad ? Sh4Ex_FpuDisabled : Sh4Ex_SlotFpuDisabled);
        t.clock.addCycles(5);
        if (t.cpu.pc != rte || t.cpu.spc != pc || !t.cpu.sr.RB)
            throw std::runtime_error("Wrong exception vector or bank");
        t.cpu.ssr &= ~0x8000u;
        expect(t.run(1, false), "ok");
        if (t.cpu.pc != pc || t.cpu.sr.FD || t.cpu.sr.RB || host::slots != 1)
            throw std::runtime_error("RTE failed to restore interrupted context");
        finish();
        expect(t.run(1, false), "ok");
        if (host::native != (pc == fpLoad ? 1 : 2)) throw std::runtime_error("Resume failed");
        finish();
    }
    for (bool links : {true, false}) {
        host::graphLinks = links;
        Trial t(0x8c0f188c);
        expect(t.run(7, true, 3), "instruction_limit");
        finish();
        expect(t.run(4, true), "ok");
        finish();
    }
    Trial slot(delayedReturn);
    f355::cpu::storeRam<u16>(ram.data(), delayedReturn+2, 0x0009);
    expect(slot.run(1, true), "delay_slot_declined");
    finish();
    Trial call(0x0c021a32);
    expect(call.run(1, true), "unadmitted_call_target");
    finish();
    // Reject a pair spanning the last RAM word without a partial write.
    // A queue pair at offset 60 instead aliases the adjacent XF word.
    for (Word address : {0x0cfffffcu, 0xe000003cu}) {
        Trial store(fpStore);
        store.cpu.fpscr.SZ = 1;
        store.cpu.r[9] = address;
        const bool queue = address == 0xe000003cu;
        expect(store.run(1, false), queue ? "ok" : "operation_declined");
        if (host::writes != (queue ? 2 : 0) || host::controlWrites != host::writes)
            throw std::runtime_error("Unexpected transfer accounting");
        finish();
    }
    p_sh4rcb = nullptr;
}

namespace f355fast { extern bool enabled; }

void checkFastDispatch(const char* image) {
    using namespace f355fast;
    Input input("fast.bin", image);
    WatchedRam ram(input.ram, false);
    mem_b.setRegion(ram.data(), ram.size());
    enabled = true;
    auto probe = [&](u32 pc, u32 budget, u64 remaining, int cycles, int memory, int variant) {
        Sh4Context c{};
        load(c, input.cpu);
        c.pc = pc;
        c.cycle_counter = cycles;
        if (variant == 1) ram.data()[pc & 0xffffff] ^= 1;
        if (variant == 2) c.r[15] = 0;
        if (variant == 3) f355::cpu::storeRam<u32>(ram.data(), c.r[10]+48, 0);
        if (variant == 4) ram.data()[0xf66e0] ^= 1;
        Sh4Cycles clock;
        clock.init(&c);
        clock.aotPipeline({CO, memory});
        host::native = host::slots = traces = traceInstructions = codeChecks = rejected = 0;
        const u32 steps = execute(c, clock, budget, remaining);
        if (steps > budget || steps + host::slots > remaining)
            throw std::runtime_error("Dispatch exceeded budget");
        Words words{};
        save(c, words);
        const auto pipeline = clock.aotPipeline();
        std::printf("FAST %08x %u %d %d %d %llu %llu %llu %llu %llu", pc, steps,
                    c.cycle_counter, int(pipeline.unit), pipeline.memoryOps, host::slots,
                    traces, traceInstructions, codeChecks, rejected);
        for (Word w : words) std::printf(" %08x", w);
        ram.reportAndRestore();
        std::puts("");
    };
    const u32 entries[] = {
#include "helpers.inc"
    };
    for (u32 pc : entries) {
        probe(pc, 32, 32, 1024, 0, 0);
        probe(pc | 0x80000000, 32, 32, 1024, 3, 1);
        probe(pc | 0xa0000000, 32, 32, 1, -1, 0);
    }
    for (u32 budget : {13, 14, 16, 17, 2048})
        for (int memory : {-1024, 0, 3, 0x7fffffd0})
            for (u32 remaining : {18, 19, 2048})
                for (int variant : {0, 1, 2, 3, 4})
                    probe(0x0c0f1884, budget, remaining, 8192, memory, variant);
    enabled = false;
    mem_b.setRegion(nullptr, 0);
}
