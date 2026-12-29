// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../src/runtime/input/force_output.h"

namespace f355::wheel::bench {

// Test the same finite constant effect and per-tick output controller as
// driving, with a predictable local force instead of the car model.
struct LiveSettings {
    int spring = 100, damping = 25; // DirectInput units at the reference displacement / speed
    bool valid() const {
        return spring >= 0 && spring <= 200 && damping >= 0 && damping <= 100
            && (spring || damping);
    }
};

struct LiveRun {
    static constexpr unsigned hz = 60, seconds = 6, durationMs = 1000*seconds;
    static constexpr int centreBand = 655, travel = 13107; // 2% and 40% of travel to one lock
    static constexpr int gain = -2; // Positive X is right, positive DD1 command pushes left.
    static constexpr int ceiling = 100 * -gain;
    static_assert(ceiling == force::Output::peak && force::Output::durationUs == 40000);

    struct Row {
        unsigned ms;
        int x, spring, damping, target, command, status;
    };
    std::array<Row,hz*seconds> rows{};
    LiveSettings settings;
    force::Link link;
    force::Output output;
    std::uint64_t start = 0, last = 0;
    unsigned count = 0, writes = 0, stops = 0, peak = 0, maxGap = 0, reversals = 0;
    unsigned maxDriverMs = 0, deferred = 0;
    int command = 0, lastSign = 0;
    bool moving = false, stopped = false;
    const char* error = nullptr;

    // The outer test already acquired and checked the device at zero. This
    // short lease owns only the stream. Stationary releases the device.
    template<class Device>
    struct Stream {
        Device& device;
        LiveRun& run;
        bool open() { return device.foreground(); }
        bool close() {
            if (run.stopped) return !run.error;
            run.stopped = true;
            const bool ok = device.send(0);
            if (!ok) run.error = "Stop failed";
            else { run.command = 0; ++run.stops; }
            return ok;
        }
        bool send(int value) {
            const auto now = device.clockMs();
            if (value && (!device.foreground() || run.stopped || now < run.last || now-run.last >= 16
                || now-run.start >= durationMs || value < -ceiling || value > ceiling)) {
                run.error = "Command blocked before write";
                return false;
            }
            if (!device.send(value)) {
                run.error = value ? "Driver rejected force" : "Stop failed";
                return false;
            }
            run.command = value;
            if (value) {
                ++run.writes;
                run.peak = std::max(run.peak,unsigned(std::abs(value)));
                if (value*run.lastSign < 0) ++run.reversals;
                run.lastSign = value;
            } else ++run.stops;
            return true;
        }
    };

    template<class Device>
    bool stop(Device& device) {
        link.cancel();
        Stream<Device> stream{device,*this};
        return output.stop(stream) != force::Event::fault && stopped && !error;
    }

    // X is relative to calibrated centre. Damping uses observed time,
    // never an assumed interval after a stall. Both terms use the model's
    // sign convention (right positive). Only the adapter reverses it.
    Row sample(unsigned elapsed, int x) {
        Row r{elapsed,x,0,0,0,0,0};
        if (!count) return r;
        moving |= std::abs(x)>centreBand;
        if (!moving) return r;
        const auto& prev = rows[count-1];
        const double dx = double(x-prev.x);
        const double velocity = dx*1000.0/(32768.0*(elapsed-prev.ms));
        const double displacement = std::copysign(std::max(0,std::abs(x)-128)/8064.0,x);
        r.spring = -int(std::lround(settings.spring*displacement));
        r.damping = -int(std::lround(settings.damping*std::clamp(velocity,-1.0,1.0)));
        r.target = std::clamp(r.spring+r.damping,-ceiling,ceiling);
        return r;
    }

    // One command at most per actual 60 Hz interval. Never catch up by
    // submitting a burst, and never renew from the last steering sample.
    template<class Device>
    const char* update(Device& device, std::uint64_t now, int x) {
        if (stopped || !settings.valid() || !device.foreground()) return "Live test interrupted";
        if (x < -travel || x > travel) return "Travel limit reached";
        if (!count) start = now;
        if (now < start || now-start >= durationMs) return "Time limit reached";
        const auto elapsed = unsigned(now-start);
        const auto index = elapsed*hz/1000;
        if (index>count) return "Missed 60 Hz update";
        const bool fresh = index==count;
        const bool centred = std::abs(x)<=centreBand;
        if (!output.armed() && !centred) return "Moved during start";
        Stream<Device> stream{device,*this};
        if (fresh) {
            if (count) {
                const unsigned gap = elapsed-rows[count-1].ms;
                // A late poll can leave only a few milliseconds until the
                // next tick. Wait for another fresh reading in that same
                // slot. Crossing a whole slot still trips the check above.
                if (gap < 12) { ++deferred; return nullptr; }
                maxGap = std::max(maxGap,gap);
                if (gap > 30) return "Late 60 Hz update";
            }
            if (count >= rows.size()) return "Time limit reached";
            auto& r = rows[count];
            r = sample(elapsed,x);
            r.status = device.playing();
            if (r.status<0) return "Cannot read effect status";
            if (command && r.status!=1) return "Effect stopped between updates";
            if (!command && r.status!=0) return "Effect still playing after stop";
            last = now;
            link.publish({now,count,float(r.target)/ceiling,true,centred});
            if (!count && !link.arm(now,centred)) return "Could not start at zero";
        }
        const auto event = output.service(stream,link,now,centred,gain);
        if (event==force::Event::fault || event==force::Event::stopped)
            return error ? error : output.reason;
        if (fresh) {
            rows[count++].command = command;
            const auto delay = device.clockMs()-now;
            maxDriverMs = std::max(maxDriverMs,unsigned(delay));
            if (delay >= 16) return "Slow driver update";
        }
        return nullptr;
    }

    void write(std::ostream& log) const {
        log << "live hz " << hz << " duration_ms " << durationMs << " spring " << settings.spring
            << " damping " << settings.damping << " gain " << gain << " samples " << count
            << " writes " << writes << " peak " << peak << " zero_writes " << stops
            << " reversals " << reversals << " max_gap_ms " << maxGap
            << " max_driver_ms " << maxDriverMs << " deferred_polls " << deferred << " stop_requested " << stopped
            << " last_accepted_command " << command << '\n';
        log << "live_ms,x_from_centre,spring,damping,target,di_command,playing_before\n";
        for (unsigned i=0;i<count;++i) {
            const auto& r = rows[i];
            log << r.ms << ',' << r.x << ',' << r.spring << ',' << r.damping << ','
                << r.target << ',' << r.command << ',' << r.status << '\n';
        }
    }
};
} // namespace f355::wheel::bench
