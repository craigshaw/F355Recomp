// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <cstring>

namespace f355::presentation {
// CPU thread only. The scene submitted at scanout used the preceding
// camera update. Changing its overlays from the new input flashes the
// wrong HUD for one frame on both press and release.
struct RearCamera {
    bool requested = false;
    bool turned = false;

    bool scanout(bool held) {
        const bool previous = turned;
        turned = false;
        requested = held;
        return previous;
    }
};
inline RearCamera rearCamera;

// USA camera setup at 0x0c02425c loads the signed local yaw into R4.
// Apply a half turn before the game constructs the view and its inverse.
template<auto Load, class State, class Memory>
auto cameraYaw(State& s, Memory& m, bool delay) {
    const auto status = Load(s, m, delay);
    if (status != decltype(status)::Applied || delay || !rearCamera.requested || s.r[0] != 0xaa)
        return status;
    // Only the current cockpit camera attached to the player's car.
    // Exterior shots can share the rolling start task.
    const auto word = [&](std::uint32_t offset) {
        std::uint32_t value;
        std::memcpy(&value, m.ctx.ram + offset, sizeof(value));
        return value;
    };
    const auto camera = word(0x2a83c0);
    const auto offset = camera - 0x0c000000u;
    if (s.r[11] == camera && offset <= 0x01000000 - 0x84 && word(offset + 0x80) == 0x0c2a8454) {
        s.r[4] = (s.r[4] & 0xffffu) - 0x8000u;
        rearCamera.turned = true;
    }
    return status;
}
} // namespace f355::presentation
