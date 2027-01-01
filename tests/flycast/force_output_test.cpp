// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/input/force_output.h"
#include "../../src/runtime/input/force_drive.h"
#include "../../tools/input/dd1_stationary.h"
#include <limits>
#include <sstream>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <initguid.h>
#include "../../src/runtime/input/direct_force.h"
#include "../../src/runtime/input/wheel_shutdown.h"
#endif

using namespace f355::wheel::force;

static void check(bool ok) {
    if (!ok) throw std::runtime_error("Force output check failed");
}

static void configuration() {
    check(pulseLevel("",false,true) == PulseLevel::off);
    check(pulseLevel("1",false,true) == PulseLevel::minimum);
    check(pulseLevel("2pct",false,true) == PulseLevel::twoPercent);
    check(pulseLevel("2pct",true,true) == PulseLevel::off);
    check(pulseLevel("2pct",false,false) == PulseLevel::off);
    bool rejectedLevel = false;
    try { pulseLevel("20pct",false,true); }
    catch (const std::runtime_error&) { rejectedLevel = true; }
    check(rejectedLevel);
    constexpr auto di = L"DirectInput";
    check(configuredGain(true,false,L"Off",L"5",L"Normal") == 0);
    check(configuredGain(true,true,di,L"5",L"Normal") == 0);
    check(configuredGain(false,false,di,L"5",L"Normal") == 0);
    check(configuredGain(true,false,di,L"0",L"") == 0);
    check(configuredGain(true,false,di,L"1",L"Normal") == 1);
    check(configuredGain(true,false,di,L"5",L"Reverse") == -5);
    check(configuredGain(true,false,di,L"10",L"Reverse")==-10);
    check(configuredGain(true,false,di,L"40",L"Reverse")==-40);
    check(configuredGain(true,false,di,L"100",L"Reverse")==-100);
    for (auto bad : {L"", L"1", L"101", L"1000", L"-1", L"1x", L"01"}) {
        bool rejected = false;
        try { configuredGain(true,false,di,bad, std::wstring_view(bad) == L"1" ? L"" : L"Normal"); }
        catch (const std::runtime_error&) { rejected = true; }
        check(rejected);
    }
}

struct Fake {
    int opens = 0, closes = 0;
    bool fail = false;
    int status = 0;
    int playing() { return status; }
    std::vector<int> commands;
    bool open() { ++opens; return !fail; }
    bool close() { ++closes; return true; }
    bool send(int value) { commands.push_back(value); return !fail; }
};

// On the DD1 three consecutive game ticks arrived while the input worker
// was changing cooperative level and creating the zero-magnitude effect.
static void slowSetup() {
    constexpr unsigned base = 80000; // steady clock already well past 15 seconds
    for (int scenario = 0; scenario < 10; ++scenario) {
        Output output;
        Fake device;
        MinimumTest test;
        Link link;
        Signal s{base+100,5106,.00065f,true,true};
        auto visit = [&](unsigned now, bool neutral = true) {
            return test.service(output,device,link,base+now,neutral);
        };
        link.publish(s);
        check(link.arm(base+100,true));
        const auto opening = visit(100);
        check(device.opens == 1 && device.commands.empty());
        for (unsigned time : {117u, 133u, 150u}) {
            ++s.tick;
            s.time = base+time;
            if (scenario == 1 && time == 133) link.cancel(true);
            if (scenario == 2 && time == 133) continue;
            if (scenario == 3 && time == 133) s.controlled = false;
            else s.controlled = true;
            if (scenario == 4 && time == 150) s.atRest = false;
            link.publish(s);
        }
        if (scenario == 9) {
            link.publish({base+167,5110,0,true,true});
            link.publish({base+184,5111,0,true,true});
            check(visit(200) == Event::stopped && device.commands.empty() && device.closes == 1);
            check(std::string_view(output.reason) == "setup timeout");
            continue;
        }
        const auto resumed = visit(scenario == 6 ? 200 : 152,scenario != 5);
        if (scenario >= 1 && scenario <= 6) {
            check(resumed == Event::stopped && device.closes == 1 && device.commands.empty());
            continue;
        }
        check(resumed == Event::none && opening == Event::none && !device.closes);
        check(!link.trigger(base+152,true) && visit(153) == Event::none);
        link.publish({base+167,5110,0,true,true});
        check(visit(168) == Event::armed && device.commands.empty());
        check(!link.trigger(base+168,true));
        link.testReady = true;
        check(link.trigger(base+169,true));
        link.publish({base+184,5111,0,true,true});
        if (scenario == 7) link.publish({base+200,5112,0,true,true});
        if (scenario == 8) {
            link.publish({base+200,5112,0,true,true});
            link.publish({base+217,5113,0,true,true});
        }
        if (scenario) {
            check(visit(scenario == 7 ? 201 : 219) == Event::stopped);
            check(std::string_view(output.reason) == (scenario == 7 ? "missed tick" : "watchdog"));
            check(device.closes == 1 && device.commands.empty());
        } else {
            check(visit(185) == Event::none && device.commands == std::vector<int>{-20});
        }
    }
}

static void minimumTest(PulseLevel level, int expected) {
    for (int scenario = 0; scenario < 10; ++scenario) {
        Output output;
        Fake device;
        MinimumTest test{level};
        Link link;
        Signal s{100,1,.005f,true,true};
        auto visit = [&](unsigned now, bool neutral = true) {
            return test.service(output,device,link,now,neutral);
        };
        auto tick = [&] {
            ++s.tick;
            s.time += 16;
            link.publish(s);
            return visit(unsigned(s.time));
        };
        link.publish(s);
        check(!link.trigger(100,true) && link.arm(100,true) && !link.trigger(100,true));
        check(visit(100) == Event::none && visit(102) == Event::none);
        check(tick() == Event::armed && device.commands.empty());
        link.testReady = true;
        if (scenario == 0) {
            for (int i = 0; i < 937; ++i) check(tick() == Event::none);
            check(tick() == Event::stopped && device.commands.empty());
            continue;
        }
        check(!link.trigger(116,false) && link.trigger(116,true) && !link.trigger(116,true));
        check(visit(117) == Event::none && device.commands.empty());
        if (scenario == 1) link.cancel(true);
        if (scenario == 2) s.atRest = false;
        if (scenario == 3) s.controlled = false;
        if (scenario == 4) device.status = -1;
        if (scenario == 5) device.status = 1;
        if (scenario <= 5) {
            check(tick() == (scenario >= 4 ? Event::fault : Event::stopped));
            check(device.commands.empty() && device.closes == 1);
            continue;
        }
        check(tick() == Event::none && device.commands == std::vector<int>{expected});
        device.status = scenario == 9 ? 0 : 1;
        check(visit(134) == Event::none);
        if (scenario == 6) {
            link.cancel(true);
            check(visit(135) == Event::stopped && !test.expired);
        } else {
            check(tick() == Event::none && tick() == Event::none);
            if (scenario == 7) {
                device.status = 0;
                check(visit(172) == Event::stopped && test.expired && test.elapsed == 40);
            } else {
                check(tick() == Event::none);
                check(visit(192) == (scenario == 8 ? Event::fault : Event::stopped));
                check(!test.expired);
            }
        }
        check(device.commands.size() == 1 && device.closes == 1);
    }
}

