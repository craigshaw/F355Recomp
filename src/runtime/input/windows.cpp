// SPDX-License-Identifier: GPL-2.0-or-later
#include "controller.h"
#include <atomic>
#ifdef F355_MACHINE
#include "wheel_windows.h"
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <Xinput.h>
#pragma comment(lib, "Xinput9_1_0.lib")

namespace f355::input {
static Bindings current;
static Gamepads pads;
static ResumeInput resumed;
static SettingsShortcut shortcut;
static std::atomic<bool> settingsRequest{false};

bool takeSettingsRequest() { return settingsRequest.exchange(false); }

// Only configure while the game worker is stopped.
void configureWindows(const Bindings& bindings) {
    current = bindings;
    shortcut = {};
    settingsRequest = false;
}

void Gamepads::pollWindows(int slot, bool list) {
    poll(slot,GetTickCount64(),[](int index, PadSample& sample) {
        XINPUT_STATE state{};
        if (XInputGetState(index,&state) != ERROR_SUCCESS) return false;
        const auto& pad = state.Gamepad;
        sample = {pad.wButtons,pad.sThumbLX,pad.sThumbRX,pad.bRightTrigger,pad.bLeftTrigger};
        return true;
    },list);
}

static bool keyDown(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }

void resumeWindows(const Bindings& bindings) {
    configureWindows(bindings);
    pads = {};
    pads.pollWindows(current.gamepad.slot,false);
    resumed.suppress(current,keyDown,pads.pad);
}

static State readDevices() {
    DWORD owner = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    if (owner != GetCurrentProcessId()) {
        shortcut = {};
        return {};
    }

#ifdef F355_MACHINE
    if (wheel::live) {
        // Keyboard navigation remains available. Do not combine a second
        // controller's axes or the gamepad dead zone with wheel input.
        auto state = wheel::read();
        state.buttons |= resumed.sample(current,keyDown,{}).buttons;
        return state;
    }
#endif
    pads.pollWindows(current.gamepad.slot,false);
    if (shortcut.sample(pads.active, pads.pad.buttons)) settingsRequest = true;
    return resumed.sample(current,keyDown,pads.pad);
}

State readWindows() {
    auto state = readDevices();
    openingButtons.filter(state);
    return state;
}
} // namespace f355::input
