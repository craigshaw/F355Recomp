// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "home_art.h"
#include "settings.h"
#include "controls.h"
#include "gamepad_art.h"
#include "wheel_view.h"
#include "source_view.h"
#include <functional>

namespace f355::app::ui {
// Use the primary monitor on startup and the game's own monitor during play.
struct DisplayArea {
    presentation::Size screen, work;
    float scale;
    presentation::Size window{};
    presentation::View windowView = presentation::View::wide;

    static DisplayArea measure(HWND owner, const Settings& current) {
        auto previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTOPRIMARY),&monitor);
        auto size = [](RECT r) { return presentation::Size{int(r.right-r.left),int(r.bottom-r.top)}; };
        RECT window{};
        if (owner && !current.fullscreen) GetClientRect(owner,&window);
        const float scale = (owner ? GetDpiForWindow(owner) : GetDpiForSystem())/96.f;
        if (previous) SetThreadDpiAwarenessContext(previous);
        return {size(monitor.rcMonitor),size(monitor.rcWork),scale,size(window),current.view};
    }
    bool keepWindow(const Settings& s) const {
        return window.width && window.height && windowView == s.view;
    }
    presentation::Size client(const Settings& s) const {
        if (s.fullscreen) return screen;
        if (keepWindow(s)) return window;
        const auto desktop = s.desktop(false);
        return presentation::windowSize({desktop.width,desktop.height},scale,work);
    }
    int drivingHeight(const Settings& s) const {
        const auto area = client(s);
        const int h = 480*s.scale;
        return s.superwide() && s.fitSuperwide ?
            presentation::fittedSuperwideHeight(h,area.width,area.height) : h;
    }
    Text explanation(const Settings& s) const {
        const auto area = client(s);
        const int selected = 480*s.scale, actual = drivingHeight(s);
        const int visible = presentation::fittedSuperwideHeight(area.height,area.width,area.height);
        if (actual < selected)
            return L"Renders at " + s.renderSize(actual) + L" to match the visible 32:9 area and save GPU power.";
        if (actual > visible)
            return L"Renders at " + s.renderSize(actual) + L", then scales down to " + s.renderSize(visible) + L".";
        if (actual < visible)
            return L"Renders at " + s.renderSize(actual) + L". The limit only affects sizes above " + s.renderSize(visible) + L".";
        return L"Renders at " + s.renderSize(actual) + L". This already matches the game area.";
    }
};

struct SettingsView {
    enum class Section { display, controls, wheel, audio, launcher, count };
    static constexpr int sections = int(Section::count);
    enum class Command { section, camera, window, resolution, limit, vsync, fps, bind, reset,
                         inputPage, open, choose, test, deadZone, sensitivity, throttleDead, brakeDead,
                         wheelPage, browseWheel, useWheel, enableForce, wheelGain, road, kerb, impact,
                         damping, wheelOverlay, resetWheel, editAxis, captureRange, cancelRange,
                         resetAxis, invertAxis, innerZone, outerZone, rimAction, sourceAction,
                         volume, mute, full, skip, playIntro, record, cancel, save, exitToDesktop };
    static constexpr ARGB background = 0xff17191d, rail = 0xff0b0e10, chip = charcoal;
    static constexpr int left = 307, right = 1082, span = right-left;
    Canvas& c;
    Section section;
    const Settings& draft;
    const Settings& saved;
    const DisplayArea& display;
    int capture;
    const Controls& controls;
    std::function<bool(RectF,Command,int)> registerButton;
    std::function<Text(int)> keyName;
    bool playing = false;
    RectF picker{};

    bool add(RectF rect, Command cmd, int value) {
        if (controls.dropdown >= 0 && cmd != Command::choose) return false;
        return registerButton(rect,cmd,value);
    }

    // Cache both the original lettering and the panoramic Motegi strip once.
    static void artwork(Canvas& bg, const LauncherArt& art) {
        bg.fill({0,0,width,height},background);
        bg.fill({0,0,268,height},rail);
        bg.line(268,0,268,height,divider,1);
        bg.tricolor(35,47);
        auto state = bg.g.Save();
        bg.g.TranslateTransform(35,58);
        Matrix skew;
        skew.Shear(-.21f,0);
        bg.g.MultiplyTransform(&skew);
        bg.label(L"SETTINGS",{0,0,240,50},34,white,false,StringAlignmentNear,L"Arial Black");
        bg.g.Restore(state);
        art.title(bg,{28,644,212,42});
        RectF image{left,74,span,218};
        bg.g.DrawImage(art.image.get(),image,168.f,383.f,1848.f,520.f,UnitPixel);
        // Shade the edge HUD without changing the camera framing.
        std::vector<ARGB> mask(span*218);
        for (int y=0; y<218; ++y) for (int x=0; x<span; ++x) {
            const float u = float(x)/span, v = y/218.f;
            const float side = .4f+.6f*std::clamp((std::min)(u,1-u)/.18f,0.f,1.f);
            const float edge = .55f+.45f*std::clamp((std::min)(v,1-v)/.18f,0.f,1.f);
            const float corner = std::clamp((std::hypot((u-.09f)/.19f,v/.39f)-.58f)/.4f,0.f,1.f);
            mask[y*span+x] = (ARGB(255.5f-255*side*edge*corner)<<24) | 0x0b0e10;
        }
        Bitmap overlay(span,218,span*4,PixelFormat32bppARGB,reinterpret_cast<BYTE*>(mask.data()));
        bg.g.DrawImage(&overlay,image);
    }

