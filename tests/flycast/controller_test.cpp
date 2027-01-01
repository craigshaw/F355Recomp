// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/input/controller.h"
#include "../../src/runtime/input/wheel.h"
#include "../../src/runtime/input/wheel_monitor.h"
#include "../../src/runtime/presentation/force_meter.h"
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

static void testRacingController() {
    auto wheel = [](State sample, unsigned attached = 3) {
        return condition(sample, 0x01002009, 0x01000000, attached, true);
    };
    check(wheel({}) == report({}));
    check(wheel({}, 1)[0] == 0x03210008);
    check(wheel({X | Y | A | B | Start | Up, 0, 0x1234, 0xabcd}) ==
          Packet{0x03230008, 0x01000000, 0xab12ffe1, 0x80808080});
    // Adjacent signed samples straddle 63/64 and 190/191 on the wire.
    check(wheel({0,-16385}) == report({Left,-16385}));
    check(wheel({0,-16384}) == report({0,-16384}));
    check(wheel({0,16127}) == report({0,16127}));
    check(wheel({0,16128}) == report({Right,16128}));
    check(wheel({Right,-32768}) == report({0,-32768}));
    check(wheel({Left,32767}) == report({0,32767}));
    check(wheel({Up | Down | Left | Right,0}) == report({}));
    for (int x = 0; x < 256; ++x) {
        const unsigned buttons = x < 64 ? Left : x > 190 ? Right : 0u;
        const int angle = x * 256 - 32768;
        check(wheel({X | Y,angle}) == report({buttons,angle}));
    }
}

static void testCalibration() {
    using namespace f355::wheel;
    Calibration calibration;
    for (unsigned x=0;x<=65535;++x) {
        const auto s = calibration.apply({A,int(x)-32768,x,65535-x});
        check(s.steering==int(x)-32768 && s.throttle==x && s.brake==65535-x && s.buttons==A);
    }
    auto& rim = calibration.axes[0];
    rim = {1000,31000,56000,5,10,false};
    check(rim.steer(0)==-32768 && rim.steer(31000)==0 && rim.steer(65535)==32767);
    check(rim.steer(29500)==0 && rim.steer(32250)==0);
    check(rim.steer(4000)==-32768 && rim.steer(53500)==32767);
    check(rim.steer(16750)==-16384 && rim.steer(42875)==16384);
    rim.reverse = true;
    check(rim.steer(0)==32767 && rim.steer(31000)==0 && rim.steer(65535)==-32768);
    calibration.axes[1] = {2000,32768,52000,4,6,true};
    calibration.axes[2] = {1000,32768,61000,0,0,false};
    const auto s = calibration.apply({Up,0,27500,61000});
    check(s.buttons==Up && s.throttle==32768 && s.brake==65535);
    check(calibration.axes[1].pedal(50000)==0 && calibration.axes[1].pedal(5000)==65535);

    Feed feed;
    Calibration half;
    half.axes[1].low = half.axes[2].low = 32768;
    for (int t=10;t<300;t+=10) feed.update({0,0,32768,32768},t,half);
    check(!feed.ready && !feed.resume({0,0,32768,32768},310,half));
    const State neutral{0,31000-32768,52000,1000};
    for (int t=320;t<550;t+=10) feed.update(neutral,t,calibration);
    check(feed.ready && !feed.last.steering && !feed.last.throttle && !feed.last.brake);
    feed.clear();
    check(feed.resume({Down,31000-32768,27500,61000},580,calibration));
    check(feed.last.throttle==32768 && feed.last.brake==65535 && !feed.last.buttons);

    RangeCapture range;
    unsigned now=0;
    auto step = [&](int x) { range.sample(x,now+=40); };
    auto hold = [&](int x) { for (int i=0;i<6;++i) step(x); };
    AxisCalibration learned;
    learned.inner = 3;
    // Settle inside the noise band. The initial reading is only a
    // stability reference, not the centre the player confirms.
    step(29380);
    check(!range.advance(true,learned,now));
    hold(29100);
    check(range.advance(true,learned,now) && range.origin==29100);
    step(30000);
    step(65535); // One spurious reading must not count as a lock.
    hold(29100);
    check(!range.advance(true,learned,now));
    step(64100);
    step(64100);
    check(!range.advance(true,learned,now));
    hold(29100);
    check(range.advance(true,learned,now));
    step(60000);
    step(60000); // Same direction cannot become the other lock.
    hold(29100);
    check(!range.advance(true,learned,now) && learned.low==0 && learned.high==65535);
    step(1100);
    step(1100);
    hold(29100);
    check(range.advance(true,learned,now));
    check(learned==AxisCalibration{1100,29100,64100,3,0,true});
    AxisCalibration pedal;
    hold(59000);
    check(range.advance(false,pedal,now));
    step(3000);
    step(3000);
    hold(59000);
    check(!range.advance(false,pedal,now+200));
    now+=200;
    step(58750);
    check(!range.active() && pedal==AxisCalibration{});
    hold(59000);
    check(range.advance(false,pedal,now));
    step(3000);
    step(3000);
    hold(59000);
    check(range.advance(false,pedal,now));
    check(pedal.high==59000 && pedal.pedal(59000)==0 && pedal.pedal(3000)==65535 && pedal.reverse);
}

