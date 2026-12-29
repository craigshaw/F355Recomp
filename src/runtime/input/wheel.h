// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "controller.h"
#include "wheel_command.h"
#include "wheel_calibration.h"
#include <algorithm>

namespace f355::wheel {
struct Profile {
    // The first trial uses one combined DirectInput device. Buttons are
    // numbered from one, as in the portable probe. Zero means unbound.
    unsigned vendor = 0x0eb7, product = 6, buttons = 108;
    unsigned steeringAxis = 0, throttleAxis = 1, brakeAxis = 5;
    bool invertSteering = false, invertThrottle = true, invertBrake = true;
    unsigned down = 6, up = 5, confirm = 0, back = 0, start = 0;

    bool matches(unsigned vid, unsigned pid, unsigned count) const {
        return vendor == vid && product == pid && (!buttons || buttons == count);
    }
    unsigned button(unsigned index) const {
        return !index ? 0 : index == down ? input::Down : index == up ? input::Up :
               index == confirm ? input::A : index == back ? input::B :
               index == start ? input::Start : 0;
    }
};

struct Axis {
    std::int32_t low = 0, high = 65535;
    unsigned normalise(std::int32_t value, bool invert) const {
        const std::int64_t span = std::int64_t(high) - low;
        if (span <= 0) return 0;
        const auto x = std::clamp(value, low, high);
        const auto offset = invert ? std::int64_t(high) - x : std::int64_t(x) - low;
        return unsigned((offset * 65535 + span/2) / span);
    }
};

inline unsigned direction(unsigned hat) {
    if (hat >= 36000) return 0;
    constexpr unsigned directions[]{input::Up, input::Right, input::Down, input::Left};
    return directions[((hat + 4500) / 9000) % 4];
}

struct Mapping {
    Profile profile;
    Axis axes[8];
    input::State sample(const std::int32_t* values, unsigned buttons, unsigned hat) const {
        auto value = [&](unsigned i, bool invert) { return axes[i].normalise(values[i], invert); };
        return {buttons | direction(hat),
                int(value(profile.steeringAxis,profile.invertSteering)) - 32768,
                value(profile.throttleAxis,profile.invertThrottle),
                value(profile.brakeAxis,profile.invertBrake)};
    }
};

// Keep latest axes and retain discrete pulls across game polls. A press
// and release between polls must still produce one edge and one release.
// Never replay stale shifts after a stop, focus loss or long stall.
struct Feed {
    static constexpr std::uint64_t staleMs = 100;
    bool ready = false;
    std::uint64_t time = 0, centredSince = 0;
    input::State last{};
    unsigned pressed = 0;
    std::array<unsigned,8> pulls{};
    unsigned count = 0;
    bool releasing = false;

    void clear() { *this = {}; }
    void press(unsigned key) {
        if (!ready) return;
        if (key == input::Up || key == input::Down) {
            if (count < pulls.size()) pulls[count++] = key;
            else clear();
        } else pressed |= key;
    }
    // Only for a previously validated device returning from our own
    // Settings dialog. Use fresh axes, never replay old values or shifts.
    bool resume(input::State state, std::uint64_t now, const Calibration& calibration = {}) {
        if (placeholder(state)) return false;
        state = calibration.apply(state);
        clear();
        state.buttons = 0;
        time = now;
        last = state;
        ready = true;
        return ready;
    }
    // A device can deliver placeholder axis midpoints on acquisition.
    // Require a continuous interval of neutral readings before enabling it.
    static bool placeholder(const input::State& state) {
        return std::abs(state.steering)<=1 && state.throttle>=32767 && state.throttle<=32768
            && state.brake>=32767 && state.brake<=32768;
    }
    void update(input::State state, std::uint64_t now, const Calibration& calibration = {}) {
        if (now - time > staleMs) clear();
        if (!ready && placeholder(state)) { clear(); return; }
        state = calibration.apply(state);
        time = now;
        if (!ready) {
            const bool neutral = std::abs(state.steering) <= 3277 && state.throttle <= 655 &&
                                 state.brake <= 655 && !state.buttons;
            if (!neutral) centredSince = 0;
            else if (!centredSince) centredSince = now;
            else if (now - centredSince >= 150) ready = true;
        }
        last = state;
    }
    input::State consume(std::uint64_t now) {
        if (now - time > staleMs) clear();
        if (!ready) return {};
        auto result = last;
        result.buttons |= pressed;
        pressed = 0;
        if (releasing) releasing = false;
        else if (count) {
            result.buttons |= pulls[0];
            for (unsigned i = 1; i < count; ++i) pulls[i-1] = pulls[i];
            --count;
            releasing = true;
        }
        return result;
    }
};
} // namespace f355::wheel
