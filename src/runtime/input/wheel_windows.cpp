// SPDX-License-Identifier: GPL-2.0-or-later
#include "wheel_windows.h"
#include "wheel_session.h"
#define WIN32_LEAN_AND_MEAN
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <initguid.h>
#include <dinput.h>
#include <wrl/client.h>
#include "direct_force.h"
#include "force_drive.h"
#include "../presentation/force_meter.h"
#include "wheel_shutdown.h"
#include <nowide/cstdlib.hpp>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <stdexcept>

namespace f355::wheel {
namespace {
using Microsoft::WRL::ComPtr;
Profile config;
Device currentDevice;
Devices connected;
SourcePlan plan;
HWND window;
std::thread worker;
std::mutex lock;
WheelSession session;
Feed& feed=session.feed;
force::Link& link=session.link;
Calibration calibration;
RimButtons buttonsForRim;
std::wstring rimName;
bool hardwareReverse = false;
std::atomic<bool> running{false};
auto& epoch=session.epoch;
enum class Status { none, searching, unavailable, ambiguous, waiting, ready, failed };
std::atomic<Status> status{Status::none};
Status shown = Status::none;
std::ofstream logFile;
unsigned reads, pulls, overflows, stale, polls, acquisitions;
int minimum = 32767, maximum = -32768;
unsigned maxGas, maxBrake, overlaps;
// Count what the game actually receives from each reader. USB events alone
// cannot distinguish a successful F10 return from waiting for neutral.
struct Delivery {
    unsigned waiting=0, accepted=0, buttons=0;
    int left=32767, right=-32768;
    unsigned throttle=0, brake=0;
} delivery;
std::atomic<bool> firstLive{false};
// The backend is fixed at boot. The player can toggle feedback in
// Settings without changing device, polarity or the hardware limit.
bool driving = false, dd1Trial = false;
force::Tuning tuning;
force::DriveTrace driveTrace;
std::ofstream commandFile;
std::thread recorder;
std::atomic<bool> recordingDone{false}, commandLogOk{false};
bool showMeter = true, feedbackOn = false;
std::atomic<bool> suspended{false};
std::atomic<int> meterCommand{-10001}; // outside the DirectInput range while inactive
std::atomic<bool> meterRecovering{false};
std::atomic<std::uint64_t> clipUntil{0}, kerbUntil{0};
bool inspectForce = false;
force::Mix sampledMix;
std::atomic<const char*> forceNotice{nullptr};

std::uint64_t milliseconds() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::uint64_t age[Feed::staleMs+1]{};

void invalidate(Status next) {
    std::lock_guard<std::mutex> guard(lock);
    session.interrupt();
    status = next;
}

// A delayed result from a retiring reader must not cancel an F10
// return or lock out the replacement reader. Check ownership and
// invalidate the input and force request in one critical section.
void readerFailed(unsigned generation,Status next,const force::Output* output=nullptr) {
    bool locked;
    {
        std::lock_guard<std::mutex> guard(lock);
        if (!running || suspended || (output && GetForegroundWindow()!=window)) return;
        const bool wasLocked=link.locked;
        const bool current=output && hasForceBackend()
            ? session.lostInput(generation,milliseconds(),*output)
            : session.interruptReader(generation);
        if (!current) return;
        locked=link.locked;
        if (locked && !wasLocked) forceNotice="Force feedback unavailable - restart required";
        status=next;
    }
    if (output) logFile << "Wheel read failed in foreground, feedback locked " << locked << std::endl;
}

bool neutral() {
    return feed.ready && std::abs(feed.last.steering) <= 1638 && feed.last.throttle <= 655
        && feed.last.brake <= 655 && !feed.last.buttons;
}

// Copy under the input lock, then release it before entering a driver.
// A pause cancels the current handover. Driver faults stay latched.
struct Motor {
    force::DirectForce<> driver;
    force::Output output;
    unsigned generation;
    force::Drive& drive;
    force::Tuning settings;
    force::Link snapshot;
    unsigned writes = 0, peak = 0;
    bool retire = false, cancelled = false;