static void testSources() {
    using namespace f355::wheel;
    Device base,usb,rim;
    base.id=std::wstring(44,L'a');
    base.axes=0x23;
    usb.id=std::wstring(44,L'b');
    usb.axes=0xc0;
    rim.id=std::wstring(44,L'c');
    rim.mapping.buttons=14;
    usb.name=rim.name=L"USB controller";
    Devices devices;
    devices.inputs={rim,usb};
    std::array<AxisFrame,4> frames{};
    auto& wheel=frames[0];
    auto& pedals=frames[1];
    wheel.present=base.axes;
    pedals.present=usb.axes;
    wheel.time=120;
    pedals.time=100;
    frames[2].time=118;
    SourcePlan plan;
    Sources bindings;
    MappedAxes result;
    Mapping original;
    check(plan.resolve(base,devices,bindings) && plan.count==1);
    for (int x=0;x<=65535;++x) {
        wheel.raw[0]=x;
        wheel.raw[1]=65535-x;
        wheel.raw[5]=(x+4321)&65535;
        auto expected=original.sample(wheel.raw.data(),0,0xffffffff);
        check(plan.sample(frames,120,result));
        check(result.state.steering==expected.steering && result.state.throttle==expected.throttle &&
              result.state.brake==expected.brake && result.oldest==120);
    }
    bindings.axes[1]={usb.id,7,false};
    bindings.axes[2]={usb.id,6,true};
    bindings.buttons=rim.id;
    base.axes=1; // Steering-only base and a separate two-axis pedal set.
    check(plan.resolve(base,devices,bindings) && plan.count==3 && plan.buttons==2);
    pedals.range[7]={-1024,1023};
    pedals.range[6]={0,255};
    pedals.raw[7]=1023;
    pedals.raw[6]=0;
    check(plan.sample(frames,120,result) && result.state.throttle==65535 && result.state.brake==65535);
    check(result.oldest==100 && result.raw[1]==1023 && result.ranges[2].high==255);
    check(!plan.sample(frames,201,result) && !result.state.throttle && !result.state.brake);
    frames[2].time=0;
    check(!plan.sample(frames,120,result));
    frames[2].time=115;
    pedals.present=0x40;
    check(!plan.sample(frames,120,result));
    pedals.present=usb.axes;
    std::reverse(devices.inputs.begin(),devices.inputs.end());
    check(plan.resolve(base,devices,bindings) && plan.devices[1]->id==usb.id && plan.devices[2]->id==rim.id);
    devices.inputs.push_back(usb);
    check(!plan.resolve(base,devices,bindings));
    devices.inputs={rim};
    check(!plan.resolve(base,devices,bindings));
    devices.inputs={usb,rim};
    bindings.axes[2]=bindings.axes[1];
    check(!plan.resolve(base,devices,bindings));
    bindings.axes[2].invert=true;
    check(plan.resolve(base,devices,bindings) && plan.split);
    check(plan.sample(frames,120,result) && !result.state.brake && result.state.throttle==65535);
    pedals.raw[7]=-1024;
    check(plan.sample(frames,120,result) && !result.state.throttle && result.state.brake==65535);
    pedals.range[7]={0,65535};
    pedals.raw[7]=32768;
    check(plan.sample(frames,120,result) && !result.state.brake && !result.state.throttle);
    bindings.axes[0]={usb.id,6,false};
    check(!plan.resolve(base,devices,bindings));
    bindings.axes[0]={{},0,true};
    check(!bindings.originalSteering(base.mapping));
    bindings.axes[2]={{},0,false};
    check(!plan.resolve(base,devices,bindings));

    // Stable control at rest, slight noise on throttle, inverted load cell.
    Movement capture;
    pedals.raw[6]=255;
    capture.add(usb.id,pedals);
    auto read=[&](const auto& id){return id==usb.id ? &pedals : nullptr;};
    pedals.raw[7]+=10;
    pedals.raw[6]=35;
    capture.update(read,100);
    check(capture.selected==0 && !capture.ambiguous && !capture.returned);
    pedals.raw[6]=255;
    capture.update(read,140);
    capture.update(read,300);
    check(capture.returned && capture.channels[0].peak<0);
    capture={};
    capture.add(usb.id,pedals);
    pedals.raw[6]=5;
    pedals.raw[7]=65535;
    capture.update(read,100);
    check(capture.ambiguous && !capture.returned);
}

