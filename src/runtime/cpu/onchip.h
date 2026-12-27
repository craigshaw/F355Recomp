// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <cstring>

namespace f355::cpu::onChip {
constexpr unsigned bankSize = 4096;
using Storage = std::array<std::uint8_t, 2 * bankSize>;

constexpr bool contains(std::uint32_t address) {
    return (address & 0xfc000000u) == 0x7c000000u;
}

// The low twelve bits select a byte. OIX changes the address bit that
// selects the bank without moving the contents of either bank.
constexpr unsigned offset(std::uint32_t address, bool oix) {
    const unsigned bank = (address >> (oix ? 25 : 13)) & 1;
    return bank * bankSize + (address & (bankSize - 1));
}

// Called for one bus operation after the CPU guard or device map has
// selected this region. A double transfer is two independent word accesses.
inline std::uint32_t read(const Storage& ram, std::uint32_t address, unsigned size,
                          bool enabled, bool oix) {
    if (!enabled || (size != 1 && size != 2 && size != 4) || (address & (size - 1))) return 0;
    std::uint32_t value = 0;
    std::memcpy(&value, ram.data() + offset(address, oix), size);
    return value;
}

inline void write(Storage& ram, std::uint32_t address, std::uint32_t value, unsigned size,
                  bool enabled, bool oix) {
    if (!enabled || (size != 1 && size != 2 && size != 4) || (address & (size - 1))) return;
    std::memcpy(ram.data() + offset(address, oix), &value, size);
}
} // namespace f355::cpu::onChip
