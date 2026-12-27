// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace f355::input {
// A plan can change the controls at most once per scanout.
inline constexpr std::uint32_t maxFrames = 1000000;

// Validate both developer plans and embedded recordings with the same
// decoder. The caller owns the stream and checks for trailing bytes.
template<class Read, class Emit>
unsigned readActions(Read read, Emit emit) {
    char magic[8];
    if (!read(magic, 8) || (std::memcmp(magic, "F355MN01", 8) && std::memcmp(magic, "F355MN02", 8)))
        throw std::runtime_error("Invalid menu plan");
    const unsigned version = magic[7] - '0';
    auto word = [&]() {
        unsigned char b[4];
        if (!read(b, 4)) throw std::runtime_error("Truncated menu plan");
        return std::uint32_t(b[0]) | std::uint32_t(b[1]) << 8 |
               std::uint32_t(b[2]) << 16 | std::uint32_t(b[3]) << 24;
    };
    const auto count = word();
    if (!count || count > maxFrames) throw std::runtime_error("Menu plan action limit");
    std::uint32_t last = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto frame = word(), buttons = word(), flags = word();
        std::int64_t steering = 0;
        std::uint32_t throttle = 0, brake = 0;
        if (version == 2) {
            const auto raw = word();
            steering = raw >= 0x80000000u ? std::int64_t(raw)-0x100000000LL : raw;
            throttle = word();
            brake = word();
        }
        if (frame <= last || frame > maxFrames || buttons > 65535 || flags > 3 ||
                steering < -32768 || steering > 32767 || throttle > 65535 || brake > 65535)
            throw std::runtime_error("Invalid menu action");
        emit(frame, buttons, flags, std::int32_t(steering), throttle, brake);
        last = frame;
    }
    return version;
}
} // namespace f355::input