    bool open() {
        const auto start = milliseconds();
        const bool ok = driver.open();
        logFile << "FFB setup tick " << snapshot.latest.tick << " open_ms " << milliseconds() - start
                << " success " << ok << '\n';
        return ok && (!dd1Trial || (driver.pulseReady() && driver.playing()==0));
    }
    bool close() {
        // A DD1 hang was captured in Acquire() while switching straight
        // back to shared input at the finish line. End the effect only.
        // The reader owns the foreground acquisition until it exits.
        if (driver.stopEffect()) return true;
        cancelled = false;
        return false;
    }
    bool send(int value) {
        if (value) {
            std::lock_guard<std::mutex> guard(lock);
            if (std::abs(value)>settings.ceiling || !commandLogOk) return false;
            if (!running || generation != epoch || GetForegroundWindow() != window
                || suspended || !feedbackOn || !session.fresh(milliseconds())
                || !link.requested || link.generation != snapshot.generation
                || !snapshot.latest.fresh(milliseconds())) {
                cancelled = true;
                return false;
            }
        }
        if (!driver.send(value)) return false;
        ++writes;
        peak = std::max(peak,unsigned(std::abs(value)));
        return true;
    }
    int playing() { return driver.playing(); }
    void report(force::Event event) {
        if (event == force::Event::none) return;
        const char* message = "Feedback ready";
        if (event != force::Event::armed) {
            // A pause may race a queued write. A genuine driver error
            // (including a failed close) always requires a restart.
            std::lock_guard<std::mutex> guard(lock);
            retire = drive.finish(link,event,cancelled);
            message = "Feedback stopped";
            if (link.locked) {
                message = "Force feedback unavailable - restart required";
                forceNotice = message;
            }
        }
        logFile << message << " tick " << snapshot.latest.tick << " writes " << writes
                << " peak " << peak;
        logFile << " signed gain " << settings.signedGain() << " limit " << settings.ceiling;
        if (*output.reason) logFile << " reason " << output.reason;
        if (dd1Trial) logFile << " driving_ms " << snapshot.drivingMs << " recoveries_30s "
                              << drive.recentRecoveries(snapshot.drivingMs);
        logFile << std::endl;
    }
    void poll(bool leaving = false) {
        cancelled = false;
        bool centred;
        int x;
        {
            std::lock_guard<std::mutex> guard(lock);
            if (leaving || suspended || !feedbackOn || !running || !session.fresh(milliseconds())
                || generation != epoch || GetForegroundWindow() != window)
                link.cancel();
            snapshot = link;
            settings = tuning;
            // Use the cue levels and log values from this exact model tick.
            settings.mix = sampledMix;
            centred = neutral();
            x = feed.last.steering;
        }
        const bool wasRecovering = drive.recovering;
        const auto event = drive.service(output,*this,snapshot,milliseconds(),centred,x,settings,dd1Trial,driveTrace);
        clipUntil = drive.clipUntil;
        kerbUntil = drive.kerbUntil;
        meterCommand = output.armed() ? output.command() : -10001;
        report(event);
        if (wasRecovering!=drive.recovering) {
            meterRecovering = drive.recovering;
            if (!drive.recovering && event==force::Event::none)
                logFile << "Feedback recovered tick " << snapshot.latest.tick
                        << " driving_ms " << snapshot.drivingMs << std::endl;
        }
    }
};

std::wstring deviceId(const GUID& guid, DWORD product, DWORD buttons) {
    wchar_t key[45]{};
    const auto* bytes = reinterpret_cast<const unsigned char*>(&guid);
    constexpr wchar_t digits[] = L"0123456789abcdef";
    for (unsigned i=0;i<sizeof(guid);++i) {
        key[2*i] = digits[bytes[i]>>4];
        key[2*i+1] = digits[bytes[i]&15];
    }
    std::swprintf(key+32,13,L"%08lx%04lx",product,buttons);
    return key;
}

struct Candidate {
    IDirectInput8W* input;
    const Profile& profile;
    const std::wstring& wanted;
    ComPtr<IDirectInputDevice8W> device;
    GUID id{};
    unsigned matches = 0;
};
BOOL CALLBACK findDevice(const DIDEVICEINSTANCEW* info, void* context) {
    auto& choice = *static_cast<Candidate*>(context);
    ComPtr<IDirectInputDevice8W> device;
    if (FAILED(choice.input->CreateDevice(info->guidInstance,&device,nullptr))) return DIENUM_CONTINUE;
    DIPROPDWORD product{{sizeof(product),sizeof(DIPROPHEADER),0,DIPH_DEVICE},0};
    DIDEVCAPS caps{sizeof(caps)};
    if (FAILED(device->GetProperty(DIPROP_VIDPID,&product.diph)) ||
        FAILED(device->GetCapabilities(&caps)) ||
        !choice.profile.matches(LOWORD(product.dwData), HIWORD(product.dwData), caps.dwButtons) ||
        (!choice.wanted.empty() && choice.wanted!=deviceId(info->guidInstance,product.dwData,caps.dwButtons)))
        return DIENUM_CONTINUE;
    choice.device = device;
    choice.id = info->guidInstance;
    ++choice.matches;
    return DIENUM_CONTINUE;
}

std::array<std::int32_t,8> rawAxes(const DIJOYSTATE2& raw) {
    return {raw.lX,raw.lY,raw.lZ,raw.lRx,raw.lRy,raw.lRz,raw.rglSlider[0],raw.rglSlider[1]};
}

struct WheelSource {
    ComPtr<IDirectInputDevice8W> device;
    Mapping mapping;
    bool buffered = false;
    AxisFrame sampleAxes;

    static unsigned inventory(IDirectInputDevice8W* dev,Mapping& mapping) {
        unsigned mask=0;
        for (unsigned i=0;i<8;++i) {
            const DWORD offset=DWORD(i*sizeof(LONG));
            DIDEVICEOBJECTINSTANCEW object{sizeof(object)};
            DIPROPRANGE range{{sizeof(range),sizeof(DIPROPHEADER),offset,DIPH_BYOFFSET},0,0};
            if (FAILED(dev->GetObjectInfo(&object,offset,DIPH_BYOFFSET)) ||
                FAILED(dev->GetProperty(DIPROP_RANGE,&range.diph)) || range.lMax<=range.lMin) continue;
            mapping.axes[i]={range.lMin,range.lMax};
            mask|=1u<<i;
        }
        return mask;
    }

    bool setup(HWND owner, const Profile& profile, std::ostream* log = nullptr) {
        mapping.profile = profile;
        if (FAILED(device->SetDataFormat(&c_dfDIJoystick2)) ||
            FAILED(device->SetCooperativeLevel(owner, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE))) return false;
        sampleAxes.present=inventory(device.Get(),mapping);
        for (unsigned i=0;i<8;++i) if (sampleAxes.has(i)) {
            sampleAxes.range[i]=mapping.axes[i];
            if (log) *log << "axis " << i << " range " << mapping.axes[i].low
                          << ".." << mapping.axes[i].high << '\n';
        }
        DIPROPDWORD buffer{{sizeof(buffer),sizeof(DIPROPHEADER),0,DIPH_DEVICE},512};
        buffered = SUCCEEDED(device->SetProperty(DIPROP_BUFFERSIZE,&buffer.diph));
        if (log) *log << "buffered " << buffered << std::endl;
        return true;
    }
};

// Non-exclusive reader for launcher previews and auxiliary game inputs.
// Keep ordered USB rim events until the base consumes the latest axes.
struct ButtonEvents {
    DIDEVICEOBJECTDATA data[512];
    DWORD count=0;
};
class LiveMonitor final : public Monitor {
    HWND owner;
    Device selected;
    std::atomic<bool> closing{false};
    std::mutex mutex;
    MonitorFrame latest;
    const bool inGame, collectButtons;
    ButtonEvents pending;
    unsigned reads=0;
    std::thread thread;

