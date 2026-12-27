// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../cpu/real_time_clock.h"

namespace f355::audio {
constexpr std::uint32_t soundRegisters = 0x00700000;
constexpr std::uint32_t clockRegisters = 0x00710000;

// The CPU guard admits P0, P1 and P2. Include the Area 0 mirror, but
// leave a pair spanning two devices to the original map as a unit.
constexpr bool registerAccess(std::uint32_t address, unsigned size) {
    const auto segment = address >> 29;
    if (segment != 0 && segment != 4 && segment != 5) return false;
    if (size != 1 && size != 2 && size != 4 && size != 8) return false;
    if (address & (size == 8 ? 3 : size - 1)) return false;
    const auto physical = address & 0x1dffffffu;
    return physical - soundRegisters <= 0x8000u - size
        || physical - clockRegisters <= 12u - size;
}

// SH-4 side of the audio interface. Only byte and halfword transactions
// reach the sound chip. Its ARM core has a separate internal register view.
struct Registers {
    using Word = std::uint32_t;
    using Wide = std::uint64_t;
    Word display = 0;
    Word armReset = 0;
    cpu::RealTimeClock rtc;

    void reset() { display = armReset = 0; }

    template<class Chip>
    Word readPort(Word address, bool byte, Chip& chip) const {
        const Word offset = address & 0x7fff;
        if (address & 0x10000) return rtc.read(offset);
        if (offset == 0x2c00) return byte ? armReset : (display << 8) | armReset;
        if (byte && offset == 0x2c01) return display;
        return chip.read(offset, byte);
    }

    template<class Chip>
    void writePort(Word address, Word value, bool byte, Chip& chip) {
        const Word offset = address & 0x7fff;
        if (address & 0x10000) {
            rtc.write(offset, value);
        } else if (offset == 0x2c00) {
            if (!byte) display = (value >> 8) & 0xff;
            armReset = value & 1;
            chip.enableArm(armReset == 0);
        } else if (byte && offset == 0x2c01) {
            display = value;
        } else {
            chip.write(offset, std::uint16_t(value), byte);
        }
    }

    // Paired accesses can have side effects on both halves. Issue low first.
    template<class Chip>
    Wide read(Word address, unsigned size, Chip& chip) const {
        const Word low = readPort(address, size == 1, chip);
        if (size == 8) return low | (Wide(readPort(address + 4, false, chip)) << 32);
        return size == 1 ? std::uint8_t(low) : low;
    }

    template<class Chip>
    void write(Word address, Wide value, unsigned size, Chip& chip) {
        writePort(address, size == 1 ? std::uint8_t(value) : Word(value), size == 1, chip);
        if (size == 8) writePort(address + 4, Word(value >> 32), false, chip);
    }
};
} // namespace f355::audio
