// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../input/controller.h"
#include <vector>

namespace f355::app::ui {
struct Controls {
    enum Page { gamepad, keyboard, mapping, advanced };
    enum Field { steering, throttle, brake, confirm, cancel, x, y, start, device };
    Page page = gamepad;
    int dropdown = -1, returnFocus = 0, parentFocus = 0;
    bool testing = false;
    input::Gamepads devices;

    int selected(const input::Gamepad& pad, int field) const {
        switch (field) {
        case device: return pad.slot;
        case steering: return pad.rightStick;
        case throttle: return pad.swapTriggers;
        case brake: return !pad.swapTriggers;
        default: return pad.buttons.at(field-confirm);
        }
    }
    std::vector<int> options(const input::Gamepad& pad, int field) const {
        if (field == device) {
            std::vector<int> slots{0};
            for (int i=1; i<=4; ++i)
                if (devices.connected[i-1] || i == pad.slot) slots.push_back(i);
            return slots;
        }
        if (field <= brake) return {0,1};
        return {0,1,2,3,4,5,6};
    }
    int open(const input::Gamepad& pad, int field, int focus) {
        dropdown = field;
        returnFocus = focus;
        const auto rows = options(pad,field);
        for (size_t i=0; i<rows.size(); ++i)
            if (rows[i] == selected(pad,field)) return int(i);
        return 0;
    }
    void choose(input::Gamepad& pad, int value) {
        switch (dropdown) {
        case device: pad.slot = value; break;
        case steering: pad.rightStick = value != 0; break;
        case throttle: pad.swapTriggers = value != 0; break;
        case brake: pad.swapTriggers = value == 0; break;
        default: pad.bind(dropdown-confirm,value); break;
        }
        dropdown = -1;
    }
};
} // namespace f355::app::ui
