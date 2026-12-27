// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_device.h"
#ifdef F355_MACHINE
#include "../../machine/interrupts.h"
#include "../../machine/clock.h"
#else
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_sched.h"
#endif
#include <cstdio>

// Record only actual vector entries. Pending-line updates and per-slice
// checks stay free of diagnostics. This history is outside quick saves.
namespace f355::cpu {
struct InterruptAudit {
    u64 delivered = 0, faults = 0, lastCycle = 0;
    u64 level2 = 0, level4 = 0, level6 = 0, timers = 0;
    u64 fingerprint = 14695981039346656037ull;

    void record(u32 pc, Sh4ExceptionCode event, bool interrupt) {
        if (interrupt) {
            ++delivered;
            if (event == Sh4Ex_ExtInterruptD) ++level2;
            if (event == Sh4Ex_ExtInterruptB) ++level4;
            if (event == Sh4Ex_ExtInterrupt9) ++level6;
            if (event >= Sh4Ex_TMU0 && event <= Sh4Ex_TMU2_TICPI2) ++timers;
        } else {
            ++faults;
        }
        lastCycle = sh4_sched_now64();
        auto mix = [&](u64 value) { fingerprint = (fingerprint ^ value) * 1099511628211ull; };
        mix(lastCycle);
        mix((u64(pc) << 32) | (u32(interrupt) << 16) | u32(event));
        const auto& ctx = device::registers();
        mix((u64(ctx.sr.getFull()) << 32) | ctx.interrupt_pend);
        mix((u64(ctx.r[15]) << 32) | ctx.vbr);
    }

    void report(FILE* out, const char* name) const {
        fprintf(out, ",\"interrupts\":{\"name\":\"%s\",\"delivered\":%llu,\"exceptions\":%llu,"
            "\"level2\":%llu,\"level4\":%llu,\"level6\":%llu,\"timers\":%llu,"
            "\"last_cycle\":%llu,\"fingerprint\":\"%016llx\"}",
            name, delivered, faults, level2, level4, level6, timers, lastCycle, fingerprint);
    }
};
} // namespace f355::cpu
