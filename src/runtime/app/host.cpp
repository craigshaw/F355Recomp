// SPDX-License-Identifier: GPL-2.0-or-later
#include <cmath>
#include <SDL.h>
#include "quick.h"
#ifdef F355_MACHINE
#include "settings.h"
#include "../input/wheel_windows.h"
#include "../av/display.h"
#include "../av/graphics.h"
#include "../av/sound.h"
#include <stb_image_write.h>
#include <chrono>
#include <cstdio>
#include <future>
#include <fstream>
namespace {
bool checking, showCounter, settingsRequested, screenshotRequested;
void displayCounter(bool enabled) {
    showCounter = enabled;
    f355::display::counter(enabled);
}
}
#else
#include "../av/overlay.h"
#include <string>

#ifdef F355_NATIVE_DEVICES
#include "desktop.h"
void runF355Window(const f355::app::Desktop&, const f355::app::SessionPaths&, void (*ready)());
#else
extern "C" int f355WindowsHost(int argc, char** argv);
#ifdef F355_NATIVE_CPU
int openF355Window(const std::string& index);
void checkF355Window();
#else
int flycast_init(int argc, char* argv[]);
#endif
#endif
#ifndef F355_NATIVE_DEVICES
namespace { std::string content; }
#endif

#ifdef F355_NATIVE_DEVICES
void f355::app::runDesktop(const Desktop& options, const SessionPaths& paths, const Settings* player) {
    checking = !player;
    showCounter = options.showFPS;
    runF355Window(options, paths, attachOverlay);
}
#else
int f355Initialize(int, char*[]) {
#ifdef F355_NATIVE_CPU
    const int result = openF355Window(content);
#else
    char app[] = "F355.exe";
    char* args[] = {app, content.data(), nullptr};
    const int result = flycast_init(2, args);
#endif
    if (result == 0) attachOverlay();
    return result;
}

int runHardware(int argc, char** argv, std::string index, bool test, bool showFPS) {
    content = std::move(index);
    checking = test;
    showCounter = showFPS;
    const int result = f355WindowsHost(argc, argv);
#ifdef F355_NATIVE_CPU
    checkF355Window();
#endif
    return result;
}

extern "C" SDL_Window* SDLCALL f355Window(const char*, int x, int y, int w, int h, Uint32 flags) {
    return SDL_CreateWindow("F355 Challenge", x, y, w, h, flags);
}

extern "C" void SDLCALL f355Title(SDL_Window* window, const char*) {
    SDL_SetWindowTitle(window, "F355 Challenge");
}

#endif

#endif // F355_MACHINE

