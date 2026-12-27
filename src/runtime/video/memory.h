// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../cpu/ram.h"
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace f355::video {
using Word = std::uint32_t;
using Wide = std::uint64_t;
using Byte = std::uint8_t;
constexpr Word ramSize = 8 * 1024 * 1024;
constexpr Word ramMask = ramSize - 1;
enum class Layout { other, linear, banked };

// Area 1 exposes the same bytes on two buses. In Area 4, each texture
// aperture has its own live bus selector. Polygon and YUV ports are separate.
constexpr Layout layout(Word address, Word mode0, Word mode1) {
    const auto segment = address >> 29;
    if (segment != 0 && segment != 4 && segment != 5) return Layout::other;
    switch ((address >> 24) & 31) {
    case 0x04: case 0x06: return Layout::linear;
    case 0x05: case 0x07: return Layout::banked;
    case 0x11: return mode0 == 1 ? Layout::banked : Layout::linear;
    case 0x13: return mode1 == 1 ? Layout::banked : Layout::linear;
    default: return Layout::other;
    }
}

constexpr bool aligned(Word address, unsigned size) {
    return (size == 1 || size == 2 || size == 4 || size == 8)
        && !(address & (size == 8 ? 3u : size - 1));
}

// The 32-bit view presents two 4 MiB banks. Their words alternate in
// physical memory. The two low bits still select a byte within a word.
constexpr Word offset(Word address, Layout view) {
    if (view == Layout::linear) return address & ramMask;
    return ((address & 0x003ffffcu) << 1) | ((address >> 20) & 4) | (address & 3);
}

// Borrow renderer-visible storage, including its texture write protection.
// Callers select a valid layout and check alignment before any side effects.
struct Memory {
    Byte* data;
    Word watchStart, watchEnd;
    bool& dirty;

    Word load(Layout view, Word address, unsigned bytes) const {
        Word value = 0;
        std::memcpy(&value, data + offset(address, view), bytes);
        return value;
    }

    void store(Layout view, Word address, Word value, unsigned bytes) const {
        if (view == Layout::banked) {
            // The watch uses the pre-interleave address, once per word.
            // The external 32-bit bus ignores byte writes.
            if (bytes == 1) return;
            const Word watched = address & ramMask;
            if (watched >= watchStart && watched < watchEnd) dirty = true;
        }
        std::memcpy(data + offset(address, view), &value, bytes);
    }

    Wide read(Layout view, Word address, unsigned size) const {
        if (size != 8) return load(view, address, size);
        const Word low = load(view, address, 4);
        return low | (Wide(load(view, address + 4, 4)) << 32);
    }

    void write(Layout view, Word address, Wide value, unsigned size) const {
        if (size != 8) return store(view, address, Word(value), size);
        store(view, address, Word(value), 4);
        store(view, address + 4, Word(value >> 32), 4);
    }

    // Store queues always submit an aligned 32-byte line.
    void line(Layout view, Word address, const Byte* bytes) const {
        address &= ramMask & ~31u;
        if (view == Layout::linear) {
            std::memcpy(data + address, bytes, 32);
            return;
        }
        for (Word i = 0; i < 32; i += 4) {
            Word value;
            std::memcpy(&value, bytes + i, 4);
            store(view, address + i, value, 4);
        }
    }

    // Both DMA engines transfer aligned words. Stop each contiguous copy at
    // the first physical wrap, even if the host maps a second virtual mirror.
    void transfer(Layout view, Word address, Byte* main, Word system, Word bytes, bool toMain) const {
        if (view == Layout::banked) {
            for (Word i = 0; i < bytes; i += 4) {
                if (toMain) cpu::storeRam(main, system + i, load(view, address + i, 4));
                else store(view, address + i, cpu::loadRam<Word>(main, system + i), 4);
            }
            return;
        }
        while (bytes) {
            const Word v = address & ramMask;
            const Word m = system & (cpu::mainRamSize - 1);
            const Word run = std::min({bytes, ramSize - v, cpu::mainRamSize - m});
            if (toMain) std::memcpy(main + m, data + v, run);
            else std::memcpy(data + v, main + m, run);
            bytes -= run;
            system += run;
            address += run;
        }
    }
};
} // namespace f355::video
