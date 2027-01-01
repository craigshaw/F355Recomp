// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "wheel_preferences.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <ostream>
#include <string_view>
#include <stdexcept>

namespace f355::wheel::force {

// Only live, foreground Precision driving can publish a usable sample.
struct Signal {
    static constexpr std::uint64_t freshMs = 50;
    std::uint64_t time = 0;
    std::uint32_t tick = 0;
    float value = 0;
    bool controlled = false, atRest = false;
    std::uint64_t frame = 0;
    int impactDip = 0;
    float road = 0, kerb = 0; // Signed detail, mixed before the final device ramp.
    bool stationary = false;

    bool fresh(std::uint64_t now) const {
        return controlled && std::isfinite(value) && std::abs(value) <= 1.f
            && impactDip>=0 && impactDip<=100
            && std::isfinite(road) && std::abs(road)<=1.f
            && std::isfinite(kerb) && std::abs(kerb)<=1.f
            && !(impactDip && (road || kerb))
            && now >= time && now - time < freshMs;
    }
};

// Access under the wheel input lock. A stop cannot be overwritten by a
// subsequent good scanout, even if both arrive between two worker polls.
struct Link {
    Signal latest;
    unsigned generation = 0;
    bool requested = false, locked = false;
    unsigned drivingTicks = 0;
    std::uint64_t drivingMs = 0, lastMovingMs = 0;
    static constexpr unsigned settleTicks = 8;
    bool testReady = false, pulse = false;
    std::uint32_t triggerTick = 0;

    // Replacing an effect during uninterrupted driving discards every
    // command and requires a new handover, but keeps the driving clock.
    void restartEffect() {
        ++generation;
        requested = testReady = pulse = false;
        drivingTicks = 0;
        latest = {};
    }
    void cancel(bool emergency = false) {
        restartEffect();
        lastMovingMs = 0;
        locked |= emergency;
    }
    void publish(Signal s) {
        if (!s.fresh(s.time)) { cancel(); return; }
        if (requested && (!latest.fresh(s.time) || s.tick != latest.tick + 1u)) cancel();
        latest = s;
    }
    // Driving only. The input reader has already verified a neutral
    // acquisition. A pause or missed publication starts a fresh sequence.
    // A held pedal at the lights must not lose feedback for the whole race.
    void drive(Signal s, std::uint64_t now, bool enabled) {
        if (!enabled || locked || !s.fresh(now)) { cancel(); return; }
        if (drivingTicks && (!latest.fresh(s.time) || s.tick!=latest.tick+1u ||
                             s.frame!=latest.frame+1u)) cancel();
        // Count only contiguous, moving player updates. A straight with
        // zero force counts, time in Settings or on the grid does not.
        if (lastMovingMs && !s.stationary && s.time-lastMovingMs<Signal::freshMs)
            drivingMs += s.time-lastMovingMs;
        lastMovingMs = s.stationary ? 0 : s.time;
        latest = s;
        if (drivingTicks<settleTicks) ++drivingTicks;
        requested = drivingTicks==settleTicks;
    }
    bool arm(std::uint64_t now, bool neutral) {
        if (locked || requested || !neutral || !latest.atRest || !latest.fresh(now)) return false;
        requested = true;
        return true;
    }
    bool trigger(std::uint64_t now, bool neutral) {
        if (!testReady || !requested || locked || pulse || !neutral ||
            !latest.atRest || !latest.fresh(now)) return false;
        triggerTick = latest.tick;
        pulse = true;
        return true;
    }
};

// inputOnly locks feedback after a confirmed stop and successful cleanup.
// A fault also requires retiring the device reader.
enum class Event { none, armed, stopped, inputOnly, fault };

// The worker owns this object and the device. The device lease is finite
// even if the worker gets stuck. Repeated worker polls never renew it.
class Output {
    enum class Phase { idle, reading, waitingTick, armed };
    Phase phase = Phase::idle;
    unsigned generation = 0;
    std::uint32_t tick = 0;
    std::uint64_t time = 0;
    int previous = 0;

public:
    static constexpr unsigned durationUs = 40000;
    static constexpr int maxGain = 100, maxPeak = 10000;
    static constexpr int peak = 200, step = 20; // Stationary tester only.
    const char* reason = "";
    bool idle() const { return phase == Phase::idle; }
    bool armed() const { return phase == Phase::armed; }
    int command() const { return previous; }

