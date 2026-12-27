// SPDX-License-Identifier: GPL-2.0-or-later
// Bounded, test-only interpreter oracle. No scheduler/device execution between steps.
#include "f355_oracle.h"
#include "f355_trace.h"
#include "f355_hardware.h"
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_core.h"
#include "hw/sh4/sh4_interrupts.h"
#include "hw/sh4/sh4_mmr.h"
#include "hw/sh4/modules/mmu.h"
#include <nowide/cstdio.hpp>
#include <nowide/cstdlib.hpp>
#include <array>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include <chrono>

namespace f355oracle {
namespace {
using File = std::unique_ptr<FILE, int(*)(FILE*)>;
void read(FILE* f, void* p, size_t n) {
    if (fread(p, 1, n, f) != n) throw FlycastException("Truncated oracle input");
}
void write(FILE* f, const void* p, size_t n) {
    if (fwrite(p, 1, n, f) != n) throw FlycastException("Cannot write oracle output");
}
u32 word(FILE* f) { u32 x; read(f, &x, 4); return x; }
void word(FILE* f, u32 x) { write(f, &x, 4); }
using State = std::array<u32, 69>;
void load(Sh4Context& c, const State& s) {
    memcpy(c.r, s.data(), 64); memcpy(c.r_bank, s.data()+16, 32);
    memcpy(c.fr, s.data()+24, 64); memcpy(c.xf, s.data()+40, 64);
    c.pc=s[56]; c.sr.setFull(s[57]); c.pr=s[58]; c.gbr=s[59]; c.vbr=s[60];
    c.ssr=s[61]; c.spc=s[62]; c.sgr=s[63]; c.dbr=s[64]; c.fpul=s[65];
    c.fpscr.full=s[66]; c.mac.h=s[67]; c.mac.l=s[68];
    c.old_sr.status=c.sr.status; c.old_fpscr=c.fpscr;
    c.restoreHostRoundingMode();
    c.cycle_counter=1000000;
}
State save(const Sh4Context& c) {
    State s{};
    memcpy(s.data(), c.r, 64); memcpy(s.data()+16, c.r_bank, 32);
    memcpy(s.data()+24, c.fr, 64); memcpy(s.data()+40, c.xf, 64);
    s[56]=c.pc; s[57]=c.sr.getFull(); s[58]=c.pr; s[59]=c.gbr; s[60]=c.vbr;
    s[61]=c.ssr; s[62]=c.spc; s[63]=c.sgr; s[64]=c.dbr; s[65]=c.fpul;
    s[66]=c.fpscr.full; s[67]=c.mac.h; s[68]=c.mac.l;
    return s;
}
}
bool run(Sh4Context& ctx, const std::function<unsigned(unsigned)>& step, const std::function<void()>& resetCycles) {
    const char* path=nowide::getenv("F355_ORACLE_SUITE");
    if (!path || !*path) return false;
    // nowide::getenv may reuse its conversion buffer on the next call.
    const std::string suitePath(path);
    const char* directory=nowide::getenv("F355_RUN_DIR");
    if (!directory || !*directory || mmu_enabled() || RAM_SIZE != 16*1024*1024)
        throw FlycastException("Oracle requires an isolated MMU-off Dreamcast run");
    const std::string outputDirectory(directory);
    const char* budgetSetting=nowide::getenv("F355_ORACLE_CYCLES");
    const int cycleBudget=budgetSetting ? std::atoi(budgetSetting) : 1000000;
    if (cycleBudget<1) throw FlycastException("Invalid oracle cycle budget");
    const char* repeatSetting=nowide::getenv("F355_ORACLE_REPEAT");
    const int repeats=repeatSetting?std::atoi(repeatSetting):1;
    if (repeats<1 || repeats>10000) throw FlycastException("Invalid oracle repeat count");
    const int warmups=repeats>1?8:0;
    double executionSeconds=0;
    File input(nowide::fopen(suitePath.c_str(), "rb"), fclose);
    if (!input) throw FlycastException("Cannot read oracle suite");
    char magic[8]; read(input.get(), magic, 8);
    const bool interrupts=memcmp(magic,"F355OR03",8)==0;
    const bool returns=interrupts || memcmp(magic,"F355OR02",8)==0;
    if (!returns && memcmp(magic, "F355OR01", 8)) throw FlycastException("Unsupported oracle schema");
    u32 count=word(input.get());
    if (!count || count > 10000) throw FlycastException("Oracle case limit");
    File output(nowide::fopen((outputDirectory+"/oracle-results.bin").c_str(), "wbx"), fclose);
    if (!output) throw FlycastException("Cannot create oracle results");
    File timing(nowide::fopen((outputDirectory+"/oracle-timing.json").c_str(), "wbx"), fclose);
    if (!timing) throw FlycastException("Cannot create oracle timing");
    fprintf(timing.get(),"{\"initial_cycles\":%d,\"remaining_cycles\":[",cycleBudget);
    File faults(nowide::fopen((outputDirectory+"/oracle-exceptions.json").c_str(), "wbx"), fclose);
    if (!faults) throw FlycastException("Cannot create oracle exceptions");
    fprintf(faults.get(),"{\"cases\":[");
    File flow(nowide::fopen((outputDirectory+"/oracle-flow.json").c_str(),"wbx"),fclose);
    if (!flow) throw FlycastException("Cannot create oracle flow results");
    fprintf(flow.get(),"{\"cases\":[");
    write(output.get(), "F355RS01", 8); word(output.get(), count);
    std::vector<u8> before(RAM_SIZE);
    std::vector<std::array<u32,2>> hardware;
    std::vector<std::array<u32,214>> startupHardware;
    std::vector<std::array<u32,16>> queues;
    std::vector<u8> expectedRam(repeats>1?RAM_SIZE:0);
    for (u32 id=0; id<count; ++id) {
        u32 steps=word(input.get());
        if (!steps || steps>(returns?4096u:256u)) throw FlycastException("Oracle instruction limit");
        const u32 stopPc=returns?word(input.get()):0;
        const u32 pending=interrupts?word(input.get()):0;
        if (pending>1) throw FlycastException("Invalid oracle interrupt setting");
        State s; read(input.get(), s.data(), sizeof(s));
        memset(&mem_b[0], 0, RAM_SIZE);
        u32 patches=word(input.get());
        if (patches>4096) throw FlycastException("Oracle patch limit");
        for (u32 i=0; i<patches; ++i) {
            u32 offset=word(input.get()), size=word(input.get());
            if (offset>RAM_SIZE || size>RAM_SIZE-offset) throw FlycastException("Oracle patch outside RAM");
            read(input.get(), &mem_b[0]+offset, size);
        }
        memcpy(before.data(), &mem_b[0], RAM_SIZE);
        // Record synchronous faults at the boundary, without entering the guest
        // exception handler. The validator rejects unexpected exceptions.
        if (id) fprintf(faults.get(),",");
        u32 completed=0;
        State expectedState{}; int expectedCycles=0; u32 expectedSteps=0;
        for (int repetition=0; repetition<repeats+warmups; ++repetition) {
        if (repetition) memcpy(&mem_b[0],before.data(),RAM_SIZE);
        load(ctx, s); ctx.cycle_counter=cycleBudget; completed=0;
        if (interrupts) {
            // OR03 is an isolated SR/interrupt fixture, not a device simulation.
            // IRL9 has fixed priority 6; preserve legacy fixture behaviour.
            interrupts_reset();
            ctx.old_sr.RB &= ctx.sr.MD;
            SRdecode();
            if (pending) SetInterruptPend(sh4_IRL_9);
        }
        // Explicit benchmark mode resets hidden pipeline state each repetition.
        // Default correctness runs retain the original oracle's cycle contract.
        if (repeats>1) resetCycles();
        const auto started=std::chrono::steady_clock::now();
        try {
            while (completed<steps && (!stopPc || ctx.pc!=stopPc)) {
                const u32 budget=stopPc?1:steps-completed;
                const u32 count=step(budget);
                if (!count || count>budget) throw FlycastException("Oracle block exceeded step budget");
                completed+=count;
            }
            if (stopPc && ctx.pc!=stopPc) throw FlycastException("Oracle did not reach function return");
            if (repetition==0) fprintf(faults.get(),"null");
        } catch (const SH4ThrownException& ex) {
            if (repeats>1) throw FlycastException("Benchmark input faulted");
            fprintf(faults.get(),"{\"pc\":%u,\"event\":%u}",ex.epc,unsigned(ex.expEvn));
        }
        const auto ended=std::chrono::steady_clock::now();
        if (repetition>=warmups) executionSeconds+=std::chrono::duration<double>(ended-started).count();
        // Reset/copy/delta scans and result validation are outside the measured
        // CPU interval. Every repetition must reproduce all CPU and RAM bytes.
        if (repeats>1) {
            if (!repetition) {
                expectedState=save(ctx); expectedCycles=ctx.cycle_counter; expectedSteps=completed;
                memcpy(expectedRam.data(),&mem_b[0],RAM_SIZE);
            } else if (save(ctx)!=expectedState || ctx.cycle_counter!=expectedCycles || completed!=expectedSteps
                    || memcmp(expectedRam.data(),&mem_b[0],RAM_SIZE))
                throw FlycastException("Non-deterministic benchmark repetition");
        }
        }
        fprintf(flow.get(),"%s{\"steps\":%u,\"stop_pc\":%u,\"reached\":%s}",id?",":"",completed,stopPc,ctx.pc==stopPc?"true":"false");
        fprintf(timing.get(),"%s%d",id?",":"",ctx.cycle_counter);
        State result=save(ctx);
        hardware.push_back({CCN_CCR.reg_data,CCN_MMUCR.reg_data});
        startupHardware.push_back(f355hw::snapshot());
        queues.push_back(f355hw::queues(ctx));
        word(output.get(), id); write(output.get(), result.data(), sizeof(result));
        std::vector<u32> changed;
        for (u32 page=0; page<RAM_SIZE; page+=4096) {
            if (!memcmp(before.data()+page, &mem_b[0]+page, 4096)) continue;
            for (u32 j=page; j<page+4096; ++j) if (before[j]!=mem_b[j]) changed.push_back(j);
        }
        word(output.get(), static_cast<u32>(changed.size()));
        for (u32 offset : changed) { word(output.get(), offset); write(output.get(), &mem_b[offset], 1); }
    }
    if (fgetc(input.get()) != EOF) throw FlycastException("Extra oracle input data");
    write(output.get(), "COMPLETE", 8);
    fprintf(timing.get(),"],\"execution_seconds\":%.9f,\"repeats\":%d,\"warmups\":%d,\"hardware\":[",executionSeconds,repeats,warmups);
    for (size_t i=0;i<hardware.size();++i)
        fprintf(timing.get(),"%s[%u,%u]",i?",":"",hardware[i][0],hardware[i][1]);
    fprintf(timing.get(),"],\"startup_hardware\":[");
    for (size_t i=0;i<startupHardware.size();++i) {
        fprintf(timing.get(),"%s[",i?",":"");
        for (size_t j=0;j<startupHardware[i].size();++j)
            fprintf(timing.get(),"%s%u",j?",":"",startupHardware[i][j]);
        fprintf(timing.get(),"]");
    }
    fprintf(timing.get(),"],\"store_queues\":[");
    for (size_t i=0;i<queues.size();++i) {
        fprintf(timing.get(),"%s[",i?",":"");
        for (size_t j=0;j<queues[i].size();++j) fprintf(timing.get(),"%s%u",j?",":"",queues[i][j]);
        fprintf(timing.get(),"]");
    }
    fprintf(timing.get(),"],\"complete\":true}\n");
    fprintf(faults.get(),"],\"complete\":true}\n");
    fprintf(flow.get(),"],\"complete\":true}\n");
    if (fflush(flow.get()) != 0) throw FlycastException("Cannot flush oracle flow results");
    if (fflush(faults.get()) != 0) throw FlycastException("Cannot flush oracle exceptions");
    if (fflush(timing.get()) != 0) throw FlycastException("Cannot flush oracle timing");
    if (fflush(output.get()) != 0) throw FlycastException("Cannot flush oracle results");
    f355trace::requestStop();
    return true;
}
}
