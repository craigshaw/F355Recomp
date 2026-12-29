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
std::atomic<bool> running{false};
std::atomic<unsigned> epoch{0};
enum class Status { none, searching, unavailable, ambiguous, waiting, ready, failed };
std::atomic<Status> status{Status::none};
Status shown = Status::none;
std::ofstream logFile;
unsigned reads, pulls, overflows, stale, polls, acquisitions;
int minimum = 32767, maximum = -32768;
unsigned maxGas, maxBrake, overlaps;
bool readyNotice = false;
std::atomic<bool> firstLive{false};
bool driving = false, dd1Trial = false;
force::Tuning tuning;
force::DriveTrace driveTrace;
std::ofstream commandFile;
std::thread recorder;
std::atomic<bool> recordingDone{false}, commandLogOk{false};
constexpr char drivingPrompt[] = "FFB armed";
bool showMeter = true;
constexpr char adjustmentPrompt[] = "Wheel adjustment";
std::atomic<int> meterCommand{-10001}; // outside the DirectInput range while disarmed
std::atomic<std::uint64_t> clipUntil{0}, kerbUntil{0};
bool inspectForce = false;
force::PulseLevel pulseLevel = force::PulseLevel::off;
bool pulseOnly() { return pulseLevel != force::PulseLevel::off; }
bool twoPercent() { return pulseLevel == force::PulseLevel::twoPercent; }
force::Link link;
force::Mix sampledMix;
std::atomic<const char*> forceNotice{nullptr};
constexpr char minimumPrompt[] = "DD1 armed at zero - F6 one pulse / F8 stop";
constexpr char stepPrompt[] = "DD1 armed at zero - F6 one 2% pulse / F8 stop";
unsigned promptGeneration, armKeys, pulseKeys, acceptedPulses;
std::uint64_t promptUntil;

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
// A missed scanout, loss of neutral on arming, or a driver fault cannot
// silently restart the effect on the next input packet.
struct Motor {
    force::DirectForce<> driver;
    force::Output output;
    unsigned generation;
    force::Drive drive;
    force::Tuning settings;
    force::Link snapshot;
    force::MinimumTest test{pulseLevel};
    force::PulseTrace trace;
    unsigned writes = 0, peak = 0;
    bool retire = false;