    template<class Device>
    Event stop(Device& device, bool fault = false, const char* why = nullptr) {
        const bool close = phase != Phase::idle;
        if (!close && !fault && !why) return Event::none;
        *this = {};
        reason = why ? why : "cancelled";
        if (close && !device.close()) { reason = "close"; fault = true; }
        return fault ? Event::fault : Event::stopped;
    }

    template<class Device>
    Event service(Device& device, const Link& link, std::uint64_t now, bool neutral, int signedGain) {
        const auto& s = link.latest;
        if (!link.requested || link.locked) return stop(device);
        if (!signedGain || signedGain < -40 || signedGain > 40 || !s.fresh(now))
            return stop(device,false,"gain or stale signal");
        const int target = std::clamp(int(std::lround(s.value * (100 * signedGain))), -peak, peak);
        return serviceTarget(device,link,now,neutral,target,step);
    }

    template<class Device>
    Event serviceTarget(Device& device, const Link& link, std::uint64_t now, bool neutral,
                        int target, int rise, bool recovering = false) {
        const auto& s = link.latest;
        if (!link.requested || link.locked) return stop(device);
        if (!s.fresh(now)) return stop(device,false,"stale signal");
        if (target < -maxPeak || target > maxPeak || rise < 1 || rise > maxPeak/10)
            return stop(device,true,"invalid output request");
        // Stationary tests retain their strict rest gate. Normal driving
        // creates a zero effect only after a continuous live handover.
        if (!armed() && link.drivingTicks!=Link::settleTicks && (!neutral || !s.atRest))
            return stop(device,false,"not at rest");
        if (phase == Phase::idle) {
            reason = "";
            generation = link.generation;
            time = s.time;
            phase = Phase::reading;
            if (!device.open()) return stop(device,true,"open");
            return Event::none;
        }
        if (generation != link.generation || s.time < time) return stop(device,false,"interrupted");
        if (phase == Phase::reading) {
            // Exclusive acquisition and creating a zero effect can take several
            // ticks. Link checks every publication while the worker is inside
            // open(). Only the next hardware poll can establish a new baseline.
            if (now - time >= 100) return stop(device,recovering,"setup timeout");
            tick = s.tick;
            time = s.time;
            phase = Phase::waitingTick;
            return Event::none;
        }
        if (now - time >= Signal::freshMs) return stop(device,false,"watchdog");
        if (tick == s.tick && time == s.time) return Event::none;
        if (s.tick != tick + 1u) return stop(device,false,"missed tick");
        tick = s.tick;
        time = s.time;
        if (phase == Phase::waitingTick) {
            phase = Phase::armed;
            return Event::armed;
        }
        // Limit increasing force. Drop an old direction immediately before
        // crossing zero, and never ramp down a stop request.
        const int limit = std::abs(previous) + rise;
        const int command = target * previous < 0 ? 0 : std::clamp(target, -limit, limit);
        if ((command || previous) && !device.send(command)) return stop(device,true,"write");
        previous = command;
        return Event::none;
    }
};

enum class PulseLevel { off, minimum, twoPercent };

inline PulseLevel pulseLevel(std::string_view value, bool recording, bool precision) {
    if (recording || !precision || value.empty() || value == "0") return PulseLevel::off;
    if (value == "1") return PulseLevel::minimum;
    if (value == "2pct") return PulseLevel::twoPercent;
    throw std::runtime_error("Unknown DD1 stationary test");
}

// Keep the original X readings in memory. Never do file I/O in the
// sampling loop, and never infer shaft torque from the steering axis.
struct PulseTrace {
    struct Reading { std::uint64_t ms; std::int32_t x; };
    std::array<Reading,256> samples{};
    unsigned next = 0, count = 0;
    std::uint64_t start = 0;
    bool triggered = false;

