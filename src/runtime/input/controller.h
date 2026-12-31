// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <stdexcept>

namespace f355::input {

// Same full resolution as the recorded controls. Quantize only when the
// game asks for a controller report. Buttons are active high here.
struct State {
    std::uint32_t buttons = 0;
    std::int32_t steering = 0;
    std::uint32_t throttle = 0, brake = 0;
};

enum Button : std::uint32_t {
    B = 2, A = 4, Start = 8, Up = 16, Down = 32, Left = 64, Right = 128,
    Y = 512, X = 1024,
    // Host camera only. Recorded, but excluded from the Maple button mask.
    LookLeft = 0x2000, LookRight = 0x4000, LookBehind = 0x8000
};

// A horizontal dead zone keeps vertical movement from steering the car.
// Preserve the asymmetric endpoints of a signed 16-bit axis.
inline int steering(std::int16_t value, int dead = 3277) {
    const int magnitude = value < 0 ? -int(value) : int(value);
    if (magnitude <= dead) return 0;
    const int limit = value < 0 ? 32768 : 32767;
    const int scaled = ((magnitude - dead) * limit + (limit - dead) / 2) / (limit - dead);
    return value < 0 ? -scaled : scaled;
}

struct Keys {
    std::uint32_t buttons = 0;
    bool left = false, right = false, throttle = false, brake = false;
};

// The Windows ABI stays in windows.cpp. Both the launcher and live play use
// these same physical samples and the same conversion to port A.
struct PadSample {
    std::uint16_t buttons = 0;
    std::int16_t lx = 0, rx = 0;
    std::uint8_t rt = 0, lt = 0;
};

struct Gamepad {
    // Slot 0 selects the first connected XInput pad. 1-4 pin a specific slot.
    int slot = 0, deadPercent = 10, sensitivity = 50, throttleDead = 0, brakeDead = 0;
    bool rightStick = false, swapTriggers = false;
    // Physical A, B, X, Y, LB, RB, Menu, left and right stick clicks.
    static constexpr std::uint16_t masks[]{0x1000,0x2000,0x4000,0x8000,0x0100,0x0200,0x0010,0x0040,0x0080};
    static constexpr Button actions[]{A,B,X,Y,Start,LookBehind,LookLeft,LookRight};
    std::array<int,std::size(actions)> buttons{0,1,2,3,6,8,4,5};

    bool operator==(const Gamepad& other) const {
        return slot == other.slot && deadPercent == other.deadPercent && sensitivity == other.sensitivity
            && throttleDead == other.throttleDead && brakeDead == other.brakeDead
            && rightStick == other.rightStick && swapTriggers == other.swapTriggers && buttons == other.buttons;
    }
    void bind(size_t action, int physical) {
        if (physical < 0 || physical >= int(std::size(masks))) return;
        auto& target = buttons.at(action);
        for (auto& old : buttons)
            if (old == physical) old = target;
        target = physical;
    }
    int threshold() const { return (32768 * deadPercent + 50) / 100; }
    int turn(std::int16_t value) const {
        const int axis = steering(value,threshold());
        // Keep the original integer transfer exactly at the default setting.
        if (sensitivity == 50 || axis == 0) return axis;
        const int limit = axis < 0 ? -32768 : 32767;
        const double power = std::exp2((sensitivity-50)/50.);
        return int(std::lround(limit * (1 - std::pow(1 - double(axis)/limit, power))));
    }
    static unsigned pedal(int value, int percent) {
        const int dead = (255 * percent + 50) / 100;
        if (value <= dead) return 0;
        return ((value - dead) * 65535u + (255 - dead)/2) / (255 - dead);
    }
    State map(PadSample pad, Keys keys = {}) const {
        State result;
        result.buttons = keys.buttons | ((pad.buttons & 15u) << 4);
        for (size_t i=0; i<buttons.size(); ++i)
            if (pad.buttons & masks[buttons[i]]) result.buttons |= actions[i];
        result.steering = keys.left && keys.right ? 0 : keys.left ? -32768 : keys.right ? 32767
            : turn(rightStick ? pad.rx : pad.lx);
        result.throttle = keys.throttle ? 65535u : pedal(swapTriggers ? pad.lt : pad.rt, throttleDead);
        result.brake = keys.brake ? 65535u : pedal(swapTriggers ? pad.rt : pad.lt, brakeDead);
        return result;
    }
};

// Windows virtual keys. Keep the original indices for saved settings.
struct Bindings {
    std::array<int, 16> keys{'X','C','Z','S',13,38,40,37,39,'J','L','V','B',' ','Q','E'};
    Gamepad gamepad;

    template<class IsDown>
    Keys sample(IsDown down) const {
        constexpr Button buttons[]{A, B, X, Y, Start, Up, Down, Left, Right};
        Keys result;
        for (unsigned i = 0; i < 9; ++i)
            if (down(keys[i])) result.buttons |= buttons[i];
        result.left = down(keys[9]);
        result.right = down(keys[10]);
        result.throttle = down(keys[11]);
        result.brake = down(keys[12]);
        if (down(keys[13])) result.buttons |= LookBehind;
        if (down(keys[14])) result.buttons |= LookLeft;
        if (down(keys[15])) result.buttons |= LookRight;
        return result;
    }
};
void configureWindows(const Bindings& bindings);
void resumeWindows(const Bindings& bindings);

// Enter, A and Start can all dismiss Settings. Only pass held buttons
// through to their new game actions after a release and a fresh press.
struct ResumeInput {
    std::array<bool,256> heldKeys{};
    std::uint16_t heldButtons = 0;