    bool open() {
        const auto start = milliseconds();
        const bool ok = driver.open();
        logFile << "FFB setup tick " << snapshot.latest.tick << " open_ms " << milliseconds() - start
                << " success " << ok << '\n';
        return ok && (!(twoPercent() || dd1Trial) || (driver.pulseReady() && driver.playing()==0));
    }
    bool close() {
        // A DD1 hang was captured in Acquire() while switching straight
        // back to shared input at the finish line. End the effect only.
        // The reader owns the foreground acquisition until it exits.
        return driver.stopEffect();
    }
    bool send(int value) {
        if (value) {
            if (twoPercent() && !driver.pulseReady()) return false;
            std::lock_guard<std::mutex> guard(lock);
            if (driving && (std::abs(value)>settings.ceiling || !commandLogOk)) return false;
            if (pulseOnly() && (value != test.magnitude() || writes || !link.pulse
                || !link.testReady || !neutral() || !link.latest.atRest
                || link.latest.tick != snapshot.latest.tick || !logFile || milliseconds() >= promptUntil)) return false;
            if (!running || generation != epoch || GetForegroundWindow() != window
                || !link.requested || link.generation != snapshot.generation
                || !snapshot.latest.fresh(milliseconds()) || (GetAsyncKeyState(VK_F8) & 0x8000))
                return false;
        }
        if (twoPercent() && value) trace.mark(milliseconds());
        if (!driver.send(value)) return false;
        ++writes;
        peak = std::max(peak,unsigned(std::abs(value)));
        return true;
    }
    int playing() { return driver.playing(); }
    void report(force::Event event) {
        if (event == force::Event::none) return;
        const char* message = "Force feedback disarmed";
        if (event == force::Event::armed) {
            message = drivingPrompt;
            if (pulseOnly()) {
                std::lock_guard<std::mutex> guard(lock);
                if (!link.requested || link.generation != snapshot.generation) return;
                promptGeneration = link.generation;
                promptUntil = test.armedAt + force::MinimumTest::windowMs;
                message = twoPercent() ? stepPrompt : minimumPrompt;
            }
        } else {
            retire = event == force::Event::fault || pulseOnly();
            std::lock_guard<std::mutex> guard(lock);
            link.cancel(event == force::Event::fault || test.sent);
            if (link.locked) message = "Force feedback locked off - restart required";
            if (test.sent && test.expired && event == force::Event::stopped)
                message = "DD1 driver reports pulse ended - force locked off";
        }
        if (test.sent) {
            logFile << "DD1 single pulse request " << test.magnitude()
                    << " duration_us " << force::Output::durationUs << " playing " << test.seenPlaying
                    << " observed_end " << test.expired << " elapsed_ms " << test.elapsed << '\n';
        }
        forceNotice = message;
        logFile << message << " tick " << snapshot.latest.tick << " writes " << writes
                << " peak " << peak;
        if (driving) logFile << " signed gain " << settings.signedGain() << " limit " << settings.ceiling;
        if (*output.reason) logFile << " reason " << output.reason;
        logFile << std::endl;
    }
    void poll(bool leaving = false) {
        if (GetAsyncKeyState(VK_F8) & 0x8000) disarm(true);
        bool centred;
        int x;
        {
            std::lock_guard<std::mutex> guard(lock);
            if (leaving || !feed.ready || !running || generation != epoch || GetForegroundWindow() != window)
                link.cancel();
            snapshot = link;
            settings = tuning;
            // Use the cue levels and log values from this exact model tick.
            settings.mix = sampledMix;
            centred = neutral();
            x = feed.last.steering;
        }
        if (pulseOnly()) report(test.service(output,*this,snapshot,milliseconds(),centred));
        else {
            const auto event = drive.service(output,*this,snapshot,milliseconds(),centred,x,settings,dd1Trial,driveTrace);
            clipUntil = drive.clipUntil;
            kerbUntil = drive.kerbUntil;
            meterCommand = output.armed() ? output.command() : -10001;
            report(event);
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
        !config.matches(LOWORD(product.dwData), HIWORD(product.dwData), caps.dwButtons) ||
        (!currentDevice.id.empty() && currentDevice.id!=deviceId(info->guidInstance,product.dwData,caps.dwButtons)))
        return DIENUM_CONTINUE;
    choice.device = device;
    choice.id = info->guidInstance;
    ++choice.matches;
    return DIENUM_CONTINUE;
}

struct Reader {
    ComPtr<IDirectInputDevice8W> device;
    Mapping mapping;
    LONG rawX = 0;
    std::uint64_t sampledAt = 0;
    bool held[128]{};
    bool buffered = false;
    bool setup() {
        mapping.profile = config;
        if (FAILED(device->SetDataFormat(&c_dfDIJoystick2)) ||
            FAILED(device->SetCooperativeLevel(window, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE))) return false;
        for (auto index : {config.steeringAxis, config.throttleAxis, config.brakeAxis}) {
            const DWORD offset = DWORD(index * sizeof(LONG));
            DIDEVICEOBJECTINSTANCEW object{sizeof(object)};
            DIPROPRANGE range{{sizeof(range),sizeof(DIPROPHEADER),offset,DIPH_BYOFFSET},0,0};
            if (FAILED(device->GetObjectInfo(&object,offset,DIPH_BYOFFSET)) ||
                FAILED(device->GetProperty(DIPROP_RANGE,&range.diph)) || range.lMax <= range.lMin)
                return false;
            mapping.axes[index] = {range.lMin,range.lMax};
            logFile << "axis " << index << " usage " << object.wUsage << " range "
                    << range.lMin << ".." << range.lMax << '\n';
        }
        DIPROPDWORD buffer{{sizeof(buffer),sizeof(DIPROPHEADER),0,DIPH_DEVICE},512};
        buffered = SUCCEEDED(device->SetProperty(DIPROP_BUFFERSIZE,&buffer.diph));
        logFile << "buffered " << buffered << std::endl;
        return true;
    }
    void change(unsigned index, bool down) {
        if (down && !held[index]) {
            const unsigned key = config.button(index+1);
            if (key) feed.press(key);
            if (key == input::Up || key == input::Down) ++pulls;
        }
        held[index] = down;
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
        const std::int32_t values[]{raw.lX,raw.lY,raw.lZ,raw.lRx,raw.lRy,raw.lRz,
                                    raw.rglSlider[0],raw.rglSlider[1]};
        const auto now = milliseconds();
        std::lock_guard<std::mutex> guard(lock);
        if (generation != epoch || GetForegroundWindow() != window) return false;
        rawX = raw.lX;
        sampledAt = now;
        ++reads;
        sync |= !feed.ready;
        if (!sync) {
            for (DWORD i=0; i<count; ++i) {
                const auto& e = events[i];
                if (e.dwOfs >= DIJOFS_BUTTON(0) && e.dwOfs < DIJOFS_BUTTON(128))
                    change(e.dwOfs - DIJOFS_BUTTON(0), (e.dwData & 0x80)!=0);
            }
        }
        unsigned buttons = 0;
        for (unsigned i=0; i<128; ++i) {
            if (sync) change(i, (raw.rgbButtons[i]&0x80)!=0);
            if (held[i]) buttons |= config.button(i+1);
        }
        // Shifts are queued edges. A held paddle cannot repeat, but must
        // be physically released to re-arm after loss of input.
        if (feed.ready) buttons &= ~(input::Up | input::Down);
        feed.update(mapping.sample(values, buttons, raw.rgdwPOV[0]), now);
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
        if (GetForegroundWindow() != window) { Sleep(30); continue; }
        Candidate choice{input.Get()};
        const auto result = input->EnumDevices(DI8DEVCLASS_GAMECTRL,findDevice,&choice,DIEDFL_ATTACHEDONLY);
        if (FAILED(result) || choice.matches != 1 || (selectedOnce && !IsEqualGUID(selected,choice.id))) {
            invalidate(choice.matches > 1 ? Status::ambiguous : Status::unavailable);
        } else {
            Reader reader;
            reader.device = choice.device;
            const auto generation = epoch.load();
            Motor motor{{reader.device.Get(),window,config.steeringAxis,logFile},{},generation};
            const bool setup = reader.setup();
            if (setup && dd1Trial) {
                for (auto i : {config.steeringAxis,config.throttleAxis,config.brakeAxis}) {
                    const auto& range = reader.mapping.axes[i];
                    if (range.low!=0 || range.high!=65535) {
                        disarm(true);
                        forceNotice = "Force locked off - unexpected DD1 axis range";
                    }
                }
            }
            if (setup && inspectForce && !motor.driver.inspect() && forceEnabled()) {
                disarm(true);
                forceNotice = "Force feedback unavailable - check wheel-input.txt";
            }
            if (!setup) invalidate(Status::failed);
            else if (FAILED(reader.device->Acquire())) invalidate(Status::unavailable);
            else {
                ++acquisitions;
                selected = choice.id;
                selectedOnce = true;
                invalidate(Status::waiting);
                while (running && epoch == generation && GetForegroundWindow() == window &&
                       reader.sample(generation)) {
                    if (twoPercent()) motor.trace.capture(reader.sampledAt,reader.rawX);
                    if (forceEnabled()) motor.poll();
                    if (motor.retire) break;
                    LARGE_INTEGER due{};
                    due.QuadPart = -20000;
                    if (timer && SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))
                        WaitForSingleObject(timer,10);
                    else Sleep(2);
                }
                if (driving) motor.poll(true);
                else motor.report(motor.output.stop(motor));
                motor.trace.write(logFile);
                if (forceEnabled()) logFile << "Releasing wheel input" << std::endl;
                const bool released = motor.driver.releaseReader();
                if (forceEnabled()) {
                    logFile << "Wheel input released " << released << std::endl;
                    if (!released) disarm(true);
                }
                invalidate(Status::unavailable);
            }
        }
        for (int i=0; i<20 && running; ++i) Sleep(25);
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
    auto& list = scan.devices.list;
    std::sort(list.begin(),list.end(),[](const Device& a,const Device& b){return a.id<b.id;});
    return std::move(scan.devices);
}
} // namespace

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
    const auto trial = option("F355_DD1_DRIVE");
    const bool diagnostic = recording || (!test.empty() && test!="0") || (!trial.empty() && trial!="0");
    if (!diagnostic && !selection.id.empty() && !selection.enabled) return;
    const auto hw = readHardware(ini);
    bool useDD1 = false, useManual = false;
    if (diagnostic) {
        if (hw.mode==Mode::off) return;
        mode = hw.mode;
        config = hw.mapping;
        currentDevice.name = L"Wheel test profile";
        currentDevice.mapping = config;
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
        if (device->feedbackEnabled(selection)) {
            useManual = device->manualForce;
            useDD1 = !useManual && device->dd1();
        }
    }
    pulseLevel = force::pulseLevel(test,recording,mode == Mode::precision);
    const auto backend = useManual ? hw.backend : L"Off";
    if (pulseOnly() && (config.vendor != 0x0eb7 || config.product != 6 || config.buttons != 108
        || config.steeringAxis != 0 || config.invertSteering))
        throw std::runtime_error("Minimum test requires the verified DD1 X-axis profile");
    tuning = force::drivingSettings(mode==Mode::precision,recording,pulseOnly(),dd1Mapping(config),
        useDD1 ? "1" : trial,backend,hw.gain,hw.direction,hw.limit);
    driving = tuning.gain!=0;
    if (diagnostic) currentDevice.force = currentDevice.manualForce = driving;
    dd1Trial = driving && (useDD1 || trial=="1");
    inspectForce = driving || backend == L"DirectInput" || recording || pulseOnly();
    applyPreferences(preferences);
    live = true;
}

