// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "force_output.h"
#include "virtual_force.h"
#include <atomic>
#include <memory>

namespace f355::wheel::force {

struct Tuning {
    int gain = 0;
    bool reverse = false;
    int ceiling = Output::maxPeak;
    Mix mix;

    int signedGain() const { return reverse ? -gain : gain; }
    bool valid() const {
        return gain>=0 && gain<=Output::maxGain && ceiling>=100
            && ceiling<=Output::maxPeak && ceiling%100==0 && mix.valid();
    }
};

// Fixed across tracks and laps. Sustained Long Beach loads reached 0.28.
// Scale before saturation so reducing gain can recover clipped detail.
struct Demand {
    static constexpr float reference = .30f;
    int requested = 0, target = 0, rise = 0;
    int road = 0, kerb = 0;
    bool clipped = false;

    static Demand map(const Signal& s, const Tuning& t) {
        Demand d;
        if (!t.valid() || !s.fresh(s.time)) return d;
        d.requested = int(std::lround(s.value / reference * (100 * t.signedGain())));
        d.target = std::clamp(d.requested,-t.ceiling,t.ceiling);
        d.clipped = d.target != d.requested;
        // Preserve the tyre signal and the existing speed-loss response.
        // Reserve symmetric room for a kerb first, then surface texture.
        // Both pass through the same polarity, reversal and rise checks.
        d.target -= d.target * s.impactDip * t.mix.impact / 20000;
        // Fade near saturation so detail alone never drives a wheel to its limit.
        const int space = (t.ceiling - std::abs(d.target))/2;
        const int scale = std::min(t.gain,t.ceiling/100) * (t.reverse ? -1 : 1);
        d.kerb = std::clamp(int(std::lround(s.kerb * scale * t.mix.kerb * .20f)), -space, space);
        const int room = space - std::abs(d.kerb);
        d.road = std::clamp(int(std::lround(s.road * scale * t.mix.road * .10f)), -room, room);
        d.target += d.kerb + d.road;
        // Ten fresh ticks from zero to the gain-scaled reference level.
        d.rise = 10 * t.gain;
        return d;
    }
};

inline Tuning drivingSettings(bool precision, bool recording, bool pulse, bool dd1Profile,
                              std::string_view trial, std::wstring_view backend, std::wstring_view gain,
                              std::wstring_view direction, std::wstring_view limit) {
    if (recording) return {};
    if (!trial.empty() && trial != "0") {
        if (trial != "1" || !dd1Profile || !precision || pulse)
            throw std::runtime_error("Live DD1 test requires the verified Precision profile and no pulse test");
        return {5,true};
    }
    if (pulse) return {};
    const auto value = configuredGain(precision,false,backend,gain,direction);
    if (!value) return {};
    return {std::abs(value),value<0,100*percentage(limit,100,"wheel.ini: ForceLimit must be 1 to 100")};
}

// One producer, one reader. Publish immutable rows only after filling them.
// No file I/O, allocations or waiting for disk on the DirectInput thread.
struct DriveTrace {
    struct Row {
        std::uint64_t frame, ms;
        std::uint32_t tick;
        int x;
        float model;
        Tuning tuning;
        int command, playing;
        const char* event;
        bool written;
        int impactDip;
        Demand demand;
        bool limited;
    };
    std::unique_ptr<Row[]> rows;
    std::atomic<unsigned> count{0};
    unsigned saved = 0;
    unsigned dropped = 0;
    static constexpr unsigned capacity = 60*60*30;
    void prepare() { rows.reset(new Row[capacity]); }
    void append(const Row& row) {
        const unsigned i = count.load(std::memory_order_relaxed);
        if (i==capacity) { ++dropped; return; }
        rows[i] = row;
        count.store(i+1,std::memory_order_release);
    }
    static void header(std::ostream& out) {
        out << "frame,tick,ms,x,model,signed_gain,limit,di_command,written,playing_before,road_di,kerb_di,impact_dip,"
               "road_pct,kerb_pct,impact_pct,damping_pct,requested,target,clipped,rate_limited,event" << std::endl;
    }
    void flush(std::ostream& out) {
        const unsigned end = count.load(std::memory_order_acquire);
        if (end==saved) return;
        for (; saved<end; ++saved) {
            const auto& r = rows[saved];
            out << r.frame << ',' << r.tick << ',' << r.ms << ',' << r.x << ',' << r.model << ','
                << r.tuning.signedGain() << ',' << r.tuning.ceiling << ',' << r.command << ',' << r.written
                << ',' << r.playing << ',' << r.demand.road << ',' << r.demand.kerb << ',' << r.impactDip << ','
                << r.tuning.mix.road << ',' << r.tuning.mix.kerb << ',' << r.tuning.mix.impact << ',' << r.tuning.mix.damping << ','
                << r.demand.requested << ',' << r.demand.target << ',' << r.demand.clipped << ','
                << r.limited << ',' << r.event << '\n';
        }
        out.flush();
    }
};

// Record the adapter result only after a successful driver call. A failed
// release is a fault, never evidence that the wheel reached zero torque.
struct Drive {
    std::uint64_t frame = 0;
    std::uint32_t tick = 0;
    bool active = false;
    static constexpr int fadeTicks = 30;
    int movingTicks = 0;
    std::uint64_t clipUntil = 0, kerbUntil = 0;
    // Worker time of the last nonzero write, independent of the model clock.
    std::uint64_t lastWrite = 0;
    bool confirmed = false, recovering = false;
    static constexpr std::uint64_t windowMs = 30000;
    // Oldest first. Each attempt expires independently on the driving clock.
    std::array<std::uint64_t,2> recoveryExpiry{};