// Exercise the complete standalone session without a window or hardware.
static void continuous() {
    using namespace f355::wheel::bench;
    struct Rig : Fake {
        unsigned now = 0, delay = 0;
        bool focused = true, failStop = false, failRelease = false;
        bool open(unsigned us) { check(us==40000); return Fake::open(); }
        bool close() { return Fake::close() && !failRelease; }
        bool send(int value) {
            if (!value && failStop) return false;
            if (value && fail) return false;
            status = value != 0;
            commands.push_back(value);
            return true;
        }
        bool foreground() { return focused; }
        bool pulseReady() { return true; }
        unsigned clockMs() { return now+delay; }
    };
    Stationary options;
    check(options.select(true) && !options.edit(Edit::left));
    for (unsigned i=0;i<4;++i) check(options.edit(Edit::weaker));
    check(!options.edit(Edit::weaker) && !options.edit(Edit::shorter));
    for (unsigned i=0;i<3;++i) check(options.edit(Edit::longer));
    check(!options.edit(Edit::longer) && options.run.settings.damping==100);
    check(options.select(false) && options.edit(Edit::right) && options.select(true));
    check(options.run.settings.spring==0 && options.settings.command()==-200);
    for (int scenario=0;scenario<=23;++scenario) {
        Rig d;
        Stationary test;
        auto poll = [&](unsigned now, int x=0, Key key=Key::none, bool released=true) {
            d.now = now;
            test.step(d,now,32768+x,released,key);
        };
        check(test.select(true));
        if (scenario==1) test.run.settings={0,100};
        if (scenario==2) test.run.settings={200,0};
        for (unsigned i=100;i<250;i+=2) poll(i,0,Key::fire);
        poll(250,0,Key::arm);
        for (unsigned i=252;i<=402;i+=2) poll(i);
        check(test.phase==Phase::armed && d.opens==1 && d.commands.empty());
        check(!test.select(false) && !test.edit(Edit::stronger));
        poll(404,0,Key::fire);
        check(test.phase==Phase::live && !test.edit(Edit::weaker));
        for (unsigned i=2;i<=100;i+=2) poll(404+i,100);
        const auto& run = test.run;
        check(run.count==7 && !run.moving && d.commands.empty());
        if (scenario<=3) {
            // Ramp right, hold, cross centre to the left, hold, then return.
            for (unsigned t=102;t<=6000;t+=2) {
                const int x = t<1100 ? int(t-100)*8192/1000 : t<2000 ? 8192 :
                    t<4000 ? 8192-int(t-2000)*8192/1000 : t<5000 ? -8192 :
                    -8192+int(t-5000)*8192/1000;
                poll(404+t,scenario==3 ? 0 : x);
            }
            check(test.phase==Phase::done && test.repeatable && d.closes==1 && !d.status);
            check(run.count==360 && run.maxGap==18 && run.stopped && run.command==0);
            check(run.writes+run.stops==d.commands.size() && d.commands.back()==0);
            int prev=0;
            for (unsigned i=0;i<run.count;++i) {
                const auto& r=run.rows[i];
                check(r.ms*60/1000==i && r.status==(prev!=0));
                check(std::abs(r.command)<=200 && std::abs(r.command)<=std::abs(prev)+20);
                check(prev*r.command>=0 && r.command*r.target<=0);
                prev=r.command;
            }
            if (scenario==0) {
                check(run.rows[60].damping<0 && run.rows[180].damping>0);
                check(run.rows[90].command==100 && run.rows[270].command==-100);
                std::ostringstream log;
                run.write(log);
                check(log.str().find("samples 360")!=std::string::npos);
                check(log.str().find("1500,8192,-100,0,-100,100,1")!=std::string::npos);
            } else if (scenario==1) {
                check(run.rows[60].command>0 && !run.rows[90].command && run.rows[180].command<0);
            } else if (scenario==2) {
                check(run.peak==200 && run.reversals==1 && !run.rows[60].damping);
            } else check(!run.writes && !run.moving);
            const auto settings = run.settings;
            check(test.next() && test.liveMode && !run.count && !run.stopped);
            check(settings.spring==run.settings.spring && settings.damping==run.settings.damping);
            for (unsigned t=6406;t<7404;t+=2) poll(t,0,Key::arm);
            check(d.opens==1);
            poll(7404,0,Key::arm);
            check(d.opens==2);
            test.finish(d,"End");
            continue;
        }
        for (unsigned i=102;i<=200;i+=2) poll(404+i,8192);
        check(run.command==100 && d.status==1);
        const auto writes=run.writes;
        switch (scenario) {
        case 4: poll(606,0,Key::fire); break;
        case 5: poll(606,0,Key::stop); break;
        case 6: d.focused=false; poll(606); break;
        case 7: poll(606,0,Key::none,false); break;
        case 8: poll(606,-LiveRun::travel-1); break;
        case 9: poll(606,LiveRun::travel+1); break;
        case 10: poll(644); break; // skipped tick
        case 11: poll(654); break; // worker stalled
        case 12: d.status=0; poll(622,8192); break;
        case 13: d.status=-1; poll(622,8192); break;
        case 14: d.fail=true; poll(622,8192); break;
        case 15: d.delay=16; poll(622,8192); break;
        case 16: d.failStop=true; poll(606,0,Key::fire); break;
        case 17: d.failRelease=true; poll(606,0,Key::fire); break;
        case 18: test.finish(d,"Lost wheel input"); break;
        case 19: poll(606,0,Key::arm); break;
        case 20:
            for (unsigned t=202;t<=5970;t+=2) poll(404+t,0);
            poll(6404);
            check(std::string_view(test.result)=="Missed final update");
            break;
        case 21:
            poll(622,0);
            d.status=1;
            poll(638,0);
            check(std::string_view(test.result)=="Effect still playing after stop");
            break;
        case 22:
            poll(632,0); // 28 ms to sample the 217 ms slot
            poll(638,8192); // too early to renew
            check(run.count==14 && run.deferred==1 && !d.status);
            poll(644,0);
            check(run.count==15 && run.rows[14].ms==240 && !run.rows[14].x);
            poll(646,0,Key::stop);
            break;
        case 23:
            poll(636,8192);
            check(std::string_view(test.result)=="Late 60 Hz update");
            break;
        }
        check(test.phase==Phase::done && d.closes==1 && run.stopped && run.writes==writes);
        check(scenario==16 || d.commands.back()==0);
        check(test.next()==(scenario==4 || scenario==19));
    }
}

