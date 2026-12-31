// SPDX-License-Identifier: GPL-2.0-or-later
// Run on a test package. Exercise the actual no-argument entry
// from outside the installation with no PATH and child processes disabled.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <vector>
#include <string>

struct Window {
    DWORD pid;
    HWND game = nullptr;
    HWND launcher = nullptr;
    HWND settings = nullptr;
};

static BOOL CALLBACK findWindow(HWND hwnd, LPARAM param) {
    auto& found = *reinterpret_cast<Window*>(param);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == found.pid) {
        wchar_t title[512]{};
        GetWindowTextW(hwnd, title, 512);
        if (std::wstring(title) == L"F355 Challenge")
            found.game = hwnd;
        if (std::wstring(title) == L"F355 Launcher")
            found.launcher = hwnd;
        if (std::wstring(title) == L"F355 Settings")
            found.settings = hwnd;
    }
    return TRUE;
}

static bool inGameSettings(Window& found, const std::filesystem::path& ini, bool exitToDesktop,
                           bool managed = false) {
    auto wait = [&](bool open) {
        for (int i = 0; i < 120; ++i) {
            Sleep(50);
            found.launcher = nullptr;
            found.settings = nullptr;
            EnumWindows(findWindow, reinterpret_cast<LPARAM>(&found));
            if (!IsWindow(found.game) || found.launcher) return false;
            if (!open && !found.settings && IsWindowEnabled(found.game)) return true;
            if (open && found.settings && !IsWindowEnabled(found.game) &&
                    GetWindow(found.settings,GW_OWNER) == found.game) return true;
        }
        return false;
    };
    auto send = [&](UINT msg, WPARAM key = 0, LPARAM bits = 0) {
        return SendMessageTimeoutW(found.settings,msg,key,bits,SMTO_ABORTIFHUNG,3000,nullptr) != 0;
    };
    auto open = [&](UINT key) {
        const LPARAM bits = 1 | (MapVirtualKeyW(key,MAPVK_VK_TO_VSC) << 16);
        const UINT down = key == VK_F10 ? WM_SYSKEYDOWN : WM_KEYDOWN;
        const UINT up = key == VK_F10 ? WM_SYSKEYUP : WM_KEYUP;
        // A held opening key can repeat and release in the new window.
        // Neither event should dismiss Settings or leave the key stuck in SDL.
        return PostMessageW(found.game,down,key,bits) && wait(true) &&
               send(down,key,bits | 0x40000000) && send(up,key,bits | 0xc0000000) && send(WM_PAINT);
    };
    auto click = [&](int x, int y) {
        RECT client{};
        if (!GetClientRect(found.settings,&client)) return false;
        LPARAM point = MAKELPARAM(MulDiv(x,client.right,1120),MulDiv(y,client.bottom,732));
        return send(WM_LBUTTONDOWN,MK_LBUTTON,point) && send(WM_LBUTTONUP,0,point)
            && (!IsWindow(found.settings) || send(WM_PAINT));
    };
    auto value = [&](const wchar_t* key) { return GetPrivateProfileIntW(L"F355",key,999,ini.c_str()); };
    if (managed) {
        // The manifest can create a partial INI before the first launch.
        return open(VK_F10) && click(750,470) && click(961,682) && wait(false) &&
               value(L"RenderScale") == 2 && value(L"Volume") == 43 && value(L"SkipLauncher") == 1;
    }
    if (exitToDesktop) {
        // Leave an unsaved resolution edit. No confirmation or WM_CLOSE
        // should be needed for the process to finish and flush its recording.
        return open(VK_ESCAPE) && click(625,450) && click(135,590);
    }
    if (!open(VK_ESCAPE) || !click(750,470) ||
        !send(WM_KEYDOWN,VK_ESCAPE) || !send(WM_KEYUP,VK_ESCAPE) || !wait(false)
        || value(L"RenderScale") != 1) return false;
    std::puts("Esc discarded changes and returned to the same game window");
    if (!open(VK_F10) || !click(750,470) ||
        !send(WM_SYSKEYDOWN,VK_F10) || !send(WM_SYSKEYUP,VK_F10) || !wait(false)
        || value(L"RenderScale") != 1) return false;
    std::puts("F10 discarded changes and returned to the same game window");
    if (!open(VK_ESCAPE) || !click(971,386) || !click(750,470) || !click(405,565) || !click(892,565)
        || !click(935,318) // Superwide now, including its own F11 slot
        || !click(110,263) || !click(853,500) // Controls and steering dead zone
        || !click(559,65) || !click(607,310) || !send(WM_KEYDOWN,'T') // Keyboard, throttle
        || !click(120,418) || !click(671,455) // Audio, 50%
        || !click(120,490) || !click(600,530) // Recording off next launch
        || !click(961,682) || !wait(false)) return false;
    if (value(L"Fullscreen") != 1 || value(L"RenderScale") != 2 || value(L"VSync") != 0 ||
        value(L"ShowFPS") != 1 || value(L"Widescreen") != 2 || value(L"DeadZone") != 20 ||
        value(L"Key11") != 'T' || value(L"Volume") != 50 || value(L"RecordGameplay") != 0) return false;
    if (!open(VK_F10)) return false;
    RECT size{};
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetClientRect(found.game,&size) ||
        !GetMonitorInfoW(MonitorFromWindow(found.game,MONITOR_DEFAULTTONEAREST),&monitor) ||
        size.right != monitor.rcMonitor.right-monitor.rcMonitor.left ||
        size.bottom != monitor.rcMonitor.bottom-monitor.rcMonitor.top) return false;
    if (!click(625,450) || !send(WM_KEYDOWN,VK_ESCAPE) || !send(WM_KEYUP,VK_ESCAPE) ||
        !wait(false) || value(L"RenderScale") != 2)
        return false;
    if (!open(VK_ESCAPE) || !click(790,386) || !click(961,682) || !wait(false) || value(L"Fullscreen") != 0)
        return false;
    // The dialog can close before SDL applies the saved size. Check the
    // actual game client, independently of the camera and settings.ini.
    auto windowed = [&](int units) {
        for (int i = 0; i < 80; ++i) {
            if (!GetClientRect(found.game,&size)) return false;
            if (size.bottom > 0 && size.right * 9 == size.bottom * units) {
                std::printf("Windowed %ld x %ld\n",size.right,size.bottom);
                return true;
            }
            Sleep(50);
        }
        std::fprintf(stderr,"Expected %d:9 window, got %ld x %ld\n",units,size.right,size.bottom);
        return false;
    };
    auto view = [&](int x, int units) {
        return open(VK_F10) && click(x,318) && click(961,682) && wait(false) && windowed(units);
    };
    if (!windowed(32) || !view(680,16) || !view(425,12) || !view(935,32)) return false;
    std::puts("In-game display, controls, volume, next-launch preferences and Esc passed");
    return true;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2 || argc > 3) return 2;
    const std::wstring mode = argc == 3 ? argv[2] : L"";
    const bool settings = mode == L"settings";
    const bool managed = mode == L"managed";
    const bool shared = mode == L"shared";
    const bool quick = settings || mode == L"quick-recording";
    const bool driver = mode == L"driver";
    const bool gamepad = mode == L"gamepad";
    const bool superwide = mode == L"superwide";
    const bool intro = mode == L"intro";
    const bool toggle = quick || intro || mode == L"toggle-recording";
    if (!managed && !shared && !driver && !gamepad && !toggle && !superwide && mode != L"" && mode != L"--launcher" && mode != L"--play" && mode != L"skip") return 2;
    const auto exe = std::filesystem::absolute(argv[1]);
    if (exe.filename() != L"F355.exe" || !std::filesystem::exists(exe)) return 2;
    // The hotkey check writes a new default slot. Never use an existing profile.
    const auto home = (managed || shared) ? exe.parent_path() / L"recompdata" : exe.parent_path();
    const auto saves = home / L"saves";
    if (driver && std::filesystem::exists(home / L"recompdata")) return 14;
    if (managed && (std::filesystem::exists(saves) || std::filesystem::exists(home / L"screenshots") ||
                    std::filesystem::exists(exe.parent_path() / L"settings.ini"))) return 14;
    if (managed) {
        if (!SetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", home.c_str())) return 3;
    } else {
        for (auto key : {L"RECOMPLAUNCHER_DATA", L"RECOMPLAUNCHER", L"RECOMPLAUNCHER_VERSION"})
            if (!SetEnvironmentVariableW(key, nullptr) && GetLastError() != ERROR_ENVVAR_NOT_FOUND) return 3;
    }
    if ((driver || gamepad || settings || intro) && std::filesystem::exists(exe.parent_path() / L"settings.ini")) return 14;
    if ((driver || gamepad || quick || superwide || intro) && (std::filesystem::exists(saves) ||
                  std::filesystem::exists(exe.parent_path() / L"recordings"))) return 14;
    wchar_t cwd[MAX_PATH];
    if (!GetWindowsDirectoryW(cwd, MAX_PATH) || !SetEnvironmentVariableW(L"PATH", L"")) return 3;
    SetEnvironmentVariableW(L"PYTHONHOME", nullptr);
    SetEnvironmentVariableW(L"PYTHONPATH", nullptr);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESHOWWINDOW;
    startup.StartupInfo.wShowWindow = SW_HIDE;
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> storage(size);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    DWORD policy = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size)
        || !UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY,
                                      &policy, sizeof(policy), nullptr, nullptr)) return 4;
    PROCESS_INFORMATION child{};
    std::wstring command = L"\"" + exe.wstring() + L"\"";
    if (driver || gamepad || toggle || superwide) command += L" --launcher";
    else if (!managed && !shared && mode != L"skip") command += L" " + mode;
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, EXTENDED_STARTUPINFO_PRESENT,
                        nullptr, cwd, &startup.StartupInfo, &child)) {
        std::fprintf(stderr, "Launch failed (%lu)\n", GetLastError());
        return 5;
    }
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    CloseHandle(child.hThread);
    std::printf("Launched PID %lu with child processes disabled and an empty PATH\n", child.dwProcessId);
    std::fflush(stdout);
    Window found{child.dwProcessId};
    for (int i = 0; i < 200 && !found.game && !found.launcher; ++i) {
        if (WaitForSingleObject(child.hProcess, 50) != WAIT_TIMEOUT) return 6;
        EnumWindows(findWindow, reinterpret_cast<LPARAM>(&found));
    }
    const bool direct = managed || shared || mode == L"--play" || mode == L"skip";
    if (direct ? !found.game : !found.launcher) {
        if (found.launcher) PostMessageW(found.launcher, WM_CLOSE, 0, 0);
        if (found.game) PostMessageW(found.game, WM_CLOSE, 0, 0);
        return 11;
    }
    if (found.launcher) {
        // A hidden window need not receive WM_PAINT before the first key.
        SendMessageW(found.launcher, WM_PAINT, 0, 0);
        auto ini = exe.parent_path() / L"settings.ini";
        auto key = [&](WPARAM vk) { SendMessageW(found.launcher, WM_KEYDOWN, vk, 0); };
        auto choose = [&](int steps) {
            for (int i = 0; i < steps; ++i) key(VK_RIGHT);
            key(VK_RETURN);
            SendMessageW(found.launcher, WM_PAINT, 0, 0);
        };
        RECT client{};
        GetClientRect(found.launcher,&client);
        auto click = [&](int x, int y) {
            LPARAM point = MAKELPARAM(MulDiv(x,client.right,1120),MulDiv(y,client.bottom,732));
            SendMessageW(found.launcher, WM_LBUTTONDOWN, MK_LBUTTON, point);
            SendMessageW(found.launcher, WM_LBUTTONUP, 0, point);
            SendMessageW(found.launcher, WM_PAINT, 0, 0);
        };
        if (driver) {
            choose(1); // Active driver
            choose(1); // Manage profiles, after Default driver
            auto create = [&](const std::wstring& name) {
                click(905,76);
                for (auto c : name) SendMessageW(found.launcher, WM_CHAR, c, 0);
                key(VK_TAB);
                key(VK_RIGHT); // Canada
                key(VK_TAB);
                choose(0);
            };
            create(L"test");
            click(640,653); // Delete driver
            choose(0);     // Cancel by default
            click(640,653);
            key(VK_ESCAPE);
            SendMessageW(found.launcher, WM_PAINT, 0, 0);
            bool cancelled = std::filesystem::is_regular_file(saves / "player-test.sav") &&
                             !std::filesystem::exists(saves / "deleted");
            create(L"craig");
            click(991,170); // Inspect TEST without selecting it
            click(640,653);
            click(910,653); // Confirm by mouse
            bool removed = !std::filesystem::exists(saves / "player-test.sav");
            create(L"test"); // Reuse the name, now active
            bool recreated = std::filesystem::is_regular_file(saves / "player-test.sav");
            choose(4); // Previous, next, new, back, delete
            choose(1); // Confirm by keyboard, leaving CRAIG active
            PostMessageW(found.launcher, WM_CLOSE, 0, 0);
            if (WaitForSingleObject(child.hProcess, 5000) != WAIT_OBJECT_0) return 19;
            DWORD code = 1;
            GetExitCodeProcess(child.hProcess, &code);
            CloseHandle(child.hProcess);
            wchar_t keyName[64]{};
            GetPrivateProfileStringW(L"F355", L"Profile", L"", keyName, 64, ini.c_str());
            return !code && cancelled && removed && recreated && std::wstring(keyName) == L"craig" &&
                   !std::filesystem::exists(saves / "player-test.sav") &&
                   !std::filesystem::exists(saves / "deleted") &&
                   std::filesystem::is_regular_file(saves / "player-craig.sav") ? 0 : 20;
        }
        if (gamepad) {
            choose(2); // Settings
            choose(1); // Controls
            click(853,500); // Steering dead zone, halfway to 40%
            key(VK_RIGHT);
            click(488,576); // Button mapping
            click(577,298); choose(1); // Right stick
            click(577,378); choose(1); // LT for throttle
            click(576,534); choose(1); // Swap A and B
            click(990,534); key(VK_ESCAPE); // Dismiss Start picker
            SendMessageW(found.launcher, WM_PAINT, 0, 0);
            click(346,197); // Back
            click(945,570); // Advanced
            click(487,400); key(VK_RIGHT);
            click(487,498); key(VK_RIGHT);
            click(487,596); key(VK_LEFT);
            click(559,65); // Keyboard reset must leave the gamepad alone
            click(981,62);
            click(971,683); // Save
            auto value = [&](const wchar_t* name) { return GetPrivateProfileIntW(L"F355",name,999,ini.c_str()); };
            if (value(L"DeadZone") != 21 || value(L"SteeringSensitivity") != 51 ||
                value(L"ThrottleDeadZone") != 21 || value(L"BrakeDeadZone") != 19 ||
                value(L"SwapTriggers") != 1 || value(L"RightStick") != 1 ||
                value(L"PadButton0") != 1 || value(L"PadButton1") != 0 || value(L"PadButton4") != 6) {
                PostMessageW(found.launcher, WM_CLOSE, 0, 0);
                return 21;
            }
            choose(2); choose(1);
            click(981,62); // Reset gamepad
            click(723,683); // Cancel
            if (value(L"DeadZone") != 21 || value(L"PadButton0") != 1) {
                PostMessageW(found.launcher, WM_CLOSE, 0, 0);
                return 22;
            }
            std::puts("Gamepad mapping, calibration, keyboard reset, save and cancel passed");
        }
        if (superwide) {
            choose(2); // Settings
            choose(6); // 32:9 Superwide, after the four sections
            choose(2); // Fullscreen
            choose(2); // 3414 x 960
            choose(3); // Limit to screen size
            choose(4); // Save changes
            if (GetPrivateProfileIntW(L"F355", L"Widescreen", 0, ini.c_str()) != 2 ||
                GetPrivateProfileIntW(L"F355", L"Fullscreen", 0, ini.c_str()) != 1 ||
                GetPrivateProfileIntW(L"F355", L"FitSuperwide", 0, ini.c_str()) != 1 ||
                GetPrivateProfileIntW(L"F355", L"RenderScale", 0, ini.c_str()) != 2) {
                PostMessageW(found.launcher, WM_CLOSE, 0, 0);
                return 18;
            }
            std::puts("Selected 32:9 fullscreen, 3414 x 960 limited to the visible area");
        }
        if (toggle) {
            auto enabled = [&] { return GetPrivateProfileIntW(L"F355", L"RecordGameplay", 0, ini.c_str()); };
            auto movie = [&] { return GetPrivateProfileIntW(L"F355", L"PlayIntro", 0, ini.c_str()); };
            auto before = enabled();
            choose(2); // Settings
            choose(3); // Launcher
            if (intro) choose(2); // Play intro
            choose(intro ? 1 : 3); // Record sessions for diagnostics
            if (enabled() != before || (intro && movie())) {
                PostMessageW(found.launcher, WM_CLOSE, 0, 0);
                return 13;
            }
            choose(2); // Save changes and return to Play
            if (enabled() != 1u - before || (intro && !movie())) {
                PostMessageW(found.launcher, WM_CLOSE, 0, 0);
                return 13;
            }
            std::printf("Record gameplay set to %u\n", enabled());
        }
        if (!PostMessageW(found.launcher, WM_KEYDOWN, VK_RETURN, 0)) return 12;
        std::puts("Selected Play in the integrated launcher");
    }
    if (WaitForSingleObject(child.hProcess, (managed || shared) ? 6000 : 41000) != WAIT_TIMEOUT) return 6;
    found.game = nullptr;
    EnumWindows(findWindow, reinterpret_cast<LPARAM>(&found));
    if (!found.game) return 7;
    const auto ini = home / L"settings.ini";
    if (shared) {
        RECT client{};
        GetClientRect(found.game, &client);
        std::printf("Direct launch without RecompLauncher, client %ld x %ld\n",client.right,client.bottom);
    }
    if (managed) {
        const LPARAM bits = 1 | (MapVirtualKeyW(VK_F9,MAPVK_VK_TO_VSC) << 16);
        PostMessageW(found.game, WM_KEYDOWN, VK_F9, bits);
        PostMessageW(found.game, WM_KEYUP, VK_F9, bits | 0xc0000000);
        Sleep(500);
    }
    if ((settings || managed) && !inGameSettings(found,ini,false,managed)) {
        if (found.settings) PostMessageW(found.settings,WM_CLOSE,0,0);
        PostMessageW(found.game,WM_CLOSE,0,0);
        return 23;
    }
    if (superwide) {
        RECT size{};
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (!GetClientRect(found.game, &size) ||
            !GetMonitorInfoW(MonitorFromWindow(found.game, MONITOR_DEFAULTTONEAREST), &monitor) ||
            size.right != monitor.rcMonitor.right - monitor.rcMonitor.left ||
            size.bottom != monitor.rcMonitor.bottom - monitor.rcMonitor.top) {
            PostMessageW(found.game, WM_CLOSE, 0, 0);
            return 19;
        }
        std::printf("Fullscreen client %ld x %ld\n", size.right, size.bottom);
    }
    bool resumed = false;
    if (quick) {
        auto key = [&](UINT vk) {
            const LPARAM bits = 1 | (MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) << 16);
            return PostMessageW(found.game, WM_KEYDOWN, vk, bits)
                && PostMessageW(found.game, WM_KEYUP, vk, bits | 0xc0000000);
        };
        const auto slot = saves / (settings ? L"quick-default.32x9.f355state" : L"quick-default.f355state");
        key('F');
        for (unsigned i = 0; i < 6 && !std::filesystem::exists(slot); ++i) {
            if (!key(VK_F11) || WaitForSingleObject(child.hProcess, 2000) != WAIT_TIMEOUT) break;
        }
        if (std::filesystem::exists(slot)) {
            key('F');
            resumed = key(VK_F12) && WaitForSingleObject(child.hProcess, 3000) == WAIT_TIMEOUT;
        }
    }
    if (settings || managed) {
        if (!inGameSettings(found,ini,true)) {
            if (found.settings) PostMessageW(found.settings,WM_CLOSE,0,0);
            PostMessageW(found.game,WM_CLOSE,0,0);
            return 24;
        }
    } else if (!PostMessageW(found.game, WM_CLOSE, 0, 0)) return 7;
    if (WaitForSingleObject(child.hProcess, 20000) != WAIT_OBJECT_0) return 8;
    DWORD code = 1;
    if (!GetExitCodeProcess(child.hProcess, &code)) return 9;
    CloseHandle(child.hProcess);
    std::printf("Closed F355 Challenge normally. Exit code %lu\n", code);
    if (settings && GetPrivateProfileIntW(L"F355",L"RenderScale",0,ini.c_str()) != 2) return 25;
    if (quick && code == 0) {
        // A recording switches to F355RC02 only after a successful restore.
        if (!resumed) return 15;
        const auto directory = exe.parent_path() / L"recordings";
        if (!std::filesystem::is_directory(directory)) return 16;
        for (auto& f : std::filesystem::directory_iterator(directory)) {
            if (f.path().extension() != L".f355rec") continue;
            char tag[8];
            std::ifstream input(f.path(), std::ios::binary);
            if (input.read(tag, sizeof(tag)) && std::string(tag, 8) == "F355RC02") return 0;
        }
        return 17;
    }
    return code == 0 ? 0 : 10;
}
