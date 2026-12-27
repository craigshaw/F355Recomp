// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace f355::presentation {
// Set once before starting the guest. Historical input plans and recordings
// depend on the original cursor order and frame timing.
inline bool localMenus = true;

// USA MK-0100 reads the network capability before drawing the main menu.
// Its own row updater sets Network Race and Home Page to disabled, so
// drawing, both directions of navigation and selection stay in sync.
inline bool offlineMenu(std::uint8_t* ram, std::size_t size) {
    constexpr std::size_t available = 0x1f1c8c;
    if (!localMenus || size < available + 4) return false;
    auto word = [ram](std::size_t offset) {
        std::uint32_t value;
        std::memcpy(&value, ram + offset, sizeof(value));
        return value;
    };
    // Require the menu's query and table, plus matching references from
    // the query and initialization routine. Leave bootstrap RAM alone.
    if (word(available) != 1 || word(0x3a0c4) != 0x0c0a38a0 ||
        word(0x3a0c8) != 0x0c18b0e8 || word(0xa38b0) != 0x0c1f1c8c ||
        word(0xa3d8c) != 0x0c1f1c8c) return false;
    std::memset(ram + available, 0, 4);
    return true;
}
} // namespace f355::presentation
