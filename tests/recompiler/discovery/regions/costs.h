// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "region.h"
#include <algorithm>
#include <fstream>
#include <map>
#include <stdexcept>

namespace cases {
namespace cpu = f355::cpu::region;
// Test backend only. The checkpoint has no pipeline, so start from reset
// and apply the per-opcode transitions measured independently on the host.
class Costs {
    struct Step { int cycles, unit, increment; };
    std::map<std::array<int,3>, Step> costs;
public:
    int reset;
    Costs() {
        std::ifstream file("costs.txt");
        if (!(file >> reset)) throw std::runtime_error("Missing timing inputs");
        int op, unit, memory;
        Step step;
        while (file >> op >> unit >> memory >> step.cycles >> step.unit >> step.increment)
            costs[{op,unit,memory}] = step;
    }
    cpu::Transition issue(cpu::Pipeline pipeline, cpu::u16 opcode) const {
        const auto& step = costs.at({opcode, pipeline.unit, std::clamp(pipeline.memoryOps, 0, 3)});
        return {step.cycles, {step.unit, int(cpu::u32(pipeline.memoryOps) + cpu::u32(step.increment))}};
    }
};
} // namespace cases
