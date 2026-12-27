// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

namespace f355::cpu::systemBus {
using Word = std::uint32_t;
using Wide = std::uint64_t;
constexpr Word base = 0x005f6800;
constexpr Word count = 0x1500 / 4;
using Storage = Word[count];

enum class Window { mapped, system, graphics };

// Only claim complete accesses in the three CPU aliases admitted by the
// standalone guard. GD-ROM has its own byte-wide port inside the SB range.
constexpr Window window(Word address, unsigned size) {
    const auto segment = address >> 29;
    if (segment != 0 && segment != 4 && segment != 5) return Window::mapped;
    if ((size != 1 && size != 2 && size != 4 && size != 8) || (address & 3))
        return Window::mapped;
    const Word first = address & 0x1fffffffu;
    const Word end = first + size;
    if (first >= base && end <= 0x005f7d00 && (end <= 0x005f7000 || first >= 0x005f7100))
        return Window::system;
    if (first >= 0x005f8000 && end <= 0x005fa000 && size >= 4)
        return Window::graphics;
    return Window::mapped;
}

// Device callbacks operate on words even for narrow SB transfers. A pair
// can acknowledge an interrupt or start DMA, so never combine or reorder it.
template<class Read>
Wide readWords(Word address, unsigned size, Read read) {
    const Word low = read(address);
    if (size == 8) return low | (Wide(read(address + 4)) << 32);
    if (size == 1) return std::uint8_t(low);
    if (size == 2) return std::uint16_t(low);
    return low;
}

template<class Write>
void writeWords(Word address, Wide value, unsigned size, Write write) {
    if (size == 1) value = std::uint8_t(value);
    if (size == 2) value = std::uint16_t(value);
    write(address, Word(value));
    if (size == 8) write(address + 4, Word(value >> 32));
}

// The register image is shared with DMA, interrupts and the snapshot stream.
// Bindings are process-local and survive a reset or a restore.
class Bank {
    using Read = Word (*)(Word);
    using Write = void (*)(Word, Word);
    struct Port {
        Read onRead = nullptr;
        Write onWrite = nullptr;
        Word mask = 0;
        Word force = 0;
        bool readable = false;
        Word preserve = 0;
    };
    Storage& words;
    std::array<Port, count> ports{};
    static constexpr Word index(Word addr) { return ((addr - base) & 0xffffu) >> 2; }

    void data(Word addr, Word mask = ~0u, Word force = 0) {
        ports[index(addr)] = {nullptr, nullptr, mask, force, true};
    }
    void counter(Word addr) { data(addr, 0); }
    void writeOnly(Word addr) { ports[index(addr)].mask = ~0u; }

public:
    explicit Bank(Storage& storage) : words(storage) {}

    // Addresses below use the low 16 bits of the 0x005f register page.
    // Unassigned ports, including the empty FIFO status, read zero and
    // discard writes. Device adapters install their handlers after init.
    void init() {
        ports.fill({});
        std::fill_n(words, count, 0);

        // Channel 2 and sort DMA, arbitration and video bus selection.
        data(0x6800, 0x03ffffe0, 0x10000000);
        data(0x6804, 0x00ffffe0);
        for (Word a : {0x6810, 0x6814}) data(a, 0x07ffffe0, 0x08000000);
        for (Word a : {0x6818, 0x681c, 0x6840, 0x6884, 0x6888}) data(a, 1);
        data(0x6844, 0x1f);
        data(0x6848, 0xf);
        data(0x684c, 3);
        for (Word a : {0x6860, 0x6880, 0x689c}) counter(a);
        data(0x68a0, 0x80000000);
        for (Word a : {0x6940, 0x6950}) {
            data(a, 0x003fffff);
            data(a + 4, 0xf);
        }

        // Maple list address, trigger, system settings and progress.
        data(0x6c04, 0x1fffffe0);
        data(0x6c10, 1);
        data(0x6c80, 0xffff130f);
        data(0x6ce8, 1);
        for (Word a : {0x6c84, 0x6cf4, 0x6cf8, 0x6cfc}) counter(a);

        // G1 DMA, bus timing and protection.
        data(0x7404, 0x1fffffe0);
        data(0x7408, 0x01ffffff);
        data(0x740c, 1);
        for (Word a : {0x7480, 0x7484, 0x7488, 0x748c, 0x7490, 0x7494,
                       0x74a0, 0x74a4, 0x74b4, 0x74b8}) writeOnly(a);
        data(0x74b0);
        counter(0x74f4);
        counter(0x74f8);

        // G2 audio and three external channels share the same address masks.
        for (Word channel = 0; channel < 4; ++channel) {
            const Word a = 0x7800 + channel * 0x20;
            data(a, 0x1fffffe0);
            data(a + 4, 0x1fffffe0);
            data(a + 8, 0x81ffffe0);
            data(a + 12, 1);
            data(a + 16, 7);
            data(a + 20, 1);
            // Only the suspend request bit is writable. Keep the live idle flag.
            data(a + 28, 1);
            ports[index(a + 28)].preserve = ~1u;
            const Word progress = 0x78c0 + channel * 16;
            for (Word offset : {0, 4, 8}) counter(progress + offset);
        }
        counter(0x7880);
        data(0x7890);
        data(0x7894);
        data(0x7898, 8);
        data(0x789c, 8);

        // PowerVR DMA setup and progress. The machine binds the start port.
        data(0x7c00, 0x1fffffe0);
        data(0x7c04, 0x1fffffe0);
        data(0x7c08, 0x00ffffe0);
        for (Word a : {0x7c0c, 0x7c10, 0x7c14}) data(a, 1);
        writeOnly(0x7c80);
        for (Word a : {0x7cf0, 0x7cf4, 0x7cf8}) counter(a);
    }

    void reset(bool hard, Word& secondStatus) {
        if (hard) {
            std::fill_n(words, count, 0);
            words[index(0x689c)] = 0xb;    // SB revision
            words[index(0x7880)] = 0x12;   // G2 version
            words[index(0x74b0)] = 1;      // G1 system mode
            words[index(0x6880)] = 8;      // TA FIFO space
            words[index(0x7c80)] = words[index(0x74b8)] = words[index(0x78bc)] = 0x7f00;
        }
        words[index(0x6900)] = secondStatus = 0;
    }

    template<Word Address>
    void bind(Read read, Write write, bool readable = true) {
        static_assert(Address >= base && Address < base + sizeof(Storage) && !(Address & 3));
        ports[index(Address)] = {read, write, 0, 0, readable};
    }

    Word read(Word address) const {
        const auto i = index(address);
        if ((address & 3) || i >= count) return 0;
        const Port& port = ports[i];
        if (port.onRead) return port.onRead(address);
        return port.readable ? words[i] : 0;
    }

    void write(Word address, Word value) {
        const auto i = index(address);
        if ((address & 3) || i >= count) return;
        const Port& port = ports[i];
        if (port.onWrite) return port.onWrite(address, value);
        if (port.mask) words[i] = (words[i] & port.preserve) | (value & port.mask) | port.force;
    }
};
} // namespace f355::cpu::systemBus
