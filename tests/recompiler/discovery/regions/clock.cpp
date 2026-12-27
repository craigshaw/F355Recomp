// SPDX-License-Identifier: GPL-2.0-or-later
#include "debug/f355_static_impl.h"
#include "dispatch.h"
#include "timing.h"
#include "debug/f355_fast_impl.h"

// Only the comparison harness borrows the release clock.
namespace f355static::detail {
using f355::cpu::region::Pipeline;
u32 dispatchCore(Sh4Context&, Pipeline&, int, u32, bool, u32&);
u32 generatedDispatch(Execution& b, bool direct) {
    const auto start = b.cycles.aotPipeline();
    Pipeline pipeline{int(start.unit), start.memoryOps};
    struct Publish {
        Sh4Cycles& cycles;
        Pipeline& pipeline;
        ~Publish() { cycles.aotPipeline({sh4_eu(pipeline.unit), pipeline.memoryOps}); }
    } publish{b.cycles, pipeline};
    return dispatchCore(b.ctx, pipeline, b.cycles.aotRatio(), b.budget, direct, b.done);
}
} // namespace f355static::detail

// The graph test calls the public release dispatcher. Adapt that one call
// for the replacement executable. These cases only admit flat RAM.
namespace f355fast {
namespace core = f355::cpu;
u32 execute(Sh4Context& c, Sh4Cycles& clock, u32 budget, u64 remaining) {
    const auto start = clock.aotPipeline();
    core::region::Pipeline pipeline{int(start.unit), start.memoryOps};
    core::onChip::Storage local{};
    core::fast::Context ctx{
        {c.r, c.pc, c.pr, c.sr.T, c.cycle_counter, pipeline, &mem_b[0]},
        {{c.mac.l, c.mac.h}, c.r_bank, c.gbr, c.ssr, c.spc, c.sgr, c.dbr, c.vbr,
         c.sr.status, c.fpul, c.fpscr.full, c.old_fpscr.full, c.fr, c.xf},
        {local, false, false, nullptr, nullptr}, reinterpret_cast<u8*>(&c.sq_buffer),
        0, 1, core::timing::issue, nullptr, nullptr
    };
    core::fast::Totals totals;
    const auto steps = core::fast::dispatch(ctx, budget, remaining, totals);
    clock.aotPipeline({sh4_eu(pipeline.unit), pipeline.memoryOps});
    f355static::detail::slots += totals.slots;
    traces += totals.traces;
    traceInstructions += totals.traced;
    rejected += totals.rejected;
    codeChecks += totals.checks;
    return steps;
}
}
