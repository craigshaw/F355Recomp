// SPDX-License-Identifier: GPL-2.0-or-later
// Comparison-only ABI for testing each driving region against release objects.
#include "f355_fast_impl.h"
#include "f355_device_bus.h"
#include "f355_onchip.h"
#include "hw/sh4/modules/ccn.h"
#include "../../cpu/fast_region.h"
#include "../../cpu/timing.h"

namespace f355::cpu::fast {
#define F355_REGION(pc, size) u32 region_##pc(Context&, u32, u64);
#include "fast_entries.inc"
#undef F355_REGION
}

namespace f355fast::driving {
namespace {
namespace core = f355::cpu::fast;

core::Pipeline pipeline(const Sh4Cycles& cycles) {
    const auto state = cycles.aotPipeline();
    return {int(state.unit), state.memoryOps};
}

struct Device {
    Sh4Context& cpu;
    Sh4Cycles& cycles;
};

void flush(void* opaque, u32 address, core::Pipeline& state) {
    auto& device = *static_cast<Device*>(opaque);
    device.cycles.aotPipeline({sh4_eu(state.unit), state.memoryOps});
    device.cpu.doSqWrite(address, &device.cpu);
    state = pipeline(device.cycles);
}

template<core::Handler handler>
u32 run(Sh4Context& c, Sh4Cycles& cycles, u32 budget, u64 remaining) {
    auto state = pipeline(cycles);
    Device device{c, cycles};
    core::Context ctx{
        {c.r, c.pc, c.pr, c.sr.T, c.cycle_counter, state, &mem_b[0]},
        {{c.mac.l, c.mac.h}, c.r_bank, c.gbr, c.ssr, c.spc, c.sgr, c.dbr, c.vbr,
         c.sr.status, c.fpul, c.fpscr.full, c.old_fpscr.full, c.fr, c.xf},
        {f355::onChip::bytes, CCN_CCR.ORA != 0, CCN_CCR.OIX != 0, f355::bus::read, f355::bus::write},
        reinterpret_cast<u8*>(&c.sq_buffer),
        CCN_QACR0.Area, cycles.aotRatio(), f355::cpu::timing::issue, &device, flush
    };
    const u32 steps = handler(ctx, budget, remaining);
    cycles.aotPipeline({sh4_eu(state.unit), state.memoryOps});
    codeChecks += ctx.checked;
    rejected += ctx.rejected;
    if (ctx.delayed) accountDelayedRegion(ctx.delayed);
    return steps;
}
} // namespace

#define F355_REGION(pc, size) \
    u32 region_##pc(Sh4Context& c, Sh4Cycles& cycles, u32 budget, u64 remaining) { \
        return run<core::region_##pc>(c, cycles, budget, remaining); \
    }
#include "fast_entries.inc"
#undef F355_REGION
} // namespace f355fast::driving
