// SPDX-License-Identifier: GPL-2.0-or-later
// Fixed F355 executor. Hardware state and exception conventions
// follow the pinned Flycast hw/sh4/interpr/sh4_interpreter.cpp.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#endif
#include "f355_device.h"
#include "f355_executor.h"
#if defined(F355_NATIVE_CPU) && !defined(F355_NATIVE_DEVICES)
#include "emulator.h"
#endif
#include "../../cpu/executor.h"
#ifdef F355_NATIVE_CPU
#include "f355_machine.h"
#include <atomic>
#endif
#include "../../cpu/ram.h"
#include "../../boot/boot.h"
#include "f355_static.h"
#include "f355_trace.h"
#include "f355_arrays.h"
#ifdef F355_NATIVE_DEVICES
#include "f355_firmware.h"
#else
#ifndef F355_MACHINE
#include "hw/flashrom/nvmem.h"
#endif
#endif
#ifndef F355_MACHINE
#include "hw/mem/addrspace.h"
#include "hw/sh4/sh4_core.h"
#include "hw/sh4/sh4_cycles.h"
#include "hw/sh4/sh4_interrupts.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/modules/mmu.h"
#endif
#include "f355_boot.h"
#ifndef F355_MACHINE
#include "debug/gdb_server.h"
#endif
#include <cstdio>
#include <cstring>

#ifndef F355_MACHINE
namespace f355 { using CpuFault = SH4ThrownException; }
#endif

namespace {
struct {
    u64 starts, resets, slices, faults, slots, rte;
} stats{};

#ifndef F355_NATIVE_DEVICES
u16 fetch(f355::Registers& ctx, bool slot) {
    const u32 pc = ctx.pc;
    if (!mmu_enabled() && (pc & 1))
        throw f355::CpuFault(pc, Sh4Ex_AddressErrorRead);
    ctx.pc += 2;
    u16 opcode;
    if (!f355::cpu::readOpcode(f355::device::ram(), pc, opcode))
        opcode = IReadMem16(pc);
    f355trace::fetch(ctx, pc, opcode, slot);
    return opcode;
}

#endif

// Reset precedes the compiled dispatch gate. Read the live BIOS word only
// on the flat path, without putting a reset check in every game fetch.
u16 fetchReset(f355::Registers& ctx) {
#ifdef F355_NATIVE_DEVICES
    if (f355::device::translated()) throw f355::Error("Translated F355 reset");
#else
    if (mmu_enabled() || CCN_MMUCR.AT || IReadMem16 != addrspace::read16)
        return fetch(ctx, false);
#endif
    const u32 pc = ctx.pc;
    ctx.pc += 2;
#ifdef F355_NATIVE_DEVICES
    const u16 opcode = f355::firmware::image.resetWord();
#else
    const u16 opcode = f355::boot::resetOpcode(nvmem::getBiosData(), BIOS_SIZE);
#endif
    f355trace::fetch(ctx, pc, opcode, false);
    return opcode;
}

class Executor {
    f355::Registers* ctx = nullptr;
#ifndef F355_NATIVE_CPU
    Sh4Cycles cycles{1};
#endif
    bool bootPending = false;
public:
    void Init() {
        ctx = &f355::device::registers();
        std::memset(ctx, 0, sizeof(*ctx));
#ifndef F355_NATIVE_CPU
        cycles.init(ctx);
#endif
        f355::arrays::init(ctx);
        stats = {};
    }
    void Reset(bool hard) {
        if (running()) throw f355::Error("Cannot reset a running F355 CPU");
#ifdef F355_NATIVE_CPU
        f355::machine.reset(hard, SH4_TIMESLICE);
        UpdateSR();
#else
        if (hard) {
            const auto next = ctx->sh4_sched_next;
            std::memset(ctx, 0, sizeof(*ctx));
            ctx->sh4_sched_next = next;
        }
        ctx->pc = f355::cpu::resetVector;
        std::memset(ctx->r, 0, sizeof(ctx->r));
        std::memset(ctx->r_bank, 0, sizeof(ctx->r_bank));
        ctx->gbr = ctx->ssr = ctx->spc = ctx->sgr = ctx->dbr = ctx->vbr = 0;
        ctx->mac.full = ctx->pr = ctx->fpul = 0;
        ctx->sr.setFull(0x700000f0);
        ctx->old_sr.status = ctx->sr.status;
        UpdateSR();
        ctx->fpscr.full = 0x00040001;
        ctx->old_fpscr = ctx->fpscr;
        cycles.reset();
        ctx->cycle_counter = SH4_TIMESLICE;
#endif
        f355::arrays::reset(hard);
        bootPending = true;
    }
#ifdef F355_NATIVE_CPU
    std::atomic<bool> active{false};
    void Start() { active.store(true); }
    void Stop() { active.store(false); }
    bool running() const { return active.load(); }
#else
    void Start() { ctx->CpuRunning = true; }
    void Stop() { ctx->CpuRunning = false; }
    bool running() const { return ctx->CpuRunning; }
#endif

