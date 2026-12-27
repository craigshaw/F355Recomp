// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>

// Fixed Dreamcast peripheral ports. Width, writable bits and reset values
// follow the pinned SH-4 BSC, CPG, RTC, UBC and SCI implementations.
namespace f355::cpu::ports {
using Word = std::uint32_t;
struct Port { unsigned width; Word mask; Word initial = 0; };
constexpr Port ubc[] = {
    {4, ~0u}, {1, 15}, {2, 127}, {4, ~0u}, {1, 15}, {2, 127},
    {4, ~0u}, {4, ~0u}, {2, 0xc4c9}
};
constexpr Port bsc[] = {
    {4, 0x033efffd}, {2, 0x3ffd, 0x3ffc}, {4, 0x77777777, 0x77777777},
    {4, 0xfffeefff, 0xfffeefff}, {4, 0x07777777, 0x07777777}, {4, 0xf8bbffff},
    {2, 0xffff}, {2, 255}, {2, 255}, {2, 255}, {2, 0, 17}, {4, ~0u}, {2, 0xffff},
    {}, {}, {}, {4, 255}, {2, 15}, {2, 0xffff}
};
constexpr Port cpg[] = {{2, 0xfff}, {1, 255}, {1, 255}, {2, 255}, {1, 0x80}};
constexpr Port rtc[] = {
    {1, 0}, {1, 127}, {1, 127}, {1, 63}, {1, 7}, {1, 63}, {1, 31}, {2, 0xffff},
    {1, 255}, {1, 255}, {1, 0xbf}, {1, 0x87}, {1, 0xbf}, {1, 0x9f}, {1, 0x99}, {1, 255, 9}
};
constexpr Port sci[] = {
    {1, 255}, {1, 255, 255}, {1, 255}, {1, 255, 255}, {1, 0xf9, 0x84}, {1, 0}, {}, {1, 0x8f}
};

template<std::size_t N>
void reset(Word (&words)[N], const Port (&ports)[N]) {
    for (unsigned i = 0; i < N; ++i) words[i] = ports[i].initial;
}

template<bool Writing, class T, std::size_t N>
T access(Word (&words)[N], const Port (&ports)[N], Word address, T value) {
    const unsigned i = (address & 255) / 4;
    if ((address & 3) || i >= N || ports[i].width != sizeof(T)) return 0;
    if constexpr (Writing) {
        if (ports[i].mask) words[i] = value & ports[i].mask;
        return 0;
    }
    return T(words[i]);
}

constexpr Word cablePins(Word control, Word data, Word cable) {
    const auto pins = control & 15;
    const bool selected = (data & 15) == 2;
    return (cable << 8) | ((pins == 8 || (pins == 11 && !selected) || (pins == 12 && selected)) ? 3 : 0);
}
// The three active banks take callbacks only for ports with side effects.
// Their word arrays are also the snapshot format and the live DMA registers.
template<bool Writing, class T, class Start>
T dma(Word (&words)[17], Word address, T value, Start start) {
    const unsigned i = (address & 255) / 4;
    if (sizeof(T) != 4 || (address & 3) || i > 16) return 0;
    if constexpr (!Writing) return T(words[i]);
    if (i == 16) words[i] = value & 0x8307;
    else if (i % 4 == 3) start(i / 4, value);
    else words[i] = i % 4 == 2 ? value & 0xffffff : value;
    return 0;
}

template<bool Writing, class T, class Rebuild>
T interrupts(Word (&words)[5], Word address, T value, Rebuild rebuild) {
    const unsigned i = (address & 255) / 4;
    if (sizeof(T) != 2 || (address & 3) || i >= 4) return 0;
    if constexpr (!Writing) return T(words[i]);
    if (!i) words[i] = value & 0x4380;
    else if (words[i] != value) {
        words[i] = value;
        rebuild();
    }
    return 0;
}

template<class Timers>
Word timer(Timers& unit, Word (&words)[12], Word address, unsigned width, bool writing, Word value) {
    const unsigned i = (address & 255) / 4;
    if ((address & 3) || i >= 11) return 0; // No external capture pin.
    if (i < 2) {
        if (width != 1) return 0;
        if (!writing) return words[i];
        if (i == 0) words[i] = value & 1;
        else unit.writeStart(value);
        return 0;
    }
    const unsigned channel = (i - 2) / 3;
    const unsigned field = (i - 2) % 3;
    if (width != (field == 2 ? 2u : 4u)) return 0;
    if (!writing) return field == 1 ? unit.readCounter(channel) : words[i];
    if (field == 0) words[i] = value;
    else if (field == 1) unit.writeCounter(channel, value);
    else unit.writeControl(channel, value);
    return 0;
}
} // namespace f355::cpu::ports
