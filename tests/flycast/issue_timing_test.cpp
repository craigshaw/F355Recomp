// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/timing.h"
#include "../../src/runtime/cpu/fast_region.h"
#include <cstdio>
#include <limits>

// Compare every possible deadline or side exit against individual issues.
// The dispatcher sends counters beyond INT_MAX-32 to the scalar path.
namespace {
using namespace f355::cpu::timing;
template<std::size_t N>
bool checkPlan(const u16 (&ops)[N]) {
    const f355::cpu::fast::CyclePlan<N> plan(ops, issue);
    for (int previous = MT; previous <= CO; ++previous) {
        auto check = [&](int before) {
            Pipeline state{previous, before};
            const auto row = plan.row(state);
            int cycles = 0;
            for (std::size_t i = 0; i <= N; ++i) {
                const auto prefix = row[i];
                if (prefix.cycles != cycles || prefix.next.unit != state.unit ||
                    prefix.next.memoryOps != state.memoryOps - before) {
                    std::fprintf(stderr, "Prefix %zu/%zu differs for unit %d, counter %d\n",
                                 i, N, previous, before);
                    return false;
                }
                if (i == N) break;
                const auto cost = issue(state, ops[i]);
                cycles += cost.cycles;
                state = cost.next;
            }
            return true;
        };
        for (int before = -int(N); before <= 4; ++before)
            if (!check(before)) return false;
        if (!check(std::numeric_limits<int>::min()) ||
            !check(std::numeric_limits<int>::max() - 32)) return false;
    }
    return true;
}
}

// Scalar rule used by the original standalone clock, including the signed
// memory counter wrap. Compare the full transition, even for zero-cycle pairs.
int main() {
    using namespace f355::cpu::timing;
    u16 loads[32];
    std::fill_n(loads, 32, 0x6122);
    constexpr u16 mixed[] = {0x0009, 0x6122, 0xf23c, 0x321c, 0x2122, 0xf349, 0x4310, 0x8bfe};
    constexpr u16 branch[] = {0x000b};
    if (!checkPlan(loads) || !checkPlan(mixed) || !checkPlan(branch)) return 1;
    constexpr int counters[] = {std::numeric_limits<int>::min(), -1, 0, 1, 2, 3, 4,
                                std::numeric_limits<int>::max()};
    for (unsigned code = 0; code < opcodes.size(); ++code) {
        const auto op = opcodes[code];
        for (int previous = -1; previous <= CO + 1; ++previous) {
            for (int before : counters) {
                const auto actual = issue({previous, before}, u16(code));
                int cycles = 0, memory = before, next = CO;
                if (op.memory) {
                    memory = int(u32(before) + 1u);
                    if (memory < 4) cycles = 2;
                }
                if (previous == CO || op.unit == CO || (previous == op.unit && op.unit != MT)) {
                    next = op.unit;
                    cycles += op.cycles;
                }
                if (actual.cycles != cycles || actual.next.unit != next || actual.next.memoryOps != memory) {
                    std::fprintf(stderr, "Issue mismatch for %04x, unit %d, counter %d\n", code, previous, before);
                    return 1;
                }
            }
        }
    }
}
