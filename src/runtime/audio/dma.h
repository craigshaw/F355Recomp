// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace f355::audio {
// Borrow the live G2 words. The registers and the scheduler deadline are
// already in the machine snapshot, including transfers awaiting completion.
struct Dma {
    using Word = std::uint32_t;
    Word& sound;
    Word& system;
    Word& length;
    Word& direction;
    Word& enable;
    Word& status;
    Word& suspend;

    static constexpr Word cyclesPerByte = 4; // 16-bit G2 at 25 MHz, CPU at 200 MHz
    static constexpr Word disableAfter = 0x80000000u;

    Word poll(bool interruptPending) {
        // Preserve the host's extra busy indication on the first poll
        // with the completion IRQ pending. The next poll clears the latch.
        if (interruptPending && !(status & 2)) {
            status |= 2;
            return 1;
        }
        status &= ~2u;
        return status;
    }

    template<class Bus>
    void start(Word value, Bus& bus) {
        if (!(value & 1) || (status & 1) || enable != 1) return;
        const Word bytes = length & ~disableAfter;
        // Bytes become visible immediately. Only the completion is delayed.
        if (bytes) bus.copy(system, sound, bytes, direction == 1);
        status = 1;
        suspend &= ~0x10u;
        const Word cycles = bytes * cyclesPerByte;
        if (cycles <= 512) complete(bus);
        else bus.schedule(cycles);
    }

    template<class Bus>
    void complete(Bus& bus) {
        // Software can change the registers while the interrupt is pending.
        // Use their values at completion, including the auto-disable bit.
        const Word bytes = length & ~disableAfter;
        enable = (length & disableAfter) ? 0 : 1;
        system += bytes;
        sound += bytes;
        status = 0;
        length = 0;
        suspend |= 0x10;
        bus.interrupt();
    }
};
} // namespace f355::audio