    void capture(std::uint64_t ms, std::int32_t x) {
        if (triggered && ms - start > 250) return;
        samples[next] = {ms,x};
        next = (next+1) % samples.size();
        if (count < samples.size()) ++count;
    }
    void mark(std::uint64_t ms) { start = ms; triggered = true; }
    void write(std::ostream& out) const {
        if (!triggered) return;
        out << "DD1 raw X relative_ms/value";
        for (unsigned i = 0; i < count; ++i) {
            const auto& s = samples[(next + samples.size() - count + i) % samples.size()];
            const auto delta = std::int64_t(s.ms) - std::int64_t(start);
            if (delta >= -100) out << ' ' << delta << '/' << s.x;
        }
        out << '\n';
    }
};

// Supervised polarity and expiry check. Reuse the normal worker interlocks,
// but discard the driving forces. Only a separate press after arming can
// produce one finite command, on the following fresh stationary tick.
struct MinimumTest {
    PulseLevel level = PulseLevel::minimum;
    int magnitude() const { return level == PulseLevel::twoPercent ? -200 : -20; }
    static_assert(Output::peak >= 200);
    static constexpr unsigned windowMs = 15000;
    bool sent = false, seenPlaying = false, expired = false;
    std::uint64_t armedAt = 0, started = 0, elapsed = 0;

    template<class Device>
    Event service(Output& output, Device& device, Link link, std::uint64_t now, bool neutral) {
        if (level == PulseLevel::off) return output.stop(device);
        if (link.requested && (!neutral || !link.latest.atRest))
            return output.stop(device,false,"not at rest");
        link.latest.value = 0;
        const auto event = output.service(device,link,now,neutral,1);
        if (event == Event::armed) armedAt = now;
        if (event != Event::none || !output.armed()) return event;
        if (!sent && now - armedAt >= windowMs) return output.stop(device,false,"arm timeout");
        if (!link.pulse) return Event::none;
        if (!sent) {
            if (!link.testReady || link.latest.tick == link.triggerTick) return Event::none;
            // Reject a busy or unreadable effect before any nonzero write.
            if (device.playing() != 0) return output.stop(device,true,"initial effect status");
            sent = true;
            started = now;
            if (!device.send(magnitude())) return output.stop(device,true,"pulse write");
        }
        // No renewals. Observe driver status before explicitly stopping
        // and releasing, even when the driver never reports playback.
        elapsed = now - started;
        const int playing = device.playing();
        if (playing < 0 || (playing && elapsed >= 60)) return output.stop(device,true,"effect status or duration");
        if (playing) seenPlaying = true;
        if (!playing && (seenPlaying || elapsed >= 60)) {
            expired = seenPlaying;
            return output.stop(device,false,expired ? "pulse ended" : "playback unconfirmed");
        }
        return Event::none;
    }
};

// Only canonical decimal percentages. Reject signs, whitespace, leading
// zeroes and trailing junk before any driver can see the configuration.
inline int percentage(std::wstring_view text, int maximum, const char* error) {
    const int n = percent(text,0);
    if (!n || n>maximum) throw std::runtime_error(error);
    return n;
}

// Force is opt-in per profile, requires a declared polarity, and can
// never be switched on by an automated check or a recording-only launch.
inline int configuredGain(bool precision, bool recording, std::wstring_view backend,
                          std::wstring_view gain, std::wstring_view direction) {
    if (!precision || recording || backend != L"DirectInput" || gain == L"0") return 0;
    const int value = percentage(gain,Output::maxGain,"wheel.ini: ForceGain must be 0 to 100");
    if (direction != L"Normal" && direction != L"Reverse")
        throw std::runtime_error("wheel.ini: select ForceDirection Normal or Reverse");
    return value * (direction == L"Reverse" ? -1 : 1);
}

} // namespace f355::wheel::force
