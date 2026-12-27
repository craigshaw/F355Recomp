// SPDX-License-Identifier: GPL-2.0-or-later
// Shared native-region execution contract. Generated regions compile separately.
#pragma once
#ifdef F355_MACHINE
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#include "../../machine/clock.h"
#include "../../machine/memory.h"
#endif
#include "f355_static.h"
#include "../../cpu/ram.h"
#include "../../cpu/store_queues.h"
#include "f355_control_registers.h"
#include "f355_device_bus.h"
#include "f355_onchip.h"
#include "f355_fast.h"
#ifndef F355_MACHINE
#include "f355_cpu_state.h"
#include "hw/sh4/modules/mmu.h"
#include "f355_fp.h"
#endif
#include "f355_trace.h"
#ifndef F355_MACHINE
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_cycles.h"
#include "hw/sh4/sh4_core.h"
#include "hw/sh4/sh4_interrupts.h"
#include "hw/sh4/sh4_mmr.h"
#include "debug/gdb_server.h"
#endif
#include "f355_boot.h"
#include <nowide/cstdlib.hpp>
#include <nowide/cstdio.hpp>
#include <cstring>
#include <string>
#include <array>
#include <map>


namespace f355static::detail {
namespace sq = f355::cpu::storeQueue;
#ifndef F355_MACHINE
using f355aot::State; using f355aot::Result; using f355aot::Control;
using f355aot::sext; using f355aot::signed32;
#endif
extern bool strict,activeSlot,graphLinks;
extern u64 limit,native,stale,declined,budgets,deadlines,reads,writes,controlReads,controlWrites,biosServices,dispatches,directLinks;
extern std::map<u32,u64> callSites,returnSites;
[[noreturn]] void halt(f355::Registers&,const char*,u32,u32,bool);
bool canonical(u32); bool context(); bool admittedCall(u32,u32);
extern const char* identity;
extern int mode;
#ifdef F355_NATIVE_CPU
bool contains(u32);
u32 dispatchNative(f355::Registers& ctx, u32 budget, bool direct);
#else
struct Execution;
// Optional compiled byte variants are consulted only after an existing fetch
// guard fails. Ordinary execution pays no additional lookup or context copy.
using VariantStep=bool(*)(Execution&,u16,bool);
inline VariantStep variantStep=nullptr;
template<bool Direct> struct Memory {
    bool controlWritten=false;
    // Standalone host mode accepts hardware but handles ordinary RAM
    // itself. The research host keeps using its original memory map.
    static bool directRam(u32 address) {
#ifdef F355_STANDALONE
        return f355::cpu::inMainRam(address);
#else
        return Direct;
#endif
    }
    static bool control(u32 address,u32 size) {
        // Direct-RAM mode rejects every hardware access.
        if (Direct || (address&(size-1))) return false;
        // Control counters include queues and on-chip RAM even when the
        // standalone runtime handles the access directly.
        if (sq::contains(address)) return size==4;
        if (address>=0xf0000000u && address<0xf8000000u) return size==4;
        if (f355::control::contains(address)) return true;
        const u32 physical=address&0x1fffffffu, region=address>>29;
        if ((region==0 || region==4 || region==5) && (physical<0x01000000u
            || (physical>=0x04000000u && physical<0x06000000u)
            || (physical>=0x10000000u && physical<0x14000000u))) return true;
        if (f355::onChip::contains(address) && CCN_CCR.ORA) return true;
        return false;
    }
    bool allowed(u32 address,u32 size) const {
        if (size!=1 && size!=2 && size!=4) return false;
        return f355::cpu::ramAccess(address,size) || control(address,size);
    }
    bool allowedTransfer(u32 address,u32 size) const {
        if (size!=4 && size!=8) return false;
        if (f355::cpu::inMainRam(address)) return f355::cpu::ramAccess(address,size);
        // The mapped queue masks the starting address once for a wide access.
        // Offset 60 reaches the following XF word, not queue offset zero.
        if constexpr(!Direct)
            if (sq::contains(address)) return !(address&3u);
        return allowed(address,4) && (size==4 || allowed(address+4u,4));
    }
    u64 readTransfer(u32 address,u32 size) const {
        if (size==4) return read(address,4);
        reads+=2;
        if (directRam(address)) return f355::cpu::loadRam<u64>(&mem_b[0],address);
        if (control(address,4)) controlReads+=2;
#ifdef F355_STANDALONE
        if (sq::contains(address)) return sq::load<u64>(Sh4cntx,address);
        return f355::bus::read(address,8);
#else
        return ReadMem64(address);
#endif
    }
    void writeTransfer(u32 address,u64 value,u32 size) {
        if (size==4) { write(address,u32(value),4);return; }
        writes+=2;
        if (directRam(address)) return f355::cpu::storeRam(&mem_b[0],address,value);
#ifdef F355_STANDALONE
        // Filling a queue cannot switch the memory mode. Keep the two
        // word counts without asking the executor to recheck its bindings.
        if (sq::contains(address)) { controlWrites+=2; return sq::store(Sh4cntx,address,value); }
#endif
        if (control(address,4)) { controlWritten=true;controlWrites+=2; }
#ifdef F355_STANDALONE
        f355::bus::write(address,value,8);
#else
        WriteMem64(address,value);
#endif
    }
    u32 read(u32 address,u32 size) const {
        ++reads;
        if (directRam(address)) {
            if (size==1) return f355::cpu::loadRam<u8>(&mem_b[0],address);
            if (size==2) return f355::cpu::loadRam<u16>(&mem_b[0],address);
            return f355::cpu::loadRam<u32>(&mem_b[0],address);
        }
        if (control(address,size)) ++controlReads;
#ifdef F355_STANDALONE
        if (sq::contains(address)) return sq::load<u32>(Sh4cntx,address);
        return u32(f355::bus::read(address,size));
#else
        if (size==1) return ReadMem8(address);
        if (size==2) return ReadMem16(address);
        return ReadMem32(address);
#endif
    }
    void write(u32 address,u32 value,u32 size) {
        ++writes;
        if (directRam(address)) {
            if (size==1) return f355::cpu::storeRam(&mem_b[0],address,u8(value));
            if (size==2) return f355::cpu::storeRam(&mem_b[0],address,u16(value));
            return f355::cpu::storeRam(&mem_b[0],address,value);
        }
#ifdef F355_STANDALONE
        if (sq::contains(address)) { ++controlWrites; return sq::store(Sh4cntx,address,value); }
#endif
        if (control(address,size)) { controlWritten=true; ++controlWrites; }
#ifdef F355_STANDALONE
        f355::bus::write(address,value,size);
#else
        if (size==1) WriteMem8(address,static_cast<u8>(value));
        else if (size==2) WriteMem16(address,static_cast<u16>(value));
        else WriteMem32(address,value);
#endif
    }
};
// Keep the generated operation visible at its call site. Otherwise MSVC shares
// one wrapper and invokes a function pointer for every guest instruction.
#ifdef _MSC_VER
#define F355_STATIC_INLINE __forceinline
#else
#define F355_STATIC_INLINE inline __attribute__((always_inline))
#endif
// Standalone and comparison builds supply different implementations.
// Generated units have no interpreter object or virtual dispatch.
u16 fetchOpcode(Sh4Context& ctx);
void runSlot(Sh4Context& ctx, Sh4Cycles& cycles, bool rte);
void researchFallback(u16 opcode);
struct Execution {
    Sh4Context& ctx; Sh4Cycles& cycles;
    u32 budget, done=0;
    u32 fast() {
        if(!strict || done>=budget) return 0;
        const u32 n=f355fast::execute(ctx,cycles,budget-done,native<limit?limit-native:0);
        native+=n;done+=n;return n;
    }
    bool ready() {
        if (done>=budget) { ++budgets; return false; }
        if (done && ctx.cycle_counter<=0) { ++deadlines; return false; }
        return true;
    }
    bool fetch(u16 expected,u16& actual) {
        if (!ready()) return false;
        if (strict && native>=limit) halt(ctx,"instruction_limit",ctx.pc,expected,false);
        actual=fetchOpcode(ctx);
        if (actual==expected) return true;
        if (variantStep && variantStep(*this,actual,mode==2)) return false;
        ++stale;
        if (strict) halt(ctx,"changed_opcode",ctx.pc-2,actual,true);
        researchFallback(actual); ++done; return false;
    }
    template<bool Direct,typename Function> F355_STATIC_INLINE bool step(u16 opcode,Function function) {
        u16 actual;
        if (!fetch(opcode,actual)) return false;
        return apply<Direct>(opcode,function);
    }
    template<bool Direct,typename Function> F355_STATIC_INLINE bool apply(u16 opcode,Function function) {
        State state(ctx); Memory<Direct> memory;
        if (function(state,memory,false)!=Result::Applied) {
            ++declined;
            if (strict) halt(ctx,"operation_declined",ctx.pc-2,opcode,true);
            researchFallback(opcode); ++done; return false;
        }
        ++native; cycles.executeCycles(opcode); ++done;
        // A device write may have enabled MMU/cache handlers. Return to the
        // eligibility gate before fetching another guest instruction.
        return !memory.controlWritten || context();
    }
    template<typename Function> F355_STATIC_INLINE bool branch(u16 opcode,Function function) {
        u16 actual;
        if (!fetch(opcode,actual)) return false;
        const Control flow=function(State(ctx));
        const u32 site=ctx.pc-2;
        if (strict && flow.call && !admittedCall(site&0x1fffffffu,flow.target))
            halt(ctx,"unadmitted_call_target",site,opcode,true);
        const u32 returnAddress=ctx.pc+2;
        // The executor owns exception-PC adjustment and slot cycle charging.
        if (flow.taken && flow.delay) {
            struct Scope { Scope(){activeSlot=true;} ~Scope(){activeSlot=false;} } scope;
            runSlot(ctx,cycles,false);
        }
        if (flow.taken) ctx.pc=flow.target;
        if (flow.call) { ctx.pr=returnAddress; debugger::subroutineCall(); ++callSites[site]; }
        if (flow.ret) { debugger::subroutineReturn(); ++returnSites[site]; }
        ++native; cycles.executeCycles(opcode); ++done;
        return context(); // A declined delay slot may have changed MMU/cache state.
    }
    bool rte() {
        u16 actual;
        if (!fetch(0x002b,actual)) return false;
        const u32 site=ctx.pc-2, target=ctx.spc;
        {
            struct Scope { Scope(){activeSlot=true;} ~Scope(){activeSlot=false;} } scope;
            // Fetch the slot using old SR, execute it with SSR installed, then
            // update banks/interrupts after committing the latched SPC target.
            runSlot(ctx,cycles,true);
        }
        ctx.pc=target;
        if (UpdateSR()) UpdateINTC();
        debugger::subroutineReturn(); ++returnSites[site];
        ++native; cycles.executeCycles(0x002b); ++done;
        return context();
    }
};
#undef F355_STATIC_INLINE
bool contains(u32);
u16 graphUnit(u32);
u32 generatedDispatch(Execution&,bool direct);
bool generatedSlot(Sh4Context&,u16,bool direct);
#endif
}
