// SPDX-License-Identifier: GPL-2.0-or-later
// Read only. No device calibration, force effects or game dependencies.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <vector>
#include <string>

static FILE* output = stdout;

using Microsoft::WRL::ComPtr;
using Devices = std::vector<DIDEVICEINSTANCEW>;
static BOOL CALLBACK collect(const DIDEVICEINSTANCEW* info, void* context) {
    static_cast<Devices*>(context)->push_back(*info);
    return DIENUM_CONTINUE;
}

static bool check(HRESULT hr, const char* operation) {
    if (SUCCEEDED(hr)) return true;
    std::fprintf(output, "%s failed (0x%08lx)\n", operation, static_cast<unsigned long>(hr));
    return false;
}

struct Range {
    LONG first = 0, low = 0, high = 0, last = 0;
    unsigned changes = 0;
    void begin(LONG v) { first = low = high = last = v; changes = 0; }
    void add(LONG v) {
        changes += v != last;
        low = std::min(low, v);
        high = std::max(high, v);
        last = v;
    }
};

static constexpr const char* names[] = {"X","Y","Z","Rx","Ry","Rz","S0","S1"};
struct Rig {
    ComPtr<IDirectInputDevice8W> device;
    unsigned id = 0, reads = 0, overflows = 0;
    bool buffered = false, ready = false, running = false;
    std::array<bool,8> axes{};
    Range interval[8], total[8];
    std::array<bool,128> pressed{};
    std::array<DWORD,4> hats{0xffff,0xffff,0xffff,0xffff};

    bool open(HWND window, const DIDEVICEINSTANCEW& info, bool sample) {
        char label[4*MAX_PATH]{};
        WideCharToMultiByte(CP_UTF8, 0, info.tszProductName, -1, label, sizeof(label), nullptr, nullptr);
        DIPROPDWORD vidpid{{sizeof(vidpid),sizeof(DIPROPHEADER),0,DIPH_DEVICE},0};
        device->GetProperty(DIPROP_VIDPID, &vidpid.diph);
        if (output != stdout) std::printf("  D%u  %s\n", id, label);
        std::fprintf(output, "D%u %s VID=%04x PID=%04x", id, label, LOWORD(vidpid.dwData), HIWORD(vidpid.dwData));
        DIDEVCAPS caps{sizeof(caps)};
        if (SUCCEEDED(device->GetCapabilities(&caps)))
            std::fprintf(output, " axes=%lu buttons=%lu hats=%lu FF-capable=%s", caps.dwAxes, caps.dwButtons,
                caps.dwPOVs, (caps.dwFlags & DIDC_FORCEFEEDBACK) ? "yes" : "no");
        std::fputc('\n', output);
        if (!check(device->SetDataFormat(&c_dfDIJoystick2), "data format")) return false;
        for (unsigned i=0; i<axes.size(); ++i) {
            const DWORD offset = i * sizeof(LONG);
            DIDEVICEOBJECTINSTANCEW object{sizeof(object)};
            axes[i] = SUCCEEDED(device->GetObjectInfo(&object,offset,DIPH_BYOFFSET));
            if (!axes[i]) continue;
            DIPROPRANGE range{{sizeof(range),sizeof(DIPROPHEADER),offset,DIPH_BYOFFSET},0,0};
            std::fprintf(output, "  %s usage=%04x/%04x", names[i], object.wUsagePage, object.wUsage);
            if (SUCCEEDED(device->GetProperty(DIPROP_RANGE,&range.diph)))
                std::fprintf(output, " range=%ld..%ld",range.lMin,range.lMax);
            std::fputc('\n', output);
        }
        if (!sample) return true;
        if (!check(device->SetCooperativeLevel(window, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE),
                   "shared background input")) return false;
        // This is DirectInput's local event queue. Leave hardware properties alone.
        DIPROPDWORD queue{{sizeof(queue),sizeof(DIPROPHEADER),0,DIPH_DEVICE},512};
        buffered = SUCCEEDED(device->SetProperty(DIPROP_BUFFERSIZE,&queue.diph));
        std::fprintf(output, "  events=%s\n", buffered ? "buffered" : "polled (brief taps can be missed)");
        return true;
    }

    void button(unsigned index, bool down, unsigned ms) {
        if (down != pressed[index])
            std::fprintf(output, "%ums D%u button %u %s\n",ms,id,index+1,down ? "down" : "up");
        pressed[index] = down;
    }
    void hat(unsigned index, DWORD value, unsigned ms) {
        if (LOWORD(value) == 0xffff) value = 0xffff;
        if (value != hats[index])
            std::fprintf(output, "%ums D%u hat %u %ld\n",ms,id,index+1,value == 0xffff ? -1L : LONG(value));
        hats[index] = value;
    }

