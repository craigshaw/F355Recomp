// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "fast_region.h"

namespace f355::cpu::fast {
struct Totals {
    u64 checks = 0, rejected = 0, traces = 0, traced = 0, slots = 0;
    int lastMemory = 0;
    void trace(u32 instructions, u32 delaySlots) {
        if (instructions) ++traces;
        traced += instructions;
        slots += delaySlots;
    }
};

// The dispatcher owns the outer step budget. Delay slots are atomic with
// their branch but also consume the separate instruction limit.
u32 dispatch(Context&, u32 budget, u64 remaining, Totals&);
} // namespace f355::cpu::fast