static void stationary() {
    using namespace f355::wheel::bench;
    struct Device : Fake {
        unsigned now = 0;
        bool focused = true, ready = true;
        unsigned delay = 0;
        unsigned duration = 0, stops = 0;
        bool stopFailure = false, closeFailure = false;
        bool open(unsigned us) { duration = us; return Fake::open(); }
        bool close() { return Fake::close() && !closeFailure; }
        bool send(int value) {
            if (value) return Fake::send(value);
            ++stops;
            return !stopFailure;
        }
        bool foreground() { return focused; }
        bool pulseReady() { return ready; }
        unsigned clockMs() { return now+delay; }
    };
    for (int scenario=0; scenario<16; ++scenario) {
        Device d;
        Stationary test;
        auto poll = [&](unsigned now, Key key=Key::none, bool neutral=true) {
            d.now = now;
            test.step(d,now,32768,neutral,key);
        };
        poll(100,Key::fire);
        poll(110,Key::arm,false);
        for (unsigned i=120;i<270;i+=10) poll(i,Key::fire);
        check(!d.opens && d.commands.empty());
        check(test.edit(Edit::right) && test.settings.command()==-200);
        d.ready = scenario != 1;
        d.delay = 48;
        poll(270,Key::arm);
        d.delay = 0;
        for (unsigned i=320;i<=470;i+=10) poll(i,Key::fire);
        check(d.opens==1 && d.commands.empty());
        if (scenario!=1) check(test.phase == Phase::armed);
        check(!test.edit(Edit::stronger) && !test.edit(Edit::left) && !test.edit(Edit::longer));
        if (scenario==2) d.focused=false;
        if (scenario==3) d.ready=false;
        if (scenario==4) d.status=1;
        if (scenario==5) d.delay=50;
        if (scenario==6) poll(480,Key::stop);
        if (scenario==7) poll(480,Key::fire,false);
        if (scenario==8) poll(530,Key::fire);
        if (scenario==9) {
            for (unsigned i=480;i<15470;i+=10) poll(i);
            poll(15470,Key::fire);
        }
        poll(scenario==9 ? 15471 : scenario==8 ? 531 : 481,Key::fire);
        if (scenario>=1 && scenario<=9) {
            check(test.phase==Phase::done && d.closes==1 && d.commands.empty());
            check(test.next()==(scenario==9));
            continue;
        }
        check(test.phase==Phase::playing && d.commands==std::vector<int>{-200});
        d.status=1;
        poll(483,Key::fire);
        poll(499,scenario==10 ? Key::stop : Key::fire);
        if (scenario==11) d.focused=false;
        d.stopFailure = scenario==13;
        d.closeFailure = scenario==14;
        if (scenario!=12) d.status=0;
        poll(522);
        poll(541,scenario==15 ? Key::stop : Key::none);
        poll(545,Key::arm);
        poll(547,Key::fire);
        for (unsigned i=550;i<=740;i+=10) poll(i,Key::fire);
        check(test.phase==Phase::done && d.commands.size()==1 && d.closes==1);
        check(test.seen && test.ended==(scenario==0 || scenario==14 || scenario==15));
        if (scenario) { check(!test.next()); continue; }
        check(d.stops==1 && d.duration==40000 && test.next());
        check(!test.wrote && !test.ended && !test.trace.triggered && !test.trace.count);
        check(test.edit(Edit::left) && test.edit(Edit::longer) && !test.edit(Edit::stronger));
        for (unsigned i=750; i<1481; i+=10) poll(i,Key::arm);
        check(d.opens==1);
        for (unsigned i=1490; i<1700; i+=10) poll(i,Key::fire);
        check(d.commands.size()==1 && d.opens==1);
        poll(1700,Key::arm);
        for (unsigned i=1710; i<=1860; i+=10) poll(i,Key::fire);
        check(test.phase==Phase::armed && d.duration==50000 && d.commands.size()==1);
        poll(1865,Key::fire);
        d.status=1;
        poll(1867);
        poll(1900,Key::fire);
        d.status=0;
        for (unsigned i=1915;i<2120;i+=10) poll(i);
        check(test.next() && d.closes==2 && d.stops==2 && d.commands==std::vector<int>({-200,200}));
        check(test.edit(Edit::shorter));
        for (int i=0;i<4;++i) check(test.edit(Edit::stronger));
        check(test.settings.command()==400 && !test.edit(Edit::stronger) && !test.edit(Edit::longer));
        for (int i=0;i<8;++i) check(test.edit(Edit::weaker));
        check(test.settings.command()==20 && !test.edit(Edit::weaker));
        for (int i=0;i<4;++i) check(test.edit(Edit::longer));
        check(test.settings.duration==80 && !test.edit(Edit::longer));
        for (int i=0;i<6;++i) check(test.edit(Edit::shorter));
        check(test.settings.duration==20 && !test.edit(Edit::shorter));
    }
}

