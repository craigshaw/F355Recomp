// SPDX-License-Identifier: GPL-2.0-or-later
#include "display.h"
#include "pacing.h"
#include "overlay.h"
#include "hw/pvr/Renderer_if.h"
#include "ui/imgui_driver.h"
#include "wsi/context.h"
#include "oslib/oslib.h"

namespace f355::desktop {
void configure(const app::Desktop&, const app::SessionPaths&);
void open(const app::Desktop&);
void pump();
void close();
}

u32 MainFrameCount;
namespace {
bool presenting, resetRenderer, rendererReady;
}

void mainui_reinit() { resetRenderer = true; }
void mainui_stop() { presenting = false; }

namespace f355::display {
void open(const app::Desktop& options, const app::SessionPaths& paths, bool test) {
    checking = test;
    showCounter = options.showFPS;
    desktop::configure(options, paths);
    desktop::open(options);
    try {
        attachOverlay();
        os_InstallFaultHandler();
    } catch (...) {
        desktop::close();
        throw;
    }
}
void begin() {
    if (!rend_init_renderer()) throw FlycastException("Cannot start F355 renderer");
    rendererReady = presenting = true;
}
bool pump() {
    if (!presenting) return false;
    desktop::pump();
    if (!presenting) return false;
    if (resetRenderer || !imguiDriver) {
        resetRenderer = false;
        end();
        switchRenderApi();
        begin();
    }
    return true;
}
void present() {
    ++MainFrameCount;
    settings.input.fastForwardMode = !av::paceOutput;
    if (imguiDriver) {
        try { imguiDriver->present(); }
        catch (const FlycastException&) { resetRenderer = true; }
    }
}
void counter(bool enabled) { displayCounter(enabled); }
void end() {
    if (rendererReady) {
        rendererReady = false;
        rend_term_renderer();
    }
}
void close() {
    os_UninstallFaultHandler();
    desktop::close();
}
} // namespace f355::display
