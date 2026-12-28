// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/input/force_trace.h"
#include <limits>
#include <stdexcept>
#include <vector>

using namespace f355::wheel::force;

static void check(bool ok) {
    if (!ok) throw std::runtime_error("Virtual steering force test failed");
}

static void zero(Result r, const char* state) {
    check(!std::strcmp(r.state, state) && r.output == 0 && r.target == 0 && !r.hit);
}

static void dynamics(int sign) {
    Model model;
    Sample s;
    auto step = [&] { ++s.tick; return model.update(s, s.tick * 17); };
    zero(step(), "prime");
    s.steering = sign * 8192;
    auto r = step();
    check(sign * r.centre < 0 && sign * r.damping < 0 && r.tyre == 0);
    check(step().damping == 0);
    s.steering = 0;
    r = step();
    check(!r.centre && sign * r.damping > 0);
    check(!step().output);

    s.kph = 90;
    s.front[0] = {-600.f * sign, 300, .25f};
    s.front[1] = {-360.f * sign, 200, .50f};
    r = step();
    check(r.output == -.2f * sign && !r.limited && !r.clipped);
    s.front[0].response = 1;
    s.steering = sign * 32766;
    r = step();
    check(!r.centre && !r.damping && r.tyre == -.2f * sign);
    s.front[0].load = s.front[1].load = 0;
    check(step().tyre == 0);
    s.front[0].load = 40;
    check(step().tyre == -.1f * sign);

    s.front[0] = {-6000.f * sign, 300, 1};
    r = step();
    check(r.clipped && r.limited && std::abs(r.output) <= .1f + Model::maxStep);
    for (int i = 0; i < 5; ++i) r = step();
    check(r.output == -sign && r.clipped && !r.limited);
    s.front[0].lateral = 6000.f * sign;
    r = step();
    check(r.output == sign * (Model::maxStep - 1) && r.limited);

    s.counter = 30;
    s.angle = sign * 7000;
    s.kph = 70;
    check(!step().hit); // wrong contact
    s.counter = 29;
    step();
    s.contact = 0x20;
    s.counter = 30;
    s.kph = 30;
    r = step();
    check(r.hit && r.impact == -.15f * sign);
    for (int i = 3; i >= 0; --i) {
        --s.kph;
        r = step();
        check(!r.hit && r.impact == -.15f * sign * (.25f * i));
    }
    s.counter = 29;
    step();
    s.counter = 30;
    --s.kph;
    check(step().hit);
    zero(model.stop("pause"), "pause");
    zero(step(), "prime");
    check(!step().impact);
}

static void discontinuities() {
    Model model;
    Sample s;
    s.steering = 32766;
    zero(model.update(s, 100), "prime");
    ++s.tick;
    check(model.update(s, 117).output < 0);
    zero(model.update(s, 134), "tick");
    s.tick += 2;
    zero(model.update(s, 151), "tick");
    --s.tick;
    zero(model.update(s, 168), "tick");
    ++s.tick;
    zero(model.update(s, 300), "timeout");
    ++s.tick;
    zero(model.update(s, 200), "timeout");
    ++s.tick;
    check(model.update(s, 217).output < 0);
    for (float value : {std::numeric_limits<float>::infinity(),
                        std::numeric_limits<float>::quiet_NaN(), 1.e30f}) {
        s.front[1].lateral = value;
        zero(model.update(s, 234), "invalid");
        s.front[1].lateral = 0;
        zero(model.update(s, 251), "prime");
    }
    s.front[0].load = -1;
    zero(model.update(s, 268), "invalid");
    s.front[0].load = 100;
    s.kph = 1000;
    zero(model.update(s, 285), "invalid");
    s.kph = 60;
    s.steering = -32768;
    zero(model.update(s, 302), "invalid");
}

static void sampling() {
    std::vector<std::uint8_t> ram(0x300000);
    auto put = [&](unsigned at, auto value) {
        std::memcpy(ram.data() + at, &value, sizeof(value));
    };
    Sample s;
    auto read = [&] { return sample(ram.data(), ram.size(), s); };
    check(sample(ram.data(), 1024, s) && read());
    put(0x2b9bd0, 5u);
    unsigned n = 0;
    for (auto callback : {0x0c055ec0u, 0x0c05ab60u, 0x0c049d60u, 0x0c03d420u}) {
        ++n;
        put(0x2bbde4 + 4 * n, 0x0c000000u + 256 * n);
        put(256 * n + 0x2c, callback);
    }
    put(0x410, 0x0c2a40e0u);
    check(!std::strcmp(read(), "pointers"));
    for (unsigned i = 0; i < 4; ++i) put(0x2bc56c + i * 4, 0x0c2bc57cu + i * 0xf8);
    put(0x2bc57c + 0xf8 + 0xb4, -432.5f);
    put(0x2a40e0 + 0xea, std::int16_t(-8192));
    check(!read() && s.front[1].lateral == -432.5f && s.steering == -8192);
    put(0x42c, 0x0c020ee0u);
    put(0x414, 44u);
    put(0x2a9188, 1u);
    put(0x2a918c, 44u);
    put(0x2a9194, 0x0c2a40e0u);
    put(0x2a91a0, 0x0c03d420u);
    bool player = false;
    check(f355::presentation::trackScene(ram.data(), ram.size(), &player) && player);
    check(!std::strcmp(read(), "inactive")); // camera survives pause, force does not
    put(0x42c, 0x0c03d420u);
    check(!read());
    put(0x2bc578, 0u);
    check(!std::strcmp(read(), "pointers"));
}

int main() {
    dynamics(1);
    dynamics(-1);
    discontinuities();
    sampling();
}