static void testRimButtons() {
    using namespace f355::wheel;
    const auto base=RimButtons::defaults(Profile{},1);
    using R=RimButtons;
    const int paddleUp=R::primary(R::shiftUp), paddleDown=R::primary(R::shiftDown);
    check(base.valid() && base.codes[paddleUp]==5 && base.codes[paddleDown]==6);
    auto map=base;
    map.assign(R::primary(R::a),17);
    map.assign(R::secondary(R::a),27);
    map.assign(R::primary(R::b),18);
    map.assign(R::primary(R::start),128);
    check(map.valid() && map.conflict(R::primary(R::b),17)==R::primary(R::a));
    check(map.find(17)==R::primary(R::a) && map.find(27)==R::secondary(R::a));
    check(map.find(0)<0 && !hatControl(0,0xffffffff) && hatControl(3,27000)==144);

    auto checkLayout=[&](const R& layout, bool driving) {
        for (int slot=0;slot<R::slots;++slot) {
            const unsigned code=layout.codes[slot];
            if (!code) continue;
            Feed f;
            check(f.resume({},10));
            RimInput reader;
            reader.context(driving,f);
            if (code<=128) reader.change(code,true,layout,f);
            else reader.hat(0,(code-129)*9000,layout,f);
            f.update({reader.buttons(layout,true)},11);
            const auto state=f.consume(11);
            const auto action=R::action(slot);
            const bool ignored=driving ? action==R::up || action==R::down :
                                         action==R::shiftUp || action==R::shiftDown || action==R::lookBehind ||
                                         action==R::lookLeft || action==R::lookRight;
            check(state.buttons==(ignored ? 0 : R::keys[action]));
            const unsigned camera = LookBehind | LookLeft | LookRight;
            check((condition(state,0x01002009,0x01000000,3,true)[2]&65535)==(65535^(state.buttons & ~camera)));
            check(f.consume(12).buttons==((driving && (action==R::shiftUp || action==R::shiftDown))
                                          ? 0 : state.buttons));
        }
    };
    const auto legacy=Rims::decode(L"0|Porsche Endurance,5,6,1,2,10,7,12,4,129,131,132,130");
    const auto paired=Rims::decode(L"v2:0|Porsche Endurance,7,0,11,0,1,0,129,5,131,6,132,0,130,0");
    R full;
    for (int slot=0;slot<R::slots;++slot) full.assign(slot,slot+1);
    for (bool driving : {false,true}) {
        checkLayout(legacy.buttons(base),driving);
        checkLayout(paired.buttons(base),driving);
        checkLayout(full,driving);
    }

    Feed feed;
    check(feed.resume({},10));
    RimInput rim;
    auto poll=[&] {
        feed.update({rim.buttons(map,feed.ready)},11);
        return feed.consume(11).buttons;
    };
    // Neither a menu paddle pull nor a held D-pad at resume can change gear.
    check(!rim.change(5,true,map,feed) && !poll());
    rim.hat(0,0,map,feed);
    check(poll()==Up);
    rim.context(true,feed);
    check(!poll());
    rim.change(5,false,map,feed);
    rim.hat(0,18000,map,feed);
    check(!poll());
    rim.context(false,feed);
    check(!poll());
    rim.hat(0,0,map,feed);
    check(poll()==Up && poll()==Up);
    rim.hat(0,0xffffffff,map,feed);
    check(!poll());
    rim.change(17,true,map,feed);
    check(poll()==A);
    rim.context(true,feed);
    check(!poll()); // menu confirm held across the start cannot toggle an assist
    rim.change(17,false,map,feed);
    rim.change(17,true,map,feed);
    rim.change(17,false,map,feed);
    check(poll()==A && !poll());
    rim.change(18,true,map,feed);
    check(poll()==B);
    rim.change(18,false,map,feed);
    check(rim.change(5,true,map,feed));
    check(!rim.change(5,true,map,feed) && poll()==Up && !poll() && !poll());
    rim.change(5,false,map,feed);
    check(rim.change(6,true,map,feed));
    rim.change(6,false,map,feed);
    check(rim.change(5,true,map,feed));
    check(poll()==Down && !poll() && poll()==Up && !poll());
    rim.change(5,false,map,feed);
    rim.change(128,true,map,feed);
    check(poll()==Start);
    rim.context(false,feed);
    check(!poll());
    rim.change(128,false,map,feed);
    rim.change(128,true,map,feed);
    check(poll()==Start);
    rim.change(128,false,map,feed);

    map.assign(R::primary(R::left),144);
    rim.hat(3,27000,map,feed);
    check(poll()==Left);
    rim.hat(3,0xffffffff,map,feed);
    rim.context(true,feed);
    map.assign(paddleDown,144);
    check(rim.hat(3,27000,map,feed));
    check(poll()==Down && !poll());
    rim.hat(3,0xffffffff,map,feed);
    map.assign(paddleDown,0);
    check(!rim.hat(3,27000,map,feed) && !poll());

    check(rim.presses[paddleUp]==2 && rim.presses[paddleDown]==2);
    check(rim.presses[R::primary(R::a)]==2 && rim.presses[R::primary(R::b)]==1);
    rim.change(27,true,map,feed);
    rim.change(17,true,map,feed);
    check(poll()==A);
    rim.change(17,false,map,feed);
    check(poll()==A); // the other physical control is still held
    rim.change(27,false,map,feed);
    check(!poll());

    // A rapid buffered tap and another tap of that same button must
    // remain distinguishable to the slower launcher timer.
    MonitorFrame frame;
    Mapping m;
    std::int32_t raw[8]{};
    unsigned char held[128]{};
    std::uint32_t hats[]{0xffffffff,0xffffffff,0xffffffff,0xffffffff};
    auto sample=[&](unsigned n) { frame.sample(m,raw,held,128,hats,4,n); };
    sample(128);
    const auto first=frame;
    sample(128);
    check(frame.lastControl==128 && frame.presses==2 && !frame.sameReading(first));
    sample(0);
    check(frame.presses==2);
    unsigned tap=0;
    MonitorFrame::record(tap,MonitorFrame::cardinal(3,27000));
    sample(tap);
    check(frame.lastControl==144 && !frame.down(144));
    MonitorFrame::record(tap,7);
    sample(tap);
    check(!frame.lastControl);
    hats[3]=27000;
    sample(0);
    check(frame.lastControl==144 && frame.down(144));
    hats[3]=0xffffffff;
    sample(0);
    hats[0]=4500;
    sample(0);
    check(!frame.lastControl);
    held[2]=held[6]=0x80;
    sample(0);
    check(!frame.lastControl);
}

