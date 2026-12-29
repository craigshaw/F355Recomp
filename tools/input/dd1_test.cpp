// SPDX-License-Identifier: GPL-2.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include "../../src/runtime/input/direct_force.h"
#include "dd1_display.h"
#include <windowsx.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

namespace {
using namespace f355::wheel;
using namespace f355::wheel::bench;
using Microsoft::WRL::ComPtr;

std::uint64_t ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

HWND window;
std::atomic<bool> quit{}, stop{}, paused{};
// The input worker alone touches the device, session and log. The
// window never draws or calls Windows while holding the snapshot lock.
Stationary test;
Panel panel;
struct Frame { Stationary test; Panel panel; };
Frame published, visible;
std::mutex frameLock;
std::atomic<Key> key{Key::none};
std::atomic<Edit> pending{Edit::none};
std::atomic<std::uint64_t> painted{};
constexpr UINT refreshView = WM_APP+1;
constexpr UINT sessionDone = WM_APP+2;
bool finished;

void publish() {
    {
        std::lock_guard lock(frameLock);
        published.test = test;
        published.panel = panel;
    }
    PostMessageW(window,refreshView,0,0);
}

void snapshot() {
    std::lock_guard lock(frameLock);
    visible = published;
}

void paint(HWND hwnd) {
    snapshot();
    PAINTSTRUCT ps{};
    HDC screen = BeginPaint(hwnd,&ps);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen,Panel::width,Panel::height);
    auto oldBitmap = SelectObject(dc,bitmap);
    visible.panel.draw(dc,visible.test);
    BitBlt(screen,0,0,Panel::width,Panel::height,dc,0,0,SRCCOPY);
    SelectObject(dc,oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
    EndPaint(hwnd,&ps);
    painted = ms();
}

void request(Edit action) {
    if (stop || paused || key!=Key::none || visible.test.phase!=Phase::idle) return;
    auto empty = Edit::none;
    pending.compare_exchange_strong(empty,action);
}

bool applyPending() {
    const auto action = pending.exchange(Edit::none);
    if (action==Edit::toggle) return test.select(!test.liveMode);
    return action!=Edit::none && test.edit(action);
}

template<class Device>
bool displayReady(Device& device,std::uint64_t now) {
    if (!test.opened || now < painted.load()+150) return true;
    test.finish(device,"Display stalled");
    return false;
}

LRESULT CALLBACK events(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == refreshView) { InvalidateRect(hwnd,nullptr,FALSE); return 0; }
    if (msg == sessionDone) { finished = true; return 0; }
    if (msg == WM_PAINT) { paint(hwnd); return 0; }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_CLOSE) { quit = stop = true; return 0; }
    const auto& shown = visible.test;
    if (msg == WM_KILLFOCUS && shown.phase==Phase::idle) {
        paused = true;
        key = Key::none;
        pending = Edit::none;
        return 0;
    }
    if (msg == WM_KILLFOCUS || (shown.opened && (msg == WM_ENTERMENULOOP || msg == WM_ENTERSIZEMOVE)))
        stop = true;
    if (msg == WM_LBUTTONDOWN) {
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (PtInRect(&Panel::toggle,p)) request(Edit::toggle);
        else if (auto button = Panel::hit(p)) request(button->action);
        return 0;
    }
    if (msg == WM_SETCURSOR && LOWORD(l)==HTCLIENT && shown.phase==Phase::idle) {
        POINT p;
        GetCursorPos(&p);
        ScreenToClient(hwnd,&p);
        const auto* c = Panel::hit(p);
        if (PtInRect(&Panel::toggle,p) || (c && shown.canEdit(c->action))) {
            SetCursor(LoadCursorW(nullptr,MAKEINTRESOURCEW(32649)));
            return TRUE;
        }
    }
    if (msg == WM_KEYDOWN && !(l & (1LL<<30))) {
        if (w == VK_ESCAPE) quit = stop = true;
        if (w == VK_F8) stop = true;
        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (!ctrl) {
            if (w==VK_TAB) request(Edit::toggle);
            if (w==VK_LEFT) request(Edit::left);
            if (w==VK_RIGHT) request(Edit::right);
            if (w==VK_UP) request(Edit::stronger);
            if (w==VK_DOWN) request(Edit::weaker);
            if (w==VK_OEM_4) request(Edit::shorter);
            if (w==VK_OEM_6) request(Edit::longer);
        }
        const bool active = shown.phase==Phase::armed || shown.phase==Phase::live;
        if (!paused && pending==Edit::none) {
            if (w==VK_F7 && ctrl && (shown.ready() || active)) key = Key::arm;
            if (w==VK_F6 && !ctrl && active) key = Key::fire;
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

struct Choice {
    IDirectInput8W* input;
    ComPtr<IDirectInputDevice8W> wheel;
    unsigned count = 0;
};
BOOL CALLBACK identify(const DIDEVICEINSTANCEW* info, void* context) {
    auto& found = *static_cast<Choice*>(context);
    ComPtr<IDirectInputDevice8W> d;
    DIPROPDWORD id{{sizeof(id),sizeof(DIPROPHEADER),0,DIPH_DEVICE},0};
    DIDEVCAPS caps{sizeof(caps)};
    if (SUCCEEDED(found.input->CreateDevice(info->guidInstance,&d,nullptr))
        && d->GetProperty(DIPROP_VIDPID,&id.diph) == DI_OK && LOWORD(id.dwData) == 0x0eb7
        && HIWORD(id.dwData) == 6 && d->GetCapabilities(&caps) == DI_OK && caps.dwButtons == 108) {
        ++found.count;
        found.wheel = d;
    }
    return DIENUM_CONTINUE;
}

using Adapter = force::DirectForce<IDirectInputDevice8W,IDirectInputEffect,BenchLimits>;
struct Motor : Adapter {
    using Adapter::Adapter;
    std::uint64_t clockMs() { return ms(); }
    bool foreground() {
        return !stop && !quit && !paused && GetForegroundWindow() == ::window
            && !(GetAsyncKeyState(VK_F8)&0x8000) && !(GetAsyncKeyState(VK_ESCAPE)&0x8000);
    }
};

void pump() {
    MSG m;
    while (PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) {
        if (m.message == WM_QUIT) { quit = stop = true; return; }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

void save(std::ofstream& file, std::ostringstream& log) {
    if (test.liveMode) {
        log << "result " << test.result << " elapsed_ms " << test.elapsed << '\n';
        test.run.write(log);
    } else {
        const Response r(test.trace);
        log << "result " << test.result << " writes " << test.wrote << " playing " << test.seen
            << " observed_end " << test.ended << " elapsed_ms " << test.elapsed
            << " baseline " << r.origin << " first_delta " << r.first << " first_ms " << r.firstMs
            << " min_delta " << r.low << " max_delta " << r.high << " gap_ms " << r.maxGap << '\n';
        test.trace.write(log);
    }
    file << log.str() << std::flush;
    log.str("");
}

const char* run(std::ofstream& file, std::ostringstream& log) {
    ComPtr<IDirectInput8W> input;
    if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr),DIRECTINPUT_VERSION,IID_IDirectInput8W,
            reinterpret_cast<void**>(input.GetAddressOf()),nullptr))) return "DirectInput unavailable";
    Choice found{input.Get()};
    if (FAILED(input->EnumDevices(DI8DEVCLASS_GAMECTRL,identify,&found,DIEDFL_ATTACHEDONLY))
        || found.count != 1) return "Connect one DD1 in PC mode";
    auto d = found.wheel.Get();
    if (FAILED(d->SetDataFormat(&c_dfDIJoystick2)) ||
        FAILED(d->SetCooperativeLevel(window,DISCL_FOREGROUND | DISCL_NONEXCLUSIVE)))
        return "DD1 input setup failed";
    for (DWORD axis : {DIJOFS_X,DIJOFS_Y,DIJOFS_RZ}) {
        DIPROPRANGE range{{sizeof(range),sizeof(DIPROPHEADER),axis,DIPH_BYOFFSET},0,0};
        if (d->GetProperty(DIPROP_RANGE,&range.diph) != DI_OK || range.lMin || range.lMax != 65535)
            return "Unexpected DD1 axis range";
    }
    Motor motor(d,window,0,log);
    if (!motor.inspect()) return "DD1 actuator check failed";
    if (FAILED(d->Acquire())) return "DD1 busy or window inactive";
    HANDLE timer = CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    std::uint64_t refresh = 0;
    unsigned attempts = 0;
    while (!quit) {
        // An idle window owns no effect. Reacquire shared input only,
        // drop queued keys and require a fresh neutral dwell on return.
        if (!test.opened && test.phase==Phase::idle && GetForegroundWindow()!=window) paused = true;
        if (!stop && !quit && paused && !test.opened && test.phase==Phase::idle) {
            key = Key::none;
            pending = Edit::none;
            test.since = 0;
            if (refresh) {
                test.result = "Paused  /  Return to the tester";
                publish();
                refresh = 0;
            }
            if (GetForegroundWindow()!=window) { Sleep(25); continue; }
            if (FAILED(d->Acquire())) { test.finish(motor,"Lost wheel input"); break; }
            test.trace = {};
            test.result = "Checking neutral";
            paused = false;
        }
        if (!motor.foreground()) { test.finish(motor,"Stopped or window inactive"); break; }
        DIJOYSTATE2 s{};
        if (FAILED(d->Poll()) || FAILED(d->GetDeviceState(sizeof(s),&s))) {
            test.finish(motor,"Lost wheel input");
            break;
        }
        const auto now = ms();
        if (!displayReady(motor,now)) break;
        const bool released = s.lY >= 64880 && s.lY <= 65535 && s.lRz >= 64880 && s.lRz <= 65535
            && !(s.rgbButtons[4]&128) && !(s.rgbButtons[5]&128);
        const auto previous = test.phase;
        const auto pressed = key.exchange(Key::none);
        if (applyPending()) refresh = 0;
        if (pressed==Key::arm && previous==Phase::idle) {
            const auto& selected = test.settings;
            log << "attempt " << ++attempts << " ms " << now;
            if (test.liveMode)
                log << " mode live spring " << test.run.settings.spring << " damping " << test.run.settings.damping;
            else
                log << " mode pulse direction " << (selected.left ? "left" : "right")
                    << " command " << selected.command() << " duration_ms " << selected.duration;
            log << '\n';
        }
        test.step(motor,now,s.lX,released,pressed);
        if (previous != test.phase) {
            log << "ms " << now << " " << test.result << " raw_x " << s.lX << '\n';
            refresh = 0;
        }
        if (test.phase == Phase::done) {
            if (!test.repeatable || !motor.foreground()) break;
            save(file,log);
            if (!file) break;
            if (test.liveMode && test.run.count) {
                panel.lastRun = test.run;
                ++panel.liveNumber;
            } else if (test.wrote) {
                panel.previous = panel.recent;
                panel.recent = test;
                ++panel.number;
            }
            if (!test.next()) break;
            refresh = 0;
        }
        if (now >= refresh) {
            sprintf_s(panel.sensors,"X  %+ld     /     Gas  %ld%%     /     Brake  %ld%%",s.lX-32768,
                (65535-s.lY)*100/65535,(65535-s.lRz)*100/65535);
            publish();
            refresh = now + (test.trace.triggered ? 16 : 40);
        }
        LARGE_INTEGER due{};
        due.QuadPart = -20000;
        if (timer && SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE)) WaitForSingleObject(timer,10);
        else Sleep(2);
    }
    test.finish(motor,"Closed");
    if (timer) CloseHandle(timer);
    d->Unacquire();
    return test.result;
}
} // namespace

