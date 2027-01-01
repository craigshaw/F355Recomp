// SPDX-License-Identifier: GPL-2.0-or-later
// The installed game has one SDL window. The renderer owns the swap chain
// and ImGui backend. The integrated F355 launcher owns settings and input.
#include "types.h"
#include "../../app/desktop.h"
#include "../../presentation/view.h"
#include "../../presentation/force_meter.h"
#include <cstdio>
#include "ui/imgui_driver.h"
#include "ui/mainui.h"
#include "wsi/context.h"
#include "oslib/oslib.h"
#include "stdclass.h"
#include <SDL.h>
#include <SDL_syswm.h>
#include <algorithm>
#include "cfg/option.h"
#include "rend/CustomTexture.h"
#include "util/worker_thread.h"
#include "../../av/display.h"

extern "C" int SDLCALL f355Event(SDL_Event*);
std::unique_ptr<ImGuiDriver> imguiDriver;

namespace {
SDL_Window* window;
f355::app::Desktop options;
bool fullscreen;
f355::app::SessionPaths session;
}

namespace f355::desktop {
std::string currentNotice();
void openLog(const std::filesystem::path&);
}

static HWND nativeHwnd() {
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!window || !SDL_GetWindowWMInfo(window, &info)) return nullptr;
    return info.info.win.window;
}

static bool setFullscreen(bool enabled) {
    if (enabled != fullscreen && SDL_SetWindowFullscreen(window, enabled ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0))
        return false;
    fullscreen = enabled;
    SDL_ShowCursor(fullscreen ? SDL_DISABLE : SDL_ENABLE);
    return true;
}

static f355::presentation::Size windowSizeForDisplay(int display) {
    float dpi;
    const float scale = !SDL_GetDisplayDPI(display, &dpi, nullptr, nullptr) && dpi > 0 ? dpi / 96.f : 1.f;
    SDL_Rect work{};
    SDL_GetDisplayUsableBounds(display, &work);
    return f355::presentation::windowSize({options.width,options.height},scale,{work.w,work.h});
}

#ifdef F355_BACKEND
void* f355::display::nativeWindow() { return nativeHwnd(); }
bool f355::display::fullscreen() { return ::fullscreen; }
bool f355::display::apply(const app::Desktop& requested) {
    // The game worker is joined. The next scene picks up the new target
    // dimensions, and the normal SDL resize events update the swap chain.
    const bool viewChanged = requested.width != options.width || requested.height != options.height;
    options = requested;
    config::RenderResolution = requested.resolution;
    config::VSync = requested.vsync;
    if (!setFullscreen(requested.fullscreen)) return false;
    if (viewChanged) {
        // In desktop fullscreen SDL updates the restore rectangle only,
        // so returning to windowed with Alt+Enter uses the new view too.
        const int display = std::max(0, SDL_GetWindowDisplayIndex(window));
        const auto size = windowSizeForDisplay(display);
        if (!requested.fullscreen && (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED))
            SDL_RestoreWindow(window);
        SDL_SetWindowSize(window, size.width, size.height);
        const int center = SDL_WINDOWPOS_CENTERED_DISPLAY(display);
        SDL_SetWindowPosition(window, center, center);
    }
    return true;
}
int f355::display::superwideHeight(int selected) {
    // The render thread updates these metrics on resize, Alt+Enter and
    // monitor changes. No per-frame window system query is needed.
    return options.fitSuperwide
        ? presentation::fittedSuperwideHeight(selected, settings.display.width, settings.display.height)
        : selected;
}
#else
HWND getNativeHwnd() { return nativeHwnd(); }
#endif

bool sdl_update_display_metrics(SDL_Window* w, u32 flags) {
    int width, height;
    SDL_GetWindowSize(w, &width, &height);
    if (!width || !height) return false;
    auto& d = settings.display;
    const float previous = d.dpi;
    d.width = width;
    d.height = height;
    if (flags & SDL_WINDOW_OPENGL) SDL_GL_GetDrawableSize(w, &d.width, &d.height);
    d.pointScale = float(d.width) / width;
    const int display = SDL_GetWindowDisplayIndex(w);
    float dpi;
    if (!SDL_GetDisplayDPI(display, &dpi, nullptr, nullptr) && dpi > 0) d.dpi = dpi;
    SDL_DisplayMode mode{};
    if (!SDL_GetDesktopDisplayMode(display, &mode))
        d.refreshRate = float(std::max(60, mode.refresh_rate + (mode.refresh_rate % 10 == 9)));
    return previous != d.dpi;
}

