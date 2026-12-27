// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_menu_plan.h"

namespace f355menu {
// Optional route capture. Sample port 0 at its first poll per scanout and hold
// that complete state for subsequent polls, so F355MN02 can replay it exactly.
// This runs only at controller polls, never at guest instruction boundaries.
struct RecordedInput { Action action; uint64_t poll,cycles; };
class InputRecorder {
    uint64_t sampledFrame=0;
    Action held;
    size_t capacity;
public:
    std::vector<RecordedInput> changes;
    uint64_t polls=0,dropped=0;
    // Keep the preallocated developer audit independent of the live session limit.
    explicit InputRecorder(size_t limit=65536) : capacity(limit) {}
    void prepare() { changes.reserve(capacity); }
    template<class Input> void sample(Input* states,uint64_t frame,uint64_t cycles) {
        ++polls;
        if (frame<sampledFrame || frame>f355::input::maxFrames) throw std::runtime_error("Invalid recording frame");
        if (frame>sampledFrame) {
            Action a{static_cast<uint32_t>(frame),(~states[0].kcode)&65535u,0,
                states[0].fullAxes[0],states[0].halfAxes[1],states[0].halfAxes[0]};
            const bool changed=changes.empty() || a.buttons!=held.buttons || a.steering!=held.steering
                || a.throttle!=held.throttle || a.brake!=held.brake;
            sampledFrame=frame;held=a;
            if (changed) {
                if (changes.size()<capacity) changes.push_back({a,polls,cycles});
                else ++dropped;
            }
        }
        // Neutralise unused axes and other ports exactly as the replay does.
        held.apply(states);
    }
};
}