    void publish(const MonitorFrame& frame) {
        std::lock_guard<std::mutex> guard(mutex);
        latest = frame;
    }

    void watch(IDirectInput8W* input) {
        Candidate choice{input,selected.mapping,selected.id};
        if (FAILED(input->EnumDevices(DI8DEVCLASS_GAMECTRL,findDevice,&choice,DIEDFL_ATTACHEDONLY)) ||
            choice.matches!=1 || closing) return;
        WheelSource source;
        source.device = choice.device;
        DIDEVCAPS caps{sizeof(caps)};
        auto* dev = source.device.Get();
        if (!source.setup(owner,selected.mapping) || FAILED(dev->GetCapabilities(&caps)) ||
            closing || FAILED(dev->Acquire())) return;
        MonitorFrame frame;
        bool hatHeld[4]{};
        while (!closing && GetForegroundWindow()==owner && SUCCEEDED(dev->Poll())) {
            unsigned lastPress = 0;
            DIDEVICEOBJECTDATA events[512];
            DWORD count=0;
            if (source.buffered) {
                count=512;
                const HRESULT result=dev->GetDeviceData(sizeof(events[0]),events,&count,0);
                if (FAILED(result) || (collectButtons && result==DI_BUFFEROVERFLOW)) break;
                for (DWORD i=0;i<count;++i) {
                    const auto& e = events[i];
                    if (e.dwOfs>=DIJOFS_BUTTON(0) && e.dwOfs<DIJOFS_BUTTON(128) && (e.dwData&0x80))
                        MonitorFrame::record(lastPress,e.dwOfs-DIJOFS_BUTTON(0)+1);
                    if (e.dwOfs>=DIJOFS_POV(0) && e.dwOfs<=DIJOFS_POV(3)) {
                        const auto index=unsigned((e.dwOfs-DIJOFS_POV(0))/sizeof(DWORD));
                        if (!hatHeld[index]) MonitorFrame::record(lastPress,MonitorFrame::cardinal(index,e.dwData));
                        hatHeld[index]=e.dwData<36000;
                    }
                }
            }
            DIJOYSTATE2 raw{};
            if (FAILED(dev->GetDeviceState(sizeof(raw),&raw))) break;
            const std::uint32_t hats[]{raw.rgdwPOV[0],raw.rgdwPOV[1],raw.rgdwPOV[2],raw.rgdwPOV[3]};
            frame.sample(source.mapping,rawAxes(raw).data(),raw.rgbButtons,caps.dwButtons,hats,caps.dwPOVs,lastPress);
            for (unsigned i=0;i<frame.hatCount;++i) hatHeld[i]=frame.hats[i]!=0;
            frame.axes=source.sampleAxes;
            frame.axes.raw=rawAxes(raw);
            frame.axes.time=milliseconds();
            {
                std::lock_guard<std::mutex> guard(mutex);
                if (collectButtons) for (DWORD i=0;i<count;++i) {
                    const auto offset=events[i].dwOfs;
                    if (offset<DIJOFS_POV(0) || offset>=DIJOFS_BUTTON(128)) continue;
                    if (pending.count==512) { latest.status=MonitorFrame::Status::unavailable; return; }
                    pending.data[pending.count++]=events[i];
                }
                latest=frame;
                ++reads;
            }
            Sleep(inGame ? 2 : 8);
        }
        // Stop publishing the previous sample before a potentially slow driver release.
        publish({MonitorFrame::Status::unavailable});
        dev->Unacquire();
    }

    void run() {
        ComPtr<IDirectInput8W> input;
        if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr),DIRECTINPUT_VERSION,IID_IDirectInput8W,
                reinterpret_cast<void**>(input.GetAddressOf()),nullptr))) {
            publish({MonitorFrame::Status::unavailable});
            return;
        }
        while (!closing && GetForegroundWindow()==owner) {
            watch(input.Get());
            publish({MonitorFrame::Status::unavailable});
            if (inGame) break;
            for (int i=0;i<25 && !closing;++i) Sleep(10);
        }
    }

public:
    LiveMonitor(HWND hwnd, const Device& device,bool game=false,bool buttons=false)
        : owner(hwnd), selected(device), inGame(game), collectButtons(buttons), thread([this] {
        try { run(); } catch (...) { publish({MonitorFrame::Status::unavailable}); }
    }) {}
    ~LiveMonitor() override {
        closing = true;
        joinReader(thread);
    }
    bool take(MonitorFrame& frame,ButtonEvents* events,unsigned& total) {
        std::lock_guard<std::mutex> guard(mutex);
        frame=latest;
        total=reads;
        if (events) {
            events->count=pending.count;
            std::copy_n(pending.data,pending.count,events->data);
            pending.count=0;
        }
        return frame.status==MonitorFrame::Status::live;
    }
    MonitorFrame read() override {
        std::lock_guard<std::mutex> guard(mutex);
        if (latest.status==MonitorFrame::Status::live && !latest.axes.fresh(milliseconds()))
            return {MonitorFrame::Status::unavailable};
        return latest;
    }
};

