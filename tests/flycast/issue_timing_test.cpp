// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/timing.h"
#include <cstdio>
#include <limits>

// Scalar rule used by the original standalone clock, including the signed
// memory counter wrap. Compare the full transition, even for zero-cycle pairs.
int main() {
    using namespace f355::cpu::timing;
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