    void icon(int i, float x, float y, ARGB color) {
        auto state = c.g.Save();
        c.g.TranslateTransform(x,y);
        Pen p(color,2);
        p.SetLineJoin(LineJoinRound);
        if (i == 0 || i == int(Section::launcher)) {
            c.outline({-12,-9,24,17},color);
            if (i == 0) {
                c.line(0,8,0,12,color); c.line(-5,12,5,12,color);
            } else {
                c.line(-12,-4,12,-4,color);
                Point triangle[]{{-2,-2},{4,2},{-2,6}};
                SolidBrush fill(color);
                c.g.FillPolygon(&fill,triangle,3);
            }
        } else if (i == 1) {
            GraphicsPath pad;
            pad.AddBezier(-6,-7,-11,-7,-11,-3,-13,6);
            pad.AddBezier(-13,6,-13,12,-10,11,-5,6);
            pad.AddLine(-5,6,5,6);
            pad.AddBezier(5,6,10,11,13,12,13,6);
            pad.AddBezier(13,6,11,-3,11,-7,6,-7);
            pad.CloseFigure();
            c.g.DrawPath(&p,&pad);
            c.line(-8,-1,-2,-1,color); c.line(-5,-4,-5,2,color);
            c.circle(4,0,1.4f,color); c.circle(8,-3,1.4f,color);
        } else if (i == int(Section::wheel)) {
            c.g.DrawEllipse(&p,-12,-12,24,24);
            c.g.DrawEllipse(&p,-3,-2,6,6);
            c.line(-11,-3,-3,0,color); c.line(11,-3,3,0,color);
            c.line(0,4,0,12,color);
        } else {
            Point speaker[]{{-11,-4},{-6,-4},{0,-10},{0,10},{-6,4},{-11,4}};
            c.g.DrawPolygon(&p,speaker,6);
            c.g.DrawArc(&p,-6,-8,14,16,-44,88);
            c.g.DrawArc(&p,-11,-13,24,26,-44,88);
        }
        c.g.Restore(state);
    }
    void sidebar() {
        const wchar_t* names[]{L"Display",L"Controls",L"Steering wheel",L"Audio",L"Launcher"};
        for (int i=0; i<sections; ++i) {
            float y = 155.f+i*76;
            RectF r{0,y,267,69};
            if (Section(i)==Section::wheel && !controls.wheelPanel.available()) {
                constexpr ARGB muted = 0xff9299a4;
                icon(i,46,y+34,muted);
                c.label(names[i],{75,y+5,170,31},19,muted,true);
                const auto& panel = controls.wheelPanel;
                const auto detail = playing ? L"Inactive this session" : panel.devices.failed ? L"Detection failed" :
                    !panel.scanned ? L"Searching..." : draft.wheelChoice.id.empty() ? L"Connect a wheel" : L"Disconnected";
                c.label(detail,{75,y+34,181,24},15,muted);
                continue;
            }
            const bool active = Section(i) == section, hot = add(r,Command::section,i);
            auto color = active ? yellow : hot ? white : silver;
            if (hot || active) c.fill(r,hot ? chip : 0xff1c1e21);
            if (active) {
                c.fill({0,y,5,69},yellow);
                c.line(234,y+28,241,y+35,yellow);
                c.line(241,y+35,234,y+42,yellow);
            }
            icon(i,46,y+34,color);
            c.label(names[i],{75,y,158,69},i==int(Section::wheel) ? 19.f : 21.f,color,true);
        }
        if (playing) {
            c.line(33,545,235,545,divider,1);
            RectF row{0,560,267,60};
            const bool hot = add(row,Command::exitToDesktop,0);
            if (hot) c.fill(row,chip);
            const auto color = hot ? white : silver;
            c.line(46,580,35,580,color);
            c.line(35,579,35,601,color);
            c.line(35,600,46,600,color);
            c.line(42,590,58,590,color);
            c.line(51,583,58,590,color);
            c.line(51,597,58,590,color);
            c.label(L"Exit to desktop",{75,row.Y,183,row.Height},19,color,true);
        }
    }
    void segment(RectF r, Command cmd, int value, const Text& name, bool selected, float size = 18) {
        bool hot = add(r,cmd,value);
        c.fill(r,hot ? 0xff41454b : selected ? 0xff45432b : chip);
        if (selected) c.fill({r.X,r.GetBottom()-3,r.Width,3},yellow);
        c.center(name,r,size,selected ? yellow : hot ? white : silver);
    }
    void toggle(RectF r, Command cmd, const Text& title, const Text& detail, bool on) {
        const bool hot = add(r,cmd,0);
        c.label(title,{r.X-3,r.Y+3,r.Width-63,28},20,hot ? yellow : white,true);
        c.label(detail,{r.X-3,r.Y+32,r.Width-63,23},15.5f,silver);
        const float x = r.GetRight()-50, y = r.Y+28;
        const auto track = on ? yellow : 0xff5c616b;
        c.circle(x+14,y,14,track);
        c.circle(x+36,y,14,track);
        c.fill({x+14,y-14,22,28},track);
        c.circle(x+(on ? 36 : 14),y,10,on ? rail : white);
    }
    void video() {
        using presentation::View;
        c.label(L"Driving view",{left-4,23,410,44},24,white,true);
        c.label(L"Menus stay at 4:3",{641,22,354,44},16,silver,false,StringAlignmentFar);
        const float fraction = draft.superwide() ? 1.f : draft.wide() ? .5f : .375f;
        const float outside = span*(1-fraction)/2;
        if (outside > 0) {
            c.fill({left,74,outside,218},0xe007090c);
            c.fill({right-outside,74,outside,218},0xe007090c);
        }
        for (float dir : {-1.f,1.f}) {
            const float x = dir > 0 ? left+outside+9 : right-outside-9;
            for (float y : {83.f,283.f}) {
                c.line(x,y,x+dir*14,y,white);
                c.line(x,y,x,y+(y == 83 ? 14 : -14),white);
            }
        }
        const wchar_t* modes[]{L"4:3  Original",L"16:9  Wide",L"32:9  Superwide"};
        const float icons[]{18,24,46};
        for (int i=0; i<3; ++i) {
            RectF r{float(left+259*i),292,257,53};
            const bool selected = draft.view == View(i), hot = add(r,Command::camera,i);
            const auto color = selected ? yellow : hot ? white : silver;
            c.fill(r,hot ? 0xff41454b : selected ? 0xff45432b : chip);
            if (selected) c.fill({r.X,342,257,3},yellow);
            const float start = r.X+(i == 2 ? 25 : 54);
            c.outline({start,311,icons[i],14},color,1.6f);
            c.label(modes[i],{start+icons[i]+11,292,169,53},18,color,true);
        }
        const auto size = display.client(draft);
        const float step = draft.superwide() ? 67.f : 89.f;
        float y = 357;
        c.label(L"Window mode",{left-3,y+3,300,28},20,white,true);
        Text info = draft.fullscreen ? L"Desktop  " : !playing ? L"Initial window  " :
                    display.keepWindow(draft) ? L"Window  " : L"Estimated window  ";
        info += std::to_wstring(size.width)+L" × "+std::to_wstring(size.height);
        c.label(info,{left-3,y+32,300,24},15.5f,silver);
        segment({678,y+6,201,46},Command::window,0,L"Windowed",!draft.fullscreen);
        segment({881,y+6,201,46},Command::window,1,L"Fullscreen",draft.fullscreen);
        y += step;
        c.line(left,y-5,right,y-5,divider,1);
        c.label(L"Render resolution",{left-3,y+3,280,28},20,white,true);
        c.label(draft.superwide() && draft.fitSuperwide ? L"Maximum while driving" : L"Resolution while driving",
                {left-3,y+32,280,24},15.5f,silver);
        for (int i=1; i<=4; ++i)
            segment({float(582+125*(i-1)),y+6,123,46},Command::resolution,i,draft.renderSize(i*480),draft.scale == i,16);
        y += step;
        if (draft.superwide()) {
            c.line(left,y-5,right,y-5,divider,1);
            toggle({left,y,span,57},Command::limit,L"Limit to screen size",display.explanation(draft),draft.fitSuperwide);
            y += step;
        }
        c.line(left,y-5,right,y-5,divider,1);
        toggle({left,y,346,57},Command::vsync,L"VSync",L"Reduce screen tearing.",draft.vsync);
        c.line(694,y+6,694,y+53,divider,1);
        toggle({735,y,347,57},Command::fps,L"Show FPS",L"Press F to toggle in game.",draft.showFPS);
    }
    void slider(RectF r, Command cmd, int value, int limit, float thickness) {
        bool hot = add(r,cmd,limit);
        const float y = r.Y+r.Height/2;
        const float amount = (r.Width-20)*value/limit;
        c.fill({r.X+10,y-thickness/2,r.Width-20,thickness},0xff555a62);
        if (amount) c.fill({r.X+10,y-thickness/2,amount,thickness},yellow);
        const float x = r.X+10+amount;
        if (cmd == Command::volume) c.fill({x-5,y-21,10,42},white);
        else c.circle(x,y,hot ? 12.f : 10.f,white);
    }
    void bindings() {
        const wchar_t* actions[]{L"A / Confirm",L"B / Cancel",L"X",L"Y",L"Start",L"D-pad up",L"D-pad down",
                                 L"D-pad left",L"D-pad right",L"Steer left",L"Steer right",L"Accelerate",L"Brake",
                                 L"Look behind",L"Look left",L"Look right"};
        const int order[]{9,10,11,12,14,15,13,4,5,6,7,8,0,1,2,3};
        c.label(capture < 0 ? L"Select a key to change it. Choosing a key already in use swaps the two."
                            : L"Press a letter, number, arrow, Enter, Space, Ctrl or Shift. F is reserved. Esc cancels.",
                {left-3,103,span,29},16,capture < 0 ? silver : yellow);
        for (int i=0; i<std::size(order); ++i) {
            const int id = order[i];
            RectF r{float(left+414*(i/8)),140.f+(i%8)*59,361,58};
            const bool waiting = capture == id;
            const bool hot = add(r,Command::bind,id);
            c.label(actions[id],{r.X-3,r.Y,200,r.Height},18,hot || waiting ? yellow : white,true);
            RectF key{r.GetRight()-114,r.Y+9,114,40};
            c.fill(key,waiting ? yellow : hot ? 0xff43474d : chip);
            c.center(waiting ? L"Press key" : keyName(draft.bindings.keys[id]),key,16,waiting ? rail : white);
            if (i%8 != 7) c.line(r.X,r.GetBottom(),r.GetRight(),r.GetBottom(),divider,1);
        }
    }
    Text choiceName(int field, int value) const {
        if (field == Controls::device) {
            if (value == 0) return L"Automatic";
            return L"Gamepad " + std::to_wstring(value) + (controls.devices.connected[value-1] ? L"" : L"  (disconnected)");
        }
        if (field == Controls::steering) return value ? L"Right stick" : L"Left stick";
        if (field <= Controls::brake) return value ? L"LT" : L"RT";
        const wchar_t* labels[]{L"A",L"B",L"X",L"Y",L"LB",L"RB",L"Menu / Start",L"Left stick click",L"Right stick click"};
        return labels[value];
    }
    void selector(RectF r, int field) {
        const auto& pad = draft.bindings.gamepad;
        Text name = choiceName(field,controls.selected(pad,field));
        if (field == Controls::device && !pad.slot && controls.devices.active)
            name += L"  ·  " + choiceName(field,controls.devices.active);
        const bool hot = add(r,Command::open,field);
        if (controls.dropdown == field) picker = r;
        c.fill(r,hot ? 0xff393d43 : chip);
        c.outline(r,hot || controls.dropdown == field ? yellow : 0xff454950);
        c.label(name,{r.X+13,r.Y,r.Width-52,r.Height},18,white,true);
        float x = r.GetRight()-23, y = r.Y+r.Height/2;
        c.line(x-6,y-3,x,y+3,silver); c.line(x,y+3,x+6,y-3,silver);
    }
    void dropdown() {
        const auto& pad = draft.bindings.gamepad;
        const int field = controls.dropdown;
        const auto rows = controls.options(pad,field);
        float h = 43.f*rows.size(), y = picker.GetBottom()+4;
        if (y+h > 631) y = (std::max)(48.f,picker.Y-h-4);
        c.fill({0,0,width,height},0x48000000);
        c.fill({picker.X-1,y-1,picker.Width+2,h+2},0xff555960);
        for (int value : rows) {
            RectF r{picker.X,y,picker.Width,43};
            const bool hot = add(r,Command::choose,value);
            c.fill(r,hot ? 0xff464a51 : chip);
            const bool selected = value == controls.selected(pad,field);
            c.label(choiceName(field,value),{r.X+13,y,r.Width-17,43},17,selected ? yellow : white,true);
            y += 43;
        }
    }
    void inputTabs() {
        const bool keys = controls.page == Controls::keyboard;
        c.line(left,87,right,87,divider,1);
        for (int i=0; i<2; ++i) {
            const float x = i ? 486.f : left;
            RectF r{x,45,147,42};
            const bool active = keys == (i == 1);
            const auto color = add(r,Command::inputPage,i) ? white : active ? yellow : silver;
            if (active) c.fill({x,84,r.Width,4},yellow);
            if (i) {
                c.outline({x+4,55,26,17},color,2);
                for (float k=9; k<29; k+=5) c.circle(x+k,60,1.3f,color);
                c.line(x+10,67,x+24,67,color);
            } else icon(1,x+17,64,color);
            c.label(i ? L"Keyboard" : L"Gamepad",{x+39,42,115,42},21,color,true);
        }
        const auto color = add({894,45,188,42},Command::reset,0) ? yellow : silver;
        c.label(keys ? L"Reset keyboard" : L"Reset gamepad",{929,42,153,42},17,color,true,StringAlignmentFar);
        Pen pen(color,2);
        c.g.DrawArc(&pen,918,56,15,15,-160,308);
        c.line(917,55,917,62,color); c.line(917,62,924,62,color);
    }
    void meter(int field, const wchar_t* label, float x, float y, int percent, ARGB color) {
        const auto& pad = draft.bindings.gamepad;
        const bool turn = field == Controls::steering;
        const Text source = choiceName(field,controls.selected(pad,field));
        Text value = std::to_wstring(std::abs(percent))+L"%";
        if (turn) value = percent == 0 ? L"Centre" : value+(percent < 0 ? L" left" : L" right");
        c.label(label,{x-3,y,96,30},18,white,true);
        const float offset = field == Controls::brake ? 60.f : 83.f;
        RectF badge{x+offset,y+4,turn ? 84.f : 31.f,22};
        c.fill(badge,divider);
        c.center(source,badge,13,white);
        c.label(value,{right-154,y,155,30},17,white,true,StringAlignmentFar);
        const float w = right-x, center = turn ? x+w/2 : x;
        const float end = center+w*percent/(turn ? 200.f : 100.f);
        c.fill({x,y+35,w,10},0xff3c4046);
        if (percent) c.fill({(std::min)(center,end),y+35,std::abs(end-center),10},color);
        if (turn) c.fill({center-1,y+32,2,16},white);
    }
    void inputTest(bool compact) {
        const auto& pad = draft.bindings.gamepad;
        const auto& physical = controls.devices.pad;
        const auto state = pad.map(physical);
        GamepadArt art{c,physical};
        if (compact) art.draw(796,222,.51f,pad);
        else art.draw(305,167,.92f,pad);
        float x = compact ? 725.f : 731.f, y = compact ? 380.f : 192.f;
        c.label(L"Input test",{x-4,y,135,35},22,white,true);
        if (controls.devices.active) {
            const float buttonWidth = controls.testing ? 194.f : 128.f;
            RectF button{right-buttonWidth,y-1,buttonWidth,38};
            const bool hot = add(button,Command::test,0);
            const auto color = hot || controls.testing ? yellow : silver;
            if (controls.testing) c.fill({button.X+7,y+13,10,10},color);
            else {
                PointF points[]{{button.X+12,y+12},{button.X+22,y+18},{button.X+12,y+24}};
                SolidBrush fill(color);
                c.g.FillPolygon(&fill,points,3);
            }
            c.label(controls.testing ? L"End test  ·  View / Esc" : L"Test buttons",
                    {button.X+21,y,button.Width-20,35},16,color,true,StringAlignmentFar);
        }
        y += compact ? 41 : 48;
        float step = compact ? 65.f : 73.f;
        meter(Controls::steering,L"Steering",x,y,int(std::lround(state.steering*100./32768)),yellow);
        meter(Controls::throttle,L"Throttle",x,y+step,int(std::lround(state.throttle*100./65535)),GamepadArt::green);
        meter(Controls::brake,L"Brake",x,y+2*step,int(std::lround(state.brake*100./65535)),GamepadArt::coral);
    }
    void more(RectF r, Controls::Page page, const wchar_t* label) {
        const bool hot = add(r,Command::inputPage,page);
        c.fill(r,hot ? 0xff393d43 : chip);
        auto color = hot ? yellow : silver;
        float x = r.X+31, y = r.Y+30;
        if (page == Controls::mapping) {
            for (float dir : {-1.f,1.f}) {
                c.circle(x+dir*8,y,4.2f,color); c.circle(x+dir*8,y,2.4f,chip);
                c.circle(x,y+dir*8,4.2f,color); c.circle(x,y+dir*8,2.4f,chip);
            }
        } else {
            for (int i=-1; i<=1; ++i) {
                const float yy = y+i*8, knob = x+(i ? -4 : 5);
                c.line(x-11,yy,x+11,yy,color);
                c.circle(knob,yy,3.7f,color); c.circle(knob,yy,2,chip);
            }
        }
        c.label(label,{r.X+54,r.Y,r.Width-90,60},19,white,true);
        x = r.GetRight()-27;
        c.line(x-3,y-6,x+3,y,color); c.line(x+3,y,x-3,y+6,color);
    }
    void mapping() {
        c.label(L"Choosing a button already in use swaps the two assignments.",{left-3,226,span,32},16,silver);
        const wchar_t* labels[]{L"Steering",L"Throttle",L"Brake",L"A / Confirm",L"B / Cancel",L"X",L"Y",L"Start",
                                L"Look behind",L"Look left",L"Look right"};
        const int order[]{Controls::steering,Controls::throttle,Controls::brake,
                          Controls::lookLeft,Controls::lookRight,Controls::lookBehind,
                          Controls::confirm,Controls::cancel,Controls::x,Controls::y,Controls::start};
        for (int i=0; i<std::size(order); ++i) {
            float x = i<6 ? left : left+411.f, y = 262.f+59*(i%6);
            c.label(labels[order[i]],{x-3,y,155,58},18,white,true);
            selector({x+155,y+7,209,44},order[i]);
            if (i!=5 && i!=10) c.line(x,y+58,x+364,y+58,divider,1);
        }
        c.label(L"Hold to look. Release to face forward.",{left+408,570,372,32},16,silver);
    }
    void tuning() {
        const auto& pad = draft.bindings.gamepad;
        auto adjust = [&](float y, Command cmd, int value, const wchar_t* name, const wchar_t* help) {
            c.label(name,{left-3,y,290,26},18,white,true);
            c.label(std::to_wstring(value)+L"%",{586,y,81,26},18,yellow,true,StringAlignmentFar);
            c.label(help,{left-3,y+25,377,23},15.5f,silver);
            slider({left-10,y+46,380,42},cmd,value,cmd == Command::sensitivity ? 100 : 40,6);
        };
        adjust(235,Command::deadZone,pad.deadPercent,L"Steering dead zone",L"Ignore stick drift near the centre.");
        adjust(333,Command::sensitivity,pad.sensitivity,L"Steering sensitivity",L"Raise to turn more with less stick travel.");
        adjust(431,Command::throttleDead,pad.throttleDead,L"Throttle dead zone",L"How far to pull before accelerating.");
        adjust(529,Command::brakeDead,pad.brakeDead,L"Brake dead zone",L"How far to pull before braking.");
        inputTest(true);
    }
    void controlsPage() {
        inputTabs();
        if (controls.page == Controls::keyboard) { bindings(); return; }
        bool connected = controls.devices.active != 0;
        if (connected || draft.bindings.gamepad.slot)
            selector({left,107,465,51},Controls::device);
        else c.label(L"Connect an XInput gamepad",{left-3,107,473,51},19,white,true);
        c.circle(connected ? 969.f : 957.f,133,5,connected ? GamepadArt::green : silver);
        c.label(connected ? L"Connected" : L"Disconnected",{952,107,131,51},17,
                connected ? white : silver,true,StringAlignmentFar);
        if (controls.page == Controls::gamepad) {
            inputTest(false);
            c.line(left,455,right,455,divider,1);
            c.label(L"Steering dead zone",{left-3,472,328,32},20,white,true);
            c.label(L"Ignore small movements near the centre.",{left-3,503,377,27},15.5f,silver);
            const int dead = draft.bindings.gamepad.deadPercent;
            slider({693,475,320,50},Command::deadZone,dead,40,6);
            c.label(std::to_wstring(dead)+L"%",{1017,475,66,50},19,yellow,true,StringAlignmentFar);
            more({left,546,377,60},Controls::mapping,L"Button mapping");
            more({705,546,377,60},Controls::advanced,L"Advanced");
        } else {
            const auto color = add({left,172,84,50},Command::inputPage,Controls::gamepad) ? white : yellow;
            c.line(320,191,314,197,color); c.line(314,197,320,203,color);
            c.label(L"Back",{327,172,65,50},17,color,true);
            c.line(399,185,399,209,divider,1);
            bool map = controls.page == Controls::mapping;
            c.label(map ? L"Button mapping" : L"Advanced",{418,172,429,50},23,white,true);
            if (map) mapping(); else tuning();
        }
    }
    void wheelDevice(const wheel::Device& device, bool active, bool feedback) {
        const auto& devices = controls.wheelPanel.devices.list;
        const int count = int(devices.size());
        const auto index = int(&device-devices.data());
        c.label(count>1 ? L"Choose a wheel base" : L"Connected wheel base",{left-3,106,330,28},17,silver,true);
        if (count>1) {
            c.label(L"Device "+std::to_wstring(index+1)+L" of "+std::to_wstring(count),
                    {806,106,276,28},16,silver,false,StringAlignmentFar);
            for (int step : {-1,1}) {
                const float x = step<0 ? left : right-54;
                RectF r{x,141,54,54};
                bool hot = add(r,Command::browseWheel,step);
                c.fill(r,hot ? 0xff41454b : chip);
                auto tint = hot ? white : yellow;
                c.line(x+27-4*step,160,x+27+4*step,168,tint);
                c.line(x+27+4*step,168,x+27-4*step,176,tint);
            }
        }
        const float margin = count>1 ? 63.f : 0.f;
        c.fill({left+margin,141,span-2*margin,54},chip);
        c.circle(left+margin+23,168,5,device.usable ? 0xff64d9b2 : yellow);
        const bool duplicate = std::count_if(devices.begin(),devices.end(),[&](const auto& other) {
            return other.name==device.name;
        })>1;
        c.label(device.name,{left+margin+39,141,span-2*margin-(duplicate?162:52),54},21,white,true);
        if (duplicate) c.label(device.id.substr(0,8),{right-margin-125,141,110,54},16,silver,true,StringAlignmentFar);
        if (!device.usable) {
            c.label(L"This device has no matching wheel profile",{left-3,225,span,40},22,white,true);
            c.label(count>1 ? L"Choose another device above for steering, throttle and brake."
                            : L"Connect a wheel base with a readable steering axis.",
                    {left-3,269,span,30},17,silver);
            return;
        }
        if (!playing) {
            const auto help = active ? L"Switch off to drive with a gamepad or keyboard." :
                L"Use this base and its pedals when the game starts.";
            toggle({left,214,span,61},Command::useWheel,L"Use steering wheel",help,active);
        } else {
            c.label(L"Active wheel",{left-3,214,span,33},20,white,true);
            c.label(L"Choose a different controller in the launcher before starting the game.",
                    {left-3,246,span,26},16,silver);
        }
        c.line(left,290,right,290,divider,1);
        const auto& p = device.mapping;
        const wchar_t* axes[]{L"X",L"Y",L"Z",L"Rx",L"Ry",L"Rz",L"S0",L"S1"};
        const auto& sources=draft.steeringWheel.sources;
        const bool assign=active && !playing;
        wheel::SourcePlan plan;
        const bool incomplete=active && !plan.resolve(device,controls.wheelPanel.devices,sources);
        if (assign) axisButton({897,309,185,51},Command::sourceAction,SourceEditor::overview,L"Assign inputs");
        if (incomplete) {
            c.label(L"Check input assignments",{left-3,302,578,34},20,yellow,true);
            c.label(L"One or more driving inputs are missing. Reconnect or reassign them.",
                    {left-3,335,586,28},16,silver);
        } else if (device.dd1() && !device.legacy) {
            c.label(L"Precision steering, pedals and paddle shifts",{left-3,302,580,34},20,white,true);
            c.label(L"Set SEN to 240° in the Fanatec app to match the cockpit wheel.",
                    {left-3,335,580,28},16,silver);
        } else {
            const Text layout = device.legacy ? L"Custom" : L"Standard";
            c.label(layout+(device.mode==wheel::Mode::precision ? L"   /   Precision" : L"   /   Original"),
                    {left-3,302,575,34},20,white,true);
            const auto src=active ? sources : wheel::Sources{};
            c.label(Text(L"Steering   ")+axes[src.get(p,0).axis]+L"          Throttle   "+axes[src.get(p,1).axis]+
                    L"          Brake   "+axes[src.get(p,2).axis],{left-3,335,580,28},16,silver);
        }
        c.line(left,377,right,377,divider,1);
        if (active && device.supportsFeedback() && !sources.originalSteering(p)) {
            c.label(L"Force feedback requires the original steering axis and direction.",{left-3,393,span,61},17,yellow);
        } else if (active && device.supportsFeedback()) {
            const int gain = draft.steeringWheel.gain;
            const Text help = !feedback ? L"Turn on to feel steering forces while driving." :
                !gain ? L"Gain is zero. Increase it in the Force feedback tab." :
                L"Starts automatically at " + std::to_wstring(gain) + L"% gain when you drive. Pauses in menus and settings.";
            toggle({left,393,span,61},Command::enableForce,L"Force feedback",help,feedback);
        } else {
            const auto help = !active ? L"Turn on this wheel to use its saved settings." :
                L"Input only. This setup has no supported force feedback profile.";
            c.label(feedback ? L"Force feedback enabled" : L"Force feedback off",
                    {left-3,393,span,31},20,silver,true);
            c.label(help,{left-3,425,span,26},16,silver);
        }
        if (active)
            toggle({left,472,span,60},Command::wheelOverlay,L"Wheel overlay",
                   L"Show steering, pedals and force feedback. Press F5 to toggle while driving.",
                   draft.steeringWheel.overlay);
        c.line(left,546,right,546,divider,1);
        const auto note = playing ? L"Save & resume applies these settings. Cancel keeps your previous settings." :
            !active && !controls.wheelPanel.devices.selected(draft.wheelChoice) ?
            L"Gamepad and keyboard will be used until a wheel is selected and connected." :
            L"The game remembers each base separately. Keyboard menu controls stay available.";
        c.label(note,{left-3,560,span,46},16,silver);
    }
    void axisButton(RectF r, Command cmd, int value, const Text& label, bool enabled = true) {
        const bool hot = add(r,cmd,value) && enabled;
        c.fill(r,hot ? yellow : chip);
        c.center(label,r,17,hot ? rail : enabled ? yellow : silver);
    }