struct Reader : WheelSource {
    RimInput& rim=session.rim;
    std::array<std::unique_ptr<LiveMonitor>,4> aux;
    std::array<AxisFrame,4> frames{};
    unsigned samples[4]{},maxAge[4]{};
    bool openInputs() {
        for (unsigned i=0;i<3;++i) {
            if (plan.from[i]==0 && !sampleAxes.has(plan.axes[i].axis)) return false;
            logFile << "Input " << i << " device " << plan.from[i] << " axis " << plan.axes[i].axis
                    << " inverted " << plan.axes[i].invert << '\n';
        }
        logFile << "Rim device " << plan.buttons << " combined pedals " << plan.split << '\n';
        for (unsigned i=1;i<plan.count;++i) {
            logFile << "Auxiliary " << i << " id ";
            for (auto ch : plan.devices[i]->id) logFile << char(ch);
            logFile << '\n';
            try { aux[i]=std::make_unique<LiveMonitor>(window,*plan.devices[i],true,plan.buttons==i); }
            catch (...) { return false; }
        }
        return true;
    }
    void report() const {
        Delivery sent;
        {
            std::lock_guard<std::mutex> guard(lock);
            sent=delivery;
        }
        logFile << "Game input polls " << sent.accepted << " waiting for neutral " << sent.waiting;
        if (sent.accepted)
            logFile << " steering " << sent.left << ".." << sent.right
                    << " max gas " << sent.throttle << " max brake " << sent.brake
                    << " button polls " << sent.buttons;
        logFile << '\n';
        for (unsigned i=0;i<plan.count;++i)
            logFile << "Input device " << i << " samples " << samples[i] << " maximum age ms " << maxAge[i] << '\n';
    }
    void button(unsigned index, bool down) {
        if (rim.change(index+1,down,buttonsForRim,feed)) ++pulls;
    }
    void hat(unsigned index, unsigned angle) {
        if (rim.hat(index,angle,buttonsForRim,feed)) ++pulls;
    }
    bool sample(unsigned generation) {
        if (FAILED(device->Poll())) return false;
        ButtonEvents queue;
        auto& events=queue.data;
        auto& count=queue.count;
        count=512;
        bool sync = !buffered && !plan.buttons;
        if (buffered) {
            const auto result = device->GetDeviceData(sizeof(events[0]),events,&count,0);
            if (FAILED(result)) return false;
            if (result == DI_BUFFEROVERFLOW) { ++overflows; return false; }
        }
        DIJOYSTATE2 raw{};
        if (FAILED(device->GetDeviceState(sizeof(raw),&raw))) return false;
        frames[0]=sampleAxes;
        frames[0].raw=rawAxes(raw);
        frames[0].time=milliseconds();
        ++samples[0];
        MonitorFrame buttons;
        for (unsigned i=1;i<plan.count;++i) {
            MonitorFrame latest;
            if (!aux[i]->take(latest,plan.buttons==i ? &queue : nullptr,samples[i])) {
                if (latest.status==MonitorFrame::Status::waiting && !frames[i].time) return true;
                logFile << "Input device " << i << " unavailable\n";
                return false;
            }
            frames[i]=latest.axes;
            if (plan.buttons==i) buttons=latest;
        }
        const auto now = milliseconds();
        MappedAxes merged;
        if (!plan.sample(frames,now,merged)) {
            logFile << "Required input missing or stale\n";
            return false;
        }
        for (unsigned i=0;i<plan.count;++i) maxAge[i]=std::max(maxAge[i],unsigned(now-frames[i].time));
        std::lock_guard<std::mutex> guard(lock);
        if (suspended || generation != epoch || GetForegroundWindow() != window) return false;
        ++reads;
        sync |= !feed.ready;
        if (!sync) {
            for (DWORD i=0; i<count; ++i) {
                const auto& e = events[i];
                if (e.dwOfs >= DIJOFS_BUTTON(0) && e.dwOfs < DIJOFS_BUTTON(128))
                    button(e.dwOfs - DIJOFS_BUTTON(0), (e.dwData & 0x80)!=0);
                else if (e.dwOfs>=DIJOFS_POV(0) && e.dwOfs<=DIJOFS_POV(3))
                    hat((e.dwOfs-DIJOFS_POV(0))/sizeof(DWORD),e.dwData);
            }
        }
        if (plan.buttons) {
            for (unsigned i=0;i<128;++i) button(i,buttons.held[i]);
            for (unsigned i=0;i<buttons.hatCount;++i)
                hat(i,buttons.hats[i] ? (buttons.hats[i]-1)*4500 : 0xffffffff);
        } else {
            if (sync)
                for (unsigned i=0;i<128;++i) button(i,(raw.rgbButtons[i]&0x80)!=0);
            for (unsigned i=0;i<currentDevice.hats;++i) hat(i,raw.rgdwPOV[i]);
        }
        if (session.submit(merged.state,merged.oldest,milliseconds(),buttonsForRim,calibration)) {
            logFile << "Settings resumed throttle " << feed.last.throttle << " brake " << feed.last.brake
                    << " feedback " << feedbackOn << " gain " << tuning.gain
                    << " locked " << link.locked << std::endl;
        }
        status = feed.ready ? Status::ready : Status::waiting;
        return true;
    }
};