static void rawTrace() {
    PulseTrace trace;
    std::ostringstream out;
    for (int t=0;t<=1000;t+=2) trace.capture(t,32768);
    trace.write(out);
    check(out.str().empty());
    trace.mark(1000);
    for (int t=1002;t<=2000;t+=2) trace.capture(t,32768-(t-1000));
    trace.write(out);
    const auto log = out.str();
    check(log.find("relative_ms/value -100/32768 ") != std::string::npos);
    check(log.find(" 0/32768 2/32766 ") != std::string::npos);
    check(log.find(" 250/32518\n") != std::string::npos);
    const f355::wheel::bench::Response response(trace);
    check(response.origin==32768 && response.first==-4 && response.firstMs==4 &&
          response.maxGap==2 && response.low==-250 && response.high==0);
}

static void exercise(int sign) {
    Link link;
    Output output;
    Fake device;
    Signal sample{100, 1, 0, true, true};
    auto service = [&](int gain) {
        return output.service(device,link,sample.time,true,gain);
    };
    auto send = [&](float value) {
        sample.time += 17;
        ++sample.tick;
        sample.value = value;
        link.publish(sample);
        return service(5 * sign);
    };
    check(!link.arm(100,true));
    link.publish(sample);
    check(!link.arm(100,false) && !link.arm(150,true));
    check(service(sign) == Event::none && device.opens == 0);
    check(link.arm(102,true));
    check(service(0) == Event::stopped && service(41) == Event::stopped && !device.opens);
    check(service(sign) == Event::none && service(sign) == Event::none);
    check(send(0) == Event::armed && device.commands.empty());
    check(send(1) == Event::none && device.commands.back() == sign * Output::step);
    for (int i = 0; i < 10; ++i) check(service(sign) == Event::none);
    check(device.commands.size() == 1); // no renewal on repeated worker polls
    for (int i = 0; i < 20; ++i) send(1);
    check(device.commands.back() == sign * Output::peak);
    send(.01f);
    check(device.commands.back() == sign * 5);
    send(-1);
    check(device.commands.back() == 0);
    send(-1);
    check(device.commands.back() == -sign * Output::step);
    send(0);
    check(device.commands.back() == 0);
    send(-1);
    check(output.service(device,link,sample.time + 50,true,sign) == Event::stopped);
    check(device.closes == 1);
    link.cancel();
    check(send(0) == Event::none && device.opens == 1);
    check(link.arm(sample.time,true) && service(sign) == Event::none);
    check(service(sign) == Event::none && send(0) == Event::armed);
    link.cancel(true);
    check(send(0) == Event::stopped && !link.arm(sample.time,true));
    link.cancel();
    check(send(0) == Event::none && !link.arm(sample.time,true));
}

static void automaticDriving() {
    Fake device;
    Drive drive;
    DriveTrace trace;
    trace.prepare();
    Output output;
    Link link;
    Tuning options{80,true};
    Signal s{0,0,.30f,true,false,0};
    s.stationary = true;
    auto sample = [&](bool enabled=true, unsigned delay=0) {
        ++s.frame;
        ++s.tick;
        s.time += 17;
        link.drive(s,s.time+delay,enabled);
        const auto result = drive.service(output,device,link,s.time+delay,false,16000,options,false,trace);
        if (result==Event::fault) link.cancel(true);
        return result;
    };
    for (int i=0;i<12;++i) sample(false);
    s.controlled = false;
    for (int i=0;i<12;++i) sample();
    s.controlled = true;
    for (unsigned i=1;i<Link::settleTicks;++i) sample();
    check(!device.opens && !link.requested);
    ++s.frame; // A gap restarts the handover.
    sample();
    check(!device.opens && link.drivingTicks==1);
    for (int i=0;i<20;++i) sample();
    check(output.armed() && device.opens==1 && device.commands.empty());
    s.stationary = false;
    for (int i=1;i<=Drive::fadeTicks;++i) {
        sample();
        check(device.commands.back()==-8000*i/Drive::fadeTicks);
        drive.service(output,device,link,s.time+2,false,16000,options,false,trace);
        check(drive.movingTicks==i);
    }
    s.stationary = true;
    sample();
    check(device.commands.back()==0 && !drive.movingTicks);
    s.stationary = false;
    sample();
    check(device.commands.back()==-8000/Drive::fadeTicks);
    check(sample(false)==Event::stopped && !link.requested && !output.armed());
    for (int i=0;i<12;++i) sample();
    check(output.armed() && device.opens==2 && drive.movingTicks<5);
    check(sample(true,50)==Event::stopped && !link.requested);
    for (int i=0;i<12;++i) sample();
    ++s.tick;
    check(sample()==Event::stopped && !output.armed());
    for (int i=0;i<12;++i) sample();
    s.controlled = false;
    check(sample()==Event::stopped && !link.requested);
    s.controlled = true;
    device.fail = true;
    for (int i=0;i<12;++i) sample();
    check(link.locked && !link.requested);
    device.fail = false;
    const int opens = device.opens;
    for (int i=0;i<60;++i) sample();
    check(device.opens==opens && !output.armed());
}

