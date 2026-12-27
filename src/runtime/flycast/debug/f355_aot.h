// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_cpu_state.h"
#include "hw/sh4/sh4_interpreter.h"
#include "hw/sh4/modules/mmu.h"
#include <cstddef>
#include <cstdint>
class Sh4Interpreter;
class Sh4Cycles;

namespace f355aot {
using ControlFunction = Control(*)(const State&);
struct BlockExecution;
using BlockFunction = void(*)(BlockExecution&);
struct Entry { u32 physical; u16 opcode; Function function; BlockFunction block = nullptr; u16 slot = 0; ControlFunction control = nullptr; bool external = false; };
extern const Entry entries[];
#ifdef _MSC_VER
#define F355_AOT_INLINE __forceinline
#else
#define F355_AOT_INLINE inline __attribute__((always_inline))
#endif
// Blocks contain linear instructions and an optional final control transfer.
// Each fetch remains guarded, including after an earlier store modifies code.
struct BlockExecution {
    Sh4Context& ctx;
    Sh4Interpreter& host;
    Sh4Cycles& cycles;
    u32 budget, slot, done = 0;
    bool shadow;
    bool yielded = false;
    u64* entryCounts;
    u64 pendingApplied = 0, pendingOnchip = 0, pendingExternal = 0;
    bool units = false;
    u64 pendingLinks = 0;
    ~BlockExecution() { flush(); }
    void flush();
    bool stop(bool deadline);
    bool fallback(u16 opcode, bool stale);
    bool reference(size_t index, u16 opcode);
    void commitBranch(size_t index,const Control& flow,u16 opcode);
    F355_AOT_INLINE bool canLink() {
        if (!units || yielded) return false;
        if (done>=budget) return stop(false);
        if (ctx.cycle_counter<=0) return stop(true);
        const u32 region=ctx.pc>>29;
        // A delay slot may have changed MMU state. The generated destination
        // switch checks the full physical PC; its next fetch still checks code.
        return !mmu_enabled() && (region==0 || region==4 || region==5);
    }
    F355_AOT_INLINE void linked() { ++pendingLinks; }
    template<ControlFunction op> F355_AOT_INLINE void branch(size_t index,u16 opcode) {
        if (done>=budget) { stop(false); return; }
        if (done && ctx.cycle_counter<=0) { stop(true); return; }
        if ((ctx.pc&0x1fffffffu)!=entries[index].physical) throw FlycastException("AOT branch PC drift");
        const u16 actual=host.AotFetch();
        if (actual!=opcode) { fallback(actual,true); return; }
        flush();
        if (shadow) reference(index,opcode);
        else commitBranch(index,op(State(ctx)),opcode);
    }
    template<Function op,bool external=false,bool floating=false> F355_AOT_INLINE bool step(size_t index, u16 opcode) {
        if (done>=budget) return stop(false);
        if (done && ctx.cycle_counter<=0) return stop(true);
        if ((ctx.pc&0x1fffffffu)!=entries[index].physical) throw FlycastException("AOT block PC drift");
        const u16 actual=host.AotFetch();
        if (actual!=opcode) return fallback(actual,true);
        // This path bypasses ExecuteOpcode, so retain its FD check before any
        // native/shadow operation. The original path delivers the exception.
        if constexpr(floating) { if (ctx.sr.FD) return fallback(actual,false); }
        if (shadow) return reference(index, opcode);
        State state(ctx);
        Memory memory{false};
        if (op(state,memory,false)!=Result::Applied) return fallback(opcode,false);
        ++entryCounts[index]; ++pendingApplied;
        if constexpr(external) ++pendingExternal;
        pendingOnchip+=(memory.checkedAddress&0xfc000000u)==0x7c000000u;
        cycles.executeCycles(opcode);
        ++done;
        return true;
    }
};
#undef F355_AOT_INLINE
extern const size_t entryCount;
extern const char* identity;
bool execute(Sh4Context& ctx, u16 opcode, bool delaySlot);
void beforeDelay(const Sh4Context& ctx);
void afterDelay(const Sh4Context& ctx);
u32 executeBlock(Sh4Interpreter& host, Sh4Context& ctx, Sh4Cycles& cycles, u32 budget);
void finish();
}