void readPreferences(Preferences& preferences) {
    std::lock_guard<std::mutex> guard(lock);
    preferences.overlay = showMeter;
    if (driving) {
        preferences.gain = tuning.gain;
        preferences.mix = tuning.mix;
    }
}

void applyPreferences(const Preferences& preferences) {
    std::lock_guard<std::mutex> guard(lock);
    showMeter = preferences.overlay;
    if (!driving) return;
    tuning.gain = preferences.gain;
    tuning.mix = preferences.mix;
    if (!tuning.gain && link.requested) link.cancel();
}

void toggleOverlay() {
    std::lock_guard<std::mutex> guard(lock);
    if (!pulseOnly()) showMeter = !showMeter;
}

void start(void* hwnd, const std::filesystem::path& run) {
    window = static_cast<HWND>(hwnd);
    if (!window) throw std::runtime_error("Missing wheel input window");
    logFile.open(run / "wheel-input.txt");
    logFile << "Wheel " << (mode == Mode::precision ? "precision" : "original")
            << " VID/PID " << config.vendor << "/" << config.product
            << " buttons " << config.buttons << std::endl;
    if (inspectForce) logFile << "FFB signed gain " << tuning.signedGain() << " percent, initially disarmed\n";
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
                    disarm(true);
                    forceNotice = "Force log failed - output locked off";
                    return;
                }
            }
            driveTrace.flush(commandFile);
        });
        logFile << "Driving limit " << tuning.ceiling << " DD1 playback check " << dd1Trial << '\n';
    }
    if (pulseOnly()) logFile << "DD1 one pulse mode, no driving forces, Ctrl+F7 then F6, F8 stop, "
                             << (twoPercent() ? "2%" : "0.2%") << '\n';
    running = true;
    status = Status::searching;
    worker = std::thread([] { try { capture(); } catch (...) { invalidate(Status::failed); } });
}