    unsigned recentRecoveries(std::uint64_t drivingMs) const {
        return unsigned(drivingMs<recoveryExpiry[0]) + unsigned(drivingMs<recoveryExpiry[1]);
    }

    template<class Device>
    Event unexpectedStop(Output& output, Device& device, std::uint64_t now, std::uint64_t drivingMs) {
        // The DD1 reported stopped after a two-frame gap (33 ms). Never
        // renew that command or retry a stop before playback was verified.
        constexpr unsigned lateMs = 2*1000/60;
        const char* failure = nullptr;
        if (recovering) failure = "effect stopped during recovery";
        else if (!confirmed || now<lastWrite || now-lastWrite<lateMs) failure = "unexpected effect stop";
        else if (drivingMs<recoveryExpiry[0]) failure = "recovery limit";
        const auto event = output.stop(device,false,failure ? failure : "late effect stop");
        if (event==Event::fault) return event; // Failed cleanup also retires the reader.
        if (failure) return Event::inputOnly;
        recoveryExpiry = {recoveryExpiry[1],drivingMs+windowMs};
        recovering = true;
        return event;
    }

    // Called under the input lock. Only a device fault needs a new reader.
    bool finish(Link& link, Event event, bool cancelled = false) {
        const bool retire = event==Event::fault && !cancelled;
        if (event==Event::stopped && recovering) link.restartEffect();
        else link.cancel(retire || event==Event::inputOnly);
        if (link.locked) recovering = false;
        return retire;
    }

    template<class Device>
    Event service(Output& output, Device& device, const Link& link, std::uint64_t now,
                  bool neutral, int x, Tuning tuning, bool verifyPlayback, DriveTrace& trace) {
        const auto& s = link.latest;
        const bool next = link.requested && (!active || frame != s.frame);
        const int prior = output.command();
        Demand demand = Demand::map(s,tuning);
        if (link.drivingTicks) {
            // Never pull against the driver on the grid. Fade in from zero
            // over half a second of new moving samples, including on resume.
            if (!output.armed() || s.stationary) movingTicks = 0;
            else if (next && movingTicks<fadeTicks) ++movingTicks;
            if (!movingTicks) demand = {};
            else demand.target = demand.target * movingTicks / fadeTicks;
            demand.rise = 10*std::clamp(tuning.gain,0,Output::maxGain);
        }
        int playing = -1;
        Event event;
        if (link.requested && !tuning.valid())
            event = output.stop(device,true,"invalid tuning");
        else if (link.requested && !tuning.gain)
            event = output.stop(device,false,"zero gain");
        else if (next && verifyPlayback && output.armed() && s.fresh(now) &&
                 (playing = device.playing()) != int(prior!=0)) {
            if (playing==0 && prior && link.drivingTicks==Link::settleTicks)
                event = unexpectedStop(output,device,now,link.drivingMs);
            else
                event = output.stop(device,true,"unexpected effect status");
        } else
            event = output.serviceTarget(device,link,now,neutral,demand.target,demand.rise,recovering);
        if (next) {
            active = true;
            frame = s.frame;
            tick = s.tick;
        }
        if (!next && event==Event::none) return event;
        const bool fault = event==Event::fault || event==Event::inputOnly;
        const bool stopped = event==Event::stopped || fault;
        const bool driving = output.armed() && event!=Event::armed;
        if (stopped) { active = confirmed = false; movingTicks = 0; clipUntil = kerbUntil = 0; }
        else if (playing==1) confirmed = true;
        // Reopening at zero isn't proof that the new effect plays. A pause
        // during recovery still needs a fresh confirmation and full fade.
        if (driving && confirmed && movingTicks==fadeTicks) recovering = false;
        if (driving && demand.clipped) clipUntil = now+450;
        if (driving && demand.kerb) kerbUntil = now+300;
        const int command = output.command();
        if (driving && command) lastWrite = now;
        const char* label = fault ? "fault" : stopped ? "stop" :
            event==Event::armed ? "ready" : output.armed() ? "drive" : "setup";
        trace.append({frame,now,tick,x,s.value,tuning,command,playing,label,
                      !stopped && (prior!=0 || command!=0),s.impactDip,
                      driving ? demand : Demand{},driving && command!=demand.target});
        return event;
    }
};
} // namespace f355::wheel::force
