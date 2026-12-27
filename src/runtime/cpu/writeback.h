// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace f355::cpu {
// 32-byte operand cache evictions, in 200 MHz CPU cycles. Console timings
// from the pinned Flycast sh4_cycles.cpp (Copyright 2023 flyinghead).
constexpr int writebackCycles(std::uint32_t addr, std::uint32_t flashSize) {
    if ((addr & 0xfc000000) == 0xe0000000) return 0;
    addr &= 0x1fffffff;
    switch (addr >> 26) {
    case 0:
        if (addr < 0x200000) return 198;
        if (addr < 0x200000 + flashSize) return 56;
        addr &= 0x1ffffff;
        if (addr >= 0x1000000) return 104;
        if (addr >= 0x700000) return 192;
        if (addr >= 0x600000 && addr < 0x600800) return 88;
        switch (addr >> 8) {
        case 0x5f68: case 0x5f69: return 10;
        case 0x5f6c: case 0x5f74: case 0x5f78: case 0x5f7c: return 24;
        case 0x5f70: return 56;
        }
        return 28;
    case 1: return 76;
    case 2: return 24;
    case 3: return 8;
    case 4: return addr & 0x1000000 ? 10 : addr & 0x800000 ? 18 : 14;
    case 5: return 104;
    case 6: return 28;
    default: return 0;
    }
}
} // namespace f355::cpu