static void driving() {
    auto setup = [](std::string_view trial, bool dd1=true, bool recording=false, bool pulse=false,
                    bool precision=true, std::wstring_view limit=L"2") {
        return drivingSettings(precision,recording,pulse,dd1,trial,L"DirectInput",L"8",L"Normal",limit);
    };
    check(!setup("1",true,true).gain && !setup("",true,false,true).gain);
    check(setup("").gain==8 && setup("",false,false,false,true,L"3").ceiling==300);
    for (int i=0;i<8;++i) {
        bool rejected = false;
        try {
            if (i<4) setup(i==0?"yes":"1",i!=1,false,i==2,i!=3);
            else setup("",true,false,false,true,i==4?L"0":i==5?L"101":i==6?L"01":L"");
        } catch (const std::runtime_error&) { rejected = true; }
        check(rejected);
    }
    auto config = setup("1");
    check(config.signedGain()==-5 && config.ceiling==10000);
    config.gain = 100;
    check(config.valid() && config.signedGain()==-100);
    for (int sign : {-1,1}) {
        Signal s{10,10,.30f*sign,true,false,10};
        auto d=Demand::map(s,config);
        check(!d.clipped && d.target==-sign*10000 && d.rise==1000);
        // Reversing coordinates on both sides preserves the physical
        // direction of a restoring torque and the profile's output limit.
        auto reversed = config;
        f355::wheel::AxisCalibration rim;
        rim.reverse = true;
        reversed.reverse = rim.inverted(config.reverse);
        auto opposite = s;
        opposite.value *= -1;
        check(Demand::map(opposite,reversed).target==d.target);
        s.value*=.5f;
        check(Demand::map(s,config).target==-sign*5000);
        auto quiet=setup("");
        check(Demand::map(s,quiet).target==sign*200 && Demand::map(s,quiet).clipped);
        s.road=float(sign);
        s.kerb=-float(sign);
        d=Demand::map(s,config);
        check(d.road==-sign*500 && d.kerb==sign*1000 && d.target==-sign*4500);
        auto normal=config;
        normal.reverse=false;
        check(Demand::map(s,normal).target==sign*4500);
        auto off = config;
        off.mix={0,0,0,0};
        check(Demand::map(s,off).target==-sign*5000);
        off.mix.kerb=100;
        check(Demand::map(s,off).target==-sign*3000);
        off.mix.kerb=0;
        off.mix.road=100;
        check(Demand::map(s,off).target==-sign*6000);
        s.value=sign*.30f;
        check(Demand::map(s,config).target==-sign*10000);
        s.value=0;
        check(Demand::map(s,quiet).target==-sign*10);
        s.value=sign*.15f;
        s.impactDip=100;
        check(!Demand::map(s,config).target); // malformed simultaneous cues
        s.road=s.kerb=0;
        check(Demand::map(s,off).target==-sign*5000);
        s.value=0;
        check(!Demand::map(s,config).target);
        s.impactDip=0;
        s.kerb=sign*1.01f;
        check(!s.fresh(10));
        s.kerb=0;
        s.road=std::numeric_limits<float>::quiet_NaN();
        check(!s.fresh(10));
    }
    struct Device : Fake {
        bool send(int value) {
            if (fail) return false;
            commands.push_back(value);
            status = value!=0;
            return true;
        }
        bool close() { status=0; return Fake::close(); }
    };
    for (int i=0;i<12;++i) {
        Drive drive;
        DriveTrace trace;
        trace.prepare();
        std::ostringstream csv;
        trace.header(csv);
        Output output;
        Device device;
        Link link;
        auto options = i==0 ? config : setup("1");
        const int peak = options.gain*100;
        Signal s{100,30,0,true,true,1000};
        auto poll = [&](unsigned offset=0) {
            return drive.service(output,device,link,s.time+offset,s.atRest,1024,options,true,trace);
        };
        auto publish = [&](float value) {
            s.time+=17;
            ++s.tick;
            ++s.frame;
            s.value=value;
            s.atRest=false;
            link.publish(s);
            return poll();
        };
        link.publish(s);
        check(poll()==Event::none && !trace.count);
        check(link.arm(s.time,true) && poll()==Event::none && poll(2)==Event::none);
        ++s.tick;
        ++s.frame;
        s.time+=17;
        link.publish(s);
        check(poll()==Event::armed && device.commands.empty());
        for (int j=0;j<52;++j) {
            check(publish(-.30f)==Event::none && poll(1)==Event::none);
            check(device.commands.size()==size_t(j+1));
            check(device.commands.back()==std::min(peak/10*(j+1),peak));
            check(trace.rows[j+2].limited==(j<9) && !trace.rows[j+2].demand.clipped);
        }
        check(trace.count==54 && trace.rows[53].written && trace.rows[53].playing==1);
        trace.flush(csv);
        const auto prefix=csv.str();
        trace.flush(csv);
        check(csv.str()==prefix && trace.saved==54);
        s.road=s.kerb=1;
        check(publish(-.21f)==Event::none && device.commands.back()==peak*55/100);
        check(drive.kerbUntil>s.time && trace.rows[54].demand.kerb==-peak/10);
        s.road=s.kerb=0;
        s.impactDip=100;
        check(publish(-.24f)==Event::none && device.commands.back()==peak*60/100);
        s.impactDip=0;
        check(publish(.75f)==Event::none && device.commands.back()==0);
        check((drive.clipUntil>s.time)==(i==0) && trace.rows[56].demand.clipped==(i==0));
        check(publish(.03f)==Event::none && device.commands.back()==-peak/10);
        --options.gain;
        check(publish(.03f)==Event::none && device.commands.back()==-10*options.gain);
        check(trace.rows[58].frame==1058 && trace.rows[58].tuning.gain==options.gain);
        Event result{};
        switch (i) {
        case 0: link.cancel(); result=poll(); break;
        case 1: link.cancel(true); result=poll(); break;
        case 2: s.controlled=false; result=publish(.01f); break;
        case 3: result=poll(50); break;
        case 4: device.status=0; result=publish(.1f); break;
        case 5: device.status=-1; result=publish(.1f); break;
        case 6: device.fail=true; result=publish(.1f); break;
        case 7: options.ceiling=10100; result=publish(.1f); break;
        case 8: options.ceiling=0; result=publish(.1f); break;
        case 9: options.mix.impact=101; result=publish(.1f); break;
        case 10: options.gain=101; result=publish(.1f); break;
        case 11: options.gain=0; result=poll(); break;
        }
        const bool fault = i>=4 && i<=10;
        check(result==(fault?Event::fault:Event::stopped));
        check(!output.armed() && device.closes==1 && device.status==0 && !drive.kerbUntil);
        const auto& last=trace.rows[trace.count-1];
        check(last.command==0 && !last.written && !trace.dropped);
        trace.flush(csv);
        check(trace.count==trace.saved && csv.str().find(prefix)==0);
        check(csv.str().find("1002,32,134,1024,-0.3,")!=std::string::npos);
        check(csv.str().find(fault?",fault\n":",stop\n")!=std::string::npos);
    }
}

