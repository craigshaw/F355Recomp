// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_types.h"
#include "f355_fast.h"
#ifndef F355_MACHINE
#include "f355_cpu_state.h"
#include "hw/sh4/modules/mmu.h"
#include "hw/sh4/sh4_cycles.h"
#include "hw/sh4/sh4_mem.h"
#endif
#include <array>
#include <initializer_list>
#include <cstring>
#include <algorithm>
#include <limits>

namespace f355static::detail { extern u64 native,slots; }
namespace f355fast {
#ifndef F355_MACHINE
using f355aot::State; using f355aot::Result;
using f355aot::sext; using f355aot::signed32;
#endif
extern u64 rejected,codeChecks;
extern int lastPipelineMemory;
void accountTrace(u32 instructions,u32 slots);
extern u64 instructions,traces,traceInstructions;
#ifndef F355_MACHINE
// A completed delayed region always contains one retired slot. Keep this
// fixed accounting at its caller; the outer-step budget still excludes the slot.
#ifdef _MSC_VER
__forceinline
#else
inline __attribute__((always_inline))
#endif
void accountDelayedRegion(u32 count) {
    ++traces;traceInstructions+=count;
    ++f355static::detail::native;++f355static::detail::slots;++instructions;
}

// No devices, exceptions, scheduler calls or asynchronous guest RAM writers
// are admitted within these blocks. Writes touching this block leave before
// their effects; the guarded path performs the write and detects changed code.
struct Memory {
    u32 first,last;
    bool allowed(u32 address,u32 size) const {
        const u32 region=address>>29,physical=address&0x1fffffffu;
        return (region==0 || region==4 || region==5) && !(address&(size-1))
            && physical>=0x0c000000u && physical<=0x0d000000u-size
            && (physical+size<=first || physical>=last);
    }
    u32 read(u32 address,u32 size) const {
        u32 value=0;memcpy(&value,&mem_b[address&0xffffffu],size);return value;
    }
    void write(u32 address,u32 value,u32 size) { memcpy(&mem_b[address&0xffffffu],&value,size); }
};

// Constructed once using the pinned timing implementation, not a duplicated
// cycle model. Include negative memory counts: the retained interpreter's
// signed counter wraps during this multi-billion-instruction boot. Negative
// counts charge every access until crossing the first-three-access threshold.
// Entries include every prefix for precise side exits before device accesses.
template<size_t N> struct CyclePlan {
    struct Prefix { int cycles; sh4_eu unit; int memoryOps; };
    std::array<std::array<std::array<Prefix,N+1>,N+4>,6> states{};
    explicit CyclePlan(const u16 (&ops)[N]) {
        for(int unit=0;unit<6;++unit) for(int memory=-int(N);memory<4;++memory) {
            Sh4Cycles probe;probe.aotPipeline({sh4_eu(unit),memory});
            auto& row=states[unit][memory+N];row[0]={0,sh4_eu(unit),0};
            int charge=0;
            for(size_t n=0;n<N;++n) {
                charge+=probe.countCycles(ops[n]);const auto state=probe.aotPipeline();
                row[n+1]={charge,state.unit,state.memoryOps-memory};
            }
        }
    }
    const auto& row(const Sh4Cycles::AotPipeline& state) const {
        // Keep the two pipeline fields scalar. Passing this aggregate by value
        // makes MSVC pack separate 32-bit stores into a dependent 64-bit load
        // at every region entry. Value bounds also avoid clamp's reference
        // selection through stack temporaries in these sampled hot paths.
        const int memory=state.memoryOps < -int(N) ? -int(N) : state.memoryOps > 3 ? 3 : state.memoryOps;
        return states[state.unit][memory+N];
    }
    void validate(const u16 (&ops)[N]) const {
        for(int unit=0;unit<6;++unit) for(int memory:{std::numeric_limits<int>::min(),-1000,-int(N)-1,-int(N),-4,-1,0,1,2,3,4,1000,std::numeric_limits<int>::max()-int(N)}) {
            Sh4Cycles probe;probe.aotPipeline({sh4_eu(unit),memory});
            const auto& predicted=row(probe.aotPipeline());int charge=0;
            for(size_t n=0;n<N;++n) {
                charge+=probe.countCycles(ops[n]);auto actual=probe.aotPipeline();
                if(predicted[n+1].cycles!=charge || predicted[n+1].unit!=actual.unit || memory+predicted[n+1].memoryOps!=actual.memoryOps)
                    throw f355::Error("Native block timing table mismatch");
            }
        }
    }
};

template<size_t N> struct Block {
    Sh4Context& ctx;Sh4Cycles& cycles;u32 pc;
    Sh4Cycles::AotPipeline initial;
    const std::array<typename CyclePlan<N>::Prefix,N+1>& timing;
    Block(Sh4Context& c,Sh4Cycles& t,const CyclePlan<N>& plan):ctx(c),cycles(t),pc(c.pc),initial(t.aotPipeline()),timing(plan.row(initial)) {}
    bool ready(u32 budget,u64 remaining,const u16 (&ops)[N]) const {
        // Conservative boundary: let the guarded path handle short budgets or
        // the instruction crossing a scheduler deadline. No deadline is skipped.
        if(budget<N || remaining<N || ctx.cycle_counter<=timing[N].cycles*cycles.aotRatio()) return false;
        ++codeChecks;
        return memcmp(&mem_b[pc&0xffffffu],ops,sizeof(ops))==0;
    }
    u32 commit(size_t n) {
        const auto& transition=timing[n];
        cycles.aotPipeline({transition.unit,initial.memoryOps+transition.memoryOps});
        cycles.addCycles(transition.cycles*cycles.aotRatio());
        ctx.pc=pc+u32(n*2);return u32(n);
    }
    u32 sideExit(size_t n) { ++rejected;return commit(n); }
};
#endif
}
