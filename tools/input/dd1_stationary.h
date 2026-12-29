// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "dd1_live.h"

namespace f355::wheel::bench {

enum class Phase { idle, settling, armed, playing, observing, live, done };
enum class Key { none, arm, fire, stop };
enum class Edit { none, toggle, left, right, weaker, stronger, shorter, longer };

// Only the bench executable uses these pulse limits. The live test
// separately enforces the game's 2% cap and 40 ms effect duration.
struct BenchLimits {
    static constexpr bool allow(int value, unsigned us) {
        if (us < 20000 || us > 80000 || us % 10000) return false;
        const int peak = us <= 40000 ? 400 : 200;
        return value >= -peak && value <= peak;
    }
};

struct Settings {
    bool left = true;
    unsigned intensity = 4, duration = 40;
    static constexpr std::array<int,9> levels{20,50,100,150,200,250,300,350,400};
    // The adapter uses a positive X direction. The first DD1 trace
    // showed an initial motion to the right for negative magnitude.
    int command() const {
        if (intensity >= levels.size()) return 0;
        return left ? levels[intensity] : -levels[intensity];
    }
    bool valid() const {
        return command() && duration <= 80 && BenchLimits::allow(command(),duration*1000);
    }
    bool edit(Edit action) {
        auto next = *this;
        switch (action) {
        case Edit::left: next.left = true; break;
        case Edit::right: next.left = false; break;
        case Edit::weaker: --next.intensity; break;
        case Edit::stronger: ++next.intensity; break;
        case Edit::shorter: next.duration -= 10; break;
        case Edit::longer: next.duration += 10; break;
        default: return false;
        }
        if (!next.valid()) return false;
        *this = next;
        return true;
    }
};

struct Response {
    int origin = 0, low = 0, high = 0, first = 0, firstMs = -1, maxGap = 0;
    explicit Response(const force::PulseTrace& trace) {
        if (!trace.triggered || !trace.count) return;
        int previous = -100;
        for (unsigned i=0; i<trace.count; ++i) {
            const auto& r = trace.samples[(trace.next+trace.samples.size()-trace.count+i)%trace.samples.size()];
            const int t = int(std::int64_t(r.ms)-std::int64_t(trace.start));
            if (t <= 0) origin = r.x;
            if (t < 0) continue;
            if (previous >= 0) maxGap = std::max(maxGap,t-previous);
            previous = t;
            const int dx = r.x-origin;
            if (!first && std::abs(dx) >= 4) { first = dx; firstMs = t; }
            low = std::min(low,dx);
            high = std::max(high,dx);
        }
    }
};

// Standalone only. No game ticks, no driving forces and no automatic
// restart. Every step consumes a new foreground input sample.
struct Stationary {
    Phase phase = Phase::idle;
    Settings settings;
    bool liveMode = false;
    LiveRun run;
    const char* result = "Centre wheel and release pedals";
    std::uint64_t last = 0, since = 0, armed = 0, start = 0, elapsed = 0;
    std::uint64_t nextArm = 0;
    bool opened = false, wrote = false, seen = false, ended = false, repeatable = false;
    force::PulseTrace trace;

    bool ready() const {
        return phase == Phase::idle && since && last >= since+150 && last >= nextArm;
    }
    bool select(bool live) {
        if (phase != Phase::idle) return false;
        liveMode = live;
        since = 0;
        result = "Centre wheel and release pedals";
        return true;
    }
    bool optionsFor(Edit action, Settings& pulse, LiveSettings& options) const {
        if (phase != Phase::idle) return false;
        if (!liveMode) return pulse.edit(action);
        switch (action) {
        case Edit::weaker: options.spring -= 25; break;
        case Edit::stronger: options.spring += 25; break;
        case Edit::shorter: options.damping -= 25; break;
        case Edit::longer: options.damping += 25; break;
        default: return false;
        }
        return options.valid();
    }
    bool canEdit(Edit action) const {
        auto pulse = settings;
        auto options = run.settings;
        return optionsFor(action,pulse,options);
    }
    bool edit(Edit action) {
        auto pulse = settings;
        auto options = run.settings;
        if (!optionsFor(action,pulse,options)) return false;
        settings = pulse;
        run.settings = options;
        return true;
    }

    // Only called after saving the completed trace and releasing the device.
    bool next() {
        if (phase != Phase::done || !repeatable || opened) return false;
        const auto options = settings;
        const auto liveOptions = run.settings;
        const bool live = liveMode;
        const auto cooldown = liveMode && run.count ? last+1000 : wrote ? start+1000 : 0;
        *this = {};
        settings = options;
        liveMode = live;
        run.settings = liveOptions;
        nextArm = cooldown;
        return true;
    }