    void Run() {
        f355::device::restoreRounding();
        ++stats.starts;
        try {
            f355::cpu::run<f355::CpuFault>(*this, SH4_TIMESLICE);
#ifdef F355_MACHINE
        } catch (const f355::Stop&) {
#else
        } catch (const debugger::Stop&) {
#endif
            Stop();
        } catch (...) {
            Stop();
            throw;
        }
    }

    int remaining() const { return ctx->cycle_counter; }
    u32 dispatch(u32 budget) {
        if (bootPending) {
            // The reset vector contains a host trap, never a game instruction.
            if (ctx->pc != f355::cpu::resetVector || fetchReset(*ctx) != f355::boot::trap)
                throw f355::Error("Invalid F355 reset vector");
            reios_trap(ctx, f355::boot::trap);
            if (ctx->pc != f355::boot::entry)
                throw f355::Error("Invalid F355 bootstrap handoff");
#ifdef F355_NATIVE_CPU
            const auto cost = f355::cpu::timing::issue({f355::cpu::timing::CO, 0}, f355::boot::trap);
            f355::machine.pipeline = cost.next;
            ctx->cycle_counter -= cost.cycles;
#else
            cycles.executeCycles(f355::boot::trap);
#endif
            bootPending = false;
            ++stats.resets;
            return 1;
        }
#ifdef F355_NATIVE_CPU
        return f355static::executeBlock(*ctx, budget);
#else
        return f355static::executeBlock(*ctx, cycles, budget);
#endif
    }
    void advance(int slice) {
        ctx->cycle_counter += slice;
        ctx->sh4_sched_next -= slice;
        if (ctx->sh4_sched_next < 0) sh4_sched_tick(slice);
        if (ctx->interrupt_pend) UpdateINTC();
        ++stats.slices;
    }
    void exception(const f355::CpuFault& error) {
        Do_Exception(error.epc, error.expEvn);
        ctx->cycle_counter -= 5;
        ++stats.faults;
    }
};

#ifdef F355_NATIVE_CPU
Executor engine;
#endif
#ifndef F355_NATIVE_DEVICES
// Only comparison builds expose the host's virtual executor.
class HostExecutor final : public Sh4Executor {
#ifndef F355_NATIVE_CPU
    Executor engine;
#endif
public:
    void Init() override { engine.Init(); }
    void Reset(bool hard) override { engine.Reset(hard); }
    void Start() override { engine.Start(); }
    void Stop() override { engine.Stop(); }
    bool IsCpuRunning() override { return engine.running(); }
    void Run() override { engine.Run(); }
    void Term() override { engine.Stop(); }
    void ResetCache() override {}
    void Step() override { throw f355::Error("Cannot single-step F355"); }
};
#endif
} // namespace

void f355SchedulerReport(FILE* out);
void f355InterruptReport(FILE* out);

#ifdef F355_NATIVE_CPU
namespace f355::execution {
void init() { engine.Init(); }
void reset() { engine.Reset(true); }
void start() { engine.Start(); }
void run() { engine.Run(); }
void stop() { engine.Stop(); }
}
#ifndef F355_NATIVE_DEVICES
Sh4Executor* Emulator::getSh4Executor() {
    static HostExecutor adapter;
    return &adapter;
}
#endif
#else
Sh4Executor* Get_Sh4Interpreter() { return new HostExecutor(); }
#endif

namespace f355static {
#ifndef F355_NATIVE_CPU
namespace detail {
u16 fetchOpcode(f355::Registers& ctx) { return fetch(ctx, false); }
void researchFallback(u16) {
    throw f355::Error("Interpreter fallback unavailable in F355");
}

void runSlot(f355::Registers& ctx, Sh4Cycles& cycles, bool rte) {
    try {
        f355::cpu::delay(rte,
            [&] { return fetch(ctx, true); },
            [&] { ctx.sr.setFull(ctx.ssr); },
            [&](u16 opcode) {
                if (ctx.sr.FD && OpDesc[opcode]->IsFloatingPoint())
                    throw f355::CpuFault(ctx.pc - 2, Sh4Ex_FpuDisabled);
                if (!executeSlot(ctx, opcode, true))
                    throw f355::Error("Missing native F355 delay slot");
                cycles.executeCycles(opcode);
            });
        ++stats.slots;
        if (rte) ++stats.rte;
    } catch (f355::CpuFault& error) {
        if (rte) throw f355::Error("SH-4 exception in F355 RTE delay slot");
        AdjustDelaySlotException(error);
        throw;
    } catch (const debugger::Stop&) {
        ctx.pc -= 2;
        throw;
    }
}
} // namespace detail
#else
void accountNativeSlot(bool rte) {
    ++stats.slots;
    if (rte) ++stats.rte;
}
#endif

void executorReport(FILE* out) {
    f355SchedulerReport(out);
    f355InterruptReport(out);
    fprintf(out, ",\"executor\":{\"name\":\"f355\",\"starts\":%llu,\"boots\":%llu,"
        "\"slices\":%llu,\"exceptions\":%llu,\"delay_slots\":%llu,\"rte_slots\":%llu}",
        stats.starts, stats.resets, stats.slices, stats.faults, stats.slots, stats.rte);
}
} // namespace f355static
