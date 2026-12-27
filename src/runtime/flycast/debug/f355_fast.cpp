// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_types.h"
#include "f355_fast.h"
#include "f355_fast_impl.h"
#include <nowide/cstdlib.hpp>
#include <cstdio>
#include <string>
namespace f355static::detail { extern u64 native,slots; }
namespace f355fast {
bool enabled=false;
bool auditExecution=true;
u64 blocks=0,instructions=0,rejected=0,codeChecks=0;
u64 traces=0,traceInstructions=0;
int lastPipelineMemory=0;
void accountTrace(u32 count,u32 slots) {
    if(count) { ++traces;traceInstructions+=count; }
    // The host step budget excludes delay slots; the native fetch counter does
    // not. Publish the extra slot retirements once for the complete trace.
    f355static::detail::native+=slots;f355static::detail::slots+=slots;instructions+=slots;
}
#if defined(F355_FAST_GENERATED) && !defined(F355_NATIVE_CPU)
u32 generated(Sh4Context&,Sh4Cycles&,u32,u64);
#endif
void init() {
    const char* setting=nowide::getenv("F355_STATIC_FAST");
    const std::string value=setting?setting:"off";
    if(value!="off" && value!="on") throw f355::Error("Invalid fast block setting");
    enabled=value=="on";
#ifndef F355_NATIVE_CPU
    if(enabled) {
        // Once per run, verify all issue-unit states, negative counts, threshold
        // crossings and the safe positive edge against the original counter.
        static const u16 ops[]={0x6002,0x0009,0x410b,0x2102,0xf000,0x6002,0x2102,0x6002};
        CyclePlan<8> plan(ops);plan.validate(ops);
    }
#ifndef F355_FAST_GENERATED
    if(enabled) throw f355::Error("Fast blocks were not built");
#endif
#endif
    // Full fetch recording is a separate correctness path. Never silently
    // produce an incomplete trace by executing a block without its fetches.
    if(enabled) for(const char* name:{"F355_REGION_PLAN","F355_TRACE_DIR","F355_COVERAGE_DIR"}) {
        const char* path=nowide::getenv(name);
        if(path && *path) throw f355::Error("Fast blocks require per-fetch recording disabled");
    }
#ifdef F355_MACHINE
    // Only the standalone app can opt out, after the trace exclusion above.
    const char* audit = nowide::getenv("F355_STATIC_AUDIT");
    auditExecution = !enabled || !audit || std::string(audit) != "0";
#endif
}
#ifndef F355_NATIVE_CPU
u32 execute(Sh4Context& c,Sh4Cycles& cycles,u32 budget,u64 remaining) {
#if defined(F355_FAST_GENERATED) && !defined(F355_NATIVE_CPU)
    if(enabled) { const u32 n=generated(c,cycles,budget,remaining);instructions+=n;if(n)++blocks;return n; }
#endif
    return 0;
}
#endif
void report(FILE* out) {
    fprintf(out,",\"fast_enabled\":%s,\"fast_blocks\":%llu,\"fast_instructions\":%llu,\"fast_rejected\":%llu,\"fast_code_checks\":%llu",enabled?"true":"false",blocks,instructions,rejected,codeChecks);
    fprintf(out,",\"fast_traces\":%llu,\"fast_trace_instructions\":%llu,\"memory_counters_scope\":\"guarded_path\",\"call_sites_scope\":\"%s\"",
        traces,traceInstructions,auditExecution ? "guarded_path" : "disabled");
    fprintf(out,",\"pipeline_signed_memory_ops\":%d",lastPipelineMemory);
}
}
