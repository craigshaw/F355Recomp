// SPDX-License-Identifier: GPL-2.0-or-later
#include "wheel_windows.h"
#include "wheel.h"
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
HWND window;
std::thread worker;
std::mutex lock;
Feed feed;
Calibration calibration;
RimButtons buttonsForRim;
std::wstring rimName;
bool hardwareReverse = false;
std::atomic<bool> running{false};
std::atomic<unsigned> epoch{0};
enum class Status { none, searching, unavailable, ambiguous, waiting, ready, failed };
std::atomic<Status> status{Status::none};
Status shown = Status::none;
std::ofstream logFile;
unsigned reads, pulls, overflows, stale, polls, acquisitions;
int minimum = 32767, maximum = -32768;
unsigned maxGas, maxBrake, overlaps;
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
std::atomic<bool> suspended{false}, resumePending{false};
std::atomic<std::uint64_t> lastDrivingFrame{0};
std::atomic<int> meterCommand{-10001}; // outside the DirectInput range while inactive
std::atomic<std::uint64_t> clipUntil{0}, kerbUntil{0};
bool inspectForce = false;
force::Link link;
force::Mix sampledMix;
std::atomic<const char*> forceNotice{nullptr};

std::uint64_t milliseconds() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::uint64_t age[Feed::staleMs+1]{};

void invalidate(Status next) {
    std::lock_guard<std::mutex> guard(lock);
    feed.clear();
    link.cancel();
    status = next;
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
    force::Drive drive;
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
                || suspended || !feedbackOn || !link.requested || link.generation != snapshot.generation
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
            retire = event == force::Event::fault && !cancelled;
            std::lock_guard<std::mutex> guard(lock);
            link.cancel(retire);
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
        logFile << std::endl;
    }
    void poll(bool leaving = false) {
        cancelled = false;
        bool centred;
        int x;
        {
            std::lock_guard<std::mutex> guard(lock);
            if (leaving || suspended || !feedbackOn || !feed.ready || !running
                || generation != epoch || GetForegroundWindow() != window)
                link.cancel();
            snapshot = link;
            settings = tuning;
            // Use the cue levels and log values from this exact model tick.
            settings.mix = sampledMix;
            centred = neutral();
            x = feed.last.steering;
        }
        const auto event = drive.service(output,*this,snapshot,milliseconds(),centred,x,settings,dd1Trial,driveTrace);
        clipUntil = drive.clipUntil;
        kerbUntil = drive.kerbUntil;
        meterCommand = output.armed() ? output.command() : -10001;
        report(event);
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

    bool setup(HWND owner, const Profile& profile, std::ostream* log = nullptr) {
        mapping.profile = profile;
        if (FAILED(device->SetDataFormat(&c_dfDIJoystick2)) ||
            FAILED(device->SetCooperativeLevel(owner, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE))) return false;
        for (auto index : {profile.steeringAxis, profile.throttleAxis, profile.brakeAxis}) {
            const DWORD offset = DWORD(index * sizeof(LONG));
            DIDEVICEOBJECTINSTANCEW object{sizeof(object)};
            DIPROPRANGE range{{sizeof(range),sizeof(DIPROPHEADER),offset,DIPH_BYOFFSET},0,0};
            if (FAILED(device->GetObjectInfo(&object,offset,DIPH_BYOFFSET)) ||
                FAILED(device->GetProperty(DIPROP_RANGE,&range.diph)) || range.lMax <= range.lMin)
                return false;
            mapping.axes[index] = {range.lMin,range.lMax};
            if (log) *log << "axis " << index << " usage " << object.wUsage << " range "
                    << range.lMin << ".." << range.lMax << '\n';
        }
        DIPROPDWORD buffer{{sizeof(buffer),sizeof(DIPROPHEADER),0,DIPH_DEVICE},512};
        buffered = SUCCEEDED(device->SetProperty(DIPROP_BUFFERSIZE,&buffer.diph));
        if (log) *log << "buffered " << buffered << std::endl;
        return true;
    }
};