void beginShutdown() {
    running = false;
    disarm();
}

void stop() {
    beginShutdown();
    joinReader(worker);
    if (driving) {
        recordingDone = true;
        if (recorder.joinable()) recorder.join();
        commandFile.close();
        logFile << "Driving Ctrl+F7 " << armKeys << " rows " << driveTrace.count.load()
                << " dropped " << driveTrace.dropped << " saved " << bool(commandFile)
                << " final gain " << tuning.signedGain() << " limit " << tuning.ceiling << '\n';
    }
    if (pulseOnly()) logFile << "DD1 Ctrl+F7 " << armKeys << " F6 " << pulseKeys
                             << " accepted " << acceptedPulses << '\n';
    logFile << "acquisitions " << acquisitions << " steering " << minimum << ".." << maximum
            << " max gas " << maxGas << " max brake " << maxBrake << " overlap polls " << overlaps << "\n";
    logFile << "reads " << reads << " pulls " << pulls << " overflows " << overflows
            << " stale " << stale << " game polls " << polls << "\nsample age ms/count";
    for (unsigned i=0; i<=Feed::staleMs; ++i) if (age[i]) logFile << " " << i << "/" << age[i];
    logFile << "\n";
    logFile.close();
}

bool forceEnabled() { return live && (driving || pulseOnly()); }

void publishForce(force::Signal signal, const std::optional<force::Mix>& mix) {
    std::lock_guard<std::mutex> guard(lock);
    if (mix) sampledMix = *mix;
    if (running && feed.ready && (!pulseOnly() || signal.atRest)) link.publish(signal);
    else link.cancel();
}

void disarm(bool emergency) {
    if (!forceEnabled()) return;
    std::lock_guard<std::mutex> guard(lock);
    if (emergency && !link.locked) forceNotice = "Force feedback locked off - restart required";
    link.cancel(emergency);
}

