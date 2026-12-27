// SPDX-License-Identifier: GPL-2.0-or-later
// Desktop presentation adapter for the fixed F355 session. Keep SDL,
// the D3D renderer and its ImGui overlay. No content browser or game loader.
#include "f355_session.h"
#include "f355_trace.h"
#include "hw/pvr/Renderer_if.h"
#include "oslib/oslib.h"
#ifndef F355_NATIVE_DEVICES
#include "cfg/cfg.h"
#include "cfg/option.h"
#include "log/LogManager.h"
#include "ui/gui.h"
#endif
#include "ui/imgui_driver.h"
#include "ui/mainui.h"
#include "wsi/context.h"
#include <exception>

#ifdef F355_NATIVE_DEVICES
#include "../../app/desktop.h"
namespace f355::desktop {
void configure(const app::Desktop& options, const app::SessionPaths& paths);
void open(const app::Desktop& options);
void pump();
void close();
}
#endif

u32 MainFrameCount = 0;
namespace {
bool presenting = false, resetRenderer = false;
std::string gameIndex;
std::exception_ptr failure;

void rememberFailure() {
    if (!failure) failure = std::current_exception();
}

void initRenderer() {
    if (!rend_init_renderer()) throw FlycastException("Cannot start F355 renderer");
}
}

#ifndef F355_NATIVE_DEVICES
int openF355Window(const std::string& index) {
    gameIndex = index;
    config::Settings::instance().reset();
    LogManager::Shutdown();
    const bool configured = config::open();
    LogManager::Init();
    if (!configured) throw FlycastException("Cannot read F355 session settings");
    config::Settings::instance().load(false);
    gui_init();
    gui_setState(GuiState::Closed);
    os_CreateWindow();
    os_SetupInput();
    return 0;
}

#endif

static void present(bool start) {
    bool rendererReady = false;
    try {
        initRenderer();
        rendererReady = true;
        f355::session.loadGame(gameIndex.c_str());
        f355::session.start();
        presenting = start;
        while (presenting && !f355trace::stopRequested()) {
#ifdef F355_NATIVE_DEVICES
            f355::desktop::pump();
#else
            os_DoEvents();
            os_UpdateInputState();
#endif
            if (!presenting) break;
            if (resetRenderer || !imguiDriver) {
                resetRenderer = false;
                rendererReady = false;
                rend_term_renderer();
                switchRenderApi();
                initRenderer();
                rendererReady = true;
            }
            if (f355::session.render()) {
                ++MainFrameCount;
                if (imguiDriver) {
                    try { imguiDriver->present(); }
                    catch (const FlycastException&) { resetRenderer = true; }
                }
            }
        }
    } catch (...) {
        rememberFailure();
    }
    try { f355::session.stop(); } catch (...) { rememberFailure(); }
    if (rendererReady) rend_term_renderer();
}
void mainui_reinit() { resetRenderer = true; }
void mainui_stop() { presenting = false; }
#ifdef F355_NATIVE_DEVICES
// SDL_main already owns the session and the UTF-8 command line. Bring up
// the video fault handler before the first render and keep it through
// device teardown, including the exception path.
void runF355Window(const f355::app::Desktop& options, const f355::app::SessionPaths& paths,
                   void (*ready)()) {
    gameIndex = paths.index.u8string();
    f355::desktop::configure(options, paths);
    f355::desktop::open(options);
    try {
        ready();
        os_InstallFaultHandler();
        present(true);
    } catch (...) { rememberFailure(); }
    try { f355::session.term(); } catch (...) { rememberFailure(); }
    try { f355::desktop::close(); } catch (...) { rememberFailure(); }
    os_UninstallFaultHandler();
    if (failure) std::rethrow_exception(failure);
}
#else
void mainui_loop(bool start) { present(start); }
void dc_exit() { mainui_stop(); }
void flycast_term() {
    try { f355::session.term(); } catch (...) { rememberFailure(); }
    os_DestroyWindow();
    gui_term();
    os_TermInput();
}
void checkF355Window() {
    if (failure) std::rethrow_exception(failure);
}

// The retained GUI and SDL libraries reference the host's state menus.
// The player-facing F11/F12 commands go through f355::quick exclusively.
bool dc_savestateAllowed() { return false; }
time_t dc_getStateCreationDate(int) { return 0; }
void dc_getStateScreenshot(int, std::vector<u8>& bytes) { bytes.clear(); }
void dc_savestate(int, const u8*, u32) { throw FlycastException("Use F11 for F355 quick save"); }
void dc_loadstate(int) { throw FlycastException("Use F12 for F355 quick resume"); }
void SaveSettings() { /* Settings belong to the launcher. */ }
#endif