// Keep discovery, device I/O and reconnect delays off the game thread.
void capture() {
    ComPtr<IDirectInput8W> input;
    if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr),DIRECTINPUT_VERSION,IID_IDirectInput8W,
            reinterpret_cast<void**>(input.GetAddressOf()),nullptr))) {
        invalidate(Status::failed);
        return;
    }
    GUID selected{};
    bool selectedOnce = false;
    // The worker outlives individual readers. Alt+Tab and Settings must
    // stop the current effect without clearing the rolling recovery limit.
    force::Drive drive;
    // Use a local waitable timer to avoid changing system timer resolution.
    HANDLE timer = CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    while (running) {
        if (suspended || GetForegroundWindow() != window) { Sleep(10); continue; }
        const auto generation = epoch.load();
        Candidate choice{input.Get(),config,currentDevice.id};
        const auto result = input->EnumDevices(DI8DEVCLASS_GAMECTRL,findDevice,&choice,DIEDFL_ATTACHEDONLY);
        if (suspended || epoch!=generation) continue;
        if (FAILED(result) || choice.matches != 1 || (selectedOnce && !IsEqualGUID(selected,choice.id))) {
            readerFailed(generation,choice.matches > 1 ? Status::ambiguous : Status::unavailable);
        } else {
            Reader reader;
            reader.device = choice.device;
            Motor motor{{reader.device.Get(),window,config.steeringAxis,logFile},{},generation,drive};
            const bool setup = reader.setup(window,config,&logFile) && reader.openInputs();
            if (setup && dd1Trial) {
                for (unsigned i=0;i<3;++i) {
                    if (plan.from[i]) continue;
                    const auto& range = reader.mapping.axes[plan.axes[i].axis];
                    if (range.low!=0 || range.high!=65535) {
                        stopFeedback(true);
                        forceNotice = "Feedback unavailable - unexpected DD1 axis range";
                    }
                }
            }
            if (setup && inspectForce && !motor.driver.inspect() && hasForceBackend()) {
                stopFeedback(true);
                forceNotice = "Force feedback unavailable - check wheel-input.txt";
            }
            if (!setup) readerFailed(generation,Status::failed);
            else if (FAILED(reader.device->Acquire())) readerFailed(generation,Status::unavailable);
            else {
                ++acquisitions;
                // One snapshot per acquisition, including a return from F10.
                // Keep formatting and file I/O outside the sampling loop.
                Calibration applied;
                RimButtons layout;
                std::wstring name;
                {
                    std::lock_guard<std::mutex> guard(lock);
                    applied = calibration;
                    layout = buttonsForRim;
                    name = rimName;
                }
                logFile << "Rim profile ";
                if (name.empty()) logFile << "(original)";
                else for (auto ch : name) logFile << static_cast<char>(ch); // validated ASCII
                for (int i=0;i<RimButtons::count;++i)
                    logFile << ' ' << RimButtons::labels[i] << '=' << layout.codes[2*i] << '/' << layout.codes[2*i+1];
                logFile << '\n';
                const char* names[]{"Steering","Throttle","Brake"};
                for (int i=0;i<3;++i) {
                    const auto& a = applied.axes[i];
                    logFile << names[i] << " calibration " << a.low << ".." << a.high;
                    if (!i) logFile << " centre " << a.centre;
                    logFile << " inner " << a.inner << " outer " << a.outer
                            << " reverse profile " << a.reverse << '\n';
                }
                selected = choice.id;
                selectedOnce = true;
                {
                    std::lock_guard<std::mutex> guard(lock);
                    delivery={};
                    if (generation==epoch && !suspended) {
                        session.acquired();
                        status=Status::waiting;
                    }
                }
                while (running && !suspended && epoch == generation && GetForegroundWindow() == window) {
                    if (!reader.sample(generation)) {
                        readerFailed(generation,Status::unavailable,&motor.output);
                        break;
                    }
                    if (hasForceBackend()) motor.poll();
                    if (motor.retire) break;
                    LARGE_INTEGER due{};
                    due.QuadPart = -20000;
                    if (timer && SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))
                        WaitForSingleObject(timer,10);
                    else Sleep(2);
                }
                if (driving) motor.poll(true);
                if (hasForceBackend()) logFile << "Releasing wheel input" << std::endl;
                const bool released = motor.driver.releaseReader();
                if (hasForceBackend()) {
                    logFile << "Wheel input released " << released << std::endl;
                    if (!released) stopFeedback(true);
                }
                reader.report();
                logFile << "Rim presses";
                for (int i=0;i<RimButtons::count;++i)
                    logFile << ' ' << RimButtons::labels[i] << '=' << reader.rim.presses[2*i]
                            << '/' << reader.rim.presses[2*i+1];
                logFile << std::endl;
                // Focus loss can end the loop without a failed read.
                std::lock_guard<std::mutex> guard(lock);
                if (!suspended && status!=Status::unavailable && session.interruptReader(generation))
                    status=Status::waiting;
            }
        }
        for (int i=0; i<20 && running && !suspended && generation==epoch; ++i) Sleep(25);
    }
    if (timer) CloseHandle(timer);
}
struct Hardware {
    Mode mode = Mode::off;
    Profile mapping;
    std::wstring backend, gain, direction, limit;
};

Hardware readHardware(const std::filesystem::path& ini) {
    Hardware result;
    if (!std::filesystem::exists(ini)) return result;
    auto& config = result.mapping;
    auto& mode = result.mode;
    auto option = [&](const wchar_t* key, const wchar_t* fallback) {
        wchar_t value[64]{};
        GetPrivateProfileStringW(L"Wheel",key,fallback,value,64,ini.c_str());
        return std::wstring(value);
    };
    const auto value = option(L"Mode",L"Off");
    if (!_wcsicmp(value.c_str(),L"Off")) return result;
    if (!_wcsicmp(value.c_str(),L"Precision")) mode = Mode::precision;
    else if (!_wcsicmp(value.c_str(),L"Original")) mode = Mode::original;
    else throw std::runtime_error("wheel.ini: choose Precision, Original or Off");
    auto number = [&](const wchar_t* key, unsigned fallback, unsigned maximum) {
        const auto n = GetPrivateProfileIntW(L"Wheel",key,int(fallback),ini.c_str());
        if (n > maximum) throw std::runtime_error("wheel.ini: value out of range");
        return n;
    };
    auto axis = [&](const wchar_t* key, const wchar_t* fallback) {
        const auto name = option(key,fallback);
        constexpr const wchar_t* names[]{L"X",L"Y",L"Z",L"Rx",L"Ry",L"Rz",L"S0",L"S1"};
        for (unsigned i=0;i<8;++i) if (!_wcsicmp(name.c_str(),names[i])) return i;
        throw std::runtime_error("wheel.ini: unknown axis");
    };
    config.vendor = number(L"Vendor",0x0eb7,65535);
    config.product = number(L"Product",6,65535);
    config.buttons = number(L"DeviceButtons",108,128);
    config.steeringAxis = axis(L"Steering",L"X");
    config.throttleAxis = axis(L"Throttle",L"Y");
    config.brakeAxis = axis(L"Brake",L"Rz");
    config.invertSteering = number(L"InvertSteering",0,1)!=0;
    config.invertThrottle = number(L"InvertThrottle",1,1)!=0;
    config.invertBrake = number(L"InvertBrake",1,1)!=0;
    config.down = number(L"ShiftDown",6,128);
    config.up = number(L"ShiftUp",5,128);
    config.confirm = number(L"Confirm",0,128);
    config.back = number(L"Back",0,128);
    config.start = number(L"Start",0,128);
    if (config.steeringAxis == config.throttleAxis || config.steeringAxis == config.brakeAxis ||
        config.throttleAxis == config.brakeAxis)
        throw std::runtime_error("wheel.ini: assign three separate axes");
    bool used[129]{};
    for (auto button : {config.down,config.up,config.confirm,config.back,config.start}) {
        if (!button) continue;
        if (used[button] || (config.buttons && button>config.buttons))
            throw std::runtime_error("wheel.ini: invalid or duplicate button");
        used[button] = true;
    }
    result.backend = option(L"ForceFeedback",L"");
    result.gain = option(L"ForceGain",L"0");
    result.direction = option(L"ForceDirection",L"");
    result.limit = option(L"ForceLimit",L"2");
    return result;
}

