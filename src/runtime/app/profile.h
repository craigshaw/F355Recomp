// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../saves/card.h"
#include <algorithm>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace f355::app {
using saves::Byte;
using saves::Image;
using Bytes = std::vector<Byte>;
using Pair = std::array<Image, 2>;
constexpr const char* names[] = {"MK-0100_vmu_save_A1.bin", "vmu_save_A2.bin"};
constexpr char magic[] = "F355VM01";

inline void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

inline unsigned le16(const Byte* p) {
    return p[0] | unsigned(p[1]) << 8;
}

inline std::uint16_t cardCrc(const Byte* data, size_t size) {
    unsigned crc = 0;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i] << 8;
        for (int j = 0; j < 8; ++j)
            crc = (crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0);
    }
    return std::uint16_t(crc);
}

struct File {
    Bytes payload;
    std::string description;
    std::vector<unsigned> writes;
};
struct Directory {
    File player, system;
    std::map<std::string, File> laps;
    bool populated() const { return !player.payload.empty(); }
};

// Course suffixes from the USA game's Driving Data directory table.
inline bool lapName(const std::string& name) {
    static constexpr const char* courses[] = {
        "MTG", "SZS", "MNZ", "SGO", "SZK", "LNG", "MRN", "ATL", "NUR", "LAG", "SEP", "FIO"
    };
    if (name.size() != 12 || name.compare(0, 9, "F355DATA.") != 0) return false;
    for (auto course : courses)
        if (name.compare(9, 3, course) == 0) return true;
    return false;
}

inline Directory inspect(const Image& card) {
    auto root = card.data() + 255 * 512;
    const unsigned geometry[] = {255, 0, 255, 254, 1, 253, 13};
    require(std::all_of(root, root + 16, [](Byte b){return b == 0x55;}), "Invalid card header");
    for (int i = 0; i < 7; ++i)
        require(le16(root + 64 + i * 2) == geometry[i], "Unsupported card layout");
    Directory dir;
    bool used[200]{};
    for (unsigned pos = 241 * 512; pos < 254 * 512; pos += 32) {
        auto entry = &card[pos];
        if (!*entry) continue;
        const std::string name(reinterpret_cast<const char*>(entry + 4), 12);
        bool player = name == "F355DATA.PLY";
        bool lap = lapName(name);
        if (!player && !lap && name != "F355DATA.SYS") continue;
        auto& file = lap ? dir.laps[name] : (player ? dir.player : dir.system);
        unsigned count = le16(entry + 24), block = le16(entry + 2);
        bool validCount = lap ? (count >= 2 && count <= 200) : count == (player ? 8 : 14);
        require(*entry == 0x33 && file.payload.empty() && validCount,
                "Invalid F355 save directory");
        Bytes bytes;
        for (unsigned i = 0; i < count; ++i) {
            require(block < 200 && !used[block], "Broken F355 save chain");
            used[block] = true;
            file.writes.push_back(block);
            auto p = &card[block * 512];
            bytes.insert(bytes.end(), p, p + 512);
            block = le16(&card[254 * 512 + block * 2]);
        }
        require(block == 0xfffa, "Unterminated F355 save");
        file.writes.push_back(pos / 512);
        file.writes.push_back(254);
        const auto p = bytes.data();
        unsigned size = le16(p + 72) | le16(p + 74) << 16;
        require(le16(p + 64) == 1 && le16(p + 68) == 0 && size && size <= bytes.size() - 640,
                "Invalid F355 save size");
        const unsigned expected = le16(p + 70);
        bytes[70] = bytes[71] = 0;
        require(cardCrc(p, 640 + size) == expected, "F355 save checksum failed");
        file.description.assign(reinterpret_cast<const char*>(p), 16);
        file.description.erase(file.description.find_last_not_of(" ") + 1);
        file.description.erase(0, file.description.find_first_not_of(" "));
        file.payload.assign(p + 640, p + 640 + size);
    }
    require(dir.populated() == !dir.system.payload.empty(), "Incomplete player and system file pair");
    return dir;
}

// Repack a payload from inspect() into the same slots on a private image.
// The validated chain ends with two metadata writes. Leave the directory,
// FAT, icon and final block padding intact, including on fragmented cards.
inline void updatePayload(Image& card, const File& file) {
    constexpr size_t header = 640;
    Bytes bytes(header + file.payload.size());
    require(file.writes.size() >= 4 && bytes.size() <= (file.writes.size() - 2) * 512 &&
            std::all_of(file.writes.begin(), file.writes.end() - 2, [](unsigned b) { return b < 200; }),
            "Invalid VMU blocks");
    auto at = [&](size_t offset) { return 512 * file.writes[offset / 512] + offset % 512; };
    for (size_t i = 0; i < header; ++i) bytes[i] = card[at(i)];
    require(le16(&bytes[72]) == file.payload.size() && le16(&bytes[74]) == 0, "Changed VMU payload size");
    std::copy(file.payload.begin(), file.payload.end(), bytes.begin() + header);
    bytes[70] = bytes[71] = 0;
    const auto vms = cardCrc(bytes.data(), bytes.size());
    bytes[70] = Byte(vms);
    bytes[71] = Byte(vms >> 8);
    for (size_t i = 0; i < bytes.size(); ++i) card[at(i)] = bytes[i];
}

// Each possible write starts on a distinct data block. PLY requires a
// following SYS write. Settings and individual laps can stand alone.
struct Transactions {
    std::map<unsigned, std::vector<unsigned>> sequences;
    size_t next = 0;
    unsigned first = 0, phases = 0, reads = 0;
    explicit Transactions(const Directory& dir) {
        if (dir.populated()) {
            const auto& system = dir.system.writes;
            sequences.emplace(system.front(), system);
            auto& both = sequences[dir.player.writes.front()];
            both = dir.player.writes;
            both.insert(both.end(), system.begin(), system.end());
        }
        for (const auto& lap : dir.laps)
            sequences.emplace(lap.second.writes.front(), lap.second.writes);
    }
    void event(unsigned cmd, unsigned address, unsigned request, unsigned reply) {
        if (cmd == 11) {
            require(request == 12 && reply == 524, "Invalid card read");
            ++reads;
        } else if (cmd == 12 || cmd == 13) {
            unsigned phase = phases % 5;
            if (!next && !phase) first = address >> 24;
            auto it = sequences.find(first);
            require(it != sequences.end(), "Unrecognised card write");
            const auto& blocks = it->second;
            unsigned block = blocks[next];
            require(cmd == (phase == 4 ? 13 : 12) && address == (block << 24 | phase << 8)
                    && request == (phase == 4 ? 12 : 140) && reply == 4, "Incomplete card write");
            ++phases;
            if (phase == 4) next = (next + 1) % blocks.size();
        }
    }
    bool complete(unsigned readCount, unsigned writes, unsigned commits, bool resumed = false) const {
        return (reads || resumed) && reads == readCount && commits == phases / 5 && writes == 4 * commits
            && next == 0 && phases % 5 == 0;
    }
};
} // namespace f355::app