static void faults() {
    for (int i = 0; i < 10; ++i) {
        Link link;
        Fake device;
        Output output;
        Signal s{83, 0, 0, true, true};
        link.publish(s);
        check(link.arm(83,true) && output.service(device,link,83,true,1) == Event::none);
        check(output.service(device,link,85,true,1) == Event::none);
        s = {100, 1, 0, true, true};
        link.publish(s);
        check(output.service(device,link,100,true,1) == Event::armed);
        s.time = 117;
        s.tick = 2;
        s.value = .25f;
        s.atRest = false;
        switch (i) {
            case 0: s.controlled = false; break;
            case 1: s.time = 99; break;
            case 2: s.time = 150; break;
            case 3: s.tick = 1; break;
            case 4: s.tick = 3; break;
            case 5: s.value = std::numeric_limits<float>::quiet_NaN(); break;
            case 6: s.value = 1.1f; break;
            case 7: link.cancel(); break;
            case 8: link.cancel(true); break;
            case 9: device.fail = true; break;
        }
        link.publish(s);
        const auto result = output.service(device,link,s.time,true,1);
        check(result == (i == 9 ? Event::fault : Event::stopped));
        check(device.closes == 1 && (i == 9 || device.commands.empty()));
        check(!link.arm(s.time,true));
    }
}

static void rearm() {
    Fake device;
    Output output;
    Link link;
    link.publish({1,0,0,true,true});
    check(link.arm(1,true));
    check(output.service(device,link,1,true,1) == Event::none);
    check(output.service(device,link,3,true,1) == Event::none);
    link.publish({10,1,0,true,true});
    check(output.service(device,link,10,true,1) == Event::armed);
    link.publish({27,2,.1f,true,false});
    check(output.service(device,link,27,false,1) == Event::none);
    check(device.commands.back() == 10);
    // A pause and resume both happen before the next worker visit.
    link.publish({44,3,0,false,false});
    link.publish({61,4,.1f,true,false});
    check(output.service(device,link,61,false,1) == Event::stopped);
    check(!link.arm(61,true)); // still moving
    link.publish({78,5,0,true,true});
    check(output.service(device,link,78,true,1) == Event::none);
    check(device.opens == 1 && device.closes == 1 && device.commands.size() == 1);
    check(link.arm(78,true));
    check(output.service(device,link,78,true,1) == Event::none);
    check(output.service(device,link,80,true,1) == Event::none);
    link.publish({95,6,0,true,true});
    check(output.service(device,link,95,true,1) == Event::armed);
    link.publish({112,7,.1f,true,false});
    link.publish({129,8,.2f,true,false}); // writer missed a tick
    check(output.service(device,link,129,false,1) == Event::stopped);
    check(device.opens == 2 && device.closes == 2 && device.commands.size() == 1);
}

#ifdef _WIN32
// The real adapter with a recording stand-in for the COM interfaces.
// This executable never creates DirectInput or enumerates controllers.
struct Effect {
    int expected = -10;
    int updates = 0, stops = 0, releases = 0, unloads = 0;
    HRESULT result = DI_OK, stopResult = DI_OK, unloadResult = DI_OK;
    DWORD duration = 40000, status = DIEGES_PLAYING;
    HRESULT GetEffectStatus(DWORD* flags) { *flags = status; return result; }
    HRESULT GetParameters(DIEFFECT* e, DWORD flags) {
        check(flags == DIEP_DURATION);
        e->dwDuration = duration;
        return DI_OK;
    }
    void verify(const DIEFFECT* e, int magnitude) {
        check(e->dwDuration == (duration == INFINITE ? 40000 : duration) && e->dwTriggerButton == DIEB_NOTRIGGER);
        check(e->cAxes == 1 && e->rgdwAxes[0] == DIJOFS_RX && e->rglDirection[0] == DI_FFNOMINALMAX);
        check(e->dwFlags == (DIEFF_OBJECTOFFSETS | DIEFF_CARTESIAN));
        check(static_cast<DICONSTANTFORCE*>(e->lpvTypeSpecificParams)->lMagnitude == magnitude);
    }
    HRESULT SetParameters(const DIEFFECT* e, DWORD flags) {
        verify(e,expected);
        check(flags == (DIEP_TYPESPECIFICPARAMS | DIEP_DURATION | DIEP_START));
        ++updates;
        return result;
    }
    HRESULT Stop() { ++stops; return stopResult; }
    HRESULT Unload() { ++unloads; return unloadResult; }
    ULONG Release() { ++releases; return 0; }
};

struct Driver {
    Effect effect;
    bool actuator = true, exclusive = false, acquired = false, fail = false;
    DWORD centre = DIPROPAUTOCENTER_ON;
    DWORD gain = 10000, state = DIGFFS_ACTUATORSON | DIGFFS_STOPPED;
    HRESULT gainResult = DI_OK, stateResult = DI_OK;
    int writes = 0, acquires = 0, unacquires = 0, effects = 0;
    HRESULT GetCapabilities(DIDEVCAPS* caps) { caps->dwFlags = DIDC_FORCEFEEDBACK; return DI_OK; }
    HRESULT GetObjectInfo(DIDEVICEOBJECTINSTANCEW* info, DWORD offset, DWORD how) {
        check(offset == DIJOFS_RX && how == DIPH_BYOFFSET);
        info->dwType = DIDFT_ABSAXIS;
        info->dwFlags = actuator ? DIDOI_FFACTUATOR : 0;
        return DI_OK;
    }
    HRESULT GetEffectInfo(DIEFFECTINFOW* info, REFGUID guid) {
        check(IsEqualGUID(guid,GUID_ConstantForce));
        info->dwStaticParams = DIEP_DURATION | DIEP_TYPESPECIFICPARAMS;
        return DI_OK;
    }
    HRESULT GetForceFeedbackState(DWORD* result) {
        check(exclusive && acquired);
        *result = state;
        return stateResult;
    }
    HRESULT GetProperty(REFGUID key, DIPROPHEADER* p) {
        if (&key == &DIPROP_FFGAIN) {
            check(exclusive && acquired && p->dwHow == DIPH_DEVICE);
            reinterpret_cast<DIPROPDWORD*>(p)->dwData = gain;
            return gainResult;
        }
        check(&key == &DIPROP_AUTOCENTER);
        reinterpret_cast<DIPROPDWORD*>(p)->dwData = centre;
        return DI_OK;
    }
    HRESULT SetProperty(REFGUID key, DIPROPHEADER* p) {
        check(&key == &DIPROP_AUTOCENTER);
        check(!acquired && p->dwHow == DIPH_DEVICE);
        centre = reinterpret_cast<DIPROPDWORD*>(p)->dwData;
        ++writes;
        return DI_OK;
    }
    HRESULT Acquire() { ++acquires; acquired = true; return DI_OK; }
    HRESULT Unacquire() { ++unacquires; acquired = false; return DI_OK; }
    HRESULT SetCooperativeLevel(HWND, DWORD flags) {
        check(!acquired && (flags & DISCL_FOREGROUND));
        exclusive = (flags & DISCL_EXCLUSIVE) != 0;
        return DI_OK;
    }
    HRESULT CreateEffect(REFGUID guid, const DIEFFECT* e, Effect** value, IUnknown*) {
        check(IsEqualGUID(guid,GUID_ConstantForce) && acquired && exclusive && !centre);
        effect.verify(e,0);
        if (fail) return DIERR_UNSUPPORTED;
        ++effects;
        *value = &effect;
        return DI_OK;
    }
};