struct Scan {
    IDirectInput8W* input;
    const Hardware& hardware;
    Devices devices;
};

BOOL CALLBACK scanDevice(const DIDEVICEINSTANCEW* info, void* context) {
    auto& scan = *static_cast<Scan*>(context);
    const auto& hw = scan.hardware;
    ComPtr<IDirectInputDevice8W> input;
    DIPROPDWORD product{{sizeof(product),sizeof(DIPROPHEADER),0,DIPH_DEVICE},0};
    DIDEVCAPS caps{sizeof(caps)};
    if (FAILED(scan.input->CreateDevice(info->guidInstance,&input,nullptr)) ||
        FAILED(input->GetProperty(DIPROP_VIDPID,&product.diph)) ||
        FAILED(input->GetCapabilities(&caps))) return DIENUM_CONTINUE;
    const auto vid = LOWORD(product.dwData), pid = HIWORD(product.dwData);
    Device d;
    const bool base=d.identify(vid,pid,caps.dwButtons,GET_DIDEVICE_TYPE(info->dwDevType)==DI8DEVTYPE_DRIVING,
                               hw.mode,hw.mapping);
    if (!base) {
        d.mapping.vendor=vid;
        d.mapping.product=pid;
        d.mapping.buttons=caps.dwButtons;
    }
    d.hats = std::min(4u,unsigned(caps.dwPOVs));
    d.id = deviceId(info->guidInstance,product.dwData,caps.dwButtons);
    d.name = info->tszProductName;
    if (d.name.empty()) d.name = L"DirectInput wheel";
    const auto& p = d.mapping;
    d.manualForce = d.legacy && hw.backend==L"DirectInput" && hw.gain!=L"0";
    if (SUCCEEDED(input->SetDataFormat(&c_dfDIJoystick2))) {
        Mapping probe;
        d.axes=WheelSource::inventory(input.Get(),probe);
        const bool companion=!d.legacy && vid==0x0eb7 && pid==6 && caps.dwButtons==63;
        d.usable=!companion && (d.axes || d.hats || caps.dwButtons);
        if (d.usable) scan.devices.inputs.push_back(d);
        if (!base) return DIENUM_CONTINUE;
        d.usable=d.axes!=0 && !companion;
        if (d.usable && d.has(p.steeringAxis) && (d.manualForce || (d.dd1() && (!d.legacy || hw.backend.empty())))) {
            // Inspect only. No acquisition, exclusive mode or test effect.
            std::ostringstream details;
            force::DirectForce<> driver(input.Get(),nullptr,p.steeringAxis,details);
            d.force = driver.inspect();
        }
    }
    if (base) scan.devices.list.push_back(std::move(d));
    return DIENUM_CONTINUE;
}

Devices scanHardware(const Hardware& hw) {
    ComPtr<IDirectInput8W> input;
    if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr),DIRECTINPUT_VERSION,IID_IDirectInput8W,
            reinterpret_cast<void**>(input.GetAddressOf()),nullptr))) return {{},true};
    Scan scan{input.Get(),hw};
    if (FAILED(input->EnumDevices(DI8DEVCLASS_GAMECTRL,scanDevice,&scan,DIEDFL_ATTACHEDONLY)))
        return {{},true};
    scan.devices.filterCompanions();
    auto& list = scan.devices.list;
    std::sort(list.begin(),list.end(),[](const Device& a,const Device& b){return a.id<b.id;});
    return std::move(scan.devices);
}
} // namespace

std::unique_ptr<Monitor> monitor(void* dialog, const Device& device) {
    if (!dialog || !device.usable || !validDeviceId(device.id)) return {};
    return std::make_unique<LiveMonitor>(static_cast<HWND>(dialog),device);
}

Devices discover(const std::filesystem::path& ini) {
    return scanHardware(readHardware(ini));
}

const Device& activeDevice() { return currentDevice; }
const Devices& activeInputs() { return connected; }

