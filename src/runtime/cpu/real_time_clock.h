// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace f355::cpu {
// Dreamcast seconds since 1950. The scheduler owns the fractional second.
// Keep both words at their original snapshot widths, including the latch.
struct RealTimeClock {
    using Word = std::uint32_t;
    Word writeEnabled = 0;
    Word seconds = 0;

    void tick() { ++seconds; }

    Word read(Word offset) const {
        if (offset == 0) return seconds >> 16;
        if (offset == 4) return seconds & 0xffff;
        return 0;
    }

    void write(Word offset, Word value) {
        if (offset == 8) {
            writeEnabled = value & 1;
        } else if (writeEnabled && offset == 4) {
            seconds = (seconds & 0xffff0000u) | (value & 0xffff);
        } else if (writeEnabled && offset == 0) {
            seconds = (seconds & 0xffff) | (value << 16);
            writeEnabled = 0;
        }
    }
};
} // namespace f355::cpu
