// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <stdexcept>

namespace f355::cpu {
constexpr std::uint32_t blockBudget = 4096;
constexpr std::uint32_t resetVector = 0xa0000000;

// Each native block stops at a branch, budget, or hardware deadline. Keep
// cycle overshoot across slices. A stop request completes the active slice
// so a quick save sees the same pipeline as uninterrupted execution.
template<class Fault, class Machine>
void run(Machine& machine, int slice) {
    do {
        try {
            do {
                if (!machine.dispatch(blockBudget))
                    throw std::runtime_error("F355 native execution made no progress");
            } while (machine.remaining() > 0);
            machine.advance(slice);
        } catch (const Fault& fault) {
            machine.exception(fault);
        }
    } while (machine.running());
}

// SH-4 instructions fetch through the old bank. For RTE the delay-slot
// operation sees the restored SR, before the branch commits its destination.
template<class Fetch, class Restore, class Execute>
inline void delay(bool rte, Fetch fetch, Restore restore, Execute execute) {
    const auto opcode = fetch();
    if (rte) restore();
    execute(opcode);
}
} // namespace f355::cpu
