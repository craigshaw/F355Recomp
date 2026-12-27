// SPDX-License-Identifier: GPL-2.0-or-later
// USA startup layout and syscall ABI. See the pinned Flycast core/reios/reios.cpp
// for the reference machine state used by the accepted captures.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string_view>

namespace f355::boot {
using Byte = std::uint8_t;
using Word = std::uint32_t;

constexpr Word ramBytes = 0x1000000, flashBytes = 0x20000;
constexpr Word partitions[][2] = {
    {0x1a000, 0x2000}, {0x18000, 0x2000}, {0x1c000, 0x4000},
    {0x10000, 0x8000}, {0, 0x10000}
};
constexpr Word ipBytes = 0x8000, programBytes = 1601268;
constexpr Word entry = 0xac008300, systemId = 0x8c000068;
constexpr Word dmaEnd = 0x0c010000 + (programBytes / 2048) * 2048;
constexpr std::uint16_t trap = 0x085b;

// Keep the live opcode check so an absent or modified reset stub cannot
// start the compiled game.
inline std::uint16_t resetOpcode(const Byte* rom, Word bytes) {
    if (!rom || bytes < 2) return 0;
    return std::uint16_t(rom[0] | (Word(rom[1]) << 8));
}
constexpr Word systemVector = 0x0c001000, flashVector = 0x0c001004;
constexpr Word driveVector = 0x0c001006, miscVector = 0x0c001008;

inline void checkImages(std::string_view ip, std::string_view program) {
    if (ip.size() != ipBytes || program.size() != programBytes ||
        ip.substr(0x60, 16) != "1ST_READ.BIN    ")
        throw std::runtime_error("Invalid USA boot files");
}

inline void systemInfo(Byte* ram, const Byte* flash, const Byte* settings = nullptr) {
    auto dst = ram + 0x68;
    std::memset(dst, 0, 24);
    std::memcpy(dst, flash + 0x1a056, 8);
    std::memcpy(dst + 8, flash + 0x1a000, 5);
    // Only the initial handoff includes the eight bytes from the user block.
    if (settings) std::memcpy(dst + 16, settings, 8);
}

inline void install(Byte* ram, Word size, const Byte* flash, const Byte* settings,
                    std::string_view ip, std::string_view program) {
    checkImages(ip, program);
    if (size != ramBytes) throw std::runtime_error("Unexpected F355 RAM size");
    std::memset(ram, 0xff, ipBytes);
    constexpr Word vectors[][2] = {
        {0xb0, systemVector}, {0xb4, 0x0c001002}, {0xb8, flashVector},
        {0xbc, driveVector}, {0xc0, 0x0c0010f0}, {0xe0, miscVector}
    };
    for (const auto& v : vectors) {
        const Word address = 0x80000000 | v[1];
        std::memcpy(ram + v[0], &address, sizeof(address));
        std::memcpy(ram + (address & 0xffffff), &trap, sizeof(trap));
    }
    // Preserve the legacy host's checksum scratch area in full-RAM replays.
    // For this fixed trap layout its 98 signed halfwords always have this form.
    std::array<std::uint16_t, 98> scratch{};
    std::fill_n(scratch.begin(), 13, 0x7fff);
    scratch[13] = 0x5086;
    std::memcpy(ram + 0x3174, scratch.data(), sizeof(scratch));
    systemInfo(ram, flash, settings);
    std::memcpy(ram + 0x8000, ip.data(), ip.size());
    std::memcpy(ram + 0x10000, program.data(), program.size());
}

inline Word flashCall(Byte* flash, Byte* ram, Word command, Word arg, Word address, Word bytes) {
    if (command > 2) throw std::runtime_error("Unsupported F355 flash command");
    if (command == 0) {
        if (arg >= 5) return 0xffffffff;
        bytes = sizeof(partitions[0]);
    } else if (bytes > flashBytes || arg > flashBytes - bytes) {
        throw std::runtime_error("F355 flash transfer outside chip");
    }
    const Word region = address >> 29, offset = address & 0xffffff;
    if ((region != 0 && region != 4 && region != 5) ||
        (address & 0x1f000000) != 0x0c000000 || offset > ramBytes - bytes)
        throw std::runtime_error("F355 flash transfer outside RAM");
    if (command == 0)
        std::memcpy(ram + offset, partitions[arg], bytes);
    else if (command == 1)
        std::memcpy(ram + offset, flash + arg, bytes);
    else {
        // Flash programming can only clear bits.
        for (Word i = 0; i < bytes; ++i) flash[arg + i] &= ram[offset + i];
        return bytes;
    }
    return 0;
}
} // namespace f355::boot
