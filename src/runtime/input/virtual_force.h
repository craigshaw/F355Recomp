// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace f355::wheel::force {

struct Mix {
    int road = 50, kerb = 50, impact = 50, damping = 20;
    bool valid() const {
        return road>=0 && road<=100 && kerb>=0 && kerb<=100
            && impact>=0 && impact<=100 && damping>=0 && damping<=100;
    }
};

// One completed USA physics update. Keep the game's units until mixing.
struct Front {
    float lateral = 0, load = 0, response = 0;
    std::int16_t slip = 0;

    bool valid() const {
        return std::isfinite(lateral) && std::abs(lateral) <= 20000
            && std::isfinite(load) && load >= 0 && load <= 20000
            && std::isfinite(response) && response >= 0 && response <= 1;
    }
};

struct Sample {
    std::uint32_t tick = 0;
    int steering = 0, kph = 0;
    Front front[2]{};
    int counter = 0, contact = 0, angle = 0;

    bool valid() const {
        return steering >= -32766 && steering <= 32766 && kph >= 0 && kph <= 500
            && front[0].valid() && front[1].valid() && counter >= 0 && counter <= 30;
    }
};

// Positive is right in the virtual steering coordinates. These numbers
// have no motor polarity, physical torque scale or device lifetime.
struct Result {
    const char* state;
    float tyre = 0, centre = 0, damping = 0, impact = 0;
    float target = 0, output = 0;
    bool hit = false, clipped = false, limited = false;
    float relief = 0, guarded = 0;
    bool collision = false;
};

class Model {
    bool primed = false;
    std::uint32_t tick = 0;
    std::uint64_t time = 0;
    int counter = 0, speed = 0, remaining = 0, protection = 0;
    float position = 0, kick = 0, previous = 0;

public:
    static constexpr float fullScale = 2400.f;
    static constexpr float maxStep = .375f; // per game tick, independent of rendering
    static constexpr float impactStep = .12f;
    static constexpr int impactTicks = 12;
    static constexpr unsigned timeoutMs = 100;

    Result stop(const char* reason) {
        *this = {};
        return {reason}; // Immediate zero, including any outstanding impact.
    }

    Result update(const Sample& s, std::uint64_t nowMs, const Mix* mix = nullptr) {
        if (!s.valid() || (mix && !mix->valid())) return stop("invalid");
        const float x = s.steering / 32766.f;
        Result r{"active"};
        if (!primed || s.tick != tick + 1u || nowMs < time || nowMs - time > timeoutMs) {
            // Prime from the current position and contact state. Never derive
            // velocity or a new impact across a pause, stall or discontinuity.
            r = stop(!primed ? "prime" : s.tick != tick + 1u ? "tick" : "timeout");
        } else {
            // The game has already reduced lateral force for slip. Fade
            // near rest and when the entire front axle unloads. Both wheels
            // can retain a large lateral term even at zero combined load.
            const auto& a = s.front[0];
            const auto& b = s.front[1];
            const float support = std::min(1.f, (a.load + b.load) / 80.f);
            r.tyre = (a.lateral + b.lateral) * .5f / fullScale * support * std::min(1.f, s.kph / 6.f);
            // Approximate the loss of steering trail at large front slip.
            // Only ease resistance, leaving countersteer and low speeds alone.
            // The game's response factor is already in the lateral forces.
            if (s.kph > 30 && x * r.tyre < 0) {
                const float degrees = (std::abs(int(a.slip)) + std::abs(int(b.slip))) * (180.f / 65536);
                const float t = std::clamp((degrees - 5.f) / 7.f, 0.f, 1.f);
                r.relief = .25f * t*t*(3 - 2*t) * std::min(1.f, (s.kph - 30) / 30.f)
                    * std::min(1.f, std::abs(x) * 4.f);
                r.tyre *= 1.f - r.relief;
            }
            const float slow = std::max(0.f, 1.f - s.kph / 12.f);
            r.centre = -.10f * x * slow;
            // Live driving uses the motion between consecutive 60 Hz samples.
            // Leave the original low-speed model intact for reference replays.
            r.damping = mix ? -.08f * (mix->damping / 100.f) * std::clamp(20.f * (x - position), -1.f, 1.f)
                            : -std::clamp(1.2f * (x - position), -.10f, .10f) * slow;

            // Wall event only. The Jump Pack selector can repeat other
            // effects for seconds. The angle sign is an experimental cue.
            const bool wall = s.counter == 30 && counter != 30 && (s.contact & 0x60);
            if (wall && s.angle && speed > s.kph) {
                r.hit = true;
                kick = (s.angle > 0 ? -1.f : 1.f) * std::min(.15f, .005f * (speed - s.kph));
                remaining = 4;
            }
            if (remaining) r.impact = kick * (.25f * remaining--);
            if (mix) r.impact *= mix->impact / 100.f;
            r.target = r.tyre + r.centre + r.damping + r.impact;
            // A collision can spike the tyre term several ticks later. Car
            // contacts can also shed speed without setting the wall flag.
            if (wall || speed - s.kph >= 15) protection = impactTicks;
            r.guarded = r.target;
            if (protection) {
                --protection;
                r.collision = true;
                const float excess = std::abs(r.target) - .24f;
                if (excess > 0)
                    r.guarded = std::copysign(.24f + .06f * excess / (.06f + excess), r.target);
            }
            const float bounded = std::clamp(r.guarded, -1.f, 1.f);
            r.clipped = bounded != r.guarded;
            const float step = r.collision ? impactStep : maxStep;
            r.output = std::clamp(bounded, previous - step, previous + step);
            // Never carry a pre-impact load through a reversal or above the guard.
            if (r.collision) {
                r.output = std::clamp(r.output, -.30f, .30f);
                if (r.output * bounded <= 0) r.output = 0;
            }
            r.limited = r.output != bounded;
        }
        primed = true;
        tick = s.tick;
        time = nowMs;
        position = x;
        speed = s.kph;
        counter = s.counter;
        previous = r.output;
        return r;
    }
};

} // namespace f355::wheel::force