    void calibrate(WheelView& view) {
        using Step = wheel::RangeCapture::Step;
        const auto& panel = controls.wheelPanel;
        const int i = panel.editing;
        const auto& axis = view.calibration.axes[i];
        const auto& range = panel.range;
        const bool steering = i==0;
        const wchar_t* titles[]{L"Steering calibration",L"Throttle calibration",L"Brake calibration"};
        c.label(titles[i],{left-3,105,422,48},26,white,true);
        view.calibrationMeter(i,range);

        const bool leftLock = range.step==Step::left;
        const auto action = !range.active() ? (steering ? L"Set centre" : L"Set rest") :
                            leftLock ? L"Next" : L"Use range";
        const auto title = !range.active() ? (panel.rangeSet ? L"Range set" : L"Set the range") :
            range.ready() ? (leftLock ? L"Left lock recorded" : L"Range recorded") :
            !steering ? L"Press fully, then release" : leftLock ? L"Turn fully left, then centre" : L"Turn fully right, then centre";
        const auto help = !range.active() ? (panel.rangeSet ? L"Check the live input above, then save your changes." :
            steering ? L"Hold the wheel straight, then select Set centre." :
                       L"Release the pedal, then select Set rest.") :
            range.ready() ? (leftLock ? L"Select Next to record right lock." : L"Select Use range to preview your calibration.") :
            steering ? L"Pause briefly at full lock and again at centre." :
                       L"Hold your normal maximum pressure briefly before releasing.";
        c.label(title,{left-3,259,546,34},21,white,true);
        c.label(help,{left-3,296,560,26},16,silver);
        axisButton({897,267,185,48},Command::captureRange,0,action,range.ready());
        c.line(left,348,right,348,divider,1);
        if (range.active()) {
            axisButton({897,107,185,44},Command::cancelRange,0,L"Cancel range");
            return view.rangeProgress(range);
        }
        axisButton({768,107,153,44},Command::resetAxis,0,L"Reset axis");
        axisButton({937,107,145,44},Command::editAxis,-1,L"Done");
        auto zone = [&](float y, Command command, const Text& name, const Text& help, int value) {
            c.label(name,{left-3,y,320,29},20,white,true);
            c.label(help,{left-3,y+28,345,26},15.5f,silver);
            slider({656,y,347,52},command,value,wheel::AxisCalibration::maxZone,8);
            c.label(std::to_wstring(value)+L"%",{1007,y,75,52},21,yellow,true,StringAlignmentFar);
        };
        zone(369,Command::innerZone,steering ? L"Centre dead zone" : L"Rest dead zone",
             steering ? L"Ignore small movements near centre." : L"Ignore light pressure at rest.",axis.inner);
        zone(449,Command::outerZone,L"Outer dead zone",
             steering ? L"Reach full lock earlier." : L"Reach 100% input earlier.",axis.outer);
        c.line(left,524,right,524,divider,1);
        toggle({left,546,span,60},Command::invertAxis,L"Invert axis",
               steering ? L"Swap left and right." : L"Swap released and fully pressed.",view.inverted(i));
    }

