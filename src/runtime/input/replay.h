// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "controller.h"
#include "plan.h"
#include "../presentation/view.h"
#include <new>
#include <string>
#include <vector>

namespace f355::input {

// Keep actual port A changes in memory, including the intro pulse.
// No filesystem access or game instruction hooks on the input path.
class Replay {
    using View = presentation::View;
    std::size_t nextView = 0;
    std::string data;
    State held{};
    std::uint64_t last = 0, origin = 0;
    std::uint32_t count = 0;
    bool lost = false, active = false, playback = false;
    std::uint64_t clock = 0, signature = 0, rolling = 14695981039346656037ull;

    // Divergence detector, independent of host wall time.
    void mix(std::uint64_t word) { rolling = (rolling ^ word) * 1099511628211ull; }

    void word(std::uint32_t n) {
        for (unsigned i = 0; i < 4; ++i) data.push_back(char((n >> (8*i)) & 255));
    }

public:
    // A camera change affects the game code that runs after this scanout.
    // Keep its frame relative to the same origin as the input recording.
    using ViewChanges = std::vector<std::array<unsigned,2>>;
    View initialView = View::wide;
    ViewChanges views;

    void start(bool verifying = false, std::uint64_t afterFrame = 0, View view = View::wide) {
        *this = Replay{};
        initialView = view;
        origin = afterFrame;
        active = true;
        playback = verifying;
        if (!playback) {
            data.assign("F355MN02");
            word(0);
        }
    }

    View viewAtScanout(View requested) {
        if (!active || lost) return requested;
        const auto frame = clock + 1;
        if (playback) {
            if (nextView < views.size() && views[nextView][0] == frame)
                return View(views[nextView++][1]);
        } else if (requested != (views.empty() ? initialView : View(views.back()[1]))) {
            try { views.push_back({unsigned(frame),unsigned(requested)}); }
            catch (const std::bad_alloc&) { lost = true; }
        }
        return requested;
    }

    // Plan rows are one-based. A load can land between a scanout and
    // the next controller poll. Row 1 owns that partial interval.
    std::uint64_t actionFrame(std::uint64_t frame) const {
        return origin ? frame - origin + 1 : frame;
    }

    // A normal close can arrive partway through a scanout. Compare only
    // through the last frame boundary, where bounded playback will stop.
    void scanout(std::uint64_t frame, std::uint32_t pc, std::uint64_t cycles) {
        if (!active) return;
        frame -= origin;
        if (frame != clock + 1 || frame > maxFrames) lost = true;
        mix(frame);
        mix(pc);
        mix(cycles);
        clock = frame;
        signature = rolling;
    }

    std::uint64_t frames() const { return clock; }
    std::uint64_t fingerprint() const { return signature; }
    bool failed() const { return lost; }
    bool verifying() const { return playback; }

    void sample(std::uint64_t frame, State state, std::uint64_t cycles = 0) {
        if (!active || lost) return;
        frame = actionFrame(frame);
        mix(frame);
        mix(cycles);
        mix(state.buttons);
        mix(std::uint32_t(state.steering));
        mix(state.throttle);
        mix(state.brake);
        if (playback || frame == last) return;
        if (frame < last || frame > maxFrames) { lost = true; return; }
        last = frame;
        if (state.buttons == held.buttons && state.steering == held.steering
                && state.throttle == held.throttle && state.brake == held.brake) return;
        // Grow on demand. A failed allocation must not interrupt driving.
        if (data.capacity() - data.size() < 24) {
            try { data.reserve(data.size() + 24); }
            catch (const std::bad_alloc&) { lost = true; return; }
        }
        held = state;
        word(std::uint32_t(frame));
        word(state.buttons);
        word(0); // no screenshot or memory captures
        word(std::uint32_t(state.steering));
        word(state.throttle);
        word(state.brake);
        ++count;
    }

    std::string plan() const {
        if (lost || !active || playback) return {};
        // Watching the intro or resuming without touching the controls
        // still needs an explicit neutral plan to keep playback scripted.
        if (!count) {
            if (!origin && !clock) return {};
            auto neutral = data;
            neutral.resize(12 + 24, 0);
            neutral[8] = neutral[12] = 1;
            return neutral;
        }
        auto result = data;
        for (unsigned i = 0; i < 4; ++i) result[8+i] = char((count >> (8*i)) & 255);
        return result;
    }
};

// Started before the hardware thread, read after it has joined.
inline Replay liveReplay;
} // namespace f355::input
