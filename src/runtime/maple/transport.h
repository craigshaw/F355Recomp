// SPDX-License-Identifier: GPL-2.0-or-later
// F355's port A and cards. Descriptor layout, absent-port replies
// and bus timing follow the pinned Flycast core/hw/maple/maple_if.cpp.
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>

namespace f355::maple {
using Byte = std::uint8_t;
using Word = std::uint32_t;
using Queue = std::vector<std::pair<Word, std::vector<Word>>>;
constexpr Word pad = 5;
constexpr Word ramSize = 0x1000000, ramBase = 0x0c000000;
constexpr Word maxWords = 256, maxDescriptors = 256;
constexpr Word clockHz = 200000000;

// For controlled comparisons keep both virtual cards on the wheel unless
// explicitly probing the reference Racing Controller's single expansion.
enum class PortA { standard, wheel, wheelA1, padVib };
constexpr Word attachments(PortA port) { return port == PortA::wheelA1 ? 1u : 3u; }
constexpr bool racing(PortA port) { return port == PortA::wheel || port == PortA::wheelA1; }
constexpr bool hasSecondCard(PortA port) { return port == PortA::standard || port == PortA::wheel; }
PortA wheelProbe();
Word vibration(const Word* request, Word bytes, Word* reply);

struct Traffic {
    std::uint64_t lists = 0, cards = 0, controllers = 0, missing = 0, cycles = 0;
    std::uint64_t delivered = 0, aborted = 0;
};

inline Word offset(Word address, Word bytes) {
    if ((address & 3) || address < ramBase || bytes > ramSize ||
        address - ramBase > ramSize - bytes)
        throw std::runtime_error("Maple DMA outside F355 RAM");
    return address - ramBase;
}

inline Word duration(Word sent, Word received) {
    // Truncate each direction separately, just like the reference clock.
    const auto clock = std::uint64_t(clockHz);
    const auto ticks = clock * sent / 250000 + clock * received / 92500;
    return ticks > clock ? clockHz : Word(ticks);
}

// Keep replies separate from guest RAM until the scheduled interrupt.
// The queue type is shared with the existing snapshot serializer.
template<class Transfer>
Word submit(const Byte* ram, Word start, Queue& replies, Traffic& stats, Transfer transfer,
            PortA port = PortA::standard) {
    if (!replies.empty() || (start & 31))
        throw std::runtime_error("Overlapping or unaligned Maple DMA");
    Word cursor = start, sent = 0, received = 0;
    auto next = [&]() {
        Word value;
        std::memcpy(&value, ram + offset(cursor, 4), 4);
        cursor += 4;
        return value;
    };
    for (Word i = 0; i < maxDescriptors; ++i) {
        const Word descriptor = next();
        const Word pattern = (descriptor >> 8) & 7;
        if (pattern == 0) {
            const Word bus = (descriptor >> 16) & 3;
            const Word words = 1 + (descriptor & 255);
            const Word address = next() & 0x1fffffe0;
            std::array<Word, maxWords> input, output;
            std::memcpy(input.data(), ram + offset(cursor, words * 4), words * 4);
            cursor += words * 4;
            const Word target = (input[0] >> 8) & 255;
            if ((input[0] >> 24) + 1 != words || (target >> 6) != bus)
                throw std::runtime_error("Invalid Maple frame header");
            const Word device = target & 63;
            Word bytes;
            if (bus == 0 && (device == 32 || device == 1 || (device == 2 && (attachments(port) & 2)))) {
                const Word slot = device == 32 ? pad : device - 1;
                bytes = transfer(slot, input.data(), words * 4, output.data());
                if (!bytes || bytes > sizeof(output) || (bytes & 3) ||
                    (output[0] >> 24) + 1 != bytes / 4)
                    throw std::runtime_error("Invalid native Maple reply");
                if (slot == pad) ++stats.controllers;
                else if (slot != 1 || port != PortA::padVib) ++stats.cards;
                // Start, parity and stop bytes in each direction.
                sent += words * 4 + 3;
                received += bytes + 3;
            } else {
                // Probing an empty socket still writes a result, with no wire time.
                output[0] = 0xffffffff;
                bytes = 4;
                ++stats.missing;
            }
            offset(address, bytes);
            replies.emplace_back(address, std::vector<Word>(output.begin(), output.begin() + bytes / 4));
        } else if (pattern == 3) {
            ++sent; // bus reset
        } else if (pattern != 7) {
            throw std::runtime_error("Unsupported F355 Maple pattern");
        }
        if (descriptor >> 31) {
            const Word delay = duration(sent, received);
            ++stats.lists;
            stats.cycles += delay;
            return delay;
        }
    }
    throw std::runtime_error("Unterminated F355 Maple DMA");
}

inline void complete(Byte* ram, Queue& replies, bool enabled, Traffic& stats) {
    if (enabled) {
        // Deserialization can restore a pending transfer. Check its bounds
        // again before trusting any of the restored destination addresses.
        for (const auto& item : replies) {
            if ((item.first & 31) || item.second.empty() || item.second.size() > maxWords)
                throw std::runtime_error("Invalid saved Maple reply");
            offset(item.first, Word(item.second.size() * 4));
        }
        for (const auto& item : replies)
            std::memcpy(ram + (item.first - ramBase), item.second.data(), item.second.size() * 4);
        ++stats.delivered;
    } else {
        ++stats.aborted;
    }
    replies.clear();
}

// The guest consumes the padded identification fields and both current
// ratings verbatim. Wheel values follow the pinned maple_racing_controller.
inline Word identify(Word header, Word bytes, Word* reply, PortA port = PortA::standard) {
    if (bytes != 4 || (header & 0xff00ff00) != 0x2000)
        throw std::runtime_error("Invalid F355 controller query");
    const Word address = 0x00200000 | (attachments(port) << 16) | ((header >> 8) & 0xff00);
    const Word command = header & 255;
    if (command == 3 || command == 4) {
        reply[0] = address | 7;
        return 4;
    }
    if (command != 1) throw std::runtime_error("Unsupported F355 controller query");
    reply[0] = address | 0x1c000005;
    reply[1] = 0x01000000;
    reply[2] = racing(port) ? 0xfe000700 : 0xfe060f00;
    reply[3] = reply[4] = 0;
    auto info = reinterpret_cast<Byte*>(reply + 5);
    info[0] = 0xff;
    info[1] = 0;
    std::memset(info + 2, ' ', 90);
    const char* name = racing(port) ? "Racing Controller" : "Dreamcast Controller";
    constexpr char brand[] = "Produced By or Under License From SEGA ENTERPRISES,LTD.";
    std::memcpy(info + 2, name, std::strlen(name));
    std::memcpy(info + 32, brand, sizeof(brand) - 1);
    reply[28] = racing(port) ? 0x022601b8 : 0x01f401ae;
    return 116;
}

// Check-only A2 Puru Puru Pack. Match the pinned maple_sega_purupuru
// register replies and keep all writes in memory, with no haptic output.
struct VibrationProbe {
    static constexpr Word function = 0x00010000;
    Word setting = 0, autoStop = 19;
    Word transfer(const Word* in, Word bytes, Word* out) {
        if (bytes < 4 || (in[0] & 0xff00) != 0x0200 || bytes != 4 * (1 + (in[0] >> 24)))
            throw std::runtime_error("Invalid A2 vibration query");
        const Word cmd = in[0] & 255;
        const Word address = 0x00020000 | ((in[0] >> 8) & 0xff00);
        out[0] = address | 7;
        if (cmd == 1 || cmd == 2) {
            identify(0x2001, 4, out);
            out[0] = address | (cmd == 1 ? 0x1c000005 : 0x30000006);
            out[1] = function;
            out[2] = 0x101;
            std::memcpy(reinterpret_cast<Byte*>(out) + 22, "Puru Puru Pack                ", 30);
            out[28] = 0x064000c8;
            if (cmd == 1) return 116;
            constexpr char extra[] = "Version 1.000,1998/11/10,315-6211-AH   ,Vibration Motor:1,Fm:4 - 30Hz,Pow:7     ";
            static_assert(sizeof(extra) == 81);
            std::memcpy(out + 29, extra, 80);
            return 196;
        }
        if (cmd == 3 || cmd == 4) return 4;
        if (bytes < 8 || in[1] != function) throw std::runtime_error("Invalid A2 vibration function");
        switch (cmd) {
        case 9: case 10:
            out[0] = address | 0x02000008;
            out[1] = function;
            out[2] = cmd == 9 ? setting : 0x3b07e010;
            return 12;
        case 11:
            out[0] = address | 0x03000008;
            out[1] = function;
            out[2] = 0;
            out[3] = (autoStop << 16) | 2;
            return 16;
        case 12:
            if (bytes < 16) break;
            autoStop = (in[3] >> 16) & 255;
            return 4;
        case 14:
            if (bytes < 12) break;
            setting = in[2];
            return 4;
        }
        throw std::runtime_error("Unsupported A2 vibration query");
    }
};
} // namespace f355::maple