// Both WSI backends call this on initialization and renderer recovery.
bool sdl_recreate_window(u32 flags) {
    auto [w,h] = windowSizeForDisplay(0);
    if (window) {
        if (!fullscreen) SDL_GetWindowSize(window, &w, &h);
        SDL_DestroyWindow(window);
    }
    flags |= SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    window = SDL_CreateWindow("F355 Challenge", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, flags);
    if (!window) return false;
    sdl_update_display_metrics(window, flags);
    void* target = (flags & SDL_WINDOW_OPENGL) ? static_cast<void*>(window) : nativeHwnd();
    if (!target) return false;
    GraphicsContext::Instance()->setWindow(target);
    SDL_ShowCursor(fullscreen ? SDL_DISABLE : SDL_ENABLE);
    return true;
}

namespace f355::desktop {
void close() {
    termRenderApi();
    SDL_DestroyWindow(window);
    window = nullptr;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    ImGui::DestroyContext();
}
void open(const app::Desktop& requested) {
    options = requested;
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
    if (SDL_InitSubSystem(SDL_INIT_VIDEO)) throw FlycastException(SDL_GetError());
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    fullscreen = options.fullscreen;
    try { initRenderApi(); }
    catch (...) { close(); throw; }
}
void pump() {
    // SDL handles WM_CLOSE, but a thread quit has no window to dispatch to.
    MSG message;
    if (PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE)) {
        mainui_stop();
        return;
    }
    SDL_Event event;
    while (f355Event(&event)) {
        if (event.type == SDL_QUIT) {
            mainui_stop();
            return;
        }
        if (event.type == SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym == SDLK_RETURN
                && (event.key.keysym.mod & KMOD_ALT)) {
            setFullscreen(!fullscreen);
        }
        if (event.type == SDL_DROPFILE || event.type == SDL_DROPTEXT) SDL_free(event.drop.file);
        if (event.type != SDL_WINDOWEVENT || event.window.windowID != SDL_GetWindowID(window)) continue;
        switch (event.window.event) {
        case SDL_WINDOWEVENT_SIZE_CHANGED:
        case SDL_WINDOWEVENT_RESTORED:
        case SDL_WINDOWEVENT_DISPLAY_CHANGED:
            if (sdl_update_display_metrics(window, SDL_GetWindowFlags(window))) gui_updateStyle();
            GraphicsContext::Instance()->resize();
            break;
        case SDL_WINDOWEVENT_FOCUS_GAINED:
            if (fullscreen) SDL_ShowCursor(SDL_DISABLE);
            break;
        case SDL_WINDOWEVENT_FOCUS_LOST: SDL_ShowCursor(SDL_ENABLE); break;
        case SDL_WINDOWEVENT_CLOSE: mainui_stop(); return;
        }
    }
}
} // namespace f355::desktop

void gui_updateStyle() {
    auto& io = ImGui::GetIO();
    if (io.Fonts->Fonts.empty()) {
        ImFontConfig font;
        font.SizePixels = 20.f;
        io.Fonts->AddFontDefault(&font);
    }
    io.FontGlobalScale = std::max(1.f, settings.display.dpi / 96.f);
}

