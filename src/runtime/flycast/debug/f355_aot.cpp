// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_aot.h"
#include "f355_trace.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_core.h"
#include "hw/sh4/sh4_opcode_list.h"
#include "hw/sh4/modules/mmu.h"
#include "hw/sh4/modules/ccn.h"
#include "hw/sh4/sh4_mmr.h"
#include "hw/sh4/sh4_interpreter.h"
#include "debug/gdb_server.h"
#include <nowide/cstdio.hpp>
#include <nowide/cstdlib.hpp>
#include <algorithm>
#include <array>
#include <cstring>
#include <cfenv>
#include <string>
#include <vector>

#if !defined(F355_AOT_GENERATED) || defined(F355_AOT_DISABLED)
namespace f355aot {
const Entry entries[]={{0,0,nullptr}};
const size_t entryCount=0;
const char* identity="none";
}
#endif

namespace f355aot {
namespace {
enum Reason { Missing, Stale, Context, MemoryAddress, DelayPc, ControlDelay, FpMode, FpSpecial, ReasonCount };
const char* reasonNames[]={"unmapped_pc","changed_opcode","context","memory_address","pc_relative_delay_slot","control_in_delay_slot","fp_mode","fp_special_value"};
int mode=0; // 0 disabled, 1 commit, 2 shadow
bool initialized=false, finished=false, previousAot=false, havePrevious=false;
bool blocksEnabled=true;
bool unitsEnabled=true;
std::string directory;
u64 attempts=0, applied=0, verified=0, failures=0, transitions=0, delayed=0;
u64 blockCalls=0, blockInstructions=0, blockDeadlines=0, blockBudgets=0, blockGuards=0, blockDeclines=0, onchipApplied=0;
u64 controlApplied=0, controlVerified=0, controlExceptions=0, chainedBlocks=0;
u64 externalApplied=0,externalVerified=0;
u64 unitCalls=0,directLinks=0;
u64 reasons[ReasonCount]{};
std::array<u64,65536> fallbackOps{};
std::array<u64,4096> memoryPages{};
std::array<u32,4096> memoryFirstPc{}, memoryFirstAddress{};
std::vector<u64> counts;
// One index per main-RAM halfword (32 MiB). Zero denotes no generated candidate.
// This removes a binary search from every guest instruction, including fallback.
std::vector<u32> dispatch;
u32 failedPc=0, failedOpcode=0, failedWord=0;
using Words=std::array<u32,69>;
struct DelayObservation { Words before{}, after{}; unsigned depth=0, slots=0; bool completed=false; };
DelayObservation* observing=nullptr;
Words words(const Sh4Context& c) {
    Words s{};
    memcpy(s.data(),c.r,64); memcpy(s.data()+16,c.r_bank,32);
    memcpy(s.data()+24,c.fr,64); memcpy(s.data()+40,c.xf,64);
    s[56]=c.pc; s[57]=c.sr.getFull(); s[58]=c.pr; s[59]=c.gbr; s[60]=c.vbr;
    s[61]=c.ssr; s[62]=c.spc; s[63]=c.sgr; s[64]=c.dbr; s[65]=c.fpul;
    s[66]=c.fpscr.full; s[67]=c.mac.h; s[68]=c.mac.l;
    return s;
}
void init() {
    if (initialized) return;
    initialized=true;
    const char* setting=nowide::getenv("F355_AOT_MODE");
    const std::string value=setting ? setting : "";
    if (value.empty() || value=="off") return;
    mode=value=="commit" ? 1 : value=="shadow" ? 2 : 0;
    const char* output=nowide::getenv("F355_RUN_DIR");
    directory=output ? output : "";
    if (!mode || directory.empty() || !entryCount)
        throw FlycastException("AOT requires commit/shadow mode, an output directory and a generated build");
    const char* blockSetting=nowide::getenv("F355_AOT_BLOCKS");
    blocksEnabled=!blockSetting || std::string(blockSetting)!="off";
    const char* unitSetting=nowide::getenv("F355_AOT_UNITS");
    unitsEnabled=!unitSetting || std::string(unitSetting)!="off";
#ifdef STRICT_MODE
    throw FlycastException("AOT bridge has not been validated with STRICT_MODE caches");
#endif
    counts.resize(entryCount);
    dispatch.resize(16*1024*1024/2);
    for (size_t i=0;i<entryCount;++i) {
        const size_t offset=(entries[i].physical-0x0c000000u)/2;
        if (offset>=dispatch.size() || i>=0xffffffffu)
            throw FlycastException("Invalid generated AOT dispatch table");
        if (!dispatch[offset]) dispatch[offset]=static_cast<u32>(i+1);
    }
}
void path(bool aot) {
    if (havePrevious && previousAot!=aot) ++transitions;
    previousAot=aot; havePrevious=true;
}
bool fallback(Reason reason,u16 op) { ++reasons[reason]; ++fallbackOps[op]; path(false); return false; }
bool codeAddress(u32 pc) {
    const u32 region=pc>>29, physical=pc&0x1fffffffu;
    return !(pc&1) && (region==0 || region==4 || region==5)
        && physical>=0x0c000000u && physical<0x0d000000u;
}
void accepted(size_t index,bool delaySlot,const Memory& mem) {
    ++applied; ++counts[index]; delayed+=delaySlot; path(true);
    onchipApplied+=(mem.checkedAddress&0xfc000000u)==0x7c000000u;
    externalApplied+=entries[index].external;
}
void mismatch(u32 pc,u16 opcode,u32 field) {
    ++failures; failedPc=pc; failedOpcode=opcode; failedWord=field;
    finish(); f355trace::requestStop(); throw debugger::Stop();
}
void applyControl(Sh4Context& ctx,Sh4Interpreter& host,const Control& flow) {
    const u32 returnAddress=ctx.pc+2;
    if (flow.taken && flow.delay) host.ExecuteDelayslot();
    if (flow.taken) ctx.pc=flow.target;
    if (flow.call) { ctx.pr=returnAddress; debugger::subroutineCall(); }
    if (flow.ret) debugger::subroutineReturn();
}
bool control(Sh4Context& ctx,u16 opcode,const Entry* entry,bool delaySlot) {
    if (delaySlot) return fallback(ControlDelay,opcode);
    const u32 pc=ctx.pc-2, returnAddress=ctx.pc+2;
    const Control flow=entry->control(State(ctx));
    const bool slot=flow.taken && flow.delay;
    accepted(entry-entries,false,Memory{mode==2}); ++controlApplied;
    if (mode==1) {
        applyControl(ctx,*Sh4Interpreter::Instance,flow);
        return true;
    }
    const Words start=words(ctx);
    DelayObservation observation;
    struct Scope {
        DelayObservation* previous;
        Scope(DelayObservation& o):previous(observing) { observing=&o; }
        ~Scope() { observing=previous; }
    } scope(observation);
    auto checkSlotEntry=[&] {
        Words expected=start; expected[56]+=2; // original slot fetch advanced PC
        if (!slot || observation.slots!=1 || expected!=observation.before) mismatch(pc,opcode,70);
    };
    try {
        // Execute the original branch once. Its delay slot remains on the normal
        // instruction/shadow path; no memory/device effect is executed twice.
        OpPtr[opcode](&ctx,opcode);
    } catch (const SH4ThrownException&) {
        // All supported native branches defer architectural writes until the
        // same delay-slot helper completes, so a slot fault leaves the same state.
        checkSlotEntry(); ++verified; ++controlVerified; ++controlExceptions;
        throw;
    }
    Words expected=start;
    if (slot) {
        checkSlotEntry();
        if (!observation.completed || observation.depth) mismatch(pc,opcode,71);
        expected=observation.after;
    } else if (observation.slots) mismatch(pc,opcode,72);
    if (flow.taken) expected[56]=flow.target;
    if (flow.call) expected[58]=returnAddress;
    const Words actual=words(ctx);
    auto different=std::mismatch(expected.begin(),expected.end(),actual.begin());
    if (different.first!=expected.end()) mismatch(pc,opcode,static_cast<u32>(different.first-expected.begin()));
    ++verified; ++controlVerified;
    return true;
}
}
void beforeDelay(const Sh4Context& ctx) {
    if (!observing) return;
    if (!observing->depth++) { observing->before=words(ctx); ++observing->slots; }
}
void afterDelay(const Sh4Context& ctx) {
    if (!observing) return;
    if (!--observing->depth) { observing->after=words(ctx); observing->completed=true; }
}
bool execute(Sh4Context& ctx,u16 opcode,bool delaySlot) {
    init();
    if (!mode) return false;
    ++attempts;
    const u32 pc=ctx.pc-2;
    Memory mem{mode==2};
    if (mmu_enabled() || RAM_SIZE!=16*1024*1024 || !codeAddress(pc)) return fallback(Context,opcode);
    const u32 physical=pc&0x1fffffffu;
    const u32 index=dispatch[(physical-0x0c000000u)/2];
    if (!index) return fallback(Missing,opcode);
    const Entry* first=entries+index-1;
    auto selected=first;
    while (selected!=entries+entryCount && selected->physical==physical && selected->opcode!=opcode) ++selected;
    if (selected==entries+entryCount || selected->physical!=physical) return fallback(Stale,opcode);
    if (selected->control) return control(ctx,opcode,selected,delaySlot);
    // The generated preflight must decline before modifying any guest state.
    // Only r[], PR, MACL and T are writable by this instruction subset.
    std::array<u32,16> savedR{};
    std::array<u32,32> savedFp;
    u32 savedFpul=0;
    fenv_t savedEnv;
    u32 savedPr=0,savedT=0,savedMacl=0;
    if (mode==2) { memcpy(savedR.data(),ctx.r,64); savedPr=ctx.pr; savedT=ctx.sr.T; savedMacl=ctx.mac.l; }
    if (mode==2 && selected->external) {
        memcpy(savedFp.data(),ctx.fr,64); memcpy(savedFp.data()+16,ctx.xf,64); savedFpul=ctx.fpul;
        fegetenv(&savedEnv);
    }
    State state(ctx);
    const Result result=selected->function(state,mem,delaySlot);
    if (result!=Result::Applied) {
        if (mode==2 && selected->external) fesetenv(&savedEnv);
        if (result==Result::Memory) {
            const u32 page=mem.checkedAddress>>20;
            if (++memoryPages[page]==1) { memoryFirstPc[page]=pc; memoryFirstAddress[page]=mem.checkedAddress; }
        }
        const Reason reason=result==Result::Memory ? MemoryAddress : result==Result::Delay ? DelayPc : result==Result::FpMode ? FpMode : FpSpecial;
        return fallback(reason,opcode);
    }
    accepted(selected-entries,delaySlot,mem);
    if (mode==2) {
        const Words expected=words(ctx);
        memcpy(ctx.r,savedR.data(),64); ctx.pr=savedPr; ctx.sr.T=savedT; ctx.mac.l=savedMacl;
        if (selected->external) {
            memcpy(ctx.fr,savedFp.data(),64); memcpy(ctx.xf,savedFp.data()+16,64); ctx.fpul=savedFpul;
            fesetenv(&savedEnv);
        }
        // Reference commits the instruction once. No cycles are charged here;
        // ExecuteOpcode charges the original instruction after this returns.
        OpPtr[opcode](&ctx,opcode);
        const Words actual=words(ctx);
        auto mismatch=std::mismatch(expected.begin(),expected.end(),actual.begin());
        u64 actualMemory=0;
        if (mem.written) actualMemory=mem.width==8 ? mem.readWide(mem.address) : mem.read(mem.address,mem.width);
        const u64 mask=mem.width==8 ? ~u64{0} : mem.width ? ((u64{1}<<(mem.width*8))-1u) : 0u;
        const u64 expectedMemory=u64(mem.value)|(u64(mem.valueHigh)<<32);
        if (mismatch.first!=expected.end() || (mem.written && actualMemory!=(expectedMemory&mask))) {
            ++failures; failedPc=pc; failedOpcode=opcode;
            failedWord=mismatch.first!=expected.end() ? static_cast<u32>(mismatch.first-expected.begin()) : 69u;
            finish(); f355trace::requestStop(); throw debugger::Stop();
        }
        ++verified;
        externalVerified+=selected->external;
    }
    return true;
}
void BlockExecution::flush() {
    blockCalls+=pendingLinks; chainedBlocks+=pendingLinks; directLinks+=pendingLinks;
    pendingLinks=0;
    if (!pendingApplied) return;
    // All committed instructions since the last flush took the same AOT path.
    // Flush before fallback and on scope exit, including exceptions from fetch.
    attempts+=pendingApplied; applied+=pendingApplied;
    blockInstructions+=pendingApplied; onchipApplied+=pendingOnchip;
    externalApplied+=pendingExternal;
    path(true); pendingApplied=pendingOnchip=pendingExternal=0;
}
bool BlockExecution::stop(bool deadline) {
    yielded=true;
    if (deadline) ++blockDeadlines; else ++blockBudgets;
    return false;
}
bool BlockExecution::fallback(u16 opcode,bool stale) {
    yielded=true;
    flush();
    if (stale) ++blockGuards; else ++blockDeclines;
    host.AotFallback(opcode); // fetched once; includes normal cycles/exceptions
    ++done;
    return false;
}
bool BlockExecution::reference(size_t index,u16 opcode) {
    if (entries[index].external && ctx.sr.FD) {
        yielded=true; ++blockDeclines;
        host.AotFallback(opcode); // original FD check throws before any attempt
        throw FlycastException("External FPU-disabled instruction did not fault");
    }
    const bool ok=execute(ctx,opcode,false);
    if (!ok) { yielded=true; ++blockDeclines; OpPtr[opcode](&ctx,opcode); }
    cycles.executeCycles(opcode);
    ++done;
    if (ok) ++blockInstructions;
    return ok;
}
void BlockExecution::commitBranch(size_t index,const Control& flow,u16 opcode) {
    accepted(index,false,Memory{false}); ++attempts; ++controlApplied;
    applyControl(ctx,host,flow);
    cycles.executeCycles(opcode);
    ++done; ++blockInstructions;
}
u32 executeBlock(Sh4Interpreter& host,Sh4Context& ctx,Sh4Cycles& cycles,u32 budget) {
    init();
    if (!mode || !blocksEnabled || !budget || mmu_enabled() || RAM_SIZE!=16*1024*1024 || !codeAddress(ctx.pc)) return 0;
    const u32 index=dispatch[((ctx.pc&0x1fffffffu)-0x0c000000u)/2];
    if (!index || !entries[index-1].block) return 0;
    const Entry& entry=entries[index-1];
    BlockExecution block{ctx,host,cycles,budget,entry.slot,0,mode==2,false,counts.data()};
    block.units=unitsEnabled;
    const Entry* next=&entry;
    for (;;) {
        ++blockCalls; ++unitCalls; block.slot=next->slot;
        next->block(block);
        if (block.yielded) break;
        if (block.done>=budget) { block.stop(false); break; }
        if (ctx.cycle_counter<=0) { block.stop(true); break; }
        if (mmu_enabled() || !codeAddress(ctx.pc)) break;
        const u32 nextIndex=dispatch[((ctx.pc&0x1fffffffu)-0x0c000000u)/2];
        if (!nextIndex || !entries[nextIndex-1].block) break;
        next=entries+nextIndex-1; ++chainedBlocks;
    }
    return block.done;
}
void finish() {
    if (!initialized || !mode || finished) return;
    finished=true;
    FILE* out=nowide::fopen((directory+"/aot-report.json").c_str(),"wb");
    if (!out) throw FlycastException("Cannot save AOT report");
    const auto number=[](u64 n){return static_cast<unsigned long long>(n);};
    fprintf(out,"{\n\"schema\":1,\"mode\":\"%s\",\"identity\":\"%s\",\"entries\":%zu,\n",mode==1?"commit":"shadow",identity,entryCount);
    fprintf(out,"\"dispatch\":\"direct_ram_halfword\",\"dispatch_bytes\":%zu,\n",dispatch.size()*sizeof(u32));
    fprintf(out,"\"control_applied\":%llu,\"control_verified\":%llu,\"control_slot_exceptions\":%llu,\"chained_blocks\":%llu,\n",number(controlApplied),number(controlVerified),number(controlExceptions),number(chainedBlocks));
    fprintf(out,"\"external_fp_applied\":%llu,\"external_fp_verified\":%llu,\n",number(externalApplied),number(externalVerified));
    fprintf(out,"\"units_enabled\":%s,\"unit_calls\":%llu,\"direct_links\":%llu,\n",unitsEnabled?"true":"false",number(unitCalls),number(directLinks));
    fprintf(out,"\"blocks_enabled\":%s,\"block_calls\":%llu,\"block_instructions\":%llu,\"block_deadline_exits\":%llu,\"block_budget_exits\":%llu,\"block_guard_exits\":%llu,\"block_decline_exits\":%llu,\"onchip_applied\":%llu,\n",blocksEnabled?"true":"false",number(blockCalls),number(blockInstructions),number(blockDeadlines),number(blockBudgets),number(blockGuards),number(blockDeclines),number(onchipApplied));
    fprintf(out,"\"attempts\":%llu,\"applied\":%llu,\"verified\":%llu,\"failures\":%llu,\"handoffs\":%llu,\"delay_slot_applied\":%llu,\n",number(attempts),number(applied),number(verified),number(failures),number(transitions),number(delayed));
    fprintf(out,"\"failed_pc\":%u,\"failed_opcode\":%u,\"failed_word\":%u,\"fallback\":{",failedPc,failedOpcode,failedWord);
    for (int i=0;i<ReasonCount;++i) fprintf(out,"%s\"%s\":%llu",i?",":"",reasonNames[i],number(reasons[i]));
    fprintf(out,"},\n\"executed_entries\":[");
    bool comma=false;
    for (size_t i=0;i<counts.size();++i) if (counts[i]) {
        fprintf(out,"%s[%u,%u,%llu]",comma?",":"",entries[i].physical,entries[i].opcode,number(counts[i])); comma=true;
    }
    fprintf(out,"],\n\"fallback_opcodes\":["); comma=false;
    for (size_t i=0;i<fallbackOps.size();++i) if (fallbackOps[i]) {
        fprintf(out,"%s[%zu,%llu]",comma?",":"",i,number(fallbackOps[i])); comma=true;
    }
    fprintf(out,"],\n\"memory_fallback_pages\":["); comma=false;
    for (size_t i=0;i<memoryPages.size();++i) if (memoryPages[i]) {
        fprintf(out,"%s[%zu,%llu,%u,%u]",comma?",":"",i<<20,number(memoryPages[i]),memoryFirstPc[i],memoryFirstAddress[i]); comma=true;
    }
    fprintf(out,"],\n\"complete\":%s\n}\n",failures?"false":"true");
    if (fclose(out)) throw FlycastException("Cannot flush AOT report");
}
}
