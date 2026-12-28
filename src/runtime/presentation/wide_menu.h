// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace f355::presentation {
// Older recordings retain their original cursor order.
inline bool lockWideMenu = false;

// On MK-0100 the Sound & Screen navigator and Wide renderer each load a
// pointer to a shared display-mode flag. Mode 1 skips the row and dims it.
// Redirect only these two data literals to the constant 1 in the Options
// table. Changing the shared flag itself would also change race cameras.
inline bool setWideRowLocked(std::uint8_t* ram, std::size_t size, bool locked) {
    constexpr std::size_t navigation = 0xac254, drawing = 0xac97c;
    constexpr std::uint32_t displayMode = 0x0c2a8ab8, one = 0x0c16e608;
    if (size < 0x16ecb0 + 4) return false;
    auto word = [ram](std::size_t offset) {
        std::uint32_t value;
        std::memcpy(&value, ram + offset, sizeof(value));
        return value;
    };
    const auto previous = locked ? displayMode : one;
    const auto next = locked ? one : displayMode;
    if (word(navigation) != previous || word(drawing) != previous ||
        word(0xac138) != 0x6012d146 || word(0xac890) != 0x6012d13a ||
        word(0x16ecb0) != 0x0c0ac880 || word(one - 0x0c000000) != 1)
        return false;
    std::memcpy(ram + navigation, &next, sizeof(next));
    std::memcpy(ram + drawing, &next, sizeof(next));
    return true;
}
} // namespace f355::presentation
