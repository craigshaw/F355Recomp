// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/audio/dma.h"
#include "../../src/runtime/audio/sound_ram.h"
#include <stdexcept>
#include <vector>

namespace {
using namespace f355::audio;
using Word = std::uint32_t;
using Bytes = std::vector<std::uint8_t>;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void waveAccess() {
    Bytes sound(soundRamSize, 0);
    std::uint64_t value = 0;
    constexpr auto bits = 0xfedcba9876543210ull;
    for (Word region : {0u, 0x80000000u, 0xa0000000u}) {
        for (Word bank = 0; bank < 4; ++bank) {
            const Word addr = region + 0x00800000 + bank * soundRamSize;
            for (unsigned size : {1u, 2u, 4u, 8u}) {
                check(writeSound(sound.data(), addr, bits, size), "valid sound write");
                check(readSound(sound.data(), 0xa0800000, size, value), "mirrored sound read");
                check(value == (bits & (~0ull >> (64 - 8 * size))), "narrow read");
            }
        }
    }
    check(writeSound(sound.data(), 0x009ffffc, bits, 8), "paired write");
    check(readSound(sound.data(), 0x80bffffc, 8, value) && value == bits, "paired read");
    check(readSound(sound.data(), 0xa0800000, 4, value) && value == 0xfedcba98, "upper word wraps");
    const auto before = sound;
    for (Word a : {0x007ffffcu, 0x00800002u, 0x00fffffcu, 0x01000000u, 0x02800000u,
                   0x20800000u, 0xc0800000u, 0xe0800000u, 0xfffffffcu}) {
        check(!readSound(sound.data(), a, 8, value), "invalid sound read");
        check(!writeSound(sound.data(), a, 0, 8), "invalid sound write");
    }
    check(!writeSound(sound.data(), 0x00800000, 0, 16) && sound == before, "rejected write effects");
}

void bulkCopy() {
    Bytes ram(f355::cpu::mainRamSize), sound(soundRamSize);
    for (Word i = 0; i < ram.size(); ++i) ram[i] = std::uint8_t((i >> 17) ^ (i * 31));
    for (Word i = 0; i < sound.size(); ++i) sound[i] = std::uint8_t((i >> 9) + i);
    for (bool reverse : {false, true}) {
        auto expected = reverse ? ram : sound;
        const auto source = reverse ? sound : ram;
        const Word n = soundRamSize + 128;
        // The two allocations wrap 32 bytes apart. The same sound bytes
        // can be reached twice in a single transfer.
        for (Word i = 0; i < n; ++i) {
            const auto m = (0x00ffffe0 + i) % ram.size();
            const auto s = (0x001fffc0 + i) % sound.size();
            if (reverse) expected[m] = source[s];
            else expected[s] = source[m];
        }
        check(copySound(ram.data(), sound.data(), 0x0dffffe0, 0x029fffc0, n, reverse), "copy mirrors");
        check((reverse ? ram : sound) == expected && (reverse ? sound : ram) == source, "copy content");
    }
    const auto oldRam = ram, oldSound = sound;
    auto copy = [&](Word system, Word wave, Word len) {
        return copySound(ram.data(), sound.data(), system, wave, len, false);
    };
    check(!copy(0x0fffffe0, 0x00800000, 64), "system span");
    check(!copy(0x0c000000, 0x00ffffe0, 64), "wave span");
    check(!copy(0x0c000000, 0x00700000, 32), "register destination");
    check(!copy(0x0bffffe0, 0x00800000, 32), "non-system source");
    check(!copy(0x0c000004, 0x00800000, 32) && !copy(0x0c000000, 0x00800000, 33), "alignment");
    check(!copy(0x0c000000, 0x00800000, 0xffffffe0), "wrapping length");
    check(oldRam == ram && oldSound == sound, "rejected copy effects");
    check(copy(0x0fffffe0, 0x00ffffe0, 32), "last line");
}

struct Machine {
    Word wave = 0x00800000, system = 0x0c000000, len = 0, dir = 0, enable = 0, status = 0, suspend = 0x11;
    int copies = 0, interrupts = 0;
    Word delay = 0;
    Dma channel() { return {wave, system, len, dir, enable, status, suspend}; }
    void copy(Word src, Word dst, Word bytes, bool reverse) {
        check(src == system && dst == wave && bytes == (len & 0x7fffffffu), "copy arguments");
        check(reverse == (dir == 1) && !(status & 1) && suspend == 0x11, "copy order");
        ++copies;
    }
    void schedule(Word cycles) {
        check(status == 1 && suspend == 1 && copies == 1, "schedule after copy");
        delay = cycles;
    }
    void interrupt() {
        check(!status && !len && suspend == 0x11, "publish registers before IRQ");
        ++interrupts;
    }
};

void completion() {
    Machine m;
    m.len = 128;
    m.channel().start(1, m);
    m.enable = 1;
    m.channel().start(0, m);
    check(!m.copies && !m.interrupts, "disabled and unrequested starts");
    m.channel().start(1, m);
    check(m.copies == 1 && m.interrupts == 1 && !m.delay && m.enable, "512 cycles immediate");
    check(m.wave == 0x00800080 && m.system == 0x0c000080, "immediate advance");
    check(m.channel().poll(true) == 1 && m.status == 2, "busy latch");
    check(m.channel().poll(true) == 0 && !m.status, "release latch");
    m.channel().start(1, m);
    check(m.copies == 1 && m.interrupts == 2 && m.enable, "zero length completion");

    Machine pending;
    pending.len = 160;
    pending.dir = pending.enable = 1;
    pending.channel().start(1, pending);
    check(pending.delay == 640 && !pending.interrupts && pending.wave == 0x00800000, "deferred");
    check(pending.channel().poll(true) == 1 && pending.channel().poll(false) == 1, "poll while active");
    pending.channel().start(1, pending);
    check(pending.copies == 1, "duplicate start");
    auto resumed = pending;
    resumed.len = 0x80000040;
    resumed.channel().complete(resumed);
    check(resumed.wave == 0x00800040 && resumed.system == 0x0c000040 && !resumed.enable,
          "completion reads live length and disable bit");
    check(resumed.copies == 1 && resumed.interrupts == 1, "restore never repeats copy");
}
} // namespace

int main() {
    waveAccess();
    bulkCopy();
    completion();
}
