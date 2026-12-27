// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../app/car_settings.h"
#include "../app/driver_name.h"
#include "../app/installation.h"
#include "../boot/flash.h"

namespace f355::media::defaults {
using app::Byte;
using app::Bytes;
using app::cardCrc;

inline void word(Bytes& data, size_t offset, unsigned value) {
    data[offset] = Byte(value);
    data[offset + 1] = Byte(value >> 8);
}

// MK-0100 system save. The controller maps, stock leaderboards and initials
// are tables in the verified game program. No player progress or presets.
inline Bytes systemData(const std::string& program) {
    Bytes data(app::car_settings::checksum + 2);
    data[0] = data[4] = 15;
    data[10] = data[11] = 3;
    // Four ports per device, followed by six range settings, for two players.
    constexpr unsigned maps[] = {0x17cf0c, 0x17cf9c, 0x17d0e0};
    for (unsigned device = 0; device < 3; ++device) {
        const auto base = data.begin() + 0x14 + device * 256;
        for (unsigned port = 0; port < 4; ++port)
            std::copy_n(program.begin() + maps[device], 56, base + port * 60 + 4);
        for (unsigned axis = 0; axis < 6; ++axis) base[245 + 2 * axis] = 100;
    }
    std::copy_n(data.begin() + 0x14, 0x300, data.begin() + 0x318);
    data[0x314] = data[0x618] = 1;
    constexpr float levels[] = {0.5655254f, 0.5655254f, 1.0f, 0.5655254f};
    std::memcpy(data.data() + 0x620, levels, sizeof(levels));
    word(data, 0x630, 0x1519);
    word(data, 0x632, 0x0910);
    std::copy_n(program.begin() + 0x14b95c, 16, data.begin() + 0x634);
    data[0x64a] = data[0x64b] = data[0x64f] = data[0x650] = data[0x654] = 1;
    data[0x64e] = 128;
    data[0x651] = 2;

    // Four top fives per circuit. Time components are separate 16-bit
    // tables. Name pointers are relative to the program's SH-4 load address.
    constexpr unsigned times[] = {0x14b190, 0x14b118, 0x14b2f8, 0x14b2f8};
    constexpr unsigned names[] = {0, 5, 15, 20};
    for (unsigned track = 0; track < 12; ++track) {
        for (unsigned group = 0; group < 4; ++group) {
            for (unsigned rank = 0; rank < 5; ++rank) {
                auto row = data.begin() + 0x758 + 160 * track + 40 * group + 8 * rank;
                const auto time = times[group] + track * (group < 2 ? 10 : 20) + 2 * rank;
                std::copy_n(program.begin() + time, 2, row);
                if (!group) std::copy_n(program.begin() + 0x14b208 + 20 * track + 2 * rank, 2, row + 2);
                std::uint32_t address;
                std::memcpy(&address, program.data() + 0x14b03c + 4 * (names[group] + rank), 4);
                const auto offset = address - 0x0c010000u;
                app::require(offset <= program.size() - 4, "Invalid leaderboard table");
                std::copy_n(program.begin() + offset, 4, row + 4);
            }
        }
    }
    std::copy_n(data.begin() + 0x758, 0x780, data.begin() + 0xed8);
    for (unsigned i = 0; i < 5; ++i)
        std::copy_n(program.begin() + 0x14b4d8, 4, data.begin() + 0x165c + 8 * i);
    word(data, app::car_settings::checksum, cardCrc(data.data(), app::car_settings::checksum));
    return data;
}

constexpr unsigned block = 512, fat = 254 * block, directory = 253 * block;
constexpr Byte stamp[] = {0x20, 0, 1, 1, 0, 0, 0, 6}; // Saturday, 1 January 2000 (BCD)
constexpr unsigned end = 0xfffa, freeBlock = 0xfffc;

inline Bytes emptyCard() {
    Bytes card(256 * block);
    constexpr unsigned root = 255 * block;
    std::fill_n(card.begin() + root, 16, 0x55);
    std::copy_n(stamp, 8, card.begin() + root + 48);
    // The Maple storage query returns all twelve words, including the
    // reserved word before the 128-byte write phase.
    constexpr unsigned geometry[] = {255, 0, 255, 254, 1, 253, 13, 5, 200, 31, 0, 128};
    for (unsigned i = 0; i < std::size(geometry); ++i)
        word(card, root + 64 + 2 * i, geometry[i]);
    for (unsigned i = 0; i < 256; ++i)
        word(card, fat + 2 * i, i < 241 ? freeBlock : i >= 242 && i <= 253 ? i - 1 : end);
    return card;
}

// Match the game's descending VMU allocation order. Preserve the save
// transaction boundaries expected by the runtime's card write checks.
inline void addFile(Bytes& card, const std::string& program, bool player, const Bytes& payload) {
    const unsigned first = player ? 199 : 191, blocks = player ? 8 : 14;
    const unsigned entry = directory + (player ? 0 : 32);
    card[entry] = 0x33;
    card[entry + 1] = 0xff;
    word(card, entry + 2, first);
    std::copy_n(player ? "F355DATA.PLY" : "F355DATA.SYS", 12, card.begin() + entry + 4);
    std::copy_n(stamp, 8, card.begin() + entry + 16);
    word(card, entry + 24, blocks);

    Bytes file(blocks * block);
    app::require(payload.size() <= file.size() - 640, "VMU file too large");
    std::fill_n(file.begin(), 48, ' ');
    if (player) std::copy_n(" 0,000km  0p:---", 16, file.begin());
    else std::copy_n(program.begin() + 0x17ba18, 14, file.begin());
    std::copy_n(program.begin() + (player ? 0x17b9ca : 0x17ba2a), 26, file.begin() + 16);
    word(file, 64, 1);
    word(file, 66, 30);
    word(file, 72, unsigned(payload.size()));
    std::copy_n(program.begin() + (player ? 0x159448 : 0x159668), 544, file.begin() + 96);
    std::copy(payload.begin(), payload.end(), file.begin() + 640);
    word(file, 70, cardCrc(file.data(), 640 + payload.size()));
    for (unsigned i = 0; i < blocks; ++i) {
        const auto slot = first - i;
        std::copy_n(file.begin() + block * i, block, card.begin() + block * slot);
        word(card, fat + 2 * slot, i + 1 == blocks ? end : slot - 1);
    }
}

inline void create(const std::filesystem::path& game) {
    const auto program = app::checkedProgram(game);
    const auto system = game / "system";
    app::require(std::filesystem::create_directory(system), "System folder already exists");
    auto firmware = std::make_unique<boot::Firmware>();
    firmware->format(app::read(game / "IP.BIN", boot::ipBytes));
    auto save = [&](const char* name, const auto& data) {
        app::write(system / name, std::string(reinterpret_cast<const char*>(data.data()), data.size()));
    };
    save("console-flash.bin", firmware->flash);
    auto card = emptyCard();
    save(app::names[1], card);
    const app::PlayerData player(program.substr(0x1571cc, 64));
    addFile(card, program, true, player.initial(program));
    addFile(card, program, false, systemData(program));
    save(app::names[0], card);
    app::checkedSeeds(system);
}
} // namespace f355::media::defaults
