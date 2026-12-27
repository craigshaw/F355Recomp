// SPDX-License-Identifier: GPL-2.0-or-later
// SH-4 timer unit. Counter timing and reload rules follow the pinned host.
#pragma once
#include <algorithm>
#include <cstdint>

namespace f355::cpu {
// The register words are saved separately. Keep these four arrays in the
// existing snapshot order, with one scheduler record per channel after them.
struct TimerState {
    std::uint32_t shift[3]{};
    std::uint64_t mask[3]{};
    std::uint32_t mode[3]{};
    std::int64_t base[3]{};
};

template<class Bus>
class TimerUnit {
public:
    using Word = std::uint32_t;
    using Registers = Word[12];
    TimerState state{};

    TimerUnit(Registers& registers, Bus& bus, int clockRate)
        : regs(registers), bus(bus), clockRate(clockRate) {}

    void reset() {
        for (auto& word : regs) word = 0;
        state = {};
        for (unsigned ch = 0; ch < 3; ++ch) {
            reload(ch) = 0xffffffffu;
            state.mode[ch] = 0xffffffffu;
        }
        for (unsigned ch = 0; ch < 3; ++ch) writeControl(ch, 0);
        writeStart(0);
        for (unsigned ch = 0; ch < 3; ++ch) writeCounter(ch, 0xffffffffu);
    }

    void writeStart(Word value) {
        regs[1] = value & 7;
        for (unsigned ch = 0; ch < 3; ++ch) {
            const auto count = remaining(ch);
            state.mask[ch] = value & (1u << ch) ? ~std::uint64_t{0} : 0;
            setCount(ch, count);
        }
    }

    void writeControl(unsigned ch, Word value) {
        const Word bits = value & (ch == 2 ? 0x03ffu : 0x013fu);
        control(ch) = bits;
        bus.pending(ch, (bits & underflow) != 0);
        bus.enabled(ch, (bits & 0x20) != 0);
        const Word mode = bits & 7;
        if (mode == state.mode[ch]) return;

        // Capture with the old divisor. Modes 0..4 divide the CPU clock
        // by 16, 64, 256, 1024 or 4096. The host advances the previous
        // shift by two on a transition to an unsupported clock source.
        const auto count = remaining(ch);
        state.mode[ch] = mode;
        state.shift[ch] = mode <= 4 ? 4 + 2 * mode : state.shift[ch] + 2;
        setCount(ch, count);
    }

    void writeCounter(unsigned ch, Word value) { setCount(ch, value); }

    Word readCounter(unsigned ch) {
        const auto count = remaining(ch);
        return count < 0 ? underflowReload(ch, count) : Word(count);
    }

    void tick(unsigned ch) {
        if (!state.mask[ch]) return;
        const auto count = remaining(ch);
        // Zero is visible for a whole timer tick. A callback landing
        // exactly on zero requests another wake-up without asserting IRQ.
        if (count < 0) underflowReload(ch, count);
        else schedule(ch, count);
    }

private:
    static constexpr Word underflow = 0x100;
    Registers& regs;
    Bus& bus;
    int clockRate;

    Word& reload(unsigned ch) { return regs[2 + 3 * ch]; }  // TCOR
    Word& control(unsigned ch) { return regs[4 + 3 * ch]; } // TCR

    // Running counters use an absolute tick as the base. Stopped counters
    // keep the remaining count in the same field, even if already overdue.
    std::uint64_t ticks(unsigned ch) const {
        return (bus.now() >> (state.shift[ch] & 63)) & state.mask[ch];
    }
    std::int64_t remaining(unsigned ch) const {
        return std::int64_t(state.base[ch] - ticks(ch));
    }
    void setCount(unsigned ch, std::int64_t count) {
        state.base[ch] = std::int64_t(count + ticks(ch));
        schedule(ch, count);
    }
    void schedule(unsigned ch, std::int64_t count) {
        if (!state.mask[ch]) return bus.request(ch, -1);
        // Use an unsigned shift even when a control write catches a late
        // timer. A long count is revisited at most one second from now.
        const auto cycles = std::uint64_t(count) << (state.shift[ch] & 63);
        bus.request(ch, int(std::clamp<std::int64_t>(std::int64_t(cycles), 0, clockRate)));
    }
    Word underflowReload(unsigned ch, std::int64_t count) {
        control(ch) |= underflow;
        bus.pending(ch, true);
        // Charge elapsed ticks once, including when a register read beats
        // the scheduled callback to the underflow.
        const auto next = std::max<std::int64_t>(0, reload(ch) + count);
        setCount(ch, next);
        return Word(next);
    }
};
} // namespace f355::cpu