// F355 reads XInput and keyboard state independently. Keep window events
// and Alt+Enter. Only interactive sessions accept player shortcuts.
extern "C" int SDLCALL f355Event(SDL_Event* e) {
    if (!e) return SDL_PollEvent(nullptr);
    f355::quick::pump();
    while (SDL_PollEvent(e)) {
#ifdef F355_MACHINE
        if (f355::wheel::live && e->type == SDL_WINDOWEVENT && e->window.event == SDL_WINDOWEVENT_FOCUS_LOST)
            f355::wheel::reset();
        if (f355::wheel::forceEnabled() && e->type == SDL_KEYDOWN && e->key.keysym.sym == SDLK_F8)
            f355::wheel::disarm(true);
        if (!checking && f355::wheel::forceEnabled() && e->type == SDL_KEYDOWN && !e->key.repeat
            && e->key.keysym.sym == SDLK_F7 && (e->key.keysym.mod & KMOD_CTRL)) {
            f355::wheel::toggleForce();
            continue;
        }
        if (!checking && f355::wheel::forceEnabled() && e->type == SDL_KEYDOWN && !e->key.repeat
            && !(e->key.keysym.mod & (KMOD_ALT | KMOD_SHIFT | KMOD_GUI))
            && (e->key.keysym.sym==SDLK_LEFTBRACKET || e->key.keysym.sym==SDLK_RIGHTBRACKET)) {
            f355::wheel::adjustForce((e->key.keysym.mod & KMOD_CTRL)!=0,
                                     e->key.keysym.sym==SDLK_RIGHTBRACKET ? 1 : -1);
            continue;
        }
#endif
        if (e->type == SDL_KEYDOWN || e->type == SDL_KEYUP) {
            if (!checking && e->type == SDL_KEYDOWN && !e->key.repeat && e->key.keysym.sym == SDLK_ESCAPE) {
                e->type = SDL_QUIT;
                return 1;
            }
            if (!checking && e->type == SDL_KEYDOWN && !e->key.repeat &&
                !(e->key.keysym.mod & (KMOD_ALT | KMOD_CTRL | KMOD_SHIFT | KMOD_GUI))) {
                if (e->key.keysym.sym == SDLK_f) displayCounter(!showCounter);
#ifdef F355_MACHINE
                if (e->key.keysym.sym == SDLK_F5 && f355::wheel::live) f355::wheel::toggleOverlay();
                if (e->key.keysym.sym == SDLK_F6) f355::wheel::forceFunctionKey();
                if (e->key.keysym.sym == SDLK_F9) screenshotRequested = true;
                if (e->key.keysym.sym == SDLK_F10) {
                    f355::wheel::disarm();
                    settingsRequested = true;
                }
                if (f355::wheel::live && (e->key.keysym.sym == SDLK_F11 || e->key.keysym.sym == SDLK_F12)) {
                    f355::graphics::notify("Quick slots unavailable during wheel tests", 3000);
                    continue;
                }
#endif
                if (e->key.keysym.sym == SDLK_F11) f355::quick::request(false);
                if (e->key.keysym.sym == SDLK_F12) f355::quick::request(true);
            }
            if (!(e->key.keysym.sym == SDLK_RETURN && (e->key.keysym.mod & KMOD_ALT)))
                continue;
        }
        if ((e->type >= SDL_JOYAXISMOTION && e->type <= SDL_JOYBUTTONUP)
            || (e->type >= SDL_CONTROLLERAXISMOTION && e->type <= SDL_CONTROLLERBUTTONUP))
            continue;
        return 1;
    }
    return 0;
}

#ifdef F355_MACHINE
#include "session.h"
#include "../flycast/debug/f355_trace.h"

