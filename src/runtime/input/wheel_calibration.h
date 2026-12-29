// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "controller.h"
#include <algorithm>

namespace f355::wheel {

// Coordinates follow the device profile's normalisation and direction.
// Steering has two independent spans so centre stays exactly zero.
struct AxisCalibration {
    static constexpr int minTravel = 6554, maxZone = 20;
    int low = 0, centre = 32768, high = 65535;
    int inner = 0, outer = 0;
    bool reverse = false;

    bool operator==(const AxisCalibration& b) const {
        return low==b.low && centre==b.centre && high==b.high &&
               inner==b.inner && outer==b.outer && reverse==b.reverse;
    }
    bool inverted(bool preset) const { return preset!=reverse; }
    bool valid(bool steering) const {
        return low>=0 && high<=65535 && high>low && high-low>=minTravel &&
               centre>=0 && centre<=65535 &&
               (!steering || (centre-low>=minTravel && high-centre>=minTravel)) &&
               inner>=0 && inner<=maxZone && outer>=0 && outer<=maxZone;
    }
    int scale(int distance, int span, int limit) const {
        const int range = span*(100-inner-outer);
        const int x = std::clamp(distance*100-span*inner,0,range);
        return int((std::int64_t(x)*limit + range/2)/range);
    }
    int steer(int x) const {
        const bool left = x<centre;
        const int span = left ? centre-low : high-centre;
        const int distance = std::abs(x-centre);
        return left!=reverse ? -scale(distance,span,32768) : scale(distance,span,32767);
    }
    unsigned pedal(int x) const {
        return scale(reverse ? high-x : x-low,high-low,65535);
    }
};

struct Calibration {
    std::array<AxisCalibration,3> axes{};
    bool operator==(const Calibration& b) const { return axes==b.axes; }
    static int position(const input::State& s, int axis) {
        return axis==0 ? s.steering+32768 : int(axis==1 ? s.throttle : s.brake);
    }
    input::State apply(input::State s) const {
        s.steering = axes[0].steer(position(s,0));
        s.throttle = axes[1].pedal(s.throttle);
        s.brake = axes[2].pedal(s.brake);
        return s;
    }
};

// Record travel on the monitor timer. The user can let go of the pedal
// or return the wheel to centre before reaching for Next.
struct RangeCapture {
    enum class Step { idle, left, right, pedal };
    Step step = Step::idle;
    // 0.5% steady band, 2% tolerance when returning to centre or rest.
    static constexpr int steadyBand = 328, returnBand = 1311;
    static constexpr std::uint64_t holdMs = 150;
    int anchor = 0, latest = 0, origin = 0, first = 0, peak = 0;
    std::uint64_t since = 0, last = 0;
    bool settled = false;

    bool active() const { return step!=Step::idle; }
    bool travelled() const { return std::abs(peak-origin)>=AxisCalibration::minTravel; }
    bool ready() const {
        return settled && (!active() || (travelled() && std::abs(latest-origin)<=returnBand));
    }
    void sample(int x, std::uint64_t now) {
        if (!last || now-last>holdMs) *this = {};
        if (!last || std::abs(x-anchor)>steadyBand) {
            anchor = x;
            since = now;
        }
        last = now;
        settled = now-since>=holdMs;
        // The anchor is only for detecting movement. Confirm the current
        // position even if the axis settled within the steady band.
        const int prior = latest;
        latest = x;
        if (!active()) return;
        // Require two readings to reach a position. A single spike must
        // neither set a lock nor spoil a genuine, shorter pedal range.
        if ((x<origin)!=(prior<origin) || (step==Step::right && (x<origin)==(first<origin))) return;
        const int reached = x<origin ? std::max(x,prior) : std::min(x,prior);
        if (std::abs(reached-origin)>std::abs(peak-origin)) peak = reached;
    }
    bool advance(bool steering, AxisCalibration& axis, std::uint64_t now) {
        if (!ready() || now-last>holdMs) return false;
        if (!active()) {
            origin = peak = latest;
            step = steering ? Step::left : Step::pedal;
        } else if (step==Step::left) {
            first = peak;
            peak = origin;
            step = Step::right;
        } else {
            auto result = axis;
            const int start = steering ? first : origin;
            result.low = std::min(start,peak);
            result.high = std::max(start,peak);
            result.reverse = start>peak;
            if (steering) result.centre = origin;
            if (!result.valid(steering)) return false;
            axis = result;
            *this = {};
        }
        return true;
    }
};
} // namespace f355::wheel