static void drawForceMeter(const f355::presentation::ForceMeter& m, const ImVec2& display) {
    if (!m.visible) return;
    const auto draw = ImGui::GetForegroundDrawList();
    const float h = std::min(display.x/49.f, std::clamp(display.y/72.f,14.f,24.f));
    using Feedback = f355::presentation::ForceMeter::Feedback;
    const bool normal = m.feedback==Feedback::normal;
    const float centre = display.x*.5f-4.5f*h, half = (normal ? 18.5f : 7.f)*h, y = h*.8f;
    const float pedals = centre+half+h;
    const auto background = IM_COL32(14,17,23,224);
    draw->AddRectFilled({pedals,y-.35f*h},{pedals+8.5f*h,y+3.15f*h},background,h*.28f);
    auto pedal = [&](float x, const char* label, unsigned input, ImU32 colour) {
        const float base = y+2.8f*h, top = base-2.8f*h*input/65535.f;
        draw->AddRectFilled({x,y},{x+.72f*h,base},IM_COL32(76,84,96,255));
        if (input) draw->AddRectFilled({x,top},{x+.72f*h,base},colour);
        for (int i=1;i<4;++i) {
            const float mark = y+i*.7f*h;
            draw->AddLine({x,mark},{x+.72f*h,mark},background);
        }
        char value[8];
        // Make a light pedal touch visible. Reserve 100% for full travel.
        const unsigned percent = input*100u/65535u;
        std::snprintf(value,sizeof(value),"%u%%",percent);
        draw->AddText(ImGui::GetFont(),h,{x+1.f*h,y+.25f*h},colour,label);
        draw->AddText(ImGui::GetFont(),h,{x+1.f*h,y+1.45f*h},IM_COL32_WHITE,input && !percent ? "<1%" : value);
    };
    pedal(pedals+.55f*h,"BRK",m.brake,IM_COL32(255,108,97,255));
    pedal(pedals+4.6f*h,"THR",m.throttle,IM_COL32(80,221,156,255));
    const auto teal = IM_COL32(78,227,190,255), red = IM_COL32(255,93,88,255);
    const auto gold = IM_COL32(255,201,86,255);
    const auto colour = m.clipped ? red : m.active ? teal : gold;
    draw->AddRectFilled({centre-half-h*.6f,y-h*.35f},{centre+half+h*.6f,y+3.15f*h},
                        background,h*.28f);
    char text[36];
    const auto font = ImGui::GetFont();
    constexpr float pi = 3.14159265f;
    if (m.feedback==Feedback::locked) {
        const float size = .94f*h;
        const char* title = "FFB LOCKED";
        const char* action = "RESTART GAME";
        const float titleW = font->CalcTextSizeA(size,1000.f,0.f,title).x;
        const float actionW = font->CalcTextSizeA(size,1000.f,0.f,action).x;
        const float left = centre-(titleW+actionW+2.3f*h)*.5f;
        const float cx = left+.4f*h;
        draw->PathArcTo({cx,y+.405f*h},.225f*h,pi,2*pi,18);
        draw->PathStroke(red,0,.117f*h);
        for (float dx : {-.225f,.225f})
            draw->AddLine({cx+dx-.5f,y+.365f*h},{cx+dx-.5f,y+.55f*h},red,.115f*h);
        draw->AddRectFilled({cx-.4f*h,y+.46f*h},{cx+.4f*h,y+1.02f*h},red,.09f*h);
        draw->AddCircleFilled({cx,y+.68f*h},.086f*h,background);
        draw->AddRectFilled({cx-1,y+.68f*h},{cx+1,y+.86f*h},background);
        draw->AddText(font,size,{left+1.13f*h,y},red,title);
        const float rule = left+1.73f*h+titleW;
        draw->AddLine({rule,y+.18f*h},{rule,y+.91f*h},IM_COL32(94,102,117,255));
        draw->AddText(font,size,{left+2.3f*h+titleW,y},IM_COL32(230,234,240,255),action);
    } else if (m.feedback==Feedback::recovering) {
        const char* title = "FFB RECOVERING";
        const float width = font->CalcTextSizeA(h,1000.f,0.f,title).x;
        const float cx = centre-width*.5f-.22f*h, cy = y+.57f*h;
        draw->PathArcTo({cx,cy},.36f*h,.03f*pi,1.70f*pi,24);
        draw->PathStroke(gold,0,.12f*h);
        draw->AddTriangleFilled({cx+.39f*h,cy-.10f*h},{cx+.39f*h,cy-.53f*h},
                                {cx-.04f*h,cy-.10f*h},gold);
        draw->AddText(font,h,{cx+.84f*h,y},gold,title);
    } else if (normal) {
        std::snprintf(text,sizeof(text),"%s %3d%%",m.clipped ? "CLIP" : "FFB",
                      (std::abs(m.command)+50)/100);
        if (m.limit<100 && !m.clipped && m.active)
            std::snprintf(text,sizeof(text),"CAP %d%%",m.limit);
        auto label = [&](float offset, ImU32 tint) {
            draw->AddText(ImGui::GetFont(),h,{centre-half+offset*h,y},tint,text);
        };
        label(0,colour);
        constexpr const char* names[] = {"GAIN","ROAD","KERB","IMPACT","DAMP"};
        // Leave room for "CLIP 100%" and the longer "IMPACT 100%" label.
        constexpr float columns[] = {5.9f,12.f,18.1f,24.2f,31.4f};
        for (int i=0;i<5;++i) {
            std::snprintf(text,sizeof(text),"%s %d%%",names[i],m.percent[i]);
            const float offset = columns[i];
            label(offset,IM_COL32_WHITE);
            if (i==2 && m.kerb) {
                const float x = centre-half+offset*h;
                draw->AddLine({x,y+1.03f*h},{x+4.6f*h,y+1.03f*h},teal,2.f);
            }
        }
    }

    // Force fills from centre. The steering pointer sits below the
    // same scale, so it stays visible even when the two coincide.
    const bool twoRows = m.feedback!=Feedback::off;
    const float bar = y+(twoRows ? 1.25f : 1.62f)*h, bottom = bar+.23f*h;
    const auto silver = IM_COL32(191,200,213,255);
    draw->AddRectFilled({centre-half,bar},{centre+half,bottom},IM_COL32(86,95,109,255));
    if ((normal || m.feedback==Feedback::recovering) && m.command) {
        const float end = centre + half*m.command/10000.f;
        draw->AddRectFilled({std::min(centre,end),bar},{std::max(centre,end),bottom},colour);
    }
    for (int i : {-1,1}) {
        const float x = centre+half*i*.5f;
        draw->AddLine({x,bar},{x,bottom},silver);
    }
    draw->AddLine({centre,bar-.1f*h},{centre,bottom+.1f*h},IM_COL32_WHITE,2.f);
    const float x = centre+half*m.steeringFraction();
    draw->AddTriangleFilled({x,bottom},{x-.35f*h,bottom+.46f*h},{x+.35f*h,bottom+.46f*h},gold);
    const int percent = m.steeringPercent();
    std::snprintf(text,sizeof(text),"STEER %3d%%%s",std::abs(percent),percent<0 ? " L" : percent>0 ? " R" : "  ");
    const float size = .92f*h, width = font->CalcTextSizeA(size,1000.f,0.f,text).x;
    const float row = y+(twoRows ? 1.98f : .32f)*h;
    draw->AddText(font,size,{centre-width*.5f,row},gold,text);
    draw->AddText(font,size,{centre-half,row},silver,"L");
    draw->AddText(font,size,{centre+half-.5f*h,row},silver,"R");
}