    template<class Device>
    void finish(Device& device, const char* reason, bool again = false) {
        if (phase == Phase::done) return;
        if (phase == Phase::live) {
            if (!run.stop(device)) {
                again = false;
                if (run.error) reason = run.error;
            }
            wrote = run.writes != 0;
        }
        phase = Phase::done;
        result = reason;
        if (opened && !device.close()) { result = "Device release failed - check base"; again = false; }
        opened = false;
        repeatable = again;
    }

    template<class Device>
    void step(Device& device, std::uint64_t now, int x, bool released, Key key) {
        if (!liveMode) trace.capture(now,x);
        if (phase == Phase::done) return;
        if (key == Key::stop || !device.foreground()) return finish(device,"Cancelled");
        if (x<0 || x>65535) return finish(device,"Invalid steering reading");
        const int offset = x-32768;
        const bool neutral = released && std::abs(offset) <= (liveMode ? LiveRun::centreBand : 1638);
        if (last && (now < last || now - last >= 50)) {
            if (opened) return finish(device,"Input stalled");
            since = 0;
        }
        last = now;
        if (phase == Phase::live) {
            elapsed = now-start;
            if (!released) return finish(device,"Pedal or paddle pressed");
            if (key==Key::fire || key==Key::arm) return finish(device,"Manually stopped",true);
            if (elapsed >= LiveRun::durationMs) {
                if (run.count!=run.rows.size() || now-run.last>30) return finish(device,"Missed final update");
                return finish(device,"Live test ended",true);
            }
            if (auto why = run.update(device,now,offset)) return finish(device,why);
            result = run.moving ? "Live  /  F6 to end" : "Live  /  Turn gently either way";
            return;
        }
        if (phase == Phase::observing) {
            // The effect is stopped. Keep sampling the same acquisition
            // through the rebound before restoring driver auto-centre.
            if (now >= start+250) finish(device,"Pulse ended",true);
            return;
        }
        if (!neutral) {
            if (opened) return finish(device,"Wheel or pedals moved");
            since = 0;
            result = "Centre wheel and release pedals";
            return;
        }
        if (phase == Phase::idle || phase == Phase::settling) {
            if (!since) since = now;
            if (now - since < 150) return;
            if (phase == Phase::idle) {
                if (now < nextArm) { result = "Waiting for next test"; return; }
                result = "Ready  /  Ctrl + F7 to arm at zero";
                if (key != Key::arm) return;
                if (liveMode ? !run.settings.valid() : !settings.valid()) return finish(device,"Invalid settings");
                opened = true; // close even on a partial setup failure
                if (!device.open(liveMode ? force::Output::durationUs : settings.duration*1000))
                    return finish(device,"DirectInput setup failed");
                if (!device.pulseReady()) return finish(device,"Check gain and actuator status");
                last = device.clockMs();
                if (last < now || last - now >= 150 || !device.foreground())
                    return finish(device,"Setup interrupted");
                since = 0;
                phase = Phase::settling;
                result = "Checking neutral after setup";
                return;
            }
            phase = Phase::armed;
            armed = now;
            result = liveMode ? "Armed at zero  /  F6 for 6 seconds" : "Armed at zero  /  F6 for one pulse";
            return;
        }
        if (key == Key::arm) return finish(device,"Disarmed",!wrote);
        if (phase == Phase::armed) {
            if (now - armed >= force::MinimumTest::windowMs) return finish(device,"Arm timed out",true);
            if (key != Key::fire) return;
            if (!device.pulseReady() || device.playing() != 0)
                return finish(device,"Device blocked or busy");
            start = device.clockMs();
            if (start < now || start - now >= 50 || start - armed >= force::MinimumTest::windowMs
                    || !device.foreground()) return finish(device,"Trigger interrupted");
            if (liveMode) {
                if (start-now >= 16) return finish(device,"Stale trigger reading");
                phase = Phase::live;
                result = "Starting at zero";
                if (auto why = run.update(device,start,offset)) return finish(device,why);
                return;
            }
            trace.mark(start);
            phase = Phase::playing;
            if (!device.send(settings.command())) return finish(device,"Driver rejected pulse");
            wrote = true;
            result = "Pulse requested";
        }
        const int status = device.playing();
        elapsed = device.clockMs() - start;
        const auto limit = settings.duration+20;
        if (status < 0 || (status && elapsed >= limit)) return finish(device,"Effect status fault");
        if (status) seen = true;
        if (!status && (seen || elapsed >= limit)) {
            if (!seen) return finish(device,"Playback unconfirmed");
            if (!device.send(0)) return finish(device,"Stop failed");
            ended = true;
            phase = Phase::observing;
            result = "Pulse ended";
        }
    }
};
} // namespace f355::wheel::bench
