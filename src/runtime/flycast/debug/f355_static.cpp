// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/registers.h"
#include "../../machine/memory.h"
#endif
#include "f355_device.h"
#include "f355_static_impl.h"
#include "f355_fast.h"
#include "../../cpu/ram.h"
#ifndef F355_STANDALONE
#include "hw/sh4/sh4_interpreter.h"
#endif
namespace f355static {
#ifdef F355_STANDALONE
#ifndef F355_NATIVE_CPU
Sh4Cycles* activeCycles = nullptr;
#endif
void executorReport(FILE* out);
#endif
namespace detail {
#ifndef F355_MACHINE
using f355aot::State;
using f355aot::Result;
using f355aot::Control;
using f355aot::sext;
using f355aot::signed32;
#endif
int mode=0;
bool initialized=false, finished=false, activeSlot=false;
bool strict=false, armed=false, halted=false;
bool graphLinks=true;
u64 dispatches=0,directLinks=0;
u32 startPc=0;
u64 limit=1000000;
const char* stopReason="none";
u32 stopPc=0, stopOpcode=0; bool afterFetch=false;
int stopCycles=0;
std::array<u32,69> stopState{};
std::map<u32,u64> callSites, returnSites;
std::string directory;
u64 native=0, slots=0, stale=0, declined=0, deadlines=0, budgets=0, calls=0, reads=0, writes=0;
u64 controlReads=0, controlWrites=0;
u64 biosServices=0;
bool admittedCall(u32 pc,u32 target);
[[noreturn]] void halt(f355::Registers& c,const char* reason,u32 pc,u32 opcode,bool fetched) {
    halted=true; stopReason=reason; stopPc=pc; stopOpcode=opcode; afterFetch=fetched; stopCycles=c.cycle_counter;
    memcpy(stopState.data(),c.r,64); memcpy(stopState.data()+16,c.r_bank,32);
    memcpy(stopState.data()+24,c.fr,64); memcpy(stopState.data()+40,c.xf,64);
    stopState[56]=c.pc; stopState[57]=c.sr.getFull(); stopState[58]=c.pr; stopState[59]=c.gbr; stopState[60]=c.vbr;
    stopState[61]=c.ssr; stopState[62]=c.spc; stopState[63]=c.sgr; stopState[64]=c.dbr; stopState[65]=c.fpul;
    stopState[66]=c.fpscr.full; stopState[67]=c.mac.h; stopState[68]=c.mac.l;
    finish(); f355trace::requestStop();
    throw f355::Error("Static native execution stopped at reported boundary");
}
bool canonical(u32 address) {
    return f355::cpu::inMainRam(address);
}
bool context() {
#ifdef F355_NATIVE_DEVICES
    return !CCN_MMUCR.AT && RAM_SIZE == f355::cpu::mainRamSize;
#elif defined(STRICT_MODE)
    return false;
#else
    // Direct RAM is valid only under the same non-cached mappings as the host
    // comparison. MMU, cache handlers and devices keep the original path.
    // Flycast can leave full-MMU emulation off even when the guest sets AT.
    // Neither form is admitted by this flat-RAM native kernel.
#ifdef F355_STANDALONE
    // Checked at dispatch and after control writes, before another fetch.
    if (IReadMem16 != addrspace::read16 || ReadMem64 != addrspace::read64
        || WriteMem64 != addrspace::write64) return false;
#endif
    return !mmu_enabled() && !CCN_MMUCR.AT && RAM_SIZE==f355::cpu::mainRamSize
        && ReadMem8==addrspace::read8 && ReadMem16==addrspace::read16 && ReadMem32==addrspace::read32
        && WriteMem8==addrspace::write8 && WriteMem16==addrspace::write16 && WriteMem32==addrspace::write32;
#endif
}

#ifndef F355_STATIC_GENERATED
const char* identity="none";
bool contains(u32) { return false; }
bool admittedCall(u32,u32) { return false; }
u32 generatedDispatch(Execution&,bool) { return 0; }
bool generatedSlot(f355::Registers&,u16,bool) { return false; }
#endif
void init() {
    if (initialized) return;
    initialized=true;
    const char* setting=nowide::getenv("F355_STATIC_MODE");
    const std::string value=setting?setting:"off";
    if (value=="off" || value.empty()) return;
    mode=value=="host"?1:value=="ram"?2:0;
    const char* output=nowide::getenv("F355_RUN_DIR"); directory=output?output:"";
    if (!mode || directory.empty() || std::string(identity)=="none")
        throw f355::Error("Static pilot requires host/ram mode, generated code and a run directory");
    f355fast::init();
    const char* policy=nowide::getenv("F355_STATIC_POLICY");
    const std::string policyValue=policy?policy:"hybrid";
    strict=policyValue=="strict";
    const char* links=nowide::getenv("F355_STATIC_DISPATCH");
    const std::string dispatchValue=links?links:"graph";
    if (dispatchValue!="graph" && dispatchValue!="instruction") throw f355::Error("Invalid static dispatch");
    graphLinks=dispatchValue=="graph";
    if (!strict && policyValue!="hybrid") throw f355::Error("Invalid static policy");
    auto number=[](const char* name,u64 fallback) {
        const char* text=nowide::getenv(name);
        if (!text || !*text) return fallback;
        char* end=nullptr; const auto value=std::strtoull(text,&end,0);
        if (*text=='-' || !end || *end) throw f355::Error("Invalid static numeric setting");
        return static_cast<u64>(value);
    };
    const u64 start=number("F355_STATIC_START",0);
    if (start>0xffffffffull) throw f355::Error("Invalid static start PC");
    startPc=static_cast<u32>(start); limit=number("F355_STATIC_LIMIT",1000000);
#ifdef F355_STANDALONE
    if (!strict || startPc!=0xac008300) throw f355::Error("Expected strict F355 bootstrap");
    if (!limit && strict) limit=~u64(0); // Interactive play has no research instruction budget.
    else
#endif
    if (!limit || limit>200000000000ull) throw f355::Error("Invalid static instruction limit");
    if (strict) {
        const char* legacy=nowide::getenv("F355_AOT_MODE");
        if (legacy && std::string(legacy)!="off") throw f355::Error("Strict pilot requires legacy AOT off");
    }
}
}
using namespace detail;
#ifdef F355_NATIVE_CPU
bool ready() { return armed && !halted; }
u32 executeBlock(f355::Registers& ctx,u32 budget) {
#elif defined(F355_STANDALONE)
u32 executeBlock(f355::Registers& ctx,Sh4Cycles& cycles,u32 budget) {
#else
// The reference host sets Instance on entry to Run and Step. Preserve
// its access hooks for research comparisons and non-strict fallback.
u16 detail::fetchOpcode(f355::Registers&) { return Sh4Interpreter::Instance->AotFetch(); }
void detail::researchFallback(u16 op) { Sh4Interpreter::Instance->AotFallback(op); }
void detail::runSlot(f355::Registers&,Sh4Cycles&,bool rte) {
    if (rte) Sh4Interpreter::Instance->ExecuteDelayslot_RTE();
    else Sh4Interpreter::Instance->ExecuteDelayslot();
}
u32 executeBlock(Sh4Interpreter&,f355::Registers& ctx,Sh4Cycles& cycles,u32 budget) {
#endif
    init();
    if (!mode) return 0;
    if (strict && !armed) {
        if (startPc && ctx.pc!=startPc) return 0;
        armed=true;
#if defined(F355_STANDALONE) && !defined(F355_NATIVE_CPU)
        activeCycles=&cycles;
#endif
    }
    const bool eligible=context() && canonical(ctx.pc) && !(ctx.pc&1);
    if (!eligible || !contains(ctx.pc&0x1fffffffu)) {
        if (strict) {
            u16 opcode=0;
            if (eligible) f355::cpu::readOpcode(f355::device::ram(), ctx.pc, opcode);
            halt(ctx,eligible?"untranslated_pc":"unsupported_context",ctx.pc,opcode,false);
        }
        return 0;
    }
    ++calls;
#ifdef F355_NATIVE_CPU
    const u32 count=dispatchNative(ctx,budget,mode==2);
#else
    Execution execution{ctx,cycles,budget};
    const u32 count=generatedDispatch(execution,mode==2);
#endif
#ifdef F355_STANDALONE
    if (!count) halt(ctx,"empty_dispatch",ctx.pc,0,false);
#endif
    return count;
}
#ifndef F355_NATIVE_CPU
bool executeSlot(f355::Registers& ctx,u16 opcode,bool delaySlot) {
    if (!activeSlot || !delaySlot) return false;
    if (strict && native>=limit) halt(ctx,"instruction_limit",ctx.pc-2,opcode,true);
    const bool applied=generatedSlot(ctx,opcode,mode==2);
    if (applied) { ++native; ++slots; }
    else if (strict) halt(ctx,"delay_slot_declined",ctx.pc-2,opcode,true);
    return applied;
}
#endif
void finish() {
    if (!initialized || !mode || finished) return;
    finished=true;
    FILE* out=nowide::fopen((directory+"/static-report.json").c_str(),"wbx");
    if (!out) throw f355::Error("Cannot create static pilot report");
    fprintf(out,"{\"identity\":\"%s\",\"mode\":\"%s\",\"native\":%llu,\"slots\":%llu,\"stale\":%llu,\"declined\":%llu,\"deadlines\":%llu,\"budgets\":%llu,\"calls\":%llu,\"reads\":%llu,\"writes\":%llu,",
        identity,mode==2?"ram":"host",native,slots,stale,declined,deadlines,budgets,calls,reads,writes);
    fprintf(out,"\"policy\":\"%s\",\"armed\":%s,\"start_pc\":%u,\"instruction_limit\":%llu,\"call_sites\":[",strict?"strict":"hybrid",armed?"true":"false",startPc,limit);
    bool comma=false;
    for (const auto& row:callSites) { fprintf(out,"%s[%u,%llu]",comma?",":"",row.first,row.second); comma=true; }
    fprintf(out,"],\"return_sites\":["); comma=false;
    for (const auto& row:returnSites) { fprintf(out,"%s[%u,%llu]",comma?",":"",row.first,row.second); comma=true; }
    fprintf(out,"],\"stop\":");
    if (!halted) fprintf(out,"null");
    else {
        fprintf(out,"{\"reason\":\"%s\",\"pc\":%u,\"opcode\":%u,\"after_fetch\":%s,\"cycles\":%d,\"state\":[",stopReason,stopPc,stopOpcode,afterFetch?"true":"false",stopCycles);
        for (size_t i=0;i<stopState.size();++i) fprintf(out,"%s%u",i?",":"",stopState[i]);
        fprintf(out,"]}");
    }
    fprintf(out,",\"dispatch_mode\":\"%s\",\"instruction_dispatches\":%llu,\"direct_links\":%llu",graphLinks?"graph":"instruction",dispatches,directLinks);
    f355fast::report(out);
#ifdef F355_STANDALONE
    executorReport(out);
#endif
    fprintf(out,",\"control_reads\":%llu,\"control_writes\":%llu,\"bios_services\":%llu,\"ccr\":%u,\"mmucr\":%u,\"complete\":true}\n",
        controlReads,controlWrites,biosServices,CCN_CCR.reg_data,CCN_MMUCR.reg_data);
    const int flushed=fflush(out); const int closed=fclose(out);
    if (flushed || closed) throw f355::Error("Cannot flush static pilot report");
}
}
