// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace f355::wheel {
enum class Mode { off, original, precision };
// The app selects the device before boot. Only the CPU thread touches the
// pending and delivered samples. Keep the original Maple bytes for menus.
inline Mode mode = Mode::off;
inline bool live = false;
struct Steering {
    int pending = 0, delivered = 0, current = 0;
    bool queued = false, received = false, valid = false;
    bool arrived = false, fresh = false, consumed = false;
    int command = 0;
    void queue(int x) { pending = x; queued = true; }
    void complete(bool enabled) {
        if (enabled && queued) { delivered = pending; received = arrived = true; }
        queued = false;
    }
    // The USA input task uses the packet already delivered at scanout.
    // A newer DMA can finish before the physics task consumes that input.
    void scanout() {
        current = delivered;
        valid = received;
        fresh = arrived;
        arrived = consumed = false;
    }
    bool controlled(int car) const { return consumed && car == command; }
    // A signed full-range axis maps to the game's original command limits.
    // Only refine the player's unmodified type-2 steering result. Preserve
    // overrides (e.g. AI) and leave the downstream handling alone.
    int refine(std::uint32_t player, int original) {
        if (!valid || (player & 0x1fffffffu) != 0x0c2a40e0u) return original;
        consumed = false;
        const int axis = ((current + 32768) >> 8) - 128;
        if (original != 258 * (axis == -128 ? -127 : axis)) return original;
        const int span = current < 0 ? 32768 : 32767;
        const int magnitude = current < 0 ? -current : current;
        const int value = (magnitude * 32766 + span/2) / span;
        // Witness a fresh Racing Controller packet actually consumed by
        // the player task. Never infer control from a matching RAM value alone.
        consumed = fresh;
        command = current < 0 ? -value : value;
        return command;
    }
};
inline Steering steering;

// Called only at the USA player's MOV R0,R2 after the steering routine.
// Preserve R0 and execute the checked instruction on both CPU paths.
template<auto Move, class State, class Memory>
auto takeCommand(State& s, Memory& m, bool delay) {
    const auto status = Move(s, m, delay);
    if (mode == Mode::precision && !delay)
        s.r[2] = static_cast<std::uint32_t>(steering.refine(s.r[8], static_cast<int>(s.r[2])));
    return status;
}
} // namespace f355::wheel