void gui_display_osd() {
    imguiDriver->newFrame();
    auto& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(float(settings.display.width), float(settings.display.height));
    ImGui::NewFrame();
    drawForceMeter(f355::presentation::forceMeter,io.DisplaySize);
    {
        if (const auto notice = f355::desktop::currentNotice(); !notice.empty()) {
            const auto text = notice.c_str();
            const auto size = ImGui::CalcTextSize(text);
            const float x = (io.DisplaySize.x - size.x) * .5f, y = io.DisplaySize.y - size.y - 36;
            auto draw = ImGui::GetForegroundDrawList();
            draw->AddRectFilled({x - 16, y - 8}, {x + size.x + 16, y + size.y + 8},
                                IM_COL32(17, 18, 21, 224), 4.f);
            draw->AddText({x, y}, IM_COL32_WHITE, text);
        }
    }
    ImGui::Render(); // also invokes the launcher's FPS hook
    imguiDriver->renderDrawData(ImGui::GetDrawData(), false);
}

namespace f355::desktop {
void configure(const app::Desktop& options, const app::SessionPaths& paths) {
    session = paths;
    config::RendererType = RenderType::DirectX11;
    config::RenderResolution = options.resolution;
    config::VSync = options.vsync;
#ifndef F355_BACKEND
    config::AudioVolume.set(options.volume);
#endif
    openLog(paths.run);
}
} // namespace f355::desktop

namespace hostfs {
std::string getShaderCachePath(const std::string& file) {
    return session.shaderCache(file).u8string();
}
}

// Renderer capability query. The offline profile uses installed textures.
CustomTexture custom_texture;
CustomTexture::~CustomTexture() = default;
bool CustomTexture::enabled() { return false; }
void CustomTexture::loadCustomTextureAsync(BaseTextureCacheData*) {
    throw FlycastException("F355 texture replacement is disabled");
}

// No light guns or synchronized multiplayer sessions.
s32 mo_x_abs[4]{}, mo_y_abs[4]{};
namespace ggpo {
bool active() { return false; }
void endOfFrame() {}
}
