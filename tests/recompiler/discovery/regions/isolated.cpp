// SPDX-License-Identifier: GPL-2.0-or-later
#include "cases.h"
#include "regions.inc"
#include "costs.h"
#include "registers.h"

namespace {
using namespace cases;

const char* reason(cpu::Exit exit) {
    switch (exit) {
        case cpu::Exit::Complete: return "complete";
        case cpu::Exit::Budget: return "budget";
        case cpu::Exit::Deadline: return "deadline";
        case cpu::Exit::InstructionLimit: return "instruction-limit";
        case cpu::Exit::CodeGuard: return "code-guard";
        case cpu::Exit::ChangedOpcode: return "changed-opcode";
        default: throw std::runtime_error("Unexpected region exit");
    }
}

Output execute(Run test, Input& input) {
    static const Costs clock;
    Output out{};
    out.cpu = input.cpu;
    out.cycles = input.cycles;
    auto& w = out.cpu;
    Word t = w[57] & 1;
    cpu::Pipeline pipeline{clock.reset, 0};
    namespace fast = f355::cpu::fast;
    std::array<Byte,64> queues{};
    Banks banks(w);
    f355::cpu::onChip::Storage local{};
    fast::Context ctx{
        {w.data(), w[56], w[58], t, out.cycles, pipeline, input.ram.data()},
        banks.view(), {local, false, false, nullptr, nullptr}, queues.data(), 0, 1,
        [](cpu::Pipeline state, cpu::u16 op) { return clock.issue(state, op); },
        nullptr, nullptr
    };
    if (test.fast) {
        out.steps = fast::region_c0f66e0(ctx, test.budget, test.remaining);
        if (ctx.rejected) throw std::runtime_error("Fast memory rejection");
        if (!out.steps) ctx.exit = cpu::Exit::CodeGuard;
        else if (!ctx.delayed) ctx.exit = out.cycles <= 0 ? cpu::Exit::Deadline :
            out.steps == test.budget ? cpu::Exit::Budget : cpu::Exit::InstructionLimit;
    }
    if (!test.fast || test.chain) {
        if (ctx.pc != 0x0c0f188c || ctx.exit != cpu::Exit::Complete)
            throw std::runtime_error("Bad fast return");
        cpu::Guarded<Costs> block{ctx, clock, test.chain ? 7u : test.budget};
        out.steps += cpu::guarded::unit_0<true, true>(block);
    }
    banks.save();
    w[57] = (w[57] & ~1u) | t;
    out.unit = pipeline.unit;
    out.memory = pipeline.memoryOps;
    out.retired = ctx.retired;
    out.slots = ctx.delayed != 0;
    out.reason = reason(ctx.exit);
    return out;
}
}

int main(int argc, char** argv) {
    return cases::check(argc, argv, execute);
}
