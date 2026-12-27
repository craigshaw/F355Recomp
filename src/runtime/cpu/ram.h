// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <cstring>

namespace f355::cpu {
constexpr std::uint32_t mainRamSize = 16 * 1024 * 1024;

// Only the three CPU aliases admitted by the compiled code. Device DMA
// and the host's additional physical mirrors have different rules.
constexpr bool inMainRam(std::uint32_t address) {
    const auto page = address >> 24;
    return page == 0x0c || page == 0x8c || page == 0xac;
}

// SH-4 double transfers require word alignment. Validate the full span
// before either half can take effect, especially at the end of an alias.
constexpr bool ramAccess(std::uint32_t address, unsigned bytes) {
    if (!inMainRam(address)) return false;
    if (bytes != 1 && bytes != 2 && bytes != 4 && bytes != 8) return false;
    const unsigned alignment = bytes == 8 ? 4 : bytes;
    return !(address & (alignment - 1)) && (address & (mainRamSize - 1)) <= mainRamSize - bytes;
}

// The operation guard has already admitted the width and address. Keep
// the raw bits of FP transfers and zero-extend narrow integer loads.
template<class T>
inline T loadRam(const std::uint8_t* ram, std::uint32_t address) {
    T value;
    std::memcpy(&value, ram + (address & (mainRamSize - 1)), sizeof(value));
    return value;
}

template<class T>
inline void storeRam(std::uint8_t* ram, std::uint32_t address, T value) {
    std::memcpy(ram + (address & (mainRamSize - 1)), &value, sizeof(value));
}

// Read the live little-endian word, including changes since compilation.
// The last aligned offset is 0xfffffe, so both bytes are in this mapping.
inline bool readOpcode(const std::uint8_t* ram, std::uint32_t pc, std::uint16_t& opcode) {
    if ((pc & 1) || !inMainRam(pc)) return false;
    opcode = loadRam<std::uint16_t>(ram, pc);
    return true;
}
} // namespace f355::cpu