static void adapter() {
    Driver d;
    std::ostringstream log;
    DirectForce<Driver,Effect> device(&d,nullptr,3,log);
    d.actuator = false;
    check(!device.inspect() && !device.open() && !d.exclusive && !d.writes);
    d.actuator = true;
    check(device.inspect() && !d.writes && !d.exclusive);
    d.fail = true;
    check(!device.open() && device.close() && !d.exclusive && d.centre && d.writes == 2);
    d.fail = false;
    check(device.open() && !d.centre && !d.effect.updates);
    check(device.pulseReady());
    const auto normal = d.state;
    for (DWORD flag : std::vector<DWORD>{DIGFFS_ACTUATORSOFF,DIGFFS_PAUSED,DIGFFS_POWEROFF,
             DIGFFS_SAFETYSWITCHOFF,DIGFFS_USERFFSWITCHOFF,DIGFFS_DEVICELOST}) {
        d.state = normal | flag;
        check(!device.pulseReady());
    }
    d.state = 0;
    check(!device.pulseReady());
    d.state = DIGFFS_STOPPED;
    check(device.pulseReady());
    d.state = DIGFFS_STOPPED | DIGFFS_ACTUATORSOFF;
    check(!device.pulseReady());
    d.state = DIGFFS_STOPPED | DIGFFS_SAFETYSWITCHOFF;
    check(!device.pulseReady());
    d.state = normal;
    d.gain = 0;
    check(!device.pulseReady());
    d.gain = 10001;
    check(!device.pulseReady());
    d.gain = 10000;
    d.gainResult = E_FAIL;
    check(!device.pulseReady());
    d.gainResult = DI_OK;
    d.stateResult = E_FAIL;
    check(!device.pulseReady());
    d.stateResult = DI_OK;
    check(device.pulseReady() && !d.effect.updates && d.writes == 3);
    d.effect.expected = -10000;
    check(!device.send(-10001) && device.send(-10000) && d.effect.updates == 1);
    d.effect.expected = -10;
    check(device.playing() == 1);
    check(device.send(-10) && device.send(0) && d.effect.stops == 1);
    d.effect.expected = 10000;
    check(!device.send(10001) && device.send(10000));
    d.effect.expected = -10;
    for (auto error : {DI_DOWNLOADSKIPPED, DI_TRUNCATED, DI_TRUNCATEDANDRESTARTED}) {
        d.effect.result = error;
        check(device.playing() < 0);
        check(!device.send(-10));
    }
    check(device.close() && !d.exclusive && d.centre && d.effect.releases == 1);
    check(d.effect.unloads == 1 && d.effect.stops == 2 && d.writes == 4);
    d.centre = 0;
    check(device.open() && device.close() && !d.centre && d.writes == 4);
    d.effect.duration = INFINITE;
    check(!device.open() && device.close() && !d.exclusive && !d.centre);
    check(!device.open(80000));
    d.effect.result = DI_OK;
    DirectForce<Driver,Effect,f355::wheel::bench::BenchLimits> bench(&d,nullptr,3,log);
    check(bench.inspect() && !bench.open(0) && !bench.open(90000) && !bench.open(45000));
    d.effect.duration = 80000;
    d.effect.expected = 200;
    check(bench.open(80000) && !bench.send(-201) && bench.send(200) && bench.close());
    d.effect.duration = 40000;
    d.effect.expected = -400;
    check(bench.open(40000) && !bench.send(401) && !bench.send(-401) && bench.send(-400) && bench.close());
    d.centre=1;
    check(device.open() && !d.centre && device.close(false) && d.centre && !d.acquired);
}

static void finishLine() {
    // On the DD1, switching back to shared input and calling Acquire
    // from inside the stop path blocked both DirectInput and shutdown.
    for (int scenario=0; scenario<4; ++scenario) {
        Driver d;
        if (scenario==1) d.centre = DIPROPAUTOCENTER_OFF;
        const DWORD original = d.centre;
        d.acquired = true; // reader already polling in shared mode
        std::ostringstream log;
        struct Wheel : DirectForce<Driver,Effect> {
            using DirectForce::DirectForce;
            bool close() { return stopEffect(); }
        } wheel(&d,nullptr,3,log);
        check(wheel.inspect());
        Output output;
        Link link;
        Signal s{100,1,0,true,true,4410};
        auto advance = [&](bool rest) {
            s.time+=17; ++s.tick; ++s.frame; s.atRest=rest;
            link.publish(s);
            return output.serviceTarget(wheel,link,s.time,rest,rest?0:3356,850);
        };
        for (int race=1;race<=2;++race) {
            link.publish(s);
            check(link.arm(s.time,true));
            check(output.serviceTarget(wheel,link,s.time,true,0,850)==Event::none);
            check(d.effects==race && d.exclusive && d.acquired && !d.centre);
            check(advance(true)==Event::none && advance(true)==Event::armed);
            check(output.command()==0);
            for (int demand : {850,1700,2550,3356}) {
                d.effect.expected=demand;
                check(advance(false)==Event::none && output.command()==demand);
            }
            if (scenario==2) d.effect.stopResult=E_FAIL;
            if (scenario==3) link.cancel(true);
            else link.publish({}); // player control ends at the flag
            const auto stopped=output.serviceTarget(wheel,link,s.time,false,0,850);
            check(stopped==(scenario==2 ? Event::fault : Event::stopped));
            check(!output.armed() && !wheel.send(3356));
            check(d.effect.stops==race && d.effect.unloads==race && d.effect.releases==race);
            check(d.acquires==1 && d.unacquires==1 && d.acquired && d.exclusive);
            if (scenario>=2) break;
            // Subsequent menu samples can never revive a stopped effect.
            for (int i=0;i<185;++i) check(advance(true)==Event::none);
            check(!output.armed() && d.effects==race && d.effect.updates==4*race);
        }
        check(wheel.releaseReader() && d.acquires==1 && d.unacquires==2);
        check(!d.acquired && d.centre==original && d.effect.releases==d.effects);
    }
}

