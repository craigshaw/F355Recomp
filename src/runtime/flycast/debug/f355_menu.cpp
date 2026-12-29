// SPDX-License-Identifier: GPL-2.0-or-later
// Frame-indexed inputs, evidence and opening sequence.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../input/controller.h"
#include "../../input/wheel_windows.h"
#include "../../input/force_trace.h"
#include "../../av/graphics.h"
#include "../../av/pacing.h"
#include "../../presentation/opening.h"
#include <chrono>
#endif
#include "f355_device.h"
#include "f355_menu.h"
#include "f355_menu_plan.h"
#include "f355_input_record.h"
#include "../../input/replay.h"
#ifdef F355_NATIVE_INPUT
#include "f355_controller.h"
#endif
#include "f355_trace.h"
#ifndef F355_MACHINE
#include "hw/maple/maple_cfg.h"
#include "hw/pvr/Renderer_if.h"
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_sched.h"
#endif
#ifdef F355_NATIVE_DEVICES
// The renderer no longer links the custom texture importer.
#define STB_IMAGE_WRITE_IMPLEMENTATION
#endif
#include "stb_image_write.h"
#include <nowide/cstdio.hpp>
#include <nowide/cstdlib.hpp>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>
#include <string>
#include <cstring>
#include <future>

namespace f355menu {
namespace {
std::once_flag once;
std::vector<Action> actions;
std::string directory;
FILE* out=nullptr;
FILE* recordOut=nullptr;
#ifdef F355_MACHINE
// Optional USA steering experiment. Both callbacks run on the guest thread.
// Sample once per scanout, with the last completed list, never on instruction
// dispatch. The list number joins to P and C in input-events.csv.
FILE* wheelOut=nullptr;
FILE* forceOut=nullptr;
f355::wheel::force::Trace forceTrace;
u64 lastList=0, deliveredAt=0;
void wheelFrame(u64 number) {
    constexpr u32 port=0x2a9358, car=0x2a40e0;
    const auto* ram=f355::device::ram();
    auto word=[ram](u32 offset) {
        u32 value;
        std::memcpy(&value,ram+offset,sizeof(value));
        return value;
    };
    auto half=[ram](u32 offset) {
        std::int16_t value;
        std::memcpy(&value,ram+offset,sizeof(value));
        return int(value);
    };
    const auto device=word(0x1977a0);
    const auto type=device>=0x0c000000 && device<=0x0cfffffc ? word(device-0x0c000000) : 0;
    fprintf(wheelOut,"%llu,%llu,%llu,%llu,%u,%u,%u,%u,%d,%u,%u,%d,%d,%d,%u,%u,%u,%u,%u,%u,%u",
        number,sh4_sched_now64(),lastList,deliveredAt,word(0x2a8a84),type,word(0x2a8c40),
        unsigned(ram[port+0x28]),int(word(port+0x34)),word(port+0x3c),word(port+0x48),
        half(car+0xea),half(car+0x620),half(car+0xe0),word(car+0x1d4),word(car+0x1d8),
        word(car+0x1dc),word(car+0x1e4),word(0x1eac08),word(0x1eac0c),unsigned(ram[0x1bf0c1]));
    fprintf(wheelOut,",%u,%u,%u",word(car+0x50),word(car+0x54),word(port+8));
    // Keep candidate wheel fields as raw bits. The task may be inactive.
    for (u32 i=0;i<4;++i) {
        const u32 w=0x2bc46c+0x110+i*0xf8;
        fprintf(wheelOut,",%u,%u,%u,%u",word(w+0x24),word(w+0x40),word(w+0x48),word(w+0xb4));
    }
    fputc('\n',wheelOut);
}
#endif
std::unique_ptr<InputRecorder> recorder;
u64 handoffFrame=0;
std::mutex mutex;
std::atomic<u64> currentFrame{0};
size_t next=0;
Action current;
unsigned version=1;
size_t lastPolledAction=0;
u64 polls=0;
bool enabled=false,closed=false,automaticStartup=false,waiting=false;

// Fallback timings from the validated config/menu-goal.json route.
void scheduleMovieSkip() {
    actions={{1800,8,0},{1808,0,0}};
}
#ifdef F355_MACHINE
bool opening=false, acceptingSkip=false;

void finishOpening() {
    opening=false;
    f355::av::paceOutput=true;
}

void updateOpening(u32 number) {
    using namespace f355::presentation;
    // End the opening input gate even if a card prompt delayed startup.
    if (number>=1800 && next==0) return finishOpening();
    if (number>=2180) return finishOpening();
    auto* ram=f355::device::ram();
    const auto scene=openingScene(ram,RAM_SIZE);
    if (automaticStartup && !skipFrame) {
        if (number==1) f355::av::paceOutput=false;
        if (playIntro && scene==Opening::movie) {
            // The game's own Start handler now owns the movie. Keep a
            // button held since Play from dismissing it at handoff.
            auto& buttons=f355::input::openingButtons;
            buttons.consumed=buttons.previous;
            return finishOpening();
        }
        // Keep sampling through the short gaps between the load message
        // and the logos. A tap there should work just like a tap on a logo.
        if (!acceptingSkip) {
            if (scene!=Opening::loaded && scene!=Opening::logos) return;
            acceptingSkip=true;
            f355::av::paceOutput=true;
        }
        const u32 buttons=interactiveOpening ? f355::input::readWindows().buttons
            : (number==testPress ? f355::input::Start : 0u);
        if (!f355::input::openingButtons.press(buttons)) return;
        skipFrame=number;
    }
    if (!skipFrame || number<skipFrame) return;
    if (scene==Opening::logos) exitLogos(ram);
    // Replays already carry the actual Start pulses in their plan.
    if (!automaticStartup) {
        if (scene==Opening::logos || scene==Opening::movie) finishOpening();
        return;
    }
    if (number==skipFrame) {
        f355::av::paceOutput=false;
        scheduleMovieSkip();
        actions.push_back({2180,f355::input::Start,0});
        actions.push_back({2188,0,0});
        fprintf(out,"{\"type\":\"skip\",\"frame\":%u,\"actions\":%zu}\n",number,actions.size());
        fflush(out);
    }
    if ((next==0 && scene==Opening::movie) || (next==2 && scene==Opening::title)) {
        actions[next]={number,f355::input::Start,0};
        actions[next+1]={number+8,0,0};
        if (scene==Opening::title) finishOpening();
    }
}
#endif
void init() {
    std::call_once(once,[] {
        const char* path=nowide::getenv("F355_MENU_PLAN");
        const std::string plan=path?path:""; // getenv reuses its conversion buffer.
#ifdef F355_MACHINE
        opening=f355::presentation::interactiveOpening || f355::presentation::playIntro || f355::presentation::testPress
            || f355::presentation::skipFrame;
#endif
        if (plan.empty()) {
            const char* mode=nowide::getenv("F355_STATIC_MODE");
            if (!mode || (strcmp(mode,"host") && strcmp(mode,"ram"))) return;
            const char* allow=nowide::getenv("F355_ALLOW_INTRO");
            if (allow && !strcmp(allow,"1")) return;
#ifdef F355_MACHINE
            if (!f355::presentation::playIntro)
#endif
                scheduleMovieSkip();
            automaticStartup=true;
        }
        const char* dest=nowide::getenv("F355_RUN_DIR");
        if (!dest || !*dest) throw f355::Error("Missing menu output directory");
        directory=dest;
#ifdef F355_MACHINE
        const char* audit=nowide::getenv("F355_INPUT_AUDIT");
        if (audit && !strcmp(audit,"1") && !automaticStartup && nowide::getenv("F355_WHEEL_PROBE")) {
            wheelOut=nowide::fopen((directory+"/wheel-events.csv").c_str(),"wbx");
            if (!wheelOut) throw f355::Error("Cannot open wheel trace");
            fprintf(wheelOut,"frame,cycles,list,delivery,tick,type,setting,axis,steer,gas,brake,car,prior,kph,"
                             "gear1,gear2,rpm1,rpm2,vib_player,vib_id,cooldown,car_gas,car_brake,keys");
            for (int i=0;i<4;++i) fprintf(wheelOut,",w%d,x%d,z%d,lateral%d",i,i,i,i);
            fputc('\n',wheelOut);
        }
        const char* trace=nowide::getenv("F355_VIRTUAL_FORCE");
        if (((trace && !strcmp(trace,"1")) || f355::wheel::hasForceBackend())
            && (wheelOut || (automaticStartup && f355::wheel::live))) {
            forceOut=nowide::fopen((directory+"/virtual-force.csv").c_str(),"wbx");
            if (!forceOut) throw f355::Error("Cannot open virtual force trace");
            forceTrace.header(forceOut);
        }
#endif
        if (!automaticStartup) {
            std::unique_ptr<FILE,int(*)(FILE*)> in(nowide::fopen(plan.c_str(),"rb"),fclose);
            try { auto parsed=readPlan(in.get()); version=parsed.version; actions=std::move(parsed.actions); }
            catch (const std::runtime_error& e) { throw f355::Error(e.what()); }
        }
        const char* handoff=nowide::getenv("F355_MENU_HANDOFF");
        if (handoff && *handoff && strcmp(handoff,"0")) {
            size_t consumed=0;const std::string value=handoff;
            handoffFrame=std::stoull(value,&consumed);
            if (consumed!=value.size() || handoffFrame>1000000 || automaticStartup || handoffFrame<=actions.back().frame)
                throw f355::Error("Menu handoff must follow every explicit action");
        }
        const char* record=nowide::getenv("F355_RECORD_INPUT");
        if (record && !strcmp(record,"1")) {
            if (automaticStartup || !handoffFrame) throw f355::Error("Controller recording requires an explicit plan and handoff");
            recorder=std::make_unique<InputRecorder>();recorder->prepare();
            recordOut=nowide::fopen((directory+"/controller-recording.jsonl").c_str(),"wbx");
            if (!recordOut) throw f355::Error("Cannot create controller recording");
            fprintf(recordOut,"{\"type\":\"header\",\"schema\":1,\"sampling\":\"first_poll_per_scanout\",\"port\":0,\"handoff_frame\":%llu}\n",handoffFrame);
            for (const auto& a:actions)
                fprintf(recordOut,"{\"type\":\"script\",\"frame\":%u,\"buttons\":%u,\"flags\":0,\"steering\":%d,\"throttle\":%u,\"brake\":%u}\n",a.frame,a.buttons,a.steering,a.throttle,a.brake);
            fflush(recordOut);
        }
        out=nowide::fopen((directory+"/menu-events.jsonl").c_str(),"wbx");
        if (!out) throw f355::Error("Cannot create menu evidence");
        enabled=true;
        fprintf(out,"{\"type\":\"header\",\"schema\":%u,\"actions\":%zu}\n",version,actions.size()); fflush(out);
    });
}
void appendPng(void* context,void* data,int size) {
    auto& bytes=*static_cast<std::vector<u8>*>(context);
    bytes.insert(bytes.end(),static_cast<u8*>(data),static_cast<u8*>(data)+size);
}
void capture(u32 requested) {
    std::vector<u8> rgb,png;
    int width=640,height=0;
    const u64 actual=currentFrame.load();
#ifdef F355_MACHINE
    if (f355::presentation::cameraCheckHeight) {
        width = 0;
        // Let DX11 report the native frame size for render-scale checks.
        height = 0;
    }
    bool ok=f355::graphics::frame(rgb,width,height);
#else
    bool ok=renderer && renderer->GetLastFrame(rgb,width,height);
#endif
    if (ok) {
        stbi_flip_vertically_on_write(0);
        ok=stbi_write_png_to_func(appendPng,&png,width,height,3,rgb.data(),0)!=0;
    }
    const std::string name="menu-"+std::to_string(requested)+".png";
    if (ok) {
        FILE* image=nowide::fopen((directory+"/"+name).c_str(),"wbx");
        if (!image) ok=false;
        else { const auto n=fwrite(png.data(),1,png.size(),image); const int status=fclose(image); ok=n==png.size() && status==0; }
    }
    std::lock_guard<std::mutex> lock(mutex);
    if (out) {
        fprintf(out,"{\"type\":\"image\",\"requested_frame\":%u,\"captured_frame\":%llu,\"width\":%d,\"height\":%d,\"ok\":%s,\"file\":\"%s\"}\n",requested,actual,width,height,ok?"true":"false",name.c_str()); fflush(out);
    }
}
}
u64 frameNumber() { return currentFrame.load(); }
bool startupComplete() {
#ifdef F355_MACHINE
    if (opening) return false;
#endif
    return automaticStartup ? next == actions.size() : frameNumber() > 1808;
}
#ifdef F355_MACHINE
void mapleDelivery(u64 list) {
    if (!wheelOut) return;
    lastList=list;
    deliveredAt=sh4_sched_now64();
}
#endif

// Hold neutral input during replay bootstrap. Ordinary check plans use
// process frame numbers, even when they schedule a quick load.
void awaitSnapshot() { waiting = true; }

void resumeInput() {
#ifdef F355_MACHINE
    finishOpening();
#endif
    if (automaticStartup) next = actions.size();
    if (waiting) {
        waiting = false;
        if (!actions.empty() && actions.front().frame == 1) current = actions[next++];
    }
}

void frame(u64 number) {
    init(); currentFrame.store(number);
    if (waiting) return;
#ifdef F355_NATIVE_INPUT
    f355::input::liveReplay.scanout(number,f355::device::pc(),sh4_sched_now64());
    if (f355::input::liveReplay.verifying()) number = f355::input::liveReplay.actionFrame(number);
#endif
    if (!enabled || closed) return;
#ifdef F355_MACHINE
    if (opening) updateOpening(static_cast<u32>(number));
    if (wheelOut) wheelFrame(number);
    if (automaticStartup && f355::wheel::live) {
        // The overlay also works on input-only wheels. The track camera
        // survives pauses and flybys, so require the live player task.
        bool player = false;
        const bool onTrack = f355::presentation::trackScene(f355::device::ram(),RAM_SIZE,&player,false);
        const bool precision = f355::wheel::mode==f355::wheel::Mode::precision;
        f355::wheel::setDriving(player && !f355::input::liveReplay.verifying()
                                && (!precision || f355::wheel::steering.consumed),onTrack);
    }
    if (forceOut) {
        // Scripted runs have a deterministic clock and no device. Live
        // diagnostics also discard history after a wall-clock stall.
        const u64 ms=wheelOut ? number*1000/60 : std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        std::optional<f355::wheel::force::Mix> mix;
        const bool available = !f355::input::liveReplay.verifying() && (wheelOut || f355::wheel::inputReady(mix));
        const auto signal=forceTrace.record(forceOut,number,ms,f355::device::ram(),RAM_SIZE,
            available,mix ? &*mix : nullptr);
        if (automaticStartup && !wheelOut && f355::wheel::hasForceBackend())
            f355::wheel::publishForce(signal,mix);
    }
    if (f355::wheel::mode == f355::wheel::Mode::precision) f355::wheel::steering.scanout();
#endif
    if (next<actions.size() && actions[next].frame==number) {
        const Action a=actions[next++]; current=a;
        if (f355::input::liveReplay.verifying()) return; // No per-change logs or captures.
        {
            std::lock_guard<std::mutex> lock(mutex);
            fprintf(out,"{\"type\":\"action\",\"frame\":%u,\"buttons\":%u,\"flags\":%u,\"pc\":%u,\"cycles\":%llu,\"polls\":%llu",a.frame,a.buttons,a.flags,f355::device::pc(),sh4_sched_now64(),polls);
            if (version==2) fprintf(out,",\"steering\":%d,\"throttle\":%u,\"brake\":%u",a.steering,a.throttle,a.brake);
            fprintf(out,"}\n");
            if (a.flags&2) f355trace::saveSnapshot(directory,out,("menu-"+std::to_string(number)).c_str(),f355::device::registers(),f355::device::pc());
            fflush(out);
        }
        if (a.flags&1) {
            // Freeze guest progress at the requested scanout. A UI-thread
            // "last frame" request can race pending Render/Present messages.
            // Ordering capture in that queue preserves identical evidence at
            // different native speeds; ordinary frames incur no wait.
            std::promise<void> done;auto completed=done.get_future();
            onRenderThread([number,&done](bool active) {
                try {
                    if(!active) throw f355::Error("Menu capture canceled");
                    capture(static_cast<u32>(number));done.set_value();
                } catch(...) { done.set_exception(std::current_exception()); }
            });
            completed.get();
        }
    }
}
void input(f355::PadSample* states) {
    init();
    if (!enabled || closed) return;
    const bool scripted=!(automaticStartup && startupComplete()) && (!handoffFrame || currentFrame.load()<handoffFrame);
    // Explicit plans own all input. Automatic startup gives control to the
    // player after the last release, without further presses.
#ifdef F355_NATIVE_INPUT
    f355pad::poll(states, currentFrame.load(), scripted ? &current : nullptr);
#else
    if (scripted) current.apply(states);
#endif
    if (recorder) recorder->sample(states,currentFrame.load(),sh4_sched_now64());
    if (!scripted) return;
    ++polls;
    if (!f355::input::liveReplay.verifying() && version==2 && next!=lastPolledAction) {
        lastPolledAction=next;
        std::lock_guard<std::mutex> lock(mutex);
        fprintf(out,"{\"type\":\"input\",\"action_frame\":%u,\"frame\":%llu,\"poll\":%llu,\"buttons\":%u,\"steering\":%d,\"throttle\":%u,\"brake\":%u}\n",
            current.frame,currentFrame.load(),polls,~states[0].kcode,states[0].fullAxes[0],states[0].halfAxes[1],states[0].halfAxes[0]);
        fflush(out);
    }
}
void finish() {
    std::lock_guard<std::mutex> lock(mutex);
    if (closed) return;
#ifdef F355_MACHINE
    if (forceOut) {
        forceTrace.finish(forceOut);
        const bool bad=ferror(forceOut)!=0;
        const int status=fclose(forceOut);
        forceOut=nullptr;
        if (bad || status) throw f355::Error("Incomplete virtual force trace");
    }
    if (wheelOut) {
        const bool bad=ferror(wheelOut)!=0;
        const int status=fclose(wheelOut);
        wheelOut=nullptr;
        if (bad || status) throw f355::Error("Incomplete wheel trace");
    }
#endif
#ifdef F355_NATIVE_INPUT
    f355pad::finish();
#endif
    if (out) {
    fprintf(out,"{\"type\":\"end\",\"frames\":%llu,\"actions\":%zu,\"polls\":%llu,\"complete\":%s}\n",currentFrame.load(),next,polls,next==actions.size()?"true":"false");
    const bool bad=ferror(out)!=0; const int status=fclose(out); out=nullptr;
    if (bad || status) throw f355::Error("Cannot finish menu evidence");
    }
    if (recordOut) {
        for (const auto& r:recorder->changes) {
            const auto& a=r.action;
            fprintf(recordOut,"{\"type\":\"input\",\"frame\":%u,\"poll\":%llu,\"cycles\":%llu,\"buttons\":%u,\"steering\":%d,\"throttle\":%u,\"brake\":%u}\n",
                a.frame,r.poll,r.cycles,a.buttons,a.steering,a.throttle,a.brake);
        }
        fprintf(recordOut,"{\"type\":\"end\",\"frames\":%llu,\"polls\":%llu,\"changes\":%zu,\"dropped\":%llu,\"complete\":%s}\n",
            currentFrame.load(),recorder->polls,recorder->changes.size(),recorder->dropped,
            !recorder->changes.empty() && !recorder->dropped?"true":"false");
        const bool bad=ferror(recordOut)!=0;const int status=fclose(recordOut);recordOut=nullptr;
        if (bad || status) throw f355::Error("Cannot finish controller recording");
    }
    closed=true;
}
}
