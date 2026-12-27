// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>

namespace f355::presentation {
// Sample the host's completed render frames. Unsigned deltas also work
// across the SDL millisecond timer and frame counter rollovers.
struct FrameRate {
    std::uint32_t startMs = 0, startFrame = 0;
    float fps = 0;
    bool ready = false;

    void update(std::uint32_t ms, std::uint32_t frame) {
        const auto elapsed = ms - startMs;
        if (elapsed < 500) return;
        fps = (frame - startFrame) * 1000.f / elapsed;
        startMs = ms;
        startFrame = frame;
        ready = true;
    }
};
} // namespace f355::presentation