// The foreground settings window owns this short-lived reader. It never
// opens a motor, changes calibration or feeds events to the game.
class LiveMonitor final : public Monitor {
    HWND owner;
    Device selected;
    std::atomic<bool> closing{false};
    std::mutex mutex;
    MonitorFrame latest;
    std::uint64_t updated = 0;
    std::thread thread;

    void publish(const MonitorFrame& frame) {
        std::lock_guard<std::mutex> guard(mutex);
        latest = frame;
        updated = milliseconds();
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
            if (source.buffered) {
                DIDEVICEOBJECTDATA events[128];
                DWORD count = 128;
                if (FAILED(dev->GetDeviceData(sizeof(events[0]),events,&count,0))) break;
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
            publish(frame);
            Sleep(8);
        }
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
            for (int i=0;i<25 && !closing;++i) Sleep(10);
        }
    }

public:
    LiveMonitor(HWND hwnd, const Device& device) : owner(hwnd), selected(device), thread([this] {
        try { run(); } catch (...) { publish({MonitorFrame::Status::unavailable}); }
    }) {}
    ~LiveMonitor() override {
        closing = true;
        joinReader(thread);
    }
    MonitorFrame read() override {
        std::lock_guard<std::mutex> guard(mutex);
        if (latest.status==MonitorFrame::Status::live && milliseconds()-updated>Feed::staleMs)
            return {MonitorFrame::Status::unavailable};
        return latest;
    }
};

