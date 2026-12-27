// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../cpu/onchip.h"
#include "f355_types.h"

namespace f355::onChip {
using cpu::onChip::contains;
extern cpu::onChip::Storage bytes;
u32 read(u32 address, u32 size);
void write(u32 address, u32 value, u32 size);

// The original map selects its handler once, then sends it two words.
// Recompute the offset for the second word even at the end of a bank.
inline u64 readWide(u32 address) {
    const u32 low = read(address, 4);
    return low | (u64(read(address + 4, 4)) << 32);
}
inline void writeWide(u32 address, u64 value) {
    write(address, u32(value), 4);
    write(address + 4, u32(value >> 32), 4);
}
} // namespace f355::onChip