    bool read(unsigned ms) {
        if (!check(device->Poll(),"poll")) return false;
        // Button and hat transitions can occur entirely between two axis polls.
        bool sync = !reads || !buffered;
        if (buffered) {
            DIDEVICEOBJECTDATA events[512];
            DWORD count = 512;
            HRESULT result = device->GetDeviceData(sizeof(events[0]),events,&count,0);
            if (!check(result,"events")) return false;
            if (result == DI_BUFFEROVERFLOW) { ++overflows; sync = true; }
            for (DWORD i=0; i<count; ++i) {
                const auto& e = events[i];
                if (e.dwOfs >= DIJOFS_BUTTON(0) && e.dwOfs < DIJOFS_BUTTON(128))
                    button(e.dwOfs-DIJOFS_BUTTON(0), (e.dwData & 0x80)!=0, ms);
                else if (e.dwOfs >= DIJOFS_POV(0) && e.dwOfs < DIJOFS_POV(4))
                    hat((e.dwOfs-DIJOFS_POV(0))/sizeof(DWORD),e.dwData,ms);
            }
        }
        DIJOYSTATE2 state{};
        if (!check(device->GetDeviceState(sizeof(state),&state),"read")) return false;
        if (sync) {
            for (unsigned i=0; i<pressed.size(); ++i) button(i,(state.rgbButtons[i]&0x80)!=0,ms);
            for (unsigned i=0; i<hats.size(); ++i) hat(i,state.rgdwPOV[i],ms);
        }
        const LONG values[]{state.lX,state.lY,state.lZ,state.lRx,state.lRy,state.lRz,
                            state.rglSlider[0],state.rglSlider[1]};
        for (unsigned i=0; i<axes.size(); ++i) {
            if (!reads) { interval[i].begin(values[i]); total[i].begin(values[i]); }
            interval[i].add(values[i]);
            total[i].add(values[i]);
        }
        ++reads;
        return true;
    }

    void report(unsigned ms, bool final) {
        if (final) std::fprintf(output, "D%u reads=%u event-overflows=%u\n",id,reads,overflows);
        if (!reads) return;
        for (unsigned i=0; i<axes.size(); ++i) {
            auto& r = final ? total[i] : interval[i];
            if (!axes[i] || (!final && !r.changes)) continue;
            std::fprintf(output, "%ums D%u %s %s start=%ld min=%ld max=%ld end=%ld changes=%u\n",
                ms,id,final ? "total" : "interval",names[i],r.first,r.low,r.high,r.last,r.changes);
            r.begin(r.last);
        }
    }
};

struct Step {
    unsigned seconds;
    const char* instruction;
};
static constexpr Step steps[] = {
    {5,  "Centre the wheel. Leave all pedals and buttons released."},
    {10, "Turn slowly LEFT as far as comfortable. Return to centre."},
    {10, "Turn slowly RIGHT as far as comfortable. Return to centre."},
    {8,  "Make tiny corrections each side of centre. Centre again."},
    {8,  "Press the THROTTLE fully, hold for 2 seconds, then release."},
    {8,  "Press the BRAKE to your normal maximum, hold, then release."},
    {8,  "Press BOTH pedals together, hold for 2 seconds, then release."},
    {6,  "Pull and release the LEFT shift paddle once."},
    {6,  "Pull and release the RIGHT shift paddle twice."},
    {10, "Tap the D-pad UP, DOWN, LEFT, RIGHT in order, if available."},
    {5,  "Centre the wheel and release all controls."},
};

static void guide(unsigned second, unsigned ms) {
    for (unsigned i=0; i<std::size(steps); ++i) {
        const auto& step = steps[i];
        if (second < step.seconds) {
            if (second == 0) {
                std::printf("\n\n[%u/%zu]  %s\n", i+1, std::size(steps), step.instruction);
                std::fprintf(output, "%ums step %u %s\n", ms, i+1, step.instruction);
            }
            std::printf("\r          %2u seconds left   ", step.seconds-second);
            std::fflush(stdout);
            return;
        }
        second -= step.seconds;
    }
}

