// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../input/plan.h"
#include <cstdio>
#include <vector>

namespace f355menu {
constexpr uint32_t MaxActions=f355::input::maxFrames;
struct Action {
    uint32_t frame=0, buttons=0, flags=0;
    int32_t steering=0;
    uint32_t throttle=0, brake=0;
    template<class Input> void apply(Input* states) const {
        for (unsigned i=0;i<4;++i) states[i]=Input{};
        states[0].kcode=~buttons;
        states[0].fullAxes[0]=static_cast<int16_t>(steering);
        states[0].halfAxes[0]=static_cast<uint16_t>(brake);
        states[0].halfAxes[1]=static_cast<uint16_t>(throttle);
    }
};
struct Plan { unsigned version=1; std::vector<Action> actions; };
inline Plan readPlan(FILE* in) {
    Plan plan;
    plan.version = f355::input::readActions(
        [in](void* bytes, size_t n) { return in && fread(bytes, 1, n, in) == n; },
        [&](auto... fields) { plan.actions.push_back(Action{fields...}); });
    if (fgetc(in)!=EOF || ferror(in)) throw std::runtime_error("Extra or unreadable menu plan data");
    return plan;
}
}
