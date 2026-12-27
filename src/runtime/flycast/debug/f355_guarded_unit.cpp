// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#endif
#include "f355_device.h"
#include "f355_static_impl.h"
#include "f355_fast.h"
#include "f355_fast_impl.h"
#include "f355_machine.h"
#include "f355_arrays.h"
#include "../../cpu/engine.h"

#ifndef F355_MACHINE
namespace f355 { using CpuFault = SH4ThrownException; }
#endif

namespace f355fast {
extern bool enabled;
extern u64 blocks;
}
namespace f355static { void accountNativeSlot(bool rte); }
namespace f355::cpu::guarded {
namespace host = f355static::detail;
const Counters counts{
    host::native, host::limit, host::stale, host::declined, host::budgets, host::deadlines,
    host::reads, host::writes, host::controlReads, host::controlWrites, host::dispatches, host::directLinks
};


// Translate only the external effects of the common machine. The native
// engine executes, charges and dispatches the instruction and its delay slot.
struct Session final : Services {
    f355::Registers& c;
    fast::Context state;

    static void flush(void* owner, u32 address, region::Pipeline&) {
        auto& session = *static_cast<Session*>(owner);
        f355::device::flushQueue(address, session.c);
    }
    Session(f355::Registers& cpu, region::Pipeline& pipeline, int ratio)
        : c(cpu),
          state{{c.r, c.pc, c.pr, c.sr.T, c.cycle_counter, pipeline, f355::device::ram()},
                {{c.mac.l, c.mac.h}, c.r_bank, c.gbr, c.ssr, c.spc, c.sgr, c.dbr, c.vbr,
                 c.sr.status, c.fpul, c.fpscr.full, c.old_fpscr.full, c.fr, c.xf},
                {f355::onChip::bytes, CCN_CCR.ORA != 0, CCN_CCR.OIX != 0, bus::read, bus::write},
                reinterpret_cast<u8*>(&c.sq_buffer), CCN_QACR0.Area, ratio,
                timing::issue, this, flush} {}

    void fetched(u32 pc, u16 op, bool slot) override {
        if (f355fast::auditExecution) f355trace::fetch(c, pc, op, slot);
    }
    bool eligible() override {
        state.io.enabled = CCN_CCR.ORA != 0;
        state.io.oix = CCN_CCR.OIX != 0;
        state.area = CCN_QACR0.Area;
        return host::context();
    }
    void record(u32 site, bool call) override {
#ifndef F355_MACHINE
        if (call) debugger::subroutineCall();
        else debugger::subroutineReturn();
#endif
        if (f355fast::auditExecution) ++(call ? host::callSites : host::returnSites)[site];
    }
    void statusChanged() override { if (UpdateSR()) UpdateINTC(); }
    void fpChanged() override { f355::device::updateFp(c); }
    void bios() override {
        reios_trap(&c, 0x085b);
        ++host::biosServices;
    }
    void trap(u32 offset) override {
#ifndef F355_MACHINE
        debugger::debugTrap(Sh4Ex_Trap);
#endif
        CCN_TRA = offset;
        Do_Exception(c.pc, Sh4Ex_Trap);
    }
    void loadTlb() override {
#ifdef F355_NATIVE_DEVICES
        f355::arrays::loadEntry();
#else
        auto& entry = UTLB[CCN_MMUCR.URC];
        entry.Data = CCN_PTEL;
        entry.Address = CCN_PTEH;
        entry.Assistance = CCN_PTEA;
        UTLB_Sync(CCN_MMUCR.URC);
#endif
    }
    void slot(bool rte) override {
        ++host::slots;
        f355static::accountNativeSlot(rte);
    }
    void batch(const fast::Totals& t, u32 steps) override {
        using namespace f355fast;
        lastPipelineMemory = t.lastMemory;
        codeChecks += t.checks;
        rejected += t.rejected;
        traces += t.traces;
        traceInstructions += t.traced;
        instructions += steps + t.slots;
        host::slots += t.slots;
        blocks += steps != 0;
    }
    void fault(u32 site, bool slot, bool rte) override {
        if (rte) throw f355::Error("SH-4 exception in F355 RTE delay slot");
        throw f355::CpuFault(slot ? site-2 : site, slot ? Sh4Ex_SlotFpuDisabled : Sh4Ex_FpuDisabled);
    }
    void stop(const char* reason, u32 pc, u16 opcode, bool fetched) override {
        host::halt(c, reason, pc, opcode, fetched);
    }
};
} // namespace f355::cpu::guarded

namespace f355static::detail {
namespace graph = f355::cpu::guarded;
const char* identity = graph::identity;
bool contains(u32 pc) { return graph::contains(pc); }
bool admittedCall(u32 pc, u32 target) { return graph::admittedCall(pc, target); }

u32 dispatchCore(f355::Registers& ctx, f355::cpu::region::Pipeline& pipeline, int ratio,
                 u32 budget, bool direct, u32& done) {
    graph::Session session(ctx, pipeline, ratio);
    graph::Device device{session.state, session, direct, f355fast::enabled};
    return device.run(budget, graphLinks, done);
}

u32 dispatchNative(f355::Registers& ctx, u32 budget, bool direct) {
    u32 done = 0;
    return dispatchCore(ctx, f355::machine.pipeline, 1, budget, direct, done);
}
} // namespace f355static::detail
