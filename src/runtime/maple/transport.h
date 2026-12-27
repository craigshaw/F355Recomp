// SPDX-License-Identifier: GPL-2.0-or-later
// F355's single pad and two cards. Descriptor layout, absent-port replies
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
constexpr Word pad = 5, attachments = 3;
constexpr Word ramSize = 0x1000000, ramBase = 0x0c000000;
constexpr Word maxWords = 256, maxDescriptors = 256;
constexpr Word clockHz = 200000000;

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
Word submit(const Byte* ram, Word start, Queue& replies, Traffic& stats, Transfer transfer) {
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
            if (bus == 0 && (device == 32 || device == 1 || device == 2)) {
                const Word slot = device == 32 ? pad : device - 1;
                bytes = transfer(slot, input.data(), words * 4, output.data());
                if (!bytes || bytes > sizeof(output) || (bytes & 3) ||
                    (output[0] >> 24) + 1 != bytes / 4)
                    throw std::runtime_error("Invalid native Maple reply");
                if (slot == pad) ++stats.controllers;
                else ++stats.cards;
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

// Standard port A controller with A1 and A2 attached. The guest consumes
// the padded identification fields and the two current ratings verbatim.
inline Word identify(Word header, Word bytes, Word* reply) {
    if (bytes != 4 || (header & 0xff00ff00) != 0x2000)
        throw std::runtime_error("Invalid F355 controller query");
    const Word address = 0x00230000 | ((header >> 8) & 0xff00);
    const Word command = header & 255;
    if (command == 3 || command == 4) {
        reply[0] = address | 7;
        return 4;
    }
    if (command != 1) throw std::runtime_error("Unsupported F355 controller query");
    reply[0] = address | 0x1c000005;
    reply[1] = 0x01000000;
    reply[2] = 0xfe060f00;
    reply[3] = reply[4] = 0;
    auto info = reinterpret_cast<Byte*>(reply + 5);
    info[0] = 0xff;
    info[1] = 0;
    std::memset(info + 2, ' ', 90);
    constexpr char name[] = "Dreamcast Controller";
    constexpr char brand[] = "Produced By or Under License From SEGA ENTERPRISES,LTD.";
    std::memcpy(info + 2, name, sizeof(name) - 1);
    std::memcpy(info + 32, brand, sizeof(brand) - 1);
    reply[28] = 0x01f401ae;
    return 116;
}
} // namespace f355::maple