namespace f355::app {
static void saveScreenshot(std::vector<graphics::Byte> rgb, int width, int height, SYSTEMTIME t) {
    std::string png;
    auto append = [](void* out, void* data, int size) {
        static_cast<std::string*>(out)->append(static_cast<const char*>(data), size);
    };
    require(stbi_write_png_to_func(append, &png, width, height, 3, rgb.data(), 0), "Cannot encode screenshot");
    const auto dir = executable().parent_path() / "screenshots";
    fs::create_directories(dir);
    char name[48];
    std::snprintf(name, sizeof(name), "F355-%04u%02u%02u-%02u%02u%02u-%03u.png",
        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    publish(dir / name, png, false);
}

static void pumpScreenshot(std::future<void>& writing) {
    try {
        if (writing.valid()) {
            // A second press should capture this frame, even during a slow write.
            if (!screenshotRequested && writing.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return;
            writing.get();
            graphics::notify("Screenshot saved", 1800);
        }
        if (!screenshotRequested) return;
        screenshotRequested = false;
        // Read the last game frame on the render thread at its native size.
        // Only PNG compression and file I/O run in the background.
        std::vector<graphics::Byte> rgb;
        int width = 0, height = 0;
        if (!graphics::frame(rgb, width, height)) {
            graphics::notify("No frame available", 1800);
            return;
        }
        SYSTEMTIME now;
        GetLocalTime(&now);
        writing = std::async(std::launch::async, saveScreenshot, std::move(rgb), width, height, now);
    } catch (const std::exception&) {
        graphics::notify("Could not save screenshot", 3000);
    }
}

static void pauseForSettings(Settings& preferences) {
    session.stop();
    // Prefill session shortcuts and live wheel tuning. Only an explicit
    // Save & resume persists these values or applies any further edits.
    preferences.showFPS = showCounter;
    preferences.fullscreen = display::fullscreen();
    if (wheel::live) wheel::readPreferences(preferences.steeringWheel);
    const int cursor = SDL_ShowCursor(SDL_ENABLE);
    bool changed = false;
    try {
        changed = editSettings(static_cast<HWND>(display::nativeWindow()), preferences);
    } catch (const std::exception& error) {
        graphics::notify(error.what(), 4000);
    }
    // The native dialog can receive the key-up for SDL's opening F10.
    // Otherwise SDL treats the next press as an auto-repeat.
    SDL_ResetKeyboard();
    SDL_ShowCursor(cursor);
    if (changed) {
        if (wheel::live) wheel::applyPreferences(preferences.steeringWheel);
        if (presentation::requestedView != preferences.view) {
            presentation::requestedView = preferences.view;
            quick::waitForScanout();
        }
        const auto live = preferences.desktop(false);
        if (!display::apply(live)) graphics::notify("Could not switch window mode", 4000);
        sound::configure(display::nativeWindow(), live.volume);
        showCounter = live.showFPS;
    }
    input::resumeWindows(preferences.bindings);
    if (wheel::live) wheel::reset();
    displayCounter(showCounter);
    session.start();
}

void runDesktop(const Desktop& options, const SessionPaths& paths, const Settings* player) {
    checking = !player;
    settingsRequested = false;
    screenshotRequested = false;
    Settings preferences = player ? *player : Settings{};
    showCounter = options.showFPS;
    display::open(options, paths, checking);
    std::exception_ptr failure;
    auto cleanup = [&](auto fn) {
        try { fn(); }
        catch (...) { if (!failure) failure = std::current_exception(); }
    };
    try {
        display::begin();
        sound::configure(display::nativeWindow(), options.volume);
        if (player && wheel::live) wheel::start(display::nativeWindow(), paths.run);
        session.loadGame(paths.index.u8string().c_str());
        session.start();
        if (player && player->wheelChoice.enabled && !wheel::live)
            graphics::notify("Saved wheel unavailable - using gamepad and keyboard",5000);
        std::future<void> screenshot;
        while (!f355trace::stopRequested() && display::pump()) {
            if (player && wheel::live) {
                int durationMs;
                if (auto message = wheel::notice(durationMs)) graphics::notify(message, durationMs);
            }
            if (screenshotRequested || screenshot.valid()) pumpScreenshot(screenshot);
            if (settingsRequested && player) {
                settingsRequested = false;
                pauseForSettings(preferences);
                continue;
            }
            if (session.render()) display::present();
        }
    } catch (...) {
        failure = std::current_exception();
    }
    // Join the CPU before releasing the renderer. VRAM protection must
    // remain available until the PVR has been torn down.
    wheel::beginShutdown();
    std::ofstream exitLog;
    if (player && wheel::live) exitLog.open(paths.run / "wheel-exit.txt");
    auto mark = [&](const char* text) {
        if (exitLog.is_open()) exitLog << SDL_GetTicks() << " " << text << std::endl;
    };
    mark("wheel stop requested, stopping CPU");
    cleanup([] { session.stop(); });
    mark("CPU stop returned, joining input");
    if (wheel::live) cleanup(wheel::stop);
    mark("input stop returned, ending display");
    cleanup(display::end);
    mark("ending session");
    cleanup([] { session.term(); });
    mark("closing window");
    cleanup(display::close);
    mark("window closed");
    if (failure) std::rethrow_exception(failure);
}
} // namespace f355::app
#endif
