// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/input/controller.h"
#include <algorithm>
#include <stdexcept>

using namespace f355::input;

static void check(bool ok) {
    if (!ok) throw std::runtime_error("F355 controller test failed");
}

static Packet report(State sample) {
    return condition(sample, 0x01002009, 0x01000000, 3);
}

static void testWire() {
    check(report({}) == Packet{0x03230008, 0x01000000, 0x0000ffff, 0x80808080});
    check(report({A | Start, -32768, 65535, 0})[2] == 0x00fffff3);
    check(report({Left | Right | Up | Down | 0xf901}) == report({}));
    check(condition({}, 0x01102009, 0x01000000, 1)[0] == 0x03211008);
    for (auto invalid : {0x01000109u, 0x01006009u, 0x01002001u, 0x00002009u}) {
        bool rejected = false;
        try { condition({}, invalid, 0x01000000, 0); }
        catch (const std::runtime_error&) { rejected = true; }
        check(rejected);
    }
}

static void testBindings() {
    const Gamepad defaults;
    auto controls = [&](std::uint16_t buttons, std::int16_t stick, std::uint8_t rt, std::uint8_t lt, Keys keys = {}) {
        return defaults.map({buttons,stick,0,rt,lt},keys);
    };
    const Button codes[] = {Up, Down, Left, Right, Start, A, B, X, Y};
    const unsigned masks[] = {1, 2, 4, 8, 16, 0x1000, 0x2000, 0x4000, 0x8000};
    for (unsigned i = 0; i < 9; ++i)
        check(controls(masks[i], 0, 0, 0).buttons == codes[i]);
    check(controls(0x0fe0, 0, 0, 0).buttons == 0);
    check(steering(3277) == 0 && steering(-3277) == 0);
    check(steering(3278) > 0 && steering(-3278) < 0);
    check(steering(-32768) == -32768 && steering(32767) == 32767);
    int previous = -32768;
    std::array<bool, 256> reachable{};
    for (int v = -32768; v <= 32767; ++v) {
        const auto sample = controls(0, static_cast<std::int16_t>(v), 0, 0);
        check(sample.steering >= previous);
        previous = sample.steering;
        reachable[report(sample)[3] & 255] = true;
    }
    check(std::all_of(reachable.begin(), reachable.end(), [](bool seen) { return seen; }));
    for (unsigned value = 0; value <= 255; ++value) {
        const auto sample = controls(0, 0, value, 255 - value);
        check(report(sample)[2] == (0xffffu | (value << 16) | ((255 - value) << 24)));
    }
    Keys keys{Start, true, false, true, false};
    check(report(controls(0x1000, 23456, 32, 128, keys)) == report({Start | A, -32768, 65535, 32896}));
    keys.right = true;
    keys.brake = true;
    check(report(controls(0, 8000, 0, 0, keys)) == report({Start, 0, 65535, 65535}));
}

static void testGamepad() {
    Gamepad pad;
    pad.rightStick = pad.swapTriggers = true;
    pad.deadPercent = 20;
    pad.throttleDead = 10;
    pad.brakeDead = 40;
    pad.bind(0,1); // B for Confirm swaps A and B
    pad.bind(4,4); // LB for Start
    check(pad.map({0x2101,32767,0,102,26}).buttons == (A | Start | Up));
    check(pad.map({0x1010}).buttons == B);
    auto zero = pad.map({0,-32768,6554,102,26});
    check(!zero.steering && !zero.throttle && !zero.brake);
    auto first = pad.map({0,0,6555,103,27});
    check(first.steering > 0 && first.throttle && first.brake);
    check(pad.map({0,0,0,255,0}).brake == 65535 && !pad.map({0,0,0,255,0}).throttle);
    check(pad.map({0,0,0,0,255}).throttle == 65535 && !pad.map({0,0,0,0,255}).brake);
    const int linear = pad.turn(16384);
    for (int sensitivity : {0,25,50,75,100}) {
        pad.sensitivity = sensitivity;
        check(pad.turn(-32768) == -32768 && pad.turn(32767) == 32767 && pad.turn(0) == 0);
        check(sensitivity < 50 ? pad.turn(16384) < linear : sensitivity == 50 ?
              pad.turn(16384) == linear : pad.turn(16384) > linear);
        int previous = -32768;
        for (int v=-32768; v<=32767; ++v) {
            const int value = pad.turn(static_cast<std::int16_t>(v));
            check(value >= previous);
            previous = value;
        }
    }
    check(report(pad.map({0x1000,0,32767,0,0},{Start,true,false,true,true})) ==
          report({Start | B,-32768,65535,65535}));
}