void toggleForce() {
    std::lock_guard<std::mutex> guard(lock);
    ++armKeys;
    if (!forceEnabled() || link.locked) {
        forceNotice = "Force feedback unavailable for this session";
    } else if (link.requested) {
        link.cancel();
    } else if (driving && !tuning.gain) {
        forceNotice = "FFB gain is zero - increase gain before arming";
    } else if (GetForegroundWindow() != window || !link.arm(milliseconds(),neutral())) {
        forceNotice = "Arm on the grid - centre wheel and release pedals";
    }
}

void adjustForce(bool fine, int delta) {
    if (!driving || GetForegroundWindow()!=window) return;
    std::lock_guard<std::mutex> guard(lock);
    if (link.locked || !tuning.adjust(fine,delta)) return;
    if (!showMeter) forceNotice = adjustmentPrompt;
    if (!tuning.gain && link.requested) {
        link.cancel();
        forceNotice = "FFB disarmed - zero gain";
    }
}

void forceFunctionKey() {
    if (!forceEnabled() || GetForegroundWindow() != window) return;
    std::lock_guard<std::mutex> guard(lock);
    if (driving) {
        if (!link.locked) {
            tuning.cycle();
            if (!showMeter) forceNotice = adjustmentPrompt;
        }
        return;
    }
    ++pulseKeys;
    const auto now = milliseconds();
    if (now < promptUntil && link.trigger(now,neutral())) ++acceptedPulses;
    else if (!link.pulse && !link.requested)
        forceNotice = link.locked ? "DD1 test locked off" : "Arm at rest with Ctrl+F7 first";
}

void reset() {
    ++epoch;
    invalidate(Status::waiting);
}

// Read-only availability check for the optional force trace. Do not consume
// a second sample or advance the paddle queue.
bool inputReady(std::optional<force::Mix>& mix) {
    std::lock_guard<std::mutex> guard(lock);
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
        const bool ready = running && firstLive && feed.ready && now-feed.time<=Feed::staleMs
            && GetForegroundWindow()==window;
        const bool armed = driving && link.requested && command>=-force::Output::maxPeak;
        presentation::forceMeter = {showMeter && ready && !pulseOnly(),
            armed,armed && now<clipUntil,armed && now<kerbUntil,armed ? command : 0,tuning.ceiling/100,tuning.selected,
            {tuning.gain,tuning.mix.road,tuning.mix.kerb,tuning.mix.impact,tuning.mix.damping},
            driving && !link.locked,ready ? feed.last.brake : 0u,ready ? feed.last.throttle : 0u};
    }
    if (auto message = forceNotice.exchange(nullptr)) {
        if (message==adjustmentPrompt) {
            static char text[64];
            constexpr const char* names[]{"Gain","Road","Kerb","Impact","Damping"};
            const auto& meter = presentation::forceMeter;
            if (!meter.feedback) return nullptr;
            std::snprintf(text,sizeof(text),"%s %d%%   F5 for wheel overlay",
                          names[meter.selected],meter.percent[meter.selected]);
            durationMs = 1400;
            return text;
        }
        if (message==drivingPrompt) {
            std::lock_guard<std::mutex> guard(lock);
            if (link.locked || !link.requested) return nullptr;
            return "FFB armed   F6 select   [ ] adjust   F8 stop";
        }
        if (message == minimumPrompt || message == stepPrompt) {
            // Never queue an early F6 while the driver is opening. Enable
            // it only as the foreground loop takes the current prompt.
            std::lock_guard<std::mutex> guard(lock);
            const auto now = milliseconds();
            if (!link.requested || link.generation != promptGeneration || now >= promptUntil)
                return nullptr;
            durationMs = int(promptUntil - now);
            link.testReady = true;
        }
        return message;
    }
    const auto current = status.load();
    // Repeat the connection notice when the boot sequence hands over to
    // the player. It may have expired before the first rendered frame.
    const bool handoff = !readyNotice && firstLive.load();
    if (handoff) readyNotice = true;
    if (!handoff && current == shown) return nullptr;
    shown = current;
    switch (current) {
    case Status::waiting: return "Centre wheel and release pedals and paddles";
    case Status::unavailable: return "Wheel unavailable - check connection and PC mode";
    case Status::ambiguous: return "Multiple matching wheels - check wheel.ini";
    case Status::failed: return "Check wheel axes and DirectInput driver";
    case Status::ready:
        if (driving) return "Wheel ready - Ctrl+F7 on grid for force feedback";
        return mode == Mode::precision ? "Wheel ready - precision" : "Wheel ready - original";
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
        feed.count = feed.pressed = 0;
        feed.releasing = false;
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