    void steeringWheel() {
        const auto& panel = controls.wheelPanel;
        const auto* device = panel.shown(draft.wheelChoice);
        if (!device) {
            c.label(L"Wheel disconnected",{left-3,54,span,45},26,white,true);
            c.label(L"Reconnect the wheel to edit its settings. Your saved profile is still available.",
                    {left-3,113,span,35},17,silver);
            return;
        }
        const bool active = playing || panel.devices.selected(draft.wheelChoice)==device;
        const bool canTune = active && device->supportsFeedback() && draft.steeringWheel.sources.originalSteering(device->mapping);
        const bool feedback = playing ? draft.wheelChoice.feedback : active && device->feedbackEnabled(draft.wheelChoice);
        const bool inspect = device->usable && wheel::validDeviceId(device->id);
        const auto tab = (panel.monitoring() && !inspect) || (panel.tab==WheelTab::feedback && !canTune)
            ? WheelTab::device : panel.tab;
        constexpr const wchar_t* names[]{L"Wheel & pedals",L"Steering",L"Pedals",L"Buttons",L"Force feedback"};
        constexpr float x[]{left,490,626,748,888,right};
        c.line(left,88,right,88,divider,1);
        for (int i=0;i<5;++i) {
            RectF r{x[i],44,x[i+1]-x[i],44};
            const bool enabled = i==0 || (i==4 ? canTune : inspect);
            const bool hot = enabled && add(r,Command::wheelPage,i);
            const bool selected = tab==WheelTab(i);
            if (selected) c.fill({r.X,85,r.Width,4},yellow);
            c.center(names[i],r,19,selected ? yellow : hot ? white : enabled ? silver : 0xff9299a4);
        }
        if (active && !playing && panel.source.active())
            return SourceView{c,panel,*device,draft.steeringWheel.sources,
                [&](RectF r,int op){return add(r,Command::sourceAction,op);}}.draw();
        if (tab==WheelTab::device) return wheelDevice(*device,active,feedback);
        if (tab!=WheelTab::feedback) {
            const auto calibration = active ? draft.steeringWheel.calibration : wheel::Calibration{};
            auto frame = panel.frame;
            frame.mapped = calibration.apply(frame.mapped);
            const auto sources=active ? draft.steeringWheel.sources : wheel::Sources{};
            const auto base=SourceEditor::defaults(*device,sources);
            const auto buttonDevice=SourceEditor::name(panel.devices,*device,sources.buttons);
            const auto& rims = draft.steeringWheel.rims;
            const auto layout = active ? rims.buttons(base) : base;
            WheelView view{c,*device,frame,calibration,active,layout,sources,panel.devices};
            const bool edit = active && frame.status==wheel::MonitorFrame::Status::live;
            if (edit && tab==WheelTab::buttons) {
                if (panel.rim.mode!=RimEditor::test)
                    return RimView{c,panel.rim,rims,frame,layout,buttonDevice,
                        [&](RectF r,int op){return add(r,Command::rimAction,op);}}.draw();
                axisButton({900,566,182,44},Command::rimAction,RimEditor::cancel,L"Back to mapping");
            }
            if (edit && panel.editing>=0) return calibrate(view);
            view.draw(tab);
            if (active && !playing && !edit)
                axisButton({left,335,201,48},Command::sourceAction,SourceEditor::overview,L"Assign inputs");
            if (edit && tab==WheelTab::steering)
                axisButton({921,188,161,43},Command::editAxis,0,L"Calibrate");
            if (edit && tab==WheelTab::pedals) {
                axisButton({611,178,167,43},Command::editAxis,1,L"Calibrate");
                axisButton({611,375,167,43},Command::editAxis,2,L"Calibrate");
            }
            if (edit && !playing && tab==WheelTab::steering)
                axisButton({921,405,161,43},Command::sourceAction,0,L"Reassign");
            if (edit && !playing && tab==WheelTab::pedals) {
                axisButton({786,178,154,43},Command::sourceAction,1,L"Reassign");
                axisButton({786,375,154,43},Command::sourceAction,2,L"Reassign");
            }
            return;
        }
        const auto& wheel = draft.steeringWheel;
        const auto reset = add({902,548,180,43},Command::resetWheel,0) ? yellow : silver;
        c.label(L"Reset defaults",{922,548,160,43},17,reset,true,StringAlignmentFar);
        Pen pen(reset,2);
        c.g.DrawArc(&pen,929,562,15,15,-160,308);
        c.line(928,561,928,568,reset); c.line(928,568,935,568,reset);
        auto row = [&](float y, Command cmd, const wchar_t* name, const wchar_t* detail, int value) {
            c.label(name,{left-3,y,320,29},20,white,true);
            c.label(detail,{left-3,y+28,323,24},15.5f,silver);
            slider({636,y,367,52},cmd,value,100,8);
            c.label(std::to_wstring(value)+L"%",{1007,y,75,52},21,yellow,true,StringAlignmentFar);
        };
        row(106,Command::wheelGain,L"Gain",L"Overall steering force",wheel.gain);
        row(176,Command::road,L"Road",L"Fine texture as speed builds",wheel.mix.road);
        row(246,Command::kerb,L"Kerb",L"Rumble over uneven surfaces",wheel.mix.kerb);
        row(316,Command::impact,L"Impact",L"Wall hits and sudden speed loss",wheel.mix.impact);
        row(386,Command::damping,L"Damping",L"Resistance to turning the wheel",wheel.mix.damping);
        c.line(left,459,right,459,divider,1);
        toggle({left,472,span,60},Command::wheelOverlay,L"Wheel overlay",
               L"Show steering, pedals and force feedback. Press F5 to toggle while driving.",wheel.overlay);
        c.line(left,546,right,546,divider,1);
        c.label(!feedback ? L"Force feedback is off. Turn it on under Wheel & pedals." :
                !wheel.gain ? L"Gain is zero. Increase it to feel force feedback." :
                L"Force feedback starts automatically when you drive.",
                {left-3,557,587,30},17,white,true);
        c.label(playing ? L"Save & resume applies these settings. Cancel keeps your previous settings."
                        : L"Press Esc or F10 while driving to pause and adjust these settings.",
                {left-3,588,span,26},16,silver);
    }
    void sound() {
        c.label(L"Master volume",{left-4,321,456,48},25,white,true);
        c.label(std::to_wstring(draft.volume)+L"%",{800,318,282,52},36,yellow,false,StringAlignmentFar,L"Arial Black");
        c.label(playing ? L"Applies to all game audio when you save and resume."
                        : L"Applies to all game audio on the next launch.",{left-3,367,span,33},17,silver);
        const auto mute = add({left,429,63,97},Command::mute,0) ? yellow : silver;
        c.outline({312,450,8,10},mute);
        c.line(320,450,327,443,mute); c.line(320,460,327,467,mute);
        c.line(327,443,327,467,mute);
        c.line(333,451,341,459,mute); c.line(333,459,341,451,mute);
        c.label(L"Mute",{left-2,481,77,35},17,mute,true);
        slider({375,426,592,59},Command::volume,draft.volume,100,28);
        const auto full = add({969,427,113,96},Command::full,0) ? yellow : silver;
        icon(int(Section::audio),1058,455,full);
        c.label(L"Full volume",{956,481,126,35},17,full,true,StringAlignmentFar);
    }
    void launcher() {
        if (playing) c.label(L"Changes here take effect on the next launch.",{left-3,592,span,30},16,yellow);
        c.label(L"S T A R T U P",{left-3,304,480,27},15,yellow,true);
        toggle({left,334,span,60},Command::skip,L"Skip launcher",
               L"Go straight to the game. Hold Shift at startup to open the launcher again.",draft.skip);
        toggle({left,400,span,60},Command::playIntro,L"Play intro",
               L"Watch the opening movie after the logos. Press Start to skip it.",draft.playIntro);
        c.line(left,468,right,468,divider,1);
        c.label(L"D I A G N O S T I C S",{left-3,478,480,27},15,yellow,true);
        toggle({left,508,span,80},Command::record,L"Record sessions for diagnostics",
               L"Keep the latest and longest sessions on this PC to help reproduce bugs.",draft.recordGameplay);
        c.label(L"Includes game inputs, starting cards and any resume snapshot. No video or audio.",
                {left-3,562,span,25},15.5f,silver);
    }
    void footerBar() {
        c.fill({269,632,851,100},0xff121417);
        c.line(269,632,width,632,divider,1);
        const bool dirty = !draft.samePreferences(saved);
        if (playing) {
            c.label(L"Game paused",{left-3,650,320,30},18,white,true);
            c.label(dirty ? L"Esc or F10 to discard changes and resume" : L"Esc or F10 to resume",{left-3,681,330,26},16,silver);
        } else c.label(dirty ? L"Unsaved changes" : L"Esc or F10 opens Settings during play.",
                       {left-3,650,330,64},16,silver);
        RectF cancel{646,654,147,56};
        c.center(L"Cancel",cancel,20,add(cancel,Command::cancel,0) ? yellow : silver);
        const bool measuring = controls.wheelPanel.range.active();
        const bool editingRim = controls.wheelPanel.rim.pending();
        const bool assigning=controls.wheelPanel.source.pending();
        const auto color = measuring || editingRim || assigning ? silver : add({806,654,276,56},Command::save,0) ? white : yellow;
        auto state = c.g.Save();
        c.g.TranslateTransform(820,654);
        Matrix skew;
        skew.Shear(-.21f,0);
        c.g.MultiplyTransform(&skew);
        c.fill({0,0,236,56},color);
        c.fill({241,0,8,56},color);
        c.fill({254,0,7,56},color);
        c.g.Restore(state);
        c.line(845,682,852,689,rail,3);
        c.line(852,689,866,675,rail,3);
        c.label(assigning ? L"Assigning" : measuring ? L"Calibrating" : editingRim ? L"Editing rim" : playing ? L"Save & resume" : L"Save changes",{878,654,164,56},20,rail,true);
    }
    void draw(Bitmap& backdrop) {
        c.g.DrawImage(&backdrop,RectF(0,0,width,height));
        sidebar();
        switch (section) {
        case Section::display: video(); break;
        case Section::controls:
            c.fill({270,0,width-270,631},background);
            controlsPage();
            break;
        case Section::wheel:
            c.fill({270,0,width-270,631},background);
            steeringWheel();
            break;
        case Section::audio: sound(); break;
        case Section::launcher: launcher(); break;
        case Section::count: break;
        }
        footerBar();
        if (controls.dropdown >= 0) dropdown();
    }
};
} // namespace f355::app::ui
