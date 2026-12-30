// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "view.h"
#include <cstdint>
#include <cstring>
#include <cmath>

namespace f355::presentation {
// CPU thread only. The scene submitted at scanout used the preceding
// camera update. Changing its overlays from the new input flashes the
// wrong HUD for one frame on both press and release.
struct HeadLook {
    static constexpr int rear = 0x8000;
    int yaw = 0, turned = 0;
    int start = 0, target = 0, elapsed = 0, duration = 0;

    // One step per 60 Hz scanout, independent of rendering speed. Ease in
    // and out from the current pose even when the driver changes direction.
    int scanout(bool driving, bool behind, int side, View view) {
        const int previous = turned;
        turned = 0;
        if (!driving || behind) {
            *this = {};
            if (driving) yaw = rear;
            return previous;
        }
        if (yaw == rear) yaw = 0;
        // Keep the driver's wing in the game's visibility range on the
        // left and the rear edge of the passenger door out of view on the right.
        const int left = view == View::original ? 60 : view == View::wide ? 63 : 68;
        const int right = view == View::superwide ? 52 : 72;
        const int limit = side > 0 ? left : right;
        const int next = side * limit * 65536 / 360;
        if (next != target) {
            start = yaw;
            target = next;
            elapsed = 0;
            const float degrees = std::abs(target-start) * (360.f / 65536);
            duration = 1 + int(15 * std::sqrt(degrees / 65));
        }
        if (elapsed < duration) {
            const float t = float(++elapsed) / duration;
            yaw = start + int(std::lround((target-start) * t*t * (3-2*t)));
        }
        return previous;
    }
};
inline HeadLook headLook;

// USA camera setup at 0x0c02425c loads the signed local yaw into R4.
// Add the head turn before the game constructs the view and its inverse.
template<auto Load, class State, class Memory>
auto cameraYaw(State& s, Memory& m, bool delay) {
    const auto status = Load(s, m, delay);
    if (status != decltype(status)::Applied || delay || !headLook.yaw || s.r[0] != 0xaa)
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
        s.r[4] = ((s.r[4] + headLook.yaw + 0x8000u) & 0xffffu) - 0x8000u;
        headLook.turned = headLook.yaw;
    }
    return status;
}
} // namespace f355::presentation