static void testWheel() {
    using namespace f355::wheel;
    Mapping map;
    check(map.profile.matches(0x0eb7, 6, 108) && !map.profile.matches(0x0eb7, 6, 63));
    check(!direction(0xffffffff) && direction(0) == Up && direction(18000) == Down);
    check(direction(27000) == Left && direction(9000) == Right);
    Axis axis{-2000, 2000};
    check(axis.normalise(-2010, false) == 0 && axis.normalise(0, false) == 32768);
    check(axis.normalise(-2000, true) == 65535 && axis.normalise(2300, true) == 0);

    f355::presentation::ForceMeter meter;
    using Feedback=f355::presentation::ForceMeter::Feedback;
    check(meter.status(false,true,true)==Feedback::off && meter.status(false,false,true)==Feedback::off);
    check(meter.status(true,false,false)==Feedback::normal);
    check(meter.status(true,false,true)==Feedback::recovering);
    check(meter.status(true,true,true)==Feedback::locked && meter.status(true,true,false)==Feedback::locked);
    check(!meter.steeringFraction() && !meter.steeringPercent());
    for (int sign : {-1,1}) {
        meter.steering = sign<0 ? -32768 : 32767;
        check(meter.steeringFraction()==sign && meter.steeringPercent()==100*sign);
        meter.steering = 16384*sign;
        check(meter.steeringPercent()==50*sign);
    }

    MonitorFrame view;
    unsigned char buttons[128]{};
    std::int32_t sample[]{65535,0,0,0,0,49151,0,0};
    std::uint32_t hats[]{0xffff,4500,18000,31500};
    buttons[4]=buttons[107]=0x80;
    view.sample(map,sample,buttons,108,hats,4,5);
    check(view.status==MonitorFrame::Status::live && view.mapped.steering==32767);
    check(view.mapped.throttle==65535 && view.mapped.brake==16384 && !view.mapped.buttons);
    check(view.raw[2]==49151 && view.ranges[1].high==65535);
    check(view.held.count()==2 && view.held[107] && view.lastButton==5);
    check(view.hats==std::array<unsigned,4>{0,2,5,8});
    const auto prior=view;
    buttons[4]=buttons[107]=0;
    view.sample(map,sample,buttons,108,hats,1,6);
    check(!view.sameReading(prior) && !view.held.any() && view.lastButton==6);
    view.sample(map,sample,buttons,108,hats,1,0);
    check(view.lastButton==6 && !view.hats[2]);
    buttons[127]=0x80;
    view.sample(map,sample,buttons,128,hats,0,0);
    check(view.lastButton==128 && view.held[127]);
    auto generic=map;
    generic.profile.steeringAxis=6;
    generic.profile.invertSteering=true;
    generic.axes[6]={-500,500};
    sample[6]=500;
    view.sample(generic,sample,buttons,0,hats,0,0);
    check(view.mapped.steering==-32768 && view.raw[0]==500 && !view.held.any());

    // Replay the DD1 report's startup, overlap and fine steering extrema.
    Feed feed;
    std::int32_t raw[8]{32767,32767,0,0,0,32767};
    for (unsigned t=10;t<4000;t+=10) feed.update(map.sample(raw,0,65535), t);
    check(!feed.ready && !feed.consume(3990).throttle);
    raw[1] = raw[5] = 65535;
    raw[0] = 32824;
    for (unsigned t=4000;t<=4150;t+=10) feed.update(map.sample(raw,0,65535), t);
    check(feed.ready && feed.consume(4150).steering == 56);
    raw[1] = raw[5] = 0;
    raw[0] = 32629;
    feed.update(map.sample(raw,0,65535),4160);
    auto state = feed.consume(4160);
    check(state.throttle == 65535 && state.brake == 65535 && state.steering == -139);
    raw[0] = 33023;
    check(map.sample(raw,0,65535).steering == 255);
    feed.press(Down);
    feed.press(Up);
    feed.press(Up);
    for (unsigned value : {unsigned(Down),0u,unsigned(Up),0u,unsigned(Up),0u})
        check(feed.consume(4170).buttons == value);
    feed.press(Down);
    check(feed.consume(4300).buttons == 0 && !feed.ready && !feed.consume(4300).throttle);
    for (unsigned t=4300;t<4600;t+=10) feed.update(map.sample(raw,0,65535),t);
    check(!feed.ready); // held pedal on reconnect

    // An F10 return is a continuation of the same verified device.
    // Reject initial driver midpoints. Take live axes without replaying shifts.
    check(!feed.resume({0,0,32768,32767},4700) && !feed.ready);
    check(feed.resume({Up,12000,65535,4200},4702));
    const auto restored = feed.consume(4703);
    check(restored.steering==12000 && restored.throttle==65535 &&
          restored.brake==4200 && !restored.buttons);
    check(!feed.consume(4900).throttle && !feed.ready);
    feed.update({0,12000,65535,4200},4901);
    check(!feed.ready); // Subsequent reconnects still require neutral.

    Steering steering;
    steering.queue(61);
    steering.complete(true);
    steering.scanout();
    steering.queue(-61);
    steering.complete(true);
    constexpr unsigned player = 0x0c2a40e0;
    check(steering.refine(player,0) == 61); // next packet arrived mid-tick
    check(steering.controlled(61) && !steering.controlled(-61));
    steering.scanout();
    check(!steering.controlled(61));
    check(steering.refine(player,-258) == -61);
    check(steering.controlled(-61));
    check(steering.refine(player,1234) == 1234 && steering.refine(player+1,-258) == -258);
    check(!steering.controlled(1234));
    steering.queue(0);
    steering.complete(false);
    steering.scanout();
    check(steering.refine(player,-258) == -61);
    check(!steering.controlled(-61)); // retained input is never fresh feedback
    int last = -32766;
    for (int v=-32768; v<=32767; ++v) {
        steering.queue(v);
        steering.complete(true);
        steering.scanout();
        int code = std::max(-127, ((v+32768)>>8)-128);
        int result = steering.refine(player, code*258);
        check(last <= result && result <= 32766 && std::abs(result-v) <= 2);
        last = result;
    }
    check(last == 32766);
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
    check(controls(0x0c60, 0, 0, 0).buttons == 0);
    check(controls(0x0100, 0, 0, 0).buttons == LookLeft);
    check(controls(0x0200, 0, 0, 0).buttons == LookRight);
    check(report(controls(0x0300, 12345, 35, 65)) == report(controls(0, 12345, 35, 65)));
    check(Bindings{}.sample([](int k){return k=='Q';}).buttons == LookLeft);
    check(Bindings{}.sample([](int k){return k=='E';}).buttons == LookRight);
    check(controls(0x0080, 0, 0, 0).buttons == LookBehind);
    check(report(controls(0x0080, 12345, 35, 65)) == report(controls(0, 12345, 35, 65)));
    auto rear = Bindings{}.sample([](int k){return k==' ' || k=='V';});
    check(rear.buttons == LookBehind && rear.throttle);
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
    check(pad.map({0x1010}).buttons == (B | LookLeft));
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

static void testOpeningButtons() {
    for (auto button : {Start, A, B, X, Y}) {
        OpeningButtons skip;
        check(!skip.press(button) && !skip.press(button)); // Held from the launcher
        check(!skip.press(0) && !skip.press(Down | Left));
        check(skip.press(button) && !skip.press(button));
        State held{button | Up, 1234, 2345, 3456};
        skip.filter(held);
        check(held.buttons == Up && held.steering == 1234 && held.throttle == 2345 && held.brake == 3456);
        skip.filter(held);
        held.buttons = button;
        skip.filter(held);
        check(held.buttons == button);
    }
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

static void testSettingsShortcut() {
    SettingsShortcut view;
    check(!view.sample(1, 0x20)); // already down at launch
    check(!view.sample(1, 0x10)); // Menu is still Start
    check(view.sample(1, 0x20));
    check(!view.sample(1, 0x20));
    check(!view.sample(1, 0));
    check(!view.sample(2, 0x20));
    check(!view.sample(2, 0));
    check(!view.sample(0, 0));
    check(!view.sample(2, 0x20));
    check(!view.sample(2, 0));
    check(view.sample(2, 0x20));
    check(Gamepad{}.map({0x20}, {}).buttons == 0);
}

int main() {
    testSettingsShortcut();
    testWire();
    testRacingController();
    testCalibration();
    testSources();
    testRimButtons();
    testWheel();
    testBindings();
    testGamepad();
    testDevices();
    testSettingsResume();
    testOpeningButtons();
    testHandoff();
}