int WINAPI WinMain(HINSTANCE instance,HINSTANCE,LPSTR,int) {
    HANDLE instanceLock = CreateMutexW(nullptr,FALSE,L"Local\\F355-DD1-Stationary");
    if (!instanceLock || GetLastError() == ERROR_ALREADY_EXISTS) return 1;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = events;
    wc.hCursor = LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    wc.lpszClassName = L"F355DD1";
    if (!RegisterClassW(&wc)) return 1;
    panel.fonts();
    const DWORD style = WS_CAPTION | WS_SYSMENU;
    RECT r{0,0,Panel::width,Panel::height};
    AdjustWindowRect(&r,style,FALSE);
    test.select(true);
    published.test = test;
    published.panel = panel;
    window = CreateWindowW(wc.lpszClassName,L"F355   /   DD1 test   /   v3",style,CW_USEDEFAULT,CW_USEDEFAULT,
        r.right-r.left,r.bottom-r.top,nullptr,nullptr,instance,nullptr);
    if (!window) return 1;
    ShowWindow(window,SW_SHOW);
    UpdateWindow(window);
    wchar_t exe[MAX_PATH]{}, name[96]{};
    SYSTEMTIME t;
    GetLocalTime(&t);
    swprintf_s(name,L"DD1-test-%04u%02u%02u-%02u%02u%02u-%03u.txt",t.wYear,t.wMonth,t.wDay,
        t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    const auto n = GetModuleFileNameW(nullptr,exe,MAX_PATH);
    if (!n || n >= MAX_PATH) return 1;
    std::ofstream file(std::filesystem::path(exe).parent_path()/name);
    std::ostringstream log;
    file << "DD1 stationary v3 VID/PID 3767/6 X Y Rz 108 buttons" << std::endl;
    std::thread worker([&] {
        test.result = file ? run(file,log) : "Cannot create test log";
        test.phase = Phase::done;
        if (file) {
            if (test.run.count || test.trace.triggered || !log.str().empty()) save(file,log);
            file << "session ended " << test.result << " successful_pulses " << panel.number
                << " live_runs " << panel.liveNumber << std::endl;
            file.close();
        }
        if (!file) test.result = "Log unavailable - check folder";
        publish();
        PostMessageW(window,sessionDone,0,0);
    });
    while (!quit || !finished) { pump(); if (!quit || !finished) WaitMessage(); }
    worker.join();
    DestroyWindow(window);
    panel.release();
    CloseHandle(instanceLock);
    return 0;
}
