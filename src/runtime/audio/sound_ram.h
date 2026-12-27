// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../cpu/ram.h"
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace f355::audio {
constexpr std::uint32_t soundRamSize = 2 * 1024 * 1024;
constexpr std::uint32_t soundBase = 0x00800000;
constexpr std::uint32_t soundWindowSize = 4 * soundRamSize;

// The guarded SH-4 path admits three aliases of the 8 MiB wave window.
// The sound control and RTC registers immediately below it have side effects.
constexpr bool soundAccess(std::uint32_t address, unsigned size) {
    const auto region = address >> 29;
    const auto offset = (address & 0x1fffffffu) - soundBase;
    if (region != 0 && region != 4 && region != 5) return false;
    if (size != 1 && size != 2 && size != 4 && size != 8) return false;
    return offset <= soundWindowSize - size && !(address & (size == 8 ? 3 : size - 1));
}

// Only a pair of words can straddle a physical mirror.
inline bool readSound(const std::uint8_t* ram, std::uint32_t address, unsigned size,
                      std::uint64_t& value) {
    if (!soundAccess(address, size)) return false;
    const auto offset = address & (soundRamSize - 1);
    value = 0;
    if (offset + size <= soundRamSize) {
        std::memcpy(&value, ram + offset, size);
    } else {
        std::memcpy(&value, ram + offset, 4);
        std::memcpy(reinterpret_cast<std::uint8_t*>(&value) + 4, ram, 4);
    }
    return true;
}

inline bool writeSound(std::uint8_t* ram, std::uint32_t address, std::uint64_t value, unsigned size) {
    if (!soundAccess(address, size)) return false;
    const auto offset = address & (soundRamSize - 1);
    if (offset + size <= soundRamSize) {
        std::memcpy(ram + offset, &value, size);
    } else {
        std::memcpy(ram + offset, &value, 4);
        std::memcpy(ram, reinterpret_cast<const std::uint8_t*>(&value) + 4, 4);
    }
    return true;
}

// G2 uses physical addresses. Validate both complete spans before touching
// either buffer. Outside these windows the bus can target another device.
inline bool copySound(std::uint8_t* main, std::uint8_t* sound, std::uint32_t systemAddress,
                      std::uint32_t soundAddress, std::uint32_t bytes, bool toSystem) {
    constexpr std::uint32_t mainWindow = 0x04000000;
    const auto system = systemAddress - 0x0c000000u;
    const auto wave = (soundAddress & ~0x02000000u) - soundBase; // Area 0 mirror
    if ((system | wave | bytes) & 31u) return false;
    if (system >= mainWindow || bytes > mainWindow - system
        || wave >= soundWindowSize || bytes > soundWindowSize - wave) return false;

    auto m = system & (cpu::mainRamSize - 1);
    auto s = wave & (soundRamSize - 1);
    while (bytes) {
        const auto run = std::min({bytes, cpu::mainRamSize - m, soundRamSize - s});
        if (toSystem) std::memcpy(main + m, sound + s, run);
        else std::memcpy(sound + s, main + m, run);
        bytes -= run;
        m = (m + run) & (cpu::mainRamSize - 1);
        s = (s + run) & (soundRamSize - 1);
    }
    return true;
}
} // namespace f355::audio
