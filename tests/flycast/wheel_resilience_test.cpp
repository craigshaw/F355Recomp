// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise the production input handoff and force controller with a fake
// clock. This target has no DirectInput backend or physical device handles.
#include "../../src/runtime/input/wheel_session.h"
#include "../../src/runtime/input/force_drive.h"
#include <cstdio>
#include <stdexcept>

namespace {
using namespace f355::wheel;
namespace input=f355::input;

void check(bool ok,const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Rig {
    WheelSession session;
    RimButtons layout=RimButtons::defaults(Profile{},1);
    Calibration calibration;
    std::uint64_t now=1000;
    Rig() {
        layout.assign(RimButtons::primary(RimButtons::a),7);
        layout.assign(RimButtons::primary(RimButtons::start),1);
        session.acquired();
        centre();
    }
    bool sample(input::State state={},unsigned ms=2) {
        now+=ms;
        return session.submit(state,now,now,layout,calibration);
    }
    void centre() {
        for (int i=0;i<4;++i) sample({},50);
        check(session.feed.ready,"neutral guard did not clear");
    }
    void press(unsigned code,bool down) {
        session.rim.change(code,down,layout,session.feed);
    }
    input::State poll() { return session.feed.consume(now); }
    void expectNeutral() {
        const auto s=poll();
        check(!session.feed.ready && !s.steering && !s.throttle && !s.brake && !s.buttons,
              "unverified input reached the game");
    }
};

void settings() {
    // Both save and cancel can resume live axes, but no pre-pause shift
    // or button held through a profile change may fire on return.
    for (bool save : {false,true}) {
        Rig r;
        auto& s=r.session;
        s.scene(true,r.now);
        r.press(5,true);
        r.sample({0,-5000,65535,0});
        const auto retiring=s.epoch.load();
        s.suspend(true,r.now);
        check(!s.interruptReader(retiring,true) && !s.link.locked,"late read fault revoked F10");
        r.expectNeutral();
        r.now+=60000;
        if (save) {
            r.layout.assign(RimButtons::primary(RimButtons::a),5);
            r.calibration.axes[2].inner=5;
        }
        s.resume(r.now);
        s.acquired();
        check(!s.interruptReader(retiring),"old worker dropped the replacement reader");
        check(!r.sample({0,0,32768,32767}),"startup placeholder accepted on F10 return");
        r.press(5,true);
        check(r.sample({0,2400,50000,1800}),"F10 did not take fresh axes");
        const auto state=r.poll();
        check(state.throttle==50000 && state.steering==2400 && state.brake==(save ? 0u : 1800u)
              && !state.buttons && !s.pending(r.now),"F10 reused old input or tuning");
        s.scene(true,r.now);
        r.sample();
        check(!r.poll().buttons,"held control crossed profile change");
        r.press(5,false);
        r.press(5,true);
        r.press(5,false);
        check(r.poll().buttons==(save ? input::A : input::Up) && !r.poll().buttons,
              "first new press missing or duplicated");
    }
}

void interruptedReturn() {
    enum Failure { expired, acquireFailed, changedWhilePaused, latePacket, staleBeforePause,
                   lostFocus, shutdown, secondAcquire, placeholderTimeout };
    for (auto why : {expired,acquireFailed,changedWhilePaused,latePacket,staleBeforePause,
                     lostFocus,shutdown,secondAcquire,placeholderTimeout}) {
        Rig r;
        auto& s=r.session;
        const input::State held{0,14000,65535,27000};
        r.sample(held);
        if (why==staleBeforePause) r.now+=Feed::staleMs+1;
        s.suspend(why!=shutdown,r.now);
        if (why==changedWhilePaused) s.cancelReturn();
        r.now+=500;
        s.resume(r.now);
        if (why==acquireFailed) check(s.interruptReader(s.epoch.load()),"acquisition failure ignored");
        s.acquired();
        if (why==secondAcquire) {
            check(r.sample(held),"initial handoff failed");
            s.acquired();
        }
        if (why==lostFocus) s.interrupt();
        if (why==latePacket)
            check(!s.submit(held,r.now-1,r.now,r.layout,{}),"pre-dialog sample accepted");
        if (why==placeholderTimeout)
            for (int i=0;i<25;++i) r.sample({0,0,32768,32768},10);
        if (why==expired) {
            r.now+=WheelSession::returnMs-2;
            s.resume(r.now);
        }
        for (int i=0;i<6;++i) { r.sample(held,i ? 50 : 2); r.expectNeutral(); }
        r.centre();
        r.sample(held);
        check(r.poll().throttle==65535,"recovered throttle failed");
    }
}

void transitions() {
    Rig r;
    auto& s=r.session;
    for (int i=0;i<100;++i) {
        r.press(129,true);
        r.sample();
        check(r.poll().buttons==input::Up,"D-pad menu repeat missing");
        s.scene(true,r.now);
        check(!r.poll().buttons,"D-pad shifted before the next USB sample");
        r.press(129,false);
        r.press(5,true);
        r.press(5,false);
        r.press(6,true);
        s.scene(false,r.now);
        check(!r.poll().buttons,"queued paddle moved pause menu");
        s.scene(true,r.now);
        r.sample();
        check(!r.poll().buttons,"held paddle retriggered on resume");
        r.press(6,false);
        r.press(1,true);
        r.sample();
        check(r.poll().buttons==input::Start,"pause lost");
        s.scene(false,r.now);
        r.sample();
        check(!r.poll().buttons,"held Start retriggered on pause");
        r.press(1,false);
    }
    // Even a suppressed button must be released for neutral acquisition.
    s.interrupt();
    s.acquired();
    r.press(7,true);
    s.scene(true,r.now);
    for (int i=0;i<6;++i) { r.sample({},50); r.expectNeutral(); }
    r.press(7,false);
    r.centre();
    for (int i=0;i<9;++i) { r.press(5,true); r.press(5,false); }
    r.expectNeutral();
    r.centre();
    check(!r.poll().buttons,"shift queue survived overflow");
}

void splitInputs() {
    // Steering at 2 ms, one pedal box at 8 ms, the other at 16 ms
    // and a separate button controller at 4 ms. Stop each in turn.
    Device base;
    base.id=std::wstring(44,L'a');
    base.axes=1;
    Device gas,brake,rim;
    gas.id=std::wstring(44,L'b');
    gas.axes=1<<6;
    brake.id=std::wstring(44,L'c');
    brake.axes=1<<2;
    rim.id=std::wstring(44,L'd');
    rim.mapping.buttons=16;
    Devices inventory;
    inventory.inputs={brake,rim,gas};
    Sources sources;
    sources.axes[1]={gas.id,6,true};
    sources.axes[2]={brake.id,2,false};
    sources.buttons=rim.id;
    SourcePlan plan;
    check(plan.resolve(base,inventory,sources) && plan.count==4,"four devices did not resolve");
    for (unsigned lost=0;lost<4;++lost) {
        Rig r;
        auto& s=r.session;
        s.scene(true,r.now);
        std::array<AxisFrame,4> frames{};
        for (unsigned i=0;i<4;++i) frames[i].present=plan.devices[i]->axes;
        frames[0].raw[0]=24576;
        frames[1].raw[6]=10000;
        frames[2].raw[2]=19999;
        MappedAxes mapped;
        const unsigned interval[]{2,8,16,4};
        for (unsigned t=0;t<=160;t+=2) {
            r.now+=2;
            for (unsigned i=0;i<4;++i) if (!(t%interval[i])) frames[i].time=r.now;
            check(plan.sample(frames,r.now,mapped),"normal polling skew rejected");
            s.scene(true,r.now);
            s.submit(mapped.state,mapped.oldest,r.now,r.layout,r.calibration);
            const auto state=r.poll();
            check(state.steering==-8192 && state.throttle==55535 && state.brake==19999,
                  "pedal overlap lost at different rates");
        }
        r.press(5,true);
        for (unsigned i=0;i<4;++i) if (i!=lost) frames[i].time=r.now+Feed::staleMs;
        r.now+=Feed::staleMs;
        check(plan.sample(frames,r.now,mapped),"stale threshold was exclusive");
        check(!plan.sample(frames,++r.now,mapped),"reader reused stale device");
        check(s.lostInput(s.epoch.load(),r.now,force::Output{}),"current reader did not interrupt");
        r.expectNeutral();
        s.acquired();
        r.sample({0,0,65535,0});
        r.expectNeutral();
        r.centre();
        check(!r.poll().buttons && s.link.locked,"disconnect leaked an edge or cleared the fault");
    }
}

struct Motor {
    bool openNow=false;
    int opens=0,closes=0,command=0,writes=0;
    bool open() {
        check(!openNow && !command,"effect opened twice");
        ++opens;
        return openNow=true;
    }
    bool close() {
        check(openNow,"effect closed twice");
        command=0;
        ++closes;
        openNow=false;
        return true;
    }
    int playing() const { return command!=0; }
    bool send(int value) {
        check(openNow && std::abs(value)<=force::Output::maxPeak,"invalid simulated output");
        ++writes;
        command=value;
        return true;
    }
};

void menuReconnect() {
    Rig r;
    auto& s=r.session;
    Motor motor;
    force::Output output;
    force::Drive drive;
    force::DriveTrace trace;
    trace.prepare();
    unsigned tick=0;
    auto frame=[&](bool player,input::State axes={}) {
        r.sample(axes,17);
        s.scene(player,r.now);
        ++tick;
        s.publish({r.now,tick,.23f,player,false,tick},r.now,true);
        check(drive.service(output,motor,s.link,r.now,false,0,{80,true},true,trace)
              !=force::Event::fault,"unexpected reconnect fault");
    };
    for (int i=0;i<10;++i) frame(false);
    r.press(7,true);
    check(s.lostInput(s.epoch.load(),r.now,output) && !s.link.locked,
          "track selection power cycle locked feedback");
    r.expectNeutral();
    r.now+=5000;
    s.acquired();
    for (int i=0;i<20;++i) frame(false,{0,0,65535,0});
    r.expectNeutral();
    for (int i=0;i<12;++i) frame(false);
    check(s.feed.ready && !r.poll().buttons && !motor.opens,"reconnect replayed input or opened motor in menu");
    for (int i=0;i<40;++i) frame(true,{0,1000,65535,0});
    check(motor.command && motor.opens==1,"feedback missing in race after reconnect");
    const auto retired=s.epoch.load();
    s.suspend(true,r.now);
    drive.service(output,motor,s.link,r.now,false,0,{80,true},true,trace);
    check(!motor.command && !s.lostInput(retired,r.now,output),"retiring reader disrupted F10");
    s.resume(r.now);
    s.acquired();
    check(r.sample({0,-9000,65535,0}) && r.poll().throttle==65535,"F10 lost throttle after reconnect");
    for (int i=0;i<40;++i) frame(true,{0,-9000,65535,0});
    r.press(6,true);
    r.sample({0,4000,0,20000});
    const auto state=r.poll();
    check(motor.command && state.steering==4000 && state.brake==20000 && state.buttons==input::Down,
          "F10 lost driving controls or feedback after reconnect");
    // Even if the game returns to a menu, a device still being serviced
    // must fail closed. A later idle disconnect must not lift that lock.
    for (int i=0;i<10;++i) { r.now+=17; s.scene(false,r.now); }
    s.lostInput(s.epoch.load(),r.now,output);
    check(s.link.locked,"active effect treated as idle");
    check(output.stop(motor)==force::Event::stopped && !motor.command,"effect survived stop");
    s.acquired();
    for (int i=0;i<12;++i) frame(false);
    s.lostInput(s.epoch.load(),r.now,output);
    check(s.link.locked,"menu reconnect cleared a previous fault");

    enum Context { unknown, racing, paused, transient, stale };
    for (auto context : {unknown,racing,paused,transient,stale}) {
        Rig other;
        auto& session=other.session;
        if (context!=unknown) {
            for (int i=0;i<10;++i) {
                other.now+=17;
                session.scene(false,other.now);
            }
            if (context==stale) other.now+=Feed::staleMs+1;
            else {
                session.scene(context==racing,other.now,true);
                if (context==transient) session.scene(false,other.now);
            }
        }
        session.lostInput(session.epoch.load(),other.now,output);
        check(session.link.locked,"unverified menu allowed automatic feedback recovery");
    }
}

// DD1 capture, 1 January. The final successful command was -471 at
// tick 12870. At 12871 the status read succeeded but reported stopped.
void stoppedPlayback() {
    Rig r;
    auto& s=r.session;
    Motor motor;
    force::Output output;
    force::Drive drive;
    force::DriveTrace trace;
    trace.prepare();
    force::Tuning tuning{80,true};
    tuning.mix.road=60;
    unsigned tick=12830;
    bool retired=false;
    auto frame=[&](unsigned ms=17) {
        ++tick;
        r.sample({0,-749,65535,1104},ms);
        s.scene(true,r.now);
        force::Signal signal{r.now,tick,.0248355f,true,false,tick+1317};
        signal.road=-191.f/480.f;
        s.publish(signal,r.now,true);
        auto event=drive.service(output,motor,s.link,r.now,false,-749,tuning,true,trace);
        if (event!=force::Event::none && event!=force::Event::armed)
            retired=drive.finish(s.link,event);
        return event;
    };
    while (tick<12870) frame();
    check(motor.command==-471 && motor.opens==1,"DD1 setup did not reproduce the previous command");
    const auto writes=motor.writes;
    motor.command=0;
    r.press(5,true);
    check(frame(33)==force::Event::stopped && drive.recovering && !retired && !s.link.locked && !s.link.requested,
          "late stopped effect retired the wheel");
    const auto state=r.poll();
    check(state.steering==-749 && state.throttle==65535 && state.brake==1104 &&
          state.buttons==input::Up && !r.poll().buttons,"feedback interruption lost live controls");
    check(!motor.openNow && motor.closes==1 && motor.writes==writes,"renewed a stopped effect");
    const auto& row=trace.rows[trace.count-1];
    check(row.frame==14188 && row.tick==12871 && row.playing==0 && !row.written &&
          !row.command && std::string_view(row.event)=="stop","missing DD1 stop evidence");
    for (unsigned i=1;i<force::Link::settleTicks;++i) frame();
    check(motor.opens==1 && motor.writes==writes,"reopened before eight fresh ticks");
    frame();
    check(motor.opens==2 && motor.openNow && !motor.command,"missing zero-effect setup");
    frame();
    check(frame()==force::Event::armed && drive.recovering && motor.writes==writes,"force sent before arming");
    frame();
    check(motor.command==-471/force::Drive::fadeTicks,"feedback did not fade back from zero");
    for (int i=1;i<force::Drive::fadeTicks-1;++i) frame();
    check(drive.recovering,"recovery cleared before full fade");
    frame();
    check(!drive.recovering && motor.command==-471,"recovery did not complete after healthy playback");
    motor.command=0;
    check(frame(33)==force::Event::stopped && drive.recovering && !retired && !s.link.locked,
          "second healthy recovery denied");

    // Settings replaces the reader. The worker and its history survive.
    const auto elapsed=s.link.drivingMs;
    s.suspend(true,r.now);
    r.now+=60000;
    s.resume(r.now);
    s.acquired();
    frame();
    check(s.link.drivingMs==elapsed && drive.recovering && drive.recentRecoveries(elapsed)==2,
          "time in Settings erased a pending recovery");
    for (int i=0;i<40;++i) frame();
    check(!drive.recovering && motor.opens==3 && motor.command==-471,"second recovery failed");
    motor.command=0;
    check(frame(33)==force::Event::inputOnly && !retired && s.link.locked && !drive.recovering &&
          std::string_view(output.reason)=="recovery limit","third stop retried or dropped the input reader");
    for (int i=0;i<40;++i) frame();
    check(!motor.command && motor.opens==3 && r.poll().throttle==65535,
          "input-only fallback failed");
}

void recoveryWindow() {
    force::DriveTrace trace;
    trace.prepare();
    for (unsigned gap : {29999u,30000u}) {
        force::Drive drive;
        force::Link link;
        force::Output output;
        Motor motor;
        force::Signal signal{1000,1,.23f,true,false,1};
        auto frame=[&](unsigned ms=17,bool enabled=true) {
            signal.time+=ms;
            ++signal.tick;
            ++signal.frame;
            link.drive(signal,signal.time,enabled);
            const auto event=drive.service(output,motor,link,signal.time,false,0,{80,true},true,trace);
            if (event!=force::Event::none && event!=force::Event::armed)
                check(!drive.finish(link,event),"unexpected reader retirement");
            return event;
        };
        auto blip=[&](std::uint64_t at) {
            while (link.drivingMs+50<at) frame();
            frame(unsigned(at-link.drivingMs-33));
            check(motor.command && !drive.recovering && !link.locked,"missing healthy playback");
            motor.command=0;
            const auto event=frame(33);
            check(link.drivingMs==at,"wrong active driving time");
            return event;
        };
        check(blip(1000)==force::Event::stopped,"first recovery failed");
        // A zero demand on a moving straight counts towards the window,
        // but does not by itself confirm that the new effect plays.
        signal.value=0;
        for (int i=0;i<50;++i) frame();
        check(drive.recovering && !motor.command && link.drivingMs==1000+50*17,
              "zero demand counted as playback or stopped the driving clock");
        signal.value=.23f;
        check(blip(3000)==force::Event::stopped,"second recovery failed");
        signal.stationary=true;
        for (int i=0;i<1800;++i) frame();
        signal.stationary=false;
        for (int i=0;i<1800;++i) frame(17,false);
        frame(60000);
        check(link.drivingMs==3000 && drive.recovering,"idle time aged out the attempts");
        const auto third=blip(1000+gap);
        if (gap==29999) {
            check(third==force::Event::inputOnly && link.locked,"oldest entry expired early");
        } else {
            check(third==force::Event::stopped && drive.recovering && !link.locked,
                  "oldest entry did not expire at 30 seconds");
            check(blip(32999)==force::Event::inputOnly && link.locked,
                  "expiry of the first attempt cleared the second");
        }
    }
}

void races() {
    Rig r;
    auto& s=r.session;
    Motor motor;
    force::Drive drive;
    force::DriveTrace trace;
    trace.prepare();
    force::Output output;
    force::Signal signal;
    const force::Tuning tuning{80,true};
    auto service=[&] {
        auto event=drive.service(output,motor,s.link,r.now,false,0,tuning,true,trace);
        check(event!=force::Event::fault,"unexpected feedback fault");
    };
    auto frame=[&](bool player,bool enabled,bool stationary=false) {
        r.sample({0,0,30000,0},17);
        s.scene(player,r.now);
        signal={r.now,signal.tick+1,.23f,true,false,signal.frame+1};
        signal.stationary=stationary;
        s.publish(signal,r.now,enabled);
        service();
    };
    auto stopped=[&] {
        service();
        check(!motor.command && !motor.openNow && !s.link.requested,"output survived stop");
    };
    for (int race=0;race<20;++race) {
        const auto writes=motor.writes;
        for (int i=0;i<60;++i) frame(false,true);
        for (int i=0;i<30;++i) frame(true,true,true);
        check(!motor.command && writes==motor.writes,"menu or grid applied force");
        for (int i=0;i<90;++i) frame(true,true);
        check(motor.command && s.inRace(r.now),"race did not start feedback");
        s.suspend(true,r.now);
        stopped();
        r.now+=1000;
        s.resume(r.now);
        s.acquired();
        check(r.sample({0,0,30000,0}),"pedal lost at F10");
        for (int i=0;i<16;++i) frame(true,false);
        stopped();
        for (int i=1;i<int(force::Link::settleTicks);++i) {
            frame(true,true);
            check(!motor.openNow,"effect restarted too early");
        }
        for (int i=0;i<40;++i) frame(true,true);
        check(motor.command,"feedback did not return");
        if (race%2) s.scene(false,r.now);
        else {
            s.interrupt();
            r.expectNeutral();
            s.acquired();
            r.sample({0,0,65535,0});
            r.expectNeutral();
            r.centre();
        }
        stopped();
        check(motor.opens==motor.closes,"effect leaked between races");
    }
    for (int i=0;i<60;++i) frame(true,true);
    check(motor.command,"fault test missing output");
    s.interrupt(true);
    stopped();
    const auto opens=motor.opens;
    s.acquired();
    r.centre();
    for (int i=0;i<60;++i) frame(true,true);
    check(s.link.locked && opens==motor.opens,"reconnect cleared a driver fault");
}
} // namespace

int main() {
    try {
        settings();
        interruptedReturn();
        transitions();
        splitInputs();
        menuReconnect();
        stoppedPlayback();
        recoveryWindow();
        races();
    } catch (const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
