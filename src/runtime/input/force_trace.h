// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "virtual_force.h"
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

class Trace {
    Model model;
    std::uint64_t last = 0;

    static void row(FILE* out, std::uint64_t frame, const Sample& s, const Result& r) {
        std::fprintf(out, "%llu,%u,%s,%d,%d", static_cast<unsigned long long>(frame),
                     s.tick, r.state, s.kph, s.steering);
        for (const auto& w : s.front)
            std::fprintf(out, ",%.9g,%.9g,%.9g,%d", w.lateral, w.load, w.response, int(w.slip));
        std::fprintf(out, ",%d,%d,%d,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%d\n",
                     s.counter, s.contact, s.angle, r.hit, r.tyre, r.centre, r.damping, r.impact,
                     r.target, r.output, r.clipped, r.limited);
    }

public:
    static void header(FILE* out) {
        std::fputs("frame,tick,state,kph,steering,lateral0,load0,response0,slip0,"
                   "lateral1,load1,response1,slip1,counter,contact,angle,hit,"
                   "tyre,centre,damping,impact,target,output,clipped,limited\n", out);
    }

    void record(FILE* out, std::uint64_t frame, std::uint64_t nowMs, const std::uint8_t* ram,
                std::size_t size, bool available) {
        Sample s;
        const char* reason = available ? sample(ram, size, s) : "input";
        if (reason) {
            const auto tick = s.tick;
            s = {};
            s.tick = tick; // Don't put invalid floats in the trace.
        }
        row(out, frame, s, reason ? model.stop(reason) : model.update(s, nowMs));
        last = frame;
    }

    void finish(FILE* out) {
        row(out, last + 1, {}, model.stop("end"));
    }
};

} // namespace f355::wheel::force
