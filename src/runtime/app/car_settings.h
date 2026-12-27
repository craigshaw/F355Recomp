// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "profile.h"

namespace f355::app {
// USA F355DATA.SYS. Each entry is a named tuning preset.
struct CarSetup {
    std::string name;
    unsigned number = 0, colour = 0; // zero number denotes an empty slot
};

namespace car_settings {
constexpr size_t start = 0x168c, stride = 44, count = 16, checksum = start + stride * count;
constexpr size_t nameLimit = 12;
constexpr const char* colours[] = {"Red", "Yellow", "Dark grey", "White", "Green", "Orange",
                                   "Blue / red", "Teal / white"};

inline std::array<CarSetup, count> read(const File& system) {
    const auto& data = system.payload;
    require(data.size() == checksum + 2 && cardCrc(data.data(), checksum) == le16(data.data() + checksum),
            "Unexpected F355 system data or checksum");
    std::array<CarSetup, count> result;
    for (size_t i = 0; i < count; ++i) {
        const auto p = data.data() + start + i * stride;
        if (!p[16]) continue;
        require(p[16] == 1 && p[17] < 99 && p[18] < std::size(colours), "Unknown F355 car setting");
        auto end = std::find(p, p + nameLimit, 0);
        result[i] = {std::string(p, end), p[17] + 1u, p[18]};
    }
    return result;
}

// Work on a private image. Use the same name to edit, or a new name to
// create a stock setup. Never allocate a VMU file or change existing tuning.
inline void put(Image& card, const CarSetup& setup) {
    require(!setup.name.empty() && setup.name.size() <= nameLimit &&
            setup.name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == std::string::npos &&
            setup.number >= 1 && setup.number <= 99 && setup.colour < std::size(colours),
            "Unsupported car setting");
    auto system = inspect(card).system;
    const auto entries = read(system);
    auto& data = system.payload;
    size_t slot = checksum, empty = checksum;
    for (size_t i = 0; i < count; ++i) {
        const auto offset = start + i * stride;
        const auto begin = data.begin() + offset;
        if (entries[i].name == setup.name) {
            require(slot == checksum, "Ambiguous car setting name");
            slot = offset;
        } else if (empty == checksum && std::all_of(begin, begin + stride, [](Byte b){ return b == 0; }))
            empty = offset;
    }
    if (slot == checksum) {
        require(empty != checksum, "No empty car setting");
        slot = empty;
        std::copy(setup.name.begin(), setup.name.end(), data.begin() + slot);
        data[slot + 16] = 1;
    }
    data[slot + 17] = Byte(setup.number - 1);
    data[slot + 18] = Byte(setup.colour);
    const auto crc = cardCrc(data.data(), checksum);
    data[checksum] = Byte(crc);
    data[checksum + 1] = Byte(crc >> 8);
    updatePayload(card, system);
}
} // namespace car_settings
} // namespace f355::app
