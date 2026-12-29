// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "force_output.h"
#include "wheel_rims.h"
#include <atomic>

namespace f355::wheel {

// The input worker and the game share this state under the input lock.
// Only the epoch is also observed while polling outside that lock.
// Timestamps use the same monotonic clock as the DirectInput samples.
struct WheelSession {
    static constexpr std::uint64_t returnMs=250;
    std::atomic<unsigned> epoch{0};
    Feed feed;
    RimInput rim;
    force::Link link;
    std::uint64_t drivingFrame=0;

    bool fresh(std::uint64_t now) const {
        return feed.ready && now>=feed.time && now-feed.time<=Feed::staleMs;
    }
    bool inRace(std::uint64_t now) const {
        return drivingFrame && now>=drivingFrame && now-drivingFrame<=Feed::staleMs;
    }
    void publish(force::Signal signal,std::uint64_t now,bool enabled) {
        link.drive(signal,now,enabled && fresh(now) && inRace(now));
    }
    void scene(bool player,std::uint64_t now,bool onTrack=false) {
        // A paused race or a missing steering packet is not a menu. Require
        // a continuous run of off-track frames before allowing a hotplug.
        if (player || onTrack) menuSince=menuFrame=0;
        else {
            if (!menuFrame || now-menuFrame>Feed::staleMs) menuSince=now;
            menuFrame=now;
        }
        // Flush the previous context before the next Maple poll, even
        // when no USB sample arrives between the two game screens.
        if (drivingFrame && (!player || !inRace(now))) {
            link.cancel();
            rim.context(false,feed);
        }
        drivingFrame=player ? now : 0;
        rim.context(player,feed);
    }
    void cancelReturn() { continuing=false; }
    void interrupt(bool fault=false) {
        cancelReturn();
        menuSince=menuFrame=0;
        drivingFrame=0;
        feed.clear();
        link.cancel(fault);
    }
    bool interruptReader(unsigned generation,bool fault=false) {
        if (generation!=epoch) return false;
        interrupt(fault);
        return true;
    }
    bool lostInput(unsigned generation,std::uint64_t now,const force::Output& output) {
        const bool idleMenu=menuSince && menuFrame-menuSince>=Feed::staleMs && now-menuFrame<=Feed::staleMs
            && !link.requested && !link.drivingTicks && output.idle();
        // Always invalidate input. A menu disconnect needs a new neutral
        // acquisition, but must never clear an earlier driver fault.
        return interruptReader(generation,!idleMenu);
    }
    void suspend(bool settings,std::uint64_t now) {
        ++epoch;
        const bool eligible=settings && fresh(now);
        interrupt();
        continuing=eligible;
        returning=false;
    }
    void resume(std::uint64_t now) {
        if (returning) return; // A duplicated resume cannot extend the window.
        returning=continuing;
        returnedAt=now;
    }
    bool pending(std::uint64_t now) const {
        return continuing && returning && now>=returnedAt && now-returnedAt<returnMs;
    }
    void acquired() {
        // A new reader starts with no old button states or queued shifts.
        // Only an uninterrupted F10 handoff can bypass the neutral gate.
        feed.clear();
        link.cancel();
        rim={};
        rim.context(drivingFrame!=0,feed);
    }
    bool submit(input::State axes,std::uint64_t sampled,std::uint64_t now,
                const RimButtons& layout,const Calibration& calibration) {
        if (sampled>now || now-sampled>Feed::staleMs) {
            interrupt();
            return false;
        }
        if (pending(now) && sampled>=returnedAt) {
            rim.blocked=rim.held;
            if (!feed.resume(axes,sampled,calibration)) return false;
            cancelReturn();
            return true;
        }
        cancelReturn();
        if (feed.ready && !fresh(sampled)) {
            feed.clear();
            link.cancel();
        }
        axes.buttons=rim.buttons(layout,feed.ready);
        feed.update(axes,sampled,calibration);
        return false;
    }
private:
    std::uint64_t menuSince=0, menuFrame=0;
    bool continuing=false, returning=false;
    std::uint64_t returnedAt=0;
};
} // namespace f355::wheel