static void testDevices() {
    Gamepads pads;
    int calls = 0, mask = 10;
    auto read = [&](int index, PadSample& sample) {
        ++calls;
        sample.rt = static_cast<std::uint8_t>(index+1);
        return (mask & (1<<index)) != 0;
    };
    pads.poll(0,0,read);
    check(calls == 4 && pads.active == 2 && pads.pad.rt == 2);
    pads.poll(4,1,read);
    check(calls == 5 && pads.active == 4 && pads.pad.rt == 4);
    mask = 2;
    pads.poll(4,2,read);
    check(calls == 6 && !pads.active && !pads.pad.rt);
    mask = 10;
    pads.poll(4,999,read);
    check(calls == 6 && !pads.active);
    pads.poll(4,1000,read);
    check(pads.active == 4);
    mask = 8;
    pads.poll(0,1001,read);
    check(pads.active == 4);
    mask = 0;
    pads.poll(0,1002,read);
    check(!pads.active && !pads.pad.rt);

    Gamepads live;
    calls = 0;
    mask = 10;
    live.poll(0,0,read,false);
    check(calls == 2 && live.active == 2);
    mask = 11; // A new player 1 must not take over the car mid-race.
    live.poll(0,5000,read,false);
    check(calls == 3 && live.active == 2);
    mask = 9;
    live.poll(0,5100,read,false);
    check(!live.active && !live.pad.rt);
    live.poll(0,5110,read,false);
    check(live.active == 1);
    live = {};
    calls = 0;
    live.poll(4,0,read,false);
    check(calls == 1 && live.active == 4);
}

static void testSettingsResume() {
    ResumeInput input;
    Bindings bindings;
    std::swap(bindings.keys[4],bindings.keys[11]); // Enter now accelerates.
    bindings.gamepad.bind(0,1);
    bindings.gamepad.rightStick = true;
    auto enter = [](int key) { return key == 13; };
    auto released = [](int) { return false; };
    PadSample held{0x1010,0,32767,0,255};
    input.suppress(bindings,enter,held);
    check(report(input.sample(bindings,enter,held)) == report({0,32767,0,65535}));
    held.buttons |= 0x2000;
    check(input.sample(bindings,enter,held).buttons == A);
    check(report(input.sample(bindings,released,{})) == report({}));
    check(report(input.sample(bindings,enter,held)) == report({A|B|Start,32767,65535,65535}));
}

static void testHandoff() {
    Source source;
    unsigned reads = 0;
    auto hardware = [&]() { return ++reads == 1 ? Gamepad{}.map({0x2000, 32767, 0, 255, 0}) : State{}; };
    const State plan{Start, -32768, 0, 65535};
    check(report(source.poll(3960, &plan, hardware)) == report(plan) && !reads);
    check(report(source.poll(3961, nullptr, hardware)) == report({B, 32767, 65535, 0}));
    check(source.poll(3961, nullptr, hardware).buttons == B && reads == 1);
    check(report(source.poll(3962, nullptr, hardware)) == report({}) && reads == 2);
}

int main() {
    testWire();
    testBindings();
    testGamepad();
    testDevices();
    testSettingsResume();
    testHandoff();
}