    template<class IsDown>
    void suppress(const Bindings& bindings, IsDown down, PadSample pad) {
        heldKeys.fill(false);
        for (int key : bindings.keys) heldKeys[key] = down(key);
        heldButtons = pad.buttons;
    }
    template<class IsDown>
    State sample(const Bindings& bindings, IsDown down, PadSample pad) {
        auto keys = bindings.sample([&](int key) {
            const bool pressed = down(key);
            if (!pressed) heldKeys[key] = false;
            return pressed && !heldKeys[key];
        });
        heldButtons &= pad.buttons;
        pad.buttons &= ~heldButtons;
        return bindings.gamepad.map(pad,keys);
    }
};

struct Gamepads {
    std::array<bool,4> connected{};
    int active = 0;
    PadSample pad{};
    std::uint64_t nextScan = 0;

    // The launcher lists available slots. During a race stick with the
    // current pad until it disconnects, avoiding slow probes of empty slots.
    template<class Read>
    void poll(int slot, std::uint64_t now, Read read, bool list = true) {
        const bool scan = (list || !active) && now >= nextScan;
        if (scan) nextScan = now + 1000;
        active = 0;
        pad = {};
        for (int i=0; i<4; ++i) {
            const bool wanted = slot ? slot == i+1 : !active;
            if (!wanted && !list) continue;
            if (!scan && !(wanted && connected[i])) continue;
            PadSample sample{};
            connected[i] = read(i,sample);
            if (wanted && connected[i]) {
                active = i+1;
                pad = sample;
            }
        }
    }
    void pollWindows(int slot, bool list = true);
};

State readWindows();

// XInput View/Back is reserved for host UI and has no Dreamcast binding.
// Require a fresh press on the same pad after focus, reconnect or resume.
struct SettingsShortcut {
    int armedSlot = 0;
    bool sample(int slot, std::uint16_t buttons) {
        const bool down = (buttons & 0x0020) != 0;
        const bool pressed = slot && armedSlot == slot && down;
        armedSlot = down ? 0 : slot;
        return pressed;
    }
};
bool takeSettingsRequest();

// Begin sampling only when the driver has loaded. A button held from
// Play must be released first, and a skip must never also select Arcade.
struct OpeningButtons {
    static constexpr std::uint32_t mask = Start | A | B | X | Y;
    std::uint32_t previous = mask, consumed = 0;

    bool press(std::uint32_t buttons) {
        const auto down = buttons & mask;
        const bool fresh = (down & ~previous) != 0;
        previous = down;
        if (fresh) consumed = down;
        return fresh;
    }
    void filter(State& state) {
        consumed &= state.buttons;
        state.buttons &= ~consumed;
    }
};
inline OpeningButtons openingButtons;

// The recorded control scheme uses one stick axis. Vertical and unused
// axes stay centred, just as they do in the input plan.
using Packet = std::array<std::uint32_t, 4>;
inline Packet condition(State state, std::uint32_t header, std::uint32_t function,
                        std::uint32_t attachments, bool racing = false) {
    if ((header & 0xff00ffffu) != 0x01002009u || function != 0x01000000u || attachments > 31)
        throw std::runtime_error("Unexpected port A controller request");
    if (state.steering < -32768 || state.steering > 32767 || state.throttle > 65535
        || state.brake > 65535 || state.buttons > 65535)
        throw std::runtime_error("Invalid controller sample");
    auto pressed = state.buttons & 0x06feu;
    const auto x = std::uint32_t(state.steering + 32768) >> 8;
    if (racing) {
        // Pinned maple_racing_controller uses the transmitted steering byte
        // to assert D-pad directions before opposing inputs cancel.
        pressed &= ~(X | Y);
        if (x < 0x40) pressed |= Left;
        if (x > 0xbe) pressed |= Right;
    }
    if ((pressed & (Up | Down)) == (Up | Down)) pressed &= ~(Up | Down);
    if ((pressed & (Left | Right)) == (Left | Right)) pressed &= ~(Left | Right);
    const auto sender = (header >> 16) & 255;
    return {0x03200008u | (attachments << 16) | (sender << 8), function,
            (pressed ^ 0xffffu) | ((state.throttle >> 8) << 16) | ((state.brake >> 8) << 24),
            0x80808000u | x};
}

// Never touch a physical device during scripted playback. Sample once at
// the first live poll in a scanout and hold through any following polls.
class Source {
    std::uint64_t last = 0;
    bool live = false;
    State held{};
public:
    template<class Read>
    State poll(std::uint64_t frame, const State* script, Read read) {
        if (script) {
            live = false;
            return *script;
        }
        if (!live || last != frame) {
            held = read();
            last = frame;
            live = true;
        }
        return held;
    }
};
} // namespace f355::input