static int probe(unsigned seconds, unsigned vendor, bool guided) {
    auto instance = GetModuleHandleW(nullptr);
    ComPtr<IDirectInput8W> input;
    if (!check(DirectInput8Create(instance,DIRECTINPUT_VERSION,IID_IDirectInput8W,
             reinterpret_cast<void**>(input.GetAddressOf()),nullptr),"DirectInput")) return 1;
    Devices devices;
    if (!check(input->EnumDevices(DI8DEVCLASS_GAMECTRL,collect,&devices,DIEDFL_ATTACHEDONLY),
               "enumeration")) return 1;
    // DirectInput needs a top-level HWND even when launched from a headless terminal.
    HWND window = CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);
    if (!window) { std::fprintf(output, "Hidden window failed (%lu)\n",GetLastError()); return 1; }
    std::vector<Rig> rigs;
    bool failed = false;
    for (const auto& info : devices) {
        Rig rig;
        if (!check(input->CreateDevice(info.guidInstance,&rig.device,nullptr),"open")) {
            failed = true;
            continue;
        }
        DIPROPDWORD prop{{sizeof(prop),sizeof(DIPROPHEADER),0,DIPH_DEVICE},0};
        if (vendor && (FAILED(rig.device->GetProperty(DIPROP_VIDPID,&prop.diph)) || LOWORD(prop.dwData)!=vendor))
            continue;
        rig.id = unsigned(rigs.size())+1;
        rig.ready = rig.open(window,info,seconds!=0);
        if (!rig.ready) failed = true;
        rigs.push_back(std::move(rig));
    }
    if (rigs.empty()) std::fprintf(output, "No matching attached DirectInput game controllers.\n");
    if (guided && std::any_of(rigs.begin(), rigs.end(), [](const Rig& r){ return r.ready; })) {
        std::puts("\nSit at the rig with the wheel centred and your feet off the pedals.");
        std::puts("Follow one prompt at a time. Never push through a stop.");
        std::printf("\nPress Enter to start the %u-second test. ", seconds);
        std::fflush(stdout);
        if (std::getchar() == EOF) return 1;
    }
    for (auto& rig : rigs) {
        if (!seconds || !rig.ready) continue;
        rig.running = check(rig.device->Acquire(),"acquire");
        if (!rig.running) failed = true;
    }
    if (guided && std::any_of(rigs.begin(), rigs.end(), [](const Rig& r){ return r.running; }))
        guide(0, 0);
    unsigned elapsed = 0, next = 1000;
    const auto start = GetTickCount64();
    while (elapsed < seconds*1000 && !rigs.empty()) {
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        elapsed = unsigned(GetTickCount64()-start);
        bool active = false;
        for (auto& rig : rigs) {
            if (!rig.running) continue;
            if (!rig.read(elapsed)) { failed = true; rig.running = false; continue; }
            if (elapsed>=next) rig.report(elapsed,false);
            active = true;
        }
        if (!active) break;
        if (elapsed>=next) {
            if (guided) guide(elapsed/1000, elapsed);
            std::fflush(output);
            next = (elapsed/1000 + 1) * 1000;
        }
        Sleep(2);
    }
    for (auto& rig : rigs) {
        if (seconds) rig.report(elapsed,true);
        if (rig.device) rig.device->Unacquire();
    }
    if (guided && rigs.empty()) failed = true;
    rigs.clear();
    DestroyWindow(window);
    return failed ? 1 : 0;
}

#ifndef F355_GUIDED_PROBE
static bool number(const char* arg, unsigned& value, unsigned maximum) {
    const char* end = arg + std::strlen(arg);
    auto parsed = std::from_chars(arg,end,value);
    return parsed.ec == std::errc{} && parsed.ptr == end && value <= maximum;
}

int main(int argc, char** argv) {
    unsigned seconds = 0, vendor = 0;
    if (argc>3 || (argc>1 && !number(argv[1],seconds,120)) || (argc>2 && !number(argv[2],vendor,65535))) {
        std::puts("Usage: rig_probe [seconds 0..120] [decimal VID or 0 for all]");
        return 2;
    }
    return probe(seconds, vendor, false);
}
#else
static int guidedTest() {
    std::puts("F355   /   Wheel and pedal test\n");
    std::puts("Reads attached game controllers. No force effects or settings changes.");
    std::puts("A local text report will be saved beside this program. No uploads.\n");
    wchar_t path[32768];
    const DWORD size = GetModuleFileNameW(nullptr, path, DWORD(std::size(path)));
    if (!size || size >= std::size(path)) {
        std::puts("Could not locate the test folder.");
        return 1;
    }
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t name[80];
    swprintf_s(name, L"F355-wheel-%04u%02u%02u-%02u%02u%02u.txt",
        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    std::wstring file(path, size);
    file.resize(file.find_last_of(L"\\/")+1);
    file += name;
    if (_wfopen_s(&output, file.c_str(), L"wx") != 0) {
        std::puts("Cannot create the report. Extract the test to a writable folder and try again.");
        return 1;
    }
    std::fprintf(output, "F355 wheel input test v1 / DirectInput 8 / elapsed milliseconds\n");
    unsigned seconds = 0;
    for (const auto& step : steps) seconds += step.seconds;
    const int result = probe(seconds, 0, true);
    std::fprintf(output, "\n%s\n", result ? "Incomplete - check device messages" : "Finished");
    const bool error = std::ferror(output) != 0;
    if (std::fclose(output) != 0 || error) {
        std::puts("\nReport could not be saved. Check free space and try again.");
        return 1;
    }
    std::puts(result ? "\nSome or all controllers were unavailable. Keep the report for diagnosis."
                     : "\n\nTest finished.");
    std::printf("\nReturn this file from the test folder:\n  %ls\n", name);
    return result;
}

int main() {
    const int result = guidedTest();
    std::printf("\nPress Enter to close. ");
    std::getchar();
    return result;
}
#endif
