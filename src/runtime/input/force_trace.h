// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "virtual_force.h"
#include "wheel_command.h"
#include "force_output.h"
#include "../presentation/aspect.h"
#include <cstdio>
#include <cstring>

namespace f355::wheel::force {

// Guest thread only. No pointers into the game survive this scanout.
inline const char* sample(const std::uint8_t* ram, std::size_t size, Sample& s) {
    constexpr unsigned car = 0x2a40e0, physics = 0x2bc46c, first = physics + 0x110, stride = 0xf8;
    if (!ram || size < first + 4 * stride) return "memory";
    auto load = [ram](unsigned offset, auto& value) {
        std::memcpy(&value, ram + offset, sizeof(value));
    };
    load(0x2a8a84, s.tick);
    bool player = false;
    presentation::trackScene(ram, size, &player, false);
    if (!player) return "inactive";
    for (unsigned i = 0; i < 4; ++i) {
        std::uint32_t pointer;
        load(physics + 0x100 + 4 * i, pointer);
        if (pointer != 0x0c000000 + first + i * stride) return "pointers";
    }
    for (unsigned i = 0; i < 2; ++i) {
        const unsigned w = first + i * stride;
        load(w + 0xb4, s.front[i].lateral);
        load(w + 0x34, s.front[i].load);
        load(w + 0xe8, s.front[i].response);
        load(w + 0xf2, s.front[i].slip);
    }
    auto half = [&](unsigned at) {
        std::int16_t value;
        load(car + at, value);
        return int(value);
    };
    s.steering = half(0xea);
    s.kph = half(0xe0);
    s.counter = ram[car + 0x49];
    s.contact = half(0x30c) & 0x60;
    s.angle = half(0xee);
    return s.valid() ? nullptr : "invalid";
}

// The front suspension reports normal loads, not surface IDs. Separate
// vertical movement from left/right weight transfer during a smooth turn.
struct RoadFeel {
    bool primed = false, haveDelta = false;
    float balance = 0, total = 0, roll = 0, heave = 0, tyre = 0;
    float distance = 0, roughness = 0, strike = 0;
    int speed = 0, quiet = 0, impactCooldown = 0, remaining = 0;

    // Two fading, balanced cycles at 60 Hz. Start by easing a loaded
    // steering wheel. The sign remains fixed for the entire strike.
    static constexpr float pulse[]{-1.f,-.5f,.6f,.9f,0.f,-.65f,-.25f,.4f,.5f,0.f};
    static constexpr int length = int(sizeof(pulse)/sizeof(pulse[0]));

    void apply(Signal& signal, const Sample& s, const Result& r) {
        signal.road = signal.kerb = 0;
        signal.impactDip = 0;
        if (!signal.controlled) { *this = {}; return; }
        const float difference = s.front[0].load - s.front[1].load;
        const float sum = s.front[0].load + s.front[1].load;
        const float dx = difference-balance, dy = sum-total;
        const float vertical = haveDelta ? std::abs(dy-heave) : 0.f;
        const float edge = haveDelta ? std::min(vertical,std::abs(dx-roll)) : 0.f;
        const int loss = speed-s.kph;
        const bool shock = primed && (loss>=6 || std::abs(r.tyre-tyre)>.20f);
        if (impactCooldown) --impactCooldown;
        if (primed && !impactCooldown && loss>=10 && !r.hit && !s.counter) {
            signal.impactDip = std::min(100,loss*5);
            impactCooldown = Model::impactTicks;
        }
        if (shock || r.hit) quiet = Model::impactTicks;
        const bool mute = !primed || s.kph<=20 || sum<80 || quiet || s.counter || r.collision;
        if (quiet) --quiet;
        balance = difference;
        total = sum;
        roll = dx;
        heave = dy;
        tyre = r.tyre;
        speed = s.kph;
        haveDelta = primed && !mute;
        primed = true;
        if (mute) {
            remaining = 0;
            roughness = distance = 0;
            return;
        }

        // Small synthetic texture sampled by distance travelled. Modulate
        // it with measured vertical motion, independent of steering angle.
        // Cap the shortest wavelength at 20 Hz on a 60 Hz physics clock.
        distance += std::min(s.kph,270) / 216.f;
        if (distance>=120.f) distance -= 120.f;
        constexpr float tau = 6.2831853f;
        const float texture = .5f*std::sin(distance*(tau/5.f))
                            + .3f*std::sin(distance*(tau/3.75f))
                            + .2f*std::sin(distance*(tau/8.f));
        roughness = std::max(.8f*roughness,std::min(1.f,vertical/16.f));
        const float moving = std::min(1.f,(s.kph-20)/80.f);
        signal.road = moving * (.72f+.28f*roughness) * texture;

        // A one-wheel step changes both total load and balance abruptly.
        // A pure roll or an equal bump on both fronts does not trigger it.
        if (!remaining && edge>30.f) {
            const float size = std::min(1.f,.3f+(edge-30.f)/160.f);
            strike = std::copysign(size,std::abs(r.output)>.02f ? r.output : dx);
            remaining = length;
        }
        if (remaining) {
            signal.kerb = strike * pulse[length-remaining] * std::min(1.f,2.f*moving);
            --remaining;
        }
    }
};

class Trace {
    Model model;
    RoadFeel road;
    std::uint64_t last = 0;

    static void row(FILE* out, std::uint64_t frame, const Sample& s, const Result& r, bool controlled) {
        std::fprintf(out, "%llu,%u,%s,%d,%d", static_cast<unsigned long long>(frame),
                     s.tick, r.state, s.kph, s.steering);
        for (const auto& w : s.front)
            std::fprintf(out, ",%.9g,%.9g,%.9g,%d", w.lateral, w.load, w.response, int(w.slip));
        std::fprintf(out, ",%d,%d,%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%d,%.9g,%d,%.9g,%d\n",
                     s.counter, s.contact, s.angle, r.hit, r.tyre, r.centre, r.damping, r.impact,
                     r.target, r.output, r.clipped, r.limited, r.relief, r.collision, r.guarded, controlled);
    }

public:
    static void header(FILE* out) {
        std::fputs("frame,tick,state,kph,steering,lateral0,load0,response0,slip0,"
                   "lateral1,load1,response1,slip1,counter,contact,angle,hit,"
                   "tyre,centre,damping,impact,target,output,clipped,limited,relief,collision,guarded,controlled\n", out);
    }

    Signal record(FILE* out, std::uint64_t frame, std::uint64_t nowMs, const std::uint8_t* ram,
                  std::size_t size, bool available, const Mix* mix = nullptr) {
        Sample s;
        const char* reason = available ? sample(ram, size, s) : "input";
        if (reason) {
            const auto tick = s.tick;
            s = {};
            s.tick = tick; // Don't put invalid floats in the trace.
        }
        const Result r = reason ? model.stop(reason) : model.update(s, nowMs, mix);
        const bool controlled = !std::strcmp(r.state, "active") && steering.controlled(s.steering);
        row(out, frame, s, r, controlled);
        last = frame;
        Signal signal{nowMs, s.tick, r.output, controlled && !std::ferror(out),
                s.kph == 0 && std::abs(s.steering) <= 1638 && std::abs(r.output) < .01f, frame};
        signal.stationary = s.kph==0;
        road.apply(signal,s,r);
        return signal;
    }

    void finish(FILE* out) {
        row(out, last + 1, {}, model.stop("end"), false);
    }
};

} // namespace f355::wheel::force
