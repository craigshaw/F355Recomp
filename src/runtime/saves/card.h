// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace f355::saves {
using Word = std::uint32_t;
using Byte = std::uint8_t;
using Image = std::array<Byte, 256 * 512>;

// Maple words as seen by the Dreamcast, after the host bus swaps them.
// The game owns file allocation, directory entries and save payloads.
struct Card {
    static constexpr Word storage = 0x02000000, screen = 0x04000000, clock = 0x08000000;
    Image data{};
    std::array<Byte, 192> lcd{};
    std::uint32_t reads = 0, writes = 0, blocks = 0;
    std::uint32_t pending = 0, next = 0;
    bool idle() const { return next == 0; }

    static void require(bool condition) {
        if (!condition) throw std::runtime_error("Invalid or unsupported F355 memory card request");
    }

    // Returns byte length, including the Maple response header.
    Word transfer(const Word* in, Word bytes, Word* out, Word slot) {
        require(in && out && slot < 2 && bytes >= 4 && bytes <= 1024 && !(bytes & 3));
        const Word count = bytes / 4 - 1;
        const Word command = in[0] & 255, recipient = (in[0] >> 8) & 255;
        require((in[0] >> 24) == count && recipient == (1u << slot));
        auto reply = [&](Word status, Word words = 0) {
            out[0] = status | ((in[0] >> 8) & 0xff00) | (recipient << 16) | (words << 24);
            return (words + 1) * 4;
        };
        if (command == 1) {
            require(!count);
            out[1] = storage | screen | clock;
            out[2] = 0x403f7e7e;
            out[3] = 0x00100500;
            out[4] = 0x00410f00;
            auto* info = reinterpret_cast<Byte*>(out + 5);
            info[0] = 255;
            info[1] = 0;
            std::memset(info + 2, ' ', 90);
            constexpr char name[] = "Visual Memory";
            constexpr char brand[] = "Produced By or Under License From SEGA ENTERPRISES,LTD.";
            std::memcpy(info + 2, name, sizeof(name) - 1);
            std::memcpy(info + 32, brand, sizeof(brand) - 1);
            out[28] = 0x0082007c;
            return reply(5, 28);
        }
        if (command == 3 || command == 4) {
            require(idle() && !count);
            return reply(7);
        }
        require(count >= 1);
        const Word fn = in[1];
        if (command == 10) {
            require(count <= 2);
            out[1] = fn;
            if (fn == storage) {
                std::memcpy(out + 2, data.data() + 255 * 512 + 64, 24);
                return reply(8, 7);
            }
            require(fn == screen && count == 2 && !in[2]);
            out[2] = 0x02101f2f;
            return reply(8, 2);
        }
        if (command == 13) {
            require(fn == storage && idle() && count <= 2);
            return reply(7);
        }
        if (command == 14) {
            require(fn == clock && count == 2);
            return reply(7);
        }
        require(count >= 2);
        const Word address = in[2];
        if (fn == screen) {
            require(command == 12 && count == 50 && address == 0);
            std::memcpy(lcd.data(), in + 3, lcd.size());
            return reply(7);
        }
        // Partition, phase and big-endian 16-bit block number on the wire.
        require(fn == storage && !(address & 0x00ff00ff));
        const Word block = address >> 24, phase = (address >> 8) & 255;
        if (command == 11) {
            require(count == 2 && phase == 0);
            out[1] = fn;
            out[2] = address;
            std::memcpy(out + 3, data.data() + block * 512, 512);
            ++reads;
            return reply(8, 130);
        }
        require(command == 12 && count == 34 && phase == next && (!next || block == pending));
        pending = block;
        std::memcpy(data.data() + block * 512 + phase * 128, in + 3, 128);
        ++writes;
        if (++next == 4) { next = 0; ++blocks; }
        return reply(7);
    }
};
} // namespace f355::saves