void configure(const std::filesystem::path& ini, const Preferences& preferences, const Selection& selection) {
    // The recording launcher always wins, even on a configured rig.
    // nowide reuses its environment buffer. Own each option before the
    // next lookup so a driving request can never be read as a pulse.
    auto option = [](const char* name) {
        const char* value = nowide::getenv(name);
        return std::string(value ? value : "");
    };
    const bool recording = option("F355_VIRTUAL_FORCE")=="1";
    const auto test = option("F355_DD1_MINIMUM");
    // Keep a saved device and its feedback switch authoritative even
    // when launched through a legacy DD1 driving shortcut.
    const auto trial = selection.id.empty() ? option("F355_DD1_DRIVE") : std::string{};
    if (!recording && !test.empty() && test!="0")
        throw std::runtime_error("Use the standalone wheel tester for stationary pulses");
    const bool diagnostic = recording || (!trial.empty() && trial!="0");
    if (!diagnostic && !selection.id.empty() && !selection.enabled) return;
    const auto hw = readHardware(ini);
    bool useDD1 = false, useManual = false;
    if (diagnostic) {
        if (hw.mode==Mode::off) return;
        mode = hw.mode;
        config = hw.mapping;
        currentDevice.name = L"Wheel test profile";
        currentDevice.mapping = config;
        currentDevice.hats = 1;
        currentDevice.axes = 255;
        if (!plan.resolve(currentDevice,connected,{})) return;
        currentDevice.mode = mode;
        currentDevice.usable = currentDevice.legacy = true;
        useManual = true;
    } else {
        if (selection.id.empty() && hw.mode==Mode::off) return;
        // Resolve again at boot, including --play and Skip Launcher. The
        // input worker must keep this exact instance across reconnects.
        const auto devices = scanHardware(hw);
        const auto* device = devices.selected(selection);
        if (!device) return;
        mode = device->mode;
        config = device->mapping;
        currentDevice = *device;
        connected.inputs=devices.inputs;
        if (!plan.resolve(currentDevice,connected,preferences.sources)) {
            mode=Mode::off;
            return;
        }
        if (!preferences.sources.originalSteering(config)) currentDevice.force=false;
        if (currentDevice.supportsFeedback()) {
            useManual = device->manualForce;
            useDD1 = !useManual && device->dd1();
        }
    }
    const auto backend = useManual ? hw.backend : L"Off";
    tuning = force::drivingSettings(mode==Mode::precision,recording,false,dd1Mapping(config),
        useDD1 ? "1" : trial,backend,hw.gain,hw.direction,hw.limit);
    hardwareReverse = tuning.reverse;
    driving = tuning.gain!=0;
    if (diagnostic) currentDevice.force = currentDevice.manualForce = driving;
    dd1Trial = driving && (useDD1 || trial=="1");
    inspectForce = driving || backend == L"DirectInput" || recording;
    applyPreferences(preferences,diagnostic || currentDevice.feedbackEnabled(selection));
    live = true;
}

void readPreferences(Preferences& preferences, Selection& selection) {
    std::lock_guard<std::mutex> guard(lock);
    preferences.overlay = showMeter;
    preferences.calibration = calibration;
    if (driving) {
        if (selection.id.empty() && validDeviceId(currentDevice.id))
            selection = {currentDevice.id,true,feedbackOn};
        selection.feedback = feedbackOn;
        preferences.gain = tuning.gain;
        preferences.mix = tuning.mix;
    }
}

void applyPreferences(const Preferences& preferences, bool enable) {
    std::lock_guard<std::mutex> guard(lock);
    showMeter = preferences.overlay;
    calibration = preferences.calibration;
    auto defaults=RimButtons::defaults(config,currentDevice.hats);
    if (plan.buttons) defaults={};
    buttonsForRim = preferences.rims.buttons(defaults);
    rimName = preferences.rims.list.empty() ? L"" : preferences.rims.name();
    if (!driving) return;
    // Transform force back to the physical axis when the player reverses steering.
    tuning.reverse = calibration.axes[0].inverted(hardwareReverse);
    tuning.gain = preferences.gain;
    tuning.mix = preferences.mix;
    feedbackOn = enable;
    if (!enable || !tuning.gain) link.cancel();
}

void setDriving(bool player,bool onTrack) {
    std::lock_guard<std::mutex> guard(lock);
    session.scene(player && !suspended,milliseconds(),onTrack);
}

// Same gate for F5 and rendering. A menu keypress cannot change a
// hidden preference, including during a stalled transition.
bool overlayAvailable(std::uint64_t now) {
    return session.inRace(now) && session.fresh(now) && !suspended && running &&
           firstLive && GetForegroundWindow()==window;
}

void toggleOverlay() {
    std::lock_guard<std::mutex> guard(lock);
    if (overlayAvailable(milliseconds())) showMeter = !showMeter;
}

void start(void* hwnd, const std::filesystem::path& run) {
    window = static_cast<HWND>(hwnd);
    if (!window) throw std::runtime_error("Missing wheel input window");
    logFile.open(run / "wheel-input.txt");
    logFile << "Wheel " << (mode == Mode::precision ? "precision" : "original")
            << " VID/PID " << config.vendor << "/" << config.product
            << " buttons " << config.buttons << std::endl;
    if (inspectForce) logFile << "FFB " << (feedbackOn ? "automatic" : "off")
                              << " signed gain " << tuning.signedGain() << " percent\n";
    if (driving) {
        driveTrace.prepare();
        commandFile.open(run / "force-commands.csv");
        driveTrace.header(commandFile);
        if (!commandFile || !logFile) throw std::runtime_error("Cannot open force feedback logs");
        commandLogOk = true;
        recorder = std::thread([] {
            while (!recordingDone) {
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                driveTrace.flush(commandFile);
                if (!commandFile) {
                    commandLogOk = false;
                    stopFeedback(true);
                    forceNotice = "Force log failed - output locked off";
                    return;
                }
            }
            driveTrace.flush(commandFile);
        });
        logFile << "Driving limit " << tuning.ceiling << " DD1 playback check " << dd1Trial << '\n';
    }
    running = true;
    status = Status::searching;
    worker = std::thread([] { try { capture(); } catch (...) { invalidate(Status::failed); } });
}

void beginShutdown() {
    running = false;
    stopFeedback();
}

