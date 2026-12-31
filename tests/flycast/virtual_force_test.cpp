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

static void drivingMix(int sign) {
    for (int level : {0,50,100}) {
        Model model;
        Mix mix{0,0,level,level};
        Sample s;
        auto step = [&] { ++s.tick; return model.update(s, s.tick * 17, &mix); };
        s.kph = 90;
        zero(step(),"prime");
        s.steering = sign*8192;
        const float damping = -.08f*sign*(level/100.f);
        check(step().damping==damping && !step().damping);
        s.steering = 0;
        check(step().damping==-damping);
        s.kph = 50;
        s.contact = 0x20;
        s.counter = 30;
        s.angle = sign*7000;
        auto r = step();
        check(r.hit && r.collision && r.impact==-.15f*sign*(level/100.f));
        mix.impact = 0;
        check(!step().impact);
        mix.damping = -1;
        zero(step(),"invalid");
    }
}

static void protection(int sign) {
    Model model;
    Sample s;
    auto step = [&] { ++s.tick; return model.update(s, s.tick * 17); };
    s.kph = 90;
    s.steering = sign * 27000;
    s.front[0] = s.front[1] = {-480.f * sign, 320, .13f, 900};
    zero(step(), "prime");
    auto r = step();
    check(!r.relief && r.output == -.2f * sign);
    s.front[0].slip = s.front[1].slip = std::int16_t(2500 * sign);
    r = step();
    check(r.relief == .25f && r.output == -.15f * sign);
    s.steering *= -1;
    check(!step().relief); // restoring a slide
    s.steering *= -1;
    s.kph = 76;
    check(!step().collision);
    s.kph -= 15;
    s.front[0].lateral = s.front[1].lateral = -3600.f * sign;
    r = step();
    check(r.collision && !r.hit && !r.impact && !r.clipped && std::abs(r.target) > 1);
    for (int i = 1; i < Model::impactTicks; ++i) {
        r = step();
        check(r.collision && std::abs(r.output) <= .30f && std::abs(r.guarded) < .30f);
    }
    check(!step().collision);
    s.counter = 30;
    s.contact = 0x20;
    s.angle = 0;
    r = step();
    check(r.collision && !r.hit && std::abs(r.output) <= .30f);
    s.front[0].lateral = s.front[1].lateral = 3600.f * sign;
    check(step().output == 0); // discard previous direction
    check(step().output == Model::impactStep * sign);
    zero(model.stop("reset"), "reset");
    zero(step(), "prime");
    check(!step().collision);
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

static void roadFeel() {
    RoadFeel road;
    Sample s;
    Result r{"active"};
    auto tick = [&](int speed,int left,int right,bool controlled=true) {
        s.kph=speed;
        s.front[0].load=float(left);
        s.front[1].load=float(right);
        Signal signal{0,0,0,controlled};
        road.apply(signal,s,r);
        return signal;
    };
    auto silent=[](Signal signal) { return !signal.road && !signal.kerb; };
    check(silent(tick(0,400,400)));
    check(silent(tick(20,400,400)));
    check(tick(90,400,400).road!=0);
    check(!tick(90,600,600).kerb); // common bump
    check(!tick(90,600,600).kerb);
    check(!tick(90,650,550).kerb); // smooth weight transfer
    check(!tick(90,700,500).kerb);
    check(!tick(90,700,500).kerb);
    r.output=.1f;
    auto strike=tick(90,700,100);
    check(strike.kerb==-1.f);
    float sum=strike.kerb;
    for (int i=1;i<RoadFeel::length;++i) {
        auto next=tick(90,700,500);
        check(next.kerb==RoadFeel::pulse[i]);
        sum+=next.kerb;
    }
    check(std::abs(sum)<1e-5f && !tick(90,700,500).kerb);
    r.output=-.1f;
    check(tick(90,200,500).kerb==1.f);
    check(silent(tick(90,400,400,false)));
    check(silent(tick(90,800,0)));
    check(!tick(90,800,0).kerb);
    check(silent(tick(90,0,0)));
    check(!tick(90,400,400).kerb);
    tick(0,0,0,false);
    check(!tick(29,454,206).impactDip);
    r.collision=true;
    auto impact=tick(9,489,175);
    check(impact.impactDip==100 && silent(impact));
    for (int i=0;i<19;++i) check(!tick(12,323,228).impactDip);
    check(tick(2,326,241).impactDip==50);
    tick(0,0,0,false);
    r.collision=false;
    tick(95,550,400);
    r.hit=true;
    check(!tick(60,900,0).impactDip);
    check(silent(tick(60,0,900)));
    r.hit=false;
    tick(0,0,0,false);
    tick(122,500,120);
    tick(122,500,120);
    // A nine km/h loss with tyre reversal on the DD1 fell just below
    // the impact threshold. Give the existing tyre response priority.
    r.tyre=.51f;
    check(silent(tick(113,500,120)));
    for (int i=1;i<Model::impactTicks;++i) check(silent(tick(113,800,0)));
    check(!tick(113,800,0).kerb);
    // One complete 120 m repeat of the spatial texture at 108 km/h.
    tick(0,0,0,false);
    tick(108,300,300);
    float mean=0,peak=0;
    for (int i=0;i<240;++i) {
        auto next=tick(108,300,300);
        check(!next.kerb && next.fresh(0));
        mean+=next.road;
        peak=std::max(peak,std::abs(next.road));
    }
    check(std::abs(mean)<.001f && peak>.5f);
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
    for (auto callback : {0x0c041460u, 0x0c041680u}) {
        put(0x42c, callback);
        check(!std::strcmp(read(), "inactive")); // Continue restart and countdown
    }
    put(0x42c, 0x0c03d420u);
    check(!read());
    put(0x2bc578, 0u);
    check(!std::strcmp(read(), "pointers"));
}

int main() {
    drivingMix(1);
    drivingMix(-1);
    dynamics(1);
    dynamics(-1);
    protection(1);
    protection(-1);
    discontinuities();
    sampling();
    roadFeel();
}