static void playbackStops() {
    enum Case { late, early, neverPlayed, unreadable, playingAtZero, stopFailed, unloadFailed,
                noGain, setupTimeout, duringFade };
    for (auto test : {late,early,neverPlayed,unreadable,playingAtZero,stopFailed,unloadFailed,
                      noGain,setupTimeout,duringFade}) {
        Driver d;
        auto& effect=d.effect;
        effect.status=0;
        std::ostringstream log;
        struct Wheel : DirectForce<Driver,Effect> {
            using DirectForce::DirectForce;
            bool open() { return DirectForce::open() && pulseReady() && playing()==0; }
            bool close() { return stopEffect(); }
        } wheel(&d,nullptr,3,log);
        check(wheel.inspect());
        Drive drive;
        DriveTrace trace;
        trace.prepare();
        Output output;
        Link link;
        Signal s{100,1,.30f,true,false,1};
        auto frame=[&](unsigned ms=17) {
            s.time+=ms;
            ++s.tick;
            ++s.frame;
            link.drive(s,s.time,true);
            return drive.service(output,wheel,link,s.time,false,0,{30,true},true,trace);
        };
        for (unsigned i=0;i<Link::settleTicks+2;++i) frame();
        check(output.armed() && !effect.updates);
        if (test!=playingAtZero) {
            effect.expected=-100;
            check(frame()==Event::none && output.command()==-100);
            if (test!=neverPlayed) {
                effect.status=DIEGES_PLAYING;
                effect.expected=-200;
                check(frame()==Event::none && output.command()==-200);
            }
        }
        const int writes=effect.updates;
        effect.status=test==playingAtZero ? DIEGES_PLAYING : 0;
        if (test==unreadable) effect.result=E_FAIL;
        if (test==stopFailed) effect.stopResult=E_FAIL;
        if (test==unloadFailed) effect.unloadResult=E_FAIL;
        const auto event=frame(test==early ? 32 : 33);
        const bool retire=drive.finish(link,event);
        check(!output.armed() && !link.requested && effect.updates==writes);
        check(effect.stops==1 && effect.unloads==1 && effect.releases==1);
        if (test==late || test==noGain || test==setupTimeout || test==duringFade) {
            check(event==Event::stopped && !retire && !link.locked && drive.recovering);
            if (test==noGain) d.gain=0;
            for (unsigned i=1;i<Link::settleTicks;++i) check(frame()==Event::none);
            const auto opened=frame();
            check(d.acquires==1 && d.unacquires==1 && d.effects==2 && effect.updates==writes);
            if (test==noGain) {
                check(opened==Event::fault && drive.finish(link,opened) && link.locked && !drive.recovering);
            } else if (test==setupTimeout) {
                // The game kept publishing while the reader was in open().
                for (int i=0;i<5;++i) {
                    s.time+=17;
                    ++s.tick;
                    ++s.frame;
                    link.drive(s,s.time,true);
                }
                const auto failed=frame();
                check(failed==Event::fault && drive.finish(link,failed) && link.locked);
                check(!drive.recovering && std::string_view(output.reason)=="setup timeout");
            } else {
                check(opened==Event::none && frame()==Event::none && frame()==Event::armed && drive.recovering);
                if (test==duringFade) {
                    effect.expected=-100;
                    check(frame()==Event::none && effect.updates==writes+1);
                    effect.status=DIEGES_PLAYING;
                    effect.expected=-200;
                    check(frame()==Event::none && effect.updates==writes+2 && drive.recovering);
                    effect.status=0;
                    const auto failed=frame(33);
                    check(failed==Event::inputOnly && !drive.finish(link,failed) && link.locked);
                    check(!drive.recovering && d.acquired && effect.updates==writes+2);
                }
            }
        } else if (test==early || test==neverPlayed) {
            check(event==Event::inputOnly && !retire && link.locked && d.acquired);
        } else {
            check(event==Event::fault && retire && link.locked);
        }
        check(wheel.releaseReader() && !d.acquired && d.centre && effect.updates==writes+(test==duringFade ? 2 : 0));
    }
}

static void shutdownMessage() {
    // A synchronous release callback must complete while the owner is
    // waiting. A queued message must remain untouched by the join.
    HWND hwnd = CreateWindowExW(0,L"STATIC",L"test",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
    check(hwnd!=nullptr && PostMessageW(hwnd,WM_APP,0,0));
    DWORD_PTR length=0;
    LRESULT result=0;
    std::thread driver([&] {
        result=SendMessageTimeoutW(hwnd,WM_GETTEXTLENGTH,0,0,SMTO_BLOCK,1500,&length);
    });
    f355::wheel::joinReader(driver);
    MSG msg{};
    check(result && length==4 && PeekMessageW(&msg,hwnd,WM_APP,WM_APP,PM_REMOVE));
    check(DestroyWindow(hwnd));
}
#endif

int main() {
    configuration();
    slowSetup();
    rawTrace();
    stationary();
    continuous();
    minimumTest(PulseLevel::minimum,-20);
    minimumTest(PulseLevel::twoPercent,-200);
    exercise(1);
    exercise(-1);
    driving();
    automaticDriving();
    faults();
    rearm();
#ifdef _WIN32
    adapter();
    finishLine();
    playbackStops();
    shutdownMessage();
#endif
}