void stop() {
    beginShutdown();
    joinReader(worker);
    if (driving) {
        recordingDone = true;
        if (recorder.joinable()) recorder.join();
        commandFile.close();
        logFile << "Driving rows " << driveTrace.count.load()
                << " dropped " << driveTrace.dropped << " saved " << bool(commandFile)
                << " final gain " << tuning.signedGain() << " limit " << tuning.ceiling << '\n';
    }
    logFile << "acquisitions " << acquisitions << " steering " << minimum << ".." << maximum
            << " max gas " << maxGas << " max brake " << maxBrake << " overlap polls " << overlaps << "\n";
    logFile << "reads " << reads << " pulls " << pulls << " overflows " << overflows
            << " stale " << stale << " game polls " << polls << "\nsample age ms/count";
    for (unsigned i=0; i<=Feed::staleMs; ++i) if (age[i]) logFile << " " << i << "/" << age[i];
    logFile << "\n";
    logFile.close();
}

bool hasForceBackend() { return live && driving; }

void publishForce(force::Signal signal, const std::optional<force::Mix>& mix) {
    std::lock_guard<std::mutex> guard(lock);
    if (mix) sampledMix = *mix;
    const auto now = milliseconds();
    session.publish(signal,now,running && driving && feedbackOn && tuning.valid() && tuning.gain>0 &&
                    !suspended && firstLive && GetForegroundWindow()==window);
}

void stopFeedback(bool fault) {
    if (!hasForceBackend()) return;
    std::lock_guard<std::mutex> guard(lock);
    if (fault && !link.locked) forceNotice = "Force feedback unavailable - restart required";
    link.cancel(fault);
}

void suspendFeedback(bool settings) {
    if (!live) return;
    std::lock_guard<std::mutex> guard(lock);
    if (suspended && settings) return;
    session.suspend(settings && running && firstLive && GetForegroundWindow()==window,milliseconds());
    suspended = true;
}

void interruptSettings() {
    std::lock_guard<std::mutex> guard(lock);
    if (suspended) session.cancelReturn();
}

void resumeFeedback() {
    {
        std::lock_guard<std::mutex> guard(lock);
        status = Status::waiting;
        session.resume(milliseconds());
        suspended = false;
    }
    // A reader can require a synchronous message from the window owner.
    // Never hold the input lock while servicing the Windows message queue.
    while (running && GetForegroundWindow()==window) {
        {
            std::lock_guard<std::mutex> guard(lock);
            if (!session.pending(milliseconds())) break;
        }
        MSG msg;
        PeekMessageW(&msg,nullptr,0,0,PM_NOREMOVE | PM_QS_SENDMESSAGE);
        Sleep(1);
    }
}

void reset() {
    // SDL can deliver the dialog's old focus-loss event after the game
    // is already foreground again. Do not invalidate the new reader.
    std::lock_guard<std::mutex> guard(lock);
    if (suspended || GetForegroundWindow()==window) return;
    session.suspend(false,milliseconds());
    status=Status::waiting;
}

// Read-only availability check for the optional force trace. Do not consume
// a second sample or advance the paddle queue.
bool inputReady(std::optional<force::Mix>& mix) {
    std::lock_guard<std::mutex> guard(lock);
    if (driving && (!feedbackOn || suspended || link.locked || !tuning.gain)) return false;
    if (driving) mix = tuning.mix;
    return running && firstLive && session.fresh(milliseconds()) && GetForegroundWindow()==window;
}

const char* notice(int& durationMs) {
    durationMs = 4000;
    {
        std::lock_guard<std::mutex> guard(lock);
        const auto now = milliseconds();
        const int command = meterCommand;
        const bool ready = overlayAvailable(now);
        const bool selected = driving && feedbackOn && tuning.gain>0;
        const auto feedback = presentation::ForceMeter::status(selected,link.locked,meterRecovering);
        const bool active = selected && !link.locked && link.requested && command>=-force::Output::maxPeak;
        // Undo device polarity for the display only. Positive always
        // points right on the shared steering and feedback scale.
        const int force = tuning.reverse ? -command : command;
        presentation::forceMeter = {showMeter && ready,
            active,active && now<clipUntil,active && now<kerbUntil,active ? force : 0,tuning.ceiling/100,
            {tuning.gain,tuning.mix.road,tuning.mix.kerb,tuning.mix.impact,tuning.mix.damping},
            feedback,ready ? feed.last.brake : 0u,ready ? feed.last.throttle : 0u,
            ready ? feed.last.steering : 0};
    }
    if (auto message = forceNotice.exchange(nullptr)) return message;
    const auto current = status.load();
    if (current == shown) return nullptr;
    shown = current;
    switch (current) {
    case Status::ambiguous: return "Multiple matching wheels - check wheel.ini";
    case Status::failed: return "Check wheel axes and DirectInput driver";
    default: return nullptr;
    }
}

input::State read() {
    std::lock_guard<std::mutex> guard(lock);
    const auto now = milliseconds();
    if (suspended) return {};
    if (GetForegroundWindow() != window) { session.interrupt(); return {}; }
    // Discard taps collected during the scripted intro or a stalled game.
    static std::uint64_t previous = 0;
    if (!previous || now - previous > 250) {
        feed.discardButtons();
    }
    if (!previous) firstLive = true;
    previous = now;
    if (!session.fresh(now)) {
        if (feed.ready) ++stale;
        if (status==Status::waiting) ++delivery.waiting;
        return feed.consume(now);
    }
    const auto result=feed.consume(now);
    ++polls;
    ++age[now-feed.time];
    ++delivery.accepted;
    if (result.buttons) ++delivery.buttons;
    delivery.left=std::min(delivery.left,result.steering);
    delivery.right=std::max(delivery.right,result.steering);
    delivery.throttle=std::max(delivery.throttle,result.throttle);
    delivery.brake=std::max(delivery.brake,result.brake);
    minimum=std::min(minimum,result.steering);
    maximum=std::max(maximum,result.steering);
    maxGas=std::max(maxGas,result.throttle);
    maxBrake=std::max(maxBrake,result.brake);
    if (result.throttle>655 && result.brake>655) ++overlaps;
    return result;
}
} // namespace f355::wheel