struct Reader : WheelSource {
    RimInput rim;
    void button(unsigned index, bool down) {
        if (rim.change(index+1,down,buttonsForRim,feed)) ++pulls;
    }
    void hat(unsigned index, unsigned angle) {
        if (rim.hat(index,angle,buttonsForRim,feed)) ++pulls;
    }
    bool sample(unsigned generation) {
        if (FAILED(device->Poll())) return false;
        DIDEVICEOBJECTDATA events[512];
        DWORD count = 512;
        bool sync = !buffered;
        if (buffered) {
            const auto result = device->GetDeviceData(sizeof(events[0]),events,&count,0);
            if (FAILED(result)) return false;
            if (result == DI_BUFFEROVERFLOW) { ++overflows; return false; }
        }
        DIJOYSTATE2 raw{};
        if (FAILED(device->GetDeviceState(sizeof(raw),&raw))) return false;
        const auto values = rawAxes(raw);
        const auto now = milliseconds();
        std::lock_guard<std::mutex> guard(lock);
        if (suspended || generation != epoch || GetForegroundWindow() != window) return false;
        ++reads;
        rim.context(lastDrivingFrame.load()!=0,feed);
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
        if (sync)
            for (unsigned i=0;i<128;++i) button(i,(raw.rgbButtons[i]&0x80)!=0);
        for (unsigned i=0;i<currentDevice.hats;++i) hat(i,raw.rgdwPOV[i]);
        // The selected layout has already mapped the hats.
        const auto axes = mapping.sample(values.data(),rim.buttons(buttonsForRim,feed.ready),0xffffffff);
        if (resumePending) {
            rim.blocked=rim.held;
            if (!feed.resume(axes,now,calibration)) return true;
            resumePending = false;
            logFile << "Settings resumed throttle " << feed.last.throttle << " brake " << feed.last.brake
                    << " feedback " << feedbackOn << " gain " << tuning.gain
                    << " locked " << link.locked << std::endl;
        } else feed.update(axes,now,calibration);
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
    // Use a local waitable timer to avoid changing system timer resolution.
    HANDLE timer = CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    while (running) {
        if (suspended || GetForegroundWindow() != window) { Sleep(10); continue; }
        const auto generation = epoch.load();
        Candidate choice{input.Get(),config,currentDevice.id};
        const auto result = input->EnumDevices(DI8DEVCLASS_GAMECTRL,findDevice,&choice,DIEDFL_ATTACHEDONLY);
        if (suspended || epoch!=generation) continue;
        if (FAILED(result) || choice.matches != 1 || (selectedOnce && !IsEqualGUID(selected,choice.id))) {
            resumePending = false;
            invalidate(choice.matches > 1 ? Status::ambiguous : Status::unavailable);
        } else {
            Reader reader;
            reader.device = choice.device;
            Motor motor{{reader.device.Get(),window,config.steeringAxis,logFile},{},generation};
            const bool setup = reader.setup(window,config,&logFile);
            if (setup && dd1Trial) {
                for (auto i : {config.steeringAxis,config.throttleAxis,config.brakeAxis}) {
                    const auto& range = reader.mapping.axes[i];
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
            if (!setup) { resumePending = false; invalidate(Status::failed); }
            else if (FAILED(reader.device->Acquire())) invalidate(Status::unavailable);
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
                invalidate(Status::waiting);
                while (running && !suspended && epoch == generation && GetForegroundWindow() == window) {
                    if (!reader.sample(generation)) {
                        // A foreground transfer is expected for Settings.
                        // Latch genuine in-play loss only on the same reader.
                        if (running && !suspended && epoch==generation && GetForegroundWindow()==window) {
                            logFile << "Wheel read failed in foreground" << std::endl;
                            resumePending = false;
                            stopFeedback(true);
                        }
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
                logFile << "Rim presses";
                for (int i=0;i<RimButtons::count;++i)
                    logFile << ' ' << RimButtons::labels[i] << '=' << reader.rim.presses[2*i]
                            << '/' << reader.rim.presses[2*i+1];
                logFile << std::endl;
                // Releasing the device for F10 or a focus change is normal.
                // Discovery reports an actual missing device separately.
                invalidate(Status::waiting);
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
    if (!d.identify(vid,pid,caps.dwButtons,GET_DIDEVICE_TYPE(info->dwDevType)==DI8DEVTYPE_DRIVING,
                    hw.mode,hw.mapping)) return DIENUM_CONTINUE;
    d.hats = std::min(4u,unsigned(caps.dwPOVs));
    d.id = deviceId(info->guidInstance,product.dwData,caps.dwButtons);
    d.name = info->tszProductName;
    if (d.name.empty()) d.name = L"DirectInput wheel";
    const auto& p = d.mapping;
    d.manualForce = d.legacy && hw.backend==L"DirectInput" && hw.gain!=L"0";
    if (SUCCEEDED(input->SetDataFormat(&c_dfDIJoystick2))) {
        d.usable = true;
        for (auto axis : {p.steeringAxis,p.throttleAxis,p.brakeAxis}) {
            DIPROPRANGE range{{sizeof(range),sizeof(DIPROPHEADER),DWORD(axis*sizeof(LONG)),DIPH_BYOFFSET},0,0};
            if (FAILED(input->GetProperty(DIPROP_RANGE,&range.diph)) || range.lMax<=range.lMin)
                d.usable = false;
        }
        if (d.usable && (d.manualForce || (d.dd1() && (!d.legacy || hw.backend.empty())))) {
            // Inspect only. No acquisition, exclusive mode or test effect.
            std::ostringstream details;
            force::DirectForce<> driver(input.Get(),nullptr,p.steeringAxis,details);
            d.force = driver.inspect();
        }
    }
    scan.devices.list.push_back(std::move(d));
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
        if (device->supportsFeedback()) {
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
    buttonsForRim = preferences.rims.buttons(RimButtons::defaults(config,currentDevice.hats));
    rimName = preferences.rims.list.empty() ? L"" : preferences.rims.name();
    if (!driving) return;
    // Transform force back to the physical axis when the player reverses steering.
    tuning.reverse = calibration.axes[0].inverted(hardwareReverse);
    tuning.gain = preferences.gain;
    tuning.mix = preferences.mix;
    feedbackOn = enable;
    if (!enable || !tuning.gain) link.cancel();
}

void setDriving(bool player) {
    lastDrivingFrame = player && !suspended ? milliseconds() : 0;
}

// Same gate for F5 and rendering. A menu keypress cannot change a
// hidden preference, including during a stalled transition.
bool overlayAvailable(std::uint64_t now) {
    const auto frame = lastDrivingFrame.load();
    return frame && now>=frame && now-frame<=Feed::staleMs && !suspended && running &&
           firstLive && feed.ready && now-feed.time<=Feed::staleMs && GetForegroundWindow()==window;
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
    link.drive(signal,now,running && driving && feedbackOn && tuning.valid() && tuning.gain>0 &&
               !suspended && firstLive && feed.ready && now-feed.time<=Feed::staleMs &&
               GetForegroundWindow()==window);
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
    resumePending = settings && running && firstLive && feed.ready &&
                    milliseconds()-feed.time<=Feed::staleMs && GetForegroundWindow()==window;
    suspended = true;
    ++epoch; // Retire the old reader before the dialog takes foreground ownership.
    lastDrivingFrame = 0;
    feed.clear();
    link.cancel();
}

void resumeFeedback() {
    {
        std::lock_guard<std::mutex> guard(lock);
        status = Status::waiting;
        suspended = false;
    }
    // Give the same device a chance to supply a fresh sample before
    // restarting the car. DirectInput may send messages to the owner.
    const auto start = milliseconds();
    while (resumePending && running && milliseconds()-start<250 && GetForegroundWindow()==window) {
        MSG msg;
        PeekMessageW(&msg,nullptr,0,0,PM_NOREMOVE | PM_QS_SENDMESSAGE);
        Sleep(1);
    }
}

void reset() {
    // SDL can deliver the dialog's old focus-loss event after the game
    // is already foreground again. Do not invalidate the new reader.
    if (suspended || GetForegroundWindow()==window) return;
    resumePending = false;
    lastDrivingFrame = 0;
    ++epoch;
    invalidate(Status::waiting);
}

// Read-only availability check for the optional force trace. Do not consume
// a second sample or advance the paddle queue.
bool inputReady(std::optional<force::Mix>& mix) {
    std::lock_guard<std::mutex> guard(lock);
    if (driving && (!feedbackOn || suspended || link.locked || !tuning.gain)) return false;
    if (driving) mix = tuning.mix;
    return running && firstLive && feed.ready && GetForegroundWindow() == window
        && milliseconds() - feed.time <= Feed::staleMs;
}

const char* notice(int& durationMs) {
    durationMs = 4000;
    {
        std::lock_guard<std::mutex> guard(lock);
        const auto now = milliseconds();
        const int command = meterCommand;
        const bool ready = overlayAvailable(now);
        const bool enabled = driving && feedbackOn && !link.locked && tuning.gain>0;
        const bool active = enabled && link.requested && command>=-force::Output::maxPeak;
        // Undo device polarity for the display only. Positive always
        // points right on the shared steering and feedback scale.
        const int force = tuning.reverse ? -command : command;
        presentation::forceMeter = {showMeter && ready,
            active,active && now<clipUntil,active && now<kerbUntil,active ? force : 0,tuning.ceiling/100,
            {tuning.gain,tuning.mix.road,tuning.mix.kerb,tuning.mix.impact,tuning.mix.damping},
            enabled,ready ? feed.last.brake : 0u,ready ? feed.last.throttle : 0u,
            ready ? feed.last.steering : 0};
    }
    if (auto message = forceNotice.exchange(nullptr)) return message;
    const auto current = status.load();
    if (current == shown) return nullptr;
    shown = current;
    switch (current) {
    case Status::unavailable: return "Wheel unavailable - check connection and PC mode";
    case Status::ambiguous: return "Multiple matching wheels - check wheel.ini";
    case Status::failed: return "Check wheel axes and DirectInput driver";
    default: return nullptr;
    }
}

input::State read() {
    std::lock_guard<std::mutex> guard(lock);
    const auto now = milliseconds();
    if (GetForegroundWindow() != window) { feed.clear(); return {}; }
    // Discard taps collected during the scripted intro or a stalled game.
    static std::uint64_t previous = 0;
    if (!previous || now - previous > 250) {
        feed.discardButtons();
    }
    if (!previous) firstLive = true;
    previous = now;
    if (feed.ready) {
        if (now - feed.time > Feed::staleMs) ++stale;
        else {
            ++polls;
            ++age[now-feed.time];
            minimum = std::min(minimum, feed.last.steering);
            maximum = std::max(maximum, feed.last.steering);
            maxGas = std::max(maxGas, feed.last.throttle);
            maxBrake = std::max(maxBrake, feed.last.brake);
            if (feed.last.throttle > 655 && feed.last.brake > 655) ++overlaps;
        }
    }
    return feed.consume(now);
}
} // namespace f355::wheel
