// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/app/home.h"
#include "../../src/runtime/app/settings_view.h"
#include <cstdio>

namespace {
using namespace f355::app;
using namespace f355::app::ui;

// Check the rendered regions without depending on exact GDI+ resampling.
void checkMotegi(Bitmap& image, Rect title, Rect body) {
    unsigned lettering = 0, script = 0, paint = 0;
    for (const Rect& area : {title,body}) {
        for (int y=area.Y; y<area.GetBottom(); y+=3) {
            for (int x=area.X; x<area.GetRight(); x+=3) {
                Color color;
                require(image.GetPixel(x,y,&color) == Ok, "Cannot read launcher preview");
                const bool red = color.GetR() > 130 && color.GetG() < 70 && color.GetB() < 70;
                if (body.Contains(x,y)) paint += red;
                else if (y >= title.Y+title.Height/2) script += red;
                else if (color.GetR() > 170 && color.GetG() > 170 && color.GetB() > 170) ++lettering;
            }
        }
    }
    require(lettering > 100 && script > 40 && paint > 800, "Missing Motegi car or two-part title");
}

void settingsPages(const LauncherArt& art, const fs::path& out) {
    using Command = SettingsView::Command;
    using Section = SettingsView::Section;
    using f355::presentation::View;
    Bitmap artwork(width,height,PixelFormat32bppPARGB);
    {
        Canvas bg(artwork,1);
        SettingsView::artwork(bg,art);
    }
    DisplayArea screen{{1920,1080},{1920,1040},1};
    Settings draft;
    draft.view = View::superwide;
    draft.scale = 2;
    draft.fullscreen = draft.fitSuperwide = true;
    const Settings saved = draft;
    Controls panel;
    auto& wheels = panel.wheelPanel;
    wheels.scanned = true;
    std::vector<Command> wheelButtons;
    auto render = [&](Section page, const wchar_t* name, bool playing = false) {
        Bitmap image(width,height,PixelFormat32bppPARGB);
        std::vector<Command> commands;
        std::vector<RectF> targets;
        {
            Canvas c(image,1);
            SettingsView view{c,page,draft,saved,screen,-1,panel,[&](RectF r,Command cmd,int) {
                require(RectF(0,0,width,height).Contains(r), "Offscreen settings control");
                require(!r.IntersectsWith(RectF(1016,0,104,43)), "Settings control under window buttons");
                for (const auto& other : targets)
                    require(!r.IntersectsWith(other), "Overlapping settings controls");
                targets.push_back(r);
                commands.push_back(cmd);
                return false;
            },[](int k) -> Text {
                static const wchar_t* arrows[]{L"Left",L"Up",L"Right",L"Down"};
                if (k >= VK_LEFT && k <= VK_DOWN) return arrows[k-VK_LEFT];
                if (k == VK_RETURN) return L"Enter";
                if (k == VK_SPACE) return L"Space";
                return Text(1,wchar_t(k));
            },playing};
            view.draw(artwork);
        }
        std::vector<Command> expected(wheels.available() ? 5 : 4,Command::section);
        if (playing) expected.push_back(Command::exitToDesktop);
        if (page == Section::display) {
            expected.insert(expected.end(),3,Command::camera);
            expected.insert(expected.end(),2,Command::window);
            expected.insert(expected.end(),4,Command::resolution);
            if (draft.superwide()) expected.push_back(Command::limit);
            expected.insert(expected.end(),{Command::vsync,Command::fps});
        } else if (page == Section::controls) {
            expected.insert(expected.end(),{Command::inputPage,Command::inputPage,Command::reset});
            if (panel.page == Controls::keyboard) expected.insert(expected.end(),16,Command::bind);
            else {
                if (panel.devices.active || draft.bindings.gamepad.slot) expected.push_back(Command::open);
                if (panel.page != Controls::gamepad) expected.push_back(Command::inputPage);
                if (panel.page == Controls::mapping) expected.insert(expected.end(),11,Command::open);
                if (panel.page == Controls::advanced)
                    expected.insert(expected.end(),{Command::deadZone,Command::sensitivity,Command::throttleDead,Command::brakeDead});
                if (panel.devices.active && panel.page != Controls::mapping) expected.push_back(Command::test);
                if (panel.page == Controls::gamepad)
                    expected.insert(expected.end(),{Command::deadZone,Command::inputPage,Command::inputPage});
            }
        } else if (page == Section::wheel)
            expected.insert(expected.end(),wheelButtons.begin(),wheelButtons.end());
        else if (page == Section::audio)
            expected.insert(expected.end(),{Command::mute,Command::volume,Command::full});
        else expected.insert(expected.end(),{Command::skip,Command::playIntro,Command::record});
        expected.push_back(Command::cancel);
        if (!wheels.range.active() && !wheels.rim.pending() && !wheels.source.pending()) expected.push_back(Command::save);
        if (panel.dropdown >= 0)
            expected.assign(panel.options(draft.bindings.gamepad,panel.dropdown).size(),Command::choose);
        require(commands == expected, "Unexpected settings navigation order");
        if (name && !out.empty()) {
            constexpr CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
            require(image.Save((out/name).c_str(),&png) == Ok, "Cannot save settings preview");
        }
    };
    require(screen.drivingHeight(draft) == 540 && draft.renderSize(540) == L"1920 × 540", "Visible height");
    require(screen.explanation(draft).find(L"1920 × 540") != Text::npos, "Visible game area");
    render(Section::display,L"display.png");
    render(Section::display,L"paused-clean.png",true);
    f355::wheel::Device base;
    base.name = L"Fanatec Podium Wheel Base DD1";
    base.id = std::wstring(44,L'a');
    base.usable = base.force = true;
    base.hats = 1;
    base.axes = 0x23;
    auto companion = base;
    companion.id = std::wstring(44,L'c');
    companion.mapping.buttons = 63;
    companion.usable = companion.force = false;
    wheels.devices.list = {companion};
    wheels.devices.filterCompanions();
    require(wheels.devices.list.size()==1,"Missing device without a usable match");
    wheelButtons = {Command::wheelPage};
    render(Section::wheel,L"wheel-unmapped.png");
    wheels.devices.list = {companion,base};
    wheels.devices.filterCompanions();
    require(wheels.devices.list.size()==1 && wheels.devices.list[0].id==base.id,"Duplicate DD1 interface");
    wheelButtons.assign(4,Command::wheelPage);
    wheelButtons.push_back(Command::useWheel);
    render(Section::wheel,L"wheel-found.png");
    draft.wheelChoice = {base.id,true,true};
    wheelButtons.assign(5,Command::wheelPage);
    wheelButtons.insert(wheelButtons.end(),{Command::useWheel,Command::sourceAction,Command::enableForce,Command::wheelOverlay});
    draft.steeringWheel.gain = 80;
    render(Section::wheel,L"wheel.png");
    auto source=[&](int op) {
        wheels.source.command(op,base,wheels.devices,wheels.readings,draft.steeringWheel);
    };
    f355::wheel::Device pedals;
    pedals.id=std::wstring(44,L'b');
    pedals.name=L"USB load cell pedals";
    pedals.axes=0xc0;
    pedals.mapping.buttons=0;
    wheels.devices.inputs={base,pedals};
    auto& primary=wheels.readings[L""];
    primary.status=f355::wheel::MonitorFrame::Status::live;
    primary.axes.present=base.axes;
    primary.axes.time=1500;
    primary.axes.raw={32768,65535,0,0,0,65535};
    auto& usb=wheels.readings[pedals.id];
    usb.status=primary.status;
    usb.axes.present=pedals.axes;
    usb.axes.time=1498;
    usb.axes.raw[6]=65535;
    // Reassigning the DD1 to its existing axes must preserve the saved tune.
    draft.steeringWheel.calibration.axes[0].centre=33049;
    source(SourceEditor::steering);
    wheels.source.tick(wheels.readings,2100);
    wheels.source.tick(wheels.readings,2400);
    require(!wheels.source.canUse(wheels.readings,draft.steeringWheel.sources,base.mapping),
            "Listening accepted the previous assignment");
    primary.axes.raw[0]=54000;
    wheels.source.tick(wheels.readings,2450);
    primary.axes.raw[0]=32768;
    wheels.source.tick(wheels.readings,2500);
    wheels.source.tick(wheels.readings,2670);
    require(wheels.source.detected,"Steering capture");
    source(SourceEditor::accept);
    require(draft.steeringWheel.sources.originalSteering(base.mapping) &&
            draft.steeringWheel.calibration.axes[0].centre==33049,"Reassignment lost DD1 calibration");
    source(SourceEditor::throttle);
    source(SourceEditor::axisNext);
    source(SourceEditor::accept);
    require(draft.steeringWheel.sources.get(base.mapping,1).axis==5 &&
            draft.steeringWheel.sources.get(base.mapping,2).axis==1,"Cannot swap assigned axes");
    source(SourceEditor::throttle);
    source(SourceEditor::axisPrev);
    source(SourceEditor::invert);
    source(SourceEditor::combine);
    require(draft.steeringWheel.sources.combined(base.mapping),"Combined pedals were not confirmed");
    draft.steeringWheel.sources={};
    auto external=pedals;
    external.id=std::wstring(44,L'c');
    external.axes=0;
    external.mapping.buttons=16;
    wheels.devices.inputs.push_back(external);
    auto& buttons=wheels.readings[external.id];
    buttons.status=primary.status;
    buttons.axes.time=1490;
    buttons.held.set(10);
    source(SourceEditor::buttons);
    source(SourceEditor::next);
    source(SourceEditor::accept);
    require(wheels.merge(base,draft.steeringWheel.sources).held[10],"Independent rim button not routed");
    draft.steeringWheel.sources={};
    draft.steeringWheel.calibration={};
    wheels.devices.inputs.pop_back();
    wheels.readings.erase(external.id);
    source(SourceEditor::overview);
    wheelButtons.assign(5,Command::wheelPage);
    wheelButtons.insert(wheelButtons.end(),5,Command::sourceAction);
    render(Section::wheel,L"wheel-sources.png");
    source(SourceEditor::throttle);
    wheels.source.tick(wheels.readings,1000);
    wheels.source.tick(wheels.readings,1300);
    usb.axes.raw[6]=30;
    wheels.source.tick(wheels.readings,1360);
    usb.axes.raw[6]=65535;
    wheels.source.tick(wheels.readings,1400);
    wheels.source.tick(wheels.readings,1600);
    require(wheels.source.detected && wheels.source.choice.invert && wheels.source.choice.id==pedals.id,
            "USB throttle was not detected");
    wheelButtons.insert(wheelButtons.end(),3,Command::sourceAction);
    render(Section::wheel,L"wheel-detected.png");
    source(SourceEditor::accept);
    source(SourceEditor::brake);
    source(SourceEditor::next);
    source(SourceEditor::axisNext);
    source(SourceEditor::invert);
    require(wheels.source.choice.axis==7 && !wheels.source.choice.invert,"Manual brake axis");
    source(SourceEditor::accept);
    usb.axes.raw[6]=31200;
    usb.axes.raw[7]=11000;
    wheels.frame=wheels.merge(base,draft.steeringWheel.sources);
    require(wheels.frame.mapped.throttle==34335 && wheels.frame.mapped.brake==11000,"Split preview mismatch");
    wheelButtons.resize(10);
    render(Section::wheel,L"wheel-sources-split.png");
    source(SourceEditor::close);
    wheels.tab=WheelTab::pedals;
    wheelButtons.resize(5);
    wheelButtons.insert(wheelButtons.end(),2,Command::editAxis);
    wheelButtons.insert(wheelButtons.end(),2,Command::sourceAction);
    render(Section::wheel,L"wheel-split.png");
    usb.status=f355::wheel::MonitorFrame::Status::unavailable;
    require(wheels.merge(base,draft.steeringWheel.sources).status==usb.status,"Missing pedals stayed live");
    source(SourceEditor::steering);
    source(SourceEditor::cancel);
    require(wheels.source.row==SourceEditor::overview,"Capture cancel");
    source(SourceEditor::close);
    wheels.devices.inputs.clear();
    wheels.readings.clear();
    draft.steeringWheel.sources={};
    wheels.frame={};
    wheels.tab=WheelTab::device;
    wheelButtons.assign(5,Command::wheelPage);
    wheelButtons.insert(wheelButtons.end(),{Command::enableForce,Command::wheelOverlay});

    render(Section::wheel,L"wheel-active.png",true);
    draft.wheelChoice.feedback = false;
    render(Section::wheel,L"wheel-off.png",true);
    draft.wheelChoice.feedback = true;
    wheelButtons.assign(5,Command::wheelPage);
    wheels.tab = WheelTab::steering;
    wheelButtons.push_back(Command::sourceAction);
    render(Section::wheel,L"wheel-waiting.png");
    wheelButtons.pop_back();
    f355::wheel::Mapping layout;
    std::int32_t raw[8]{46300,12000,0,0,0,47200};
    unsigned char held[128]{};
    held[4]=held[67]=0x80;
    std::uint32_t pov[]{27000,0xffffffff,0xffffffff,0xffffffff};
    wheels.frame.sample(layout,raw,held,108,pov,1,5);
    wheelButtons.push_back(Command::editAxis);
    wheelButtons.push_back(Command::sourceAction);
    render(Section::wheel,L"wheel-steering.png");
    auto editor = [&] {
        wheelButtons.assign(5,Command::wheelPage);
        wheelButtons.insert(wheelButtons.end(),{Command::captureRange,Command::resetAxis,
            Command::editAxis,Command::innerZone,Command::outerZone,Command::invertAxis});
    };
    wheels.edit(0);
    editor();
    auto reading = wheels.frame;
    reading.mapped.steering=0;
    reading.raw[0]=32768;
    for (int t=10;t<=210;t+=40) wheels.sample(reading,t);
    render(Section::wheel,L"wheel-calibrate.png");
    require(wheels.range.advance(true,draft.steeringWheel.calibration.axes[0],210),"Cannot start at centre");
    reading.mapped.steering=-30000;
    reading.raw[0]=2768;
    wheels.sample(reading,250);
    wheels.sample(reading,290);
    wheelButtons.resize(6);
    wheelButtons.push_back(Command::cancelRange);
    render(Section::wheel,L"wheel-range.png",true);
    reading.mapped.steering=0;
    reading.raw[0]=32768;
    for (int t=330;t<=530;t+=40) wheels.sample(reading,t);
    require(wheels.range.ready(),"Guide missed the return to centre");
    render(Section::wheel,L"wheel-range-next.png",true);
    wheels.sample({f355::wheel::MonitorFrame::Status::unavailable},570);
    require(wheels.editing<0 && !wheels.range.active(),"Capture survived monitor loss");
    wheels.frame.sample(layout,raw,held,108,pov,1,5);
    wheels.tab = WheelTab::pedals;
    wheelButtons.assign(5,Command::wheelPage);
    wheelButtons.insert(wheelButtons.end(),2,Command::editAxis);
    wheelButtons.insert(wheelButtons.end(),2,Command::sourceAction);
    render(Section::wheel,L"wheel-pedals.png");
    wheels.edit(1);
    editor();
    wheels.sample(wheels.frame,700);
    render(Section::wheel,L"wheel-throttle.png");
    wheels.edit(2);
    draft.steeringWheel.calibration.axes[2]={300,32768,57100,3,8,false};
    render(Section::wheel,L"wheel-brake.png",true);
    wheels.edit();
    wheelButtons.assign(5,Command::wheelPage);
    draft.wheelChoice.enabled = false;
    wheelButtons.assign(4,Command::wheelPage);
    render(Section::wheel,L"wheel-inactive-pedals.png");
    draft.wheelChoice.enabled = true;
    wheelButtons.assign(5,Command::wheelPage);
    wheels.tab = WheelTab::buttons;
    using Buttons = f355::wheel::RimButtons;
    const auto standard=Buttons::defaults(base.mapping,base.hats);
    auto& rims=draft.steeringWheel.rims;
    auto& rim=wheels.rim;
    auto button=[&](int op) { rim.command(op,rims,standard,wheels.frame.presses); };
    auto renderRim=[&](const wchar_t* name,int count,bool paused=false) {
        wheelButtons.assign(5,Command::wheelPage);
        wheelButtons.insert(wheelButtons.end(),count,Command::rimAction);
        render(Section::wheel,name,paused);
    };
    constexpr int rimActions=Buttons::slots+7;
    renderRim(L"wheel-rim-default.png",rimActions);
    const auto imported=f355::wheel::Rims::decode(L"v2:0|Porsche Endurance,7,0,11,0,1,0,129,5,131,6,132,0,130,0");
    rims=imported;
    renderRim(L"wheel-rim-imported.png",rimActions);
    rims={};
    button(RimEditor::changeName);
    for (auto ch : Text(L"Porsche Endurance")) rim.type(ch);
    button(RimEditor::accept);
    require(rims.name()==L"Porsche Endurance","Rename failed");
    button(RimEditor::add);
    for (auto ch : Text(L"Formula v2.5")) rim.type(ch);
    renderRim(L"wheel-rim-new.png",2);
    button(RimEditor::accept);
    require(rims.size()==2 && rims.name()==L"Formula v2.5","New profile missing");
    button(Buttons::primary(Buttons::shiftDown));
    renderRim(L"wheel-rim-listen.png",2,true);
    require(!rim.capture(wheels.frame,rims,standard),"A pre-existing press became a binding");
    wheels.frame.sample(layout,raw,held,108,pov,1,5);
    require(rim.capture(wheels.frame,rims,standard) && rim.mode==RimEditor::conflict,"Conflict missing");
    renderRim(L"wheel-rim-swap.png",2,true);
    button(RimEditor::cancel);
    require(rims.buttons(standard)==standard,"Conflict changed settings without consent");
    button(Buttons::primary(Buttons::shiftDown));
    wheels.frame.sample(layout,raw,held,108,pov,1,5);
    rim.capture(wheels.frame,rims,standard);
    button(RimEditor::accept);
    require(rims.buttons(standard).codes[Buttons::primary(Buttons::shiftUp)]==6,"Swap failed");
    button(RimEditor::previous);
    require(rims.buttons(standard)==standard,"Swap leaked across profiles");
    button(Buttons::primary(Buttons::a));
    wheels.frame.sample(layout,raw,held,108,pov,1,68);
    require(rim.capture(wheels.frame,rims,standard) && rim.mode==RimEditor::mapping,"Binding failed");
    button(Buttons::secondary(Buttons::a));
    wheels.frame.sample(layout,raw,held,108,pov,1,17);
    require(rim.capture(wheels.frame,rims,standard) && rim.mode==RimEditor::mapping,"Second slot failed");
    require(rims.buttons(standard).codes[Buttons::primary(Buttons::a)]==68,"Replaced other slot");
    renderRim(L"wheel-rims.png",rimActions,true);
    button(RimEditor::inspect);
    renderRim(L"wheel-buttons.png",1);
    wheels.devices.list[0].mapping.buttons = 128;
    wheelButtons.assign(4,Command::wheelPage); // Non-DD1 input-only device
    wheelButtons.push_back(Command::rimAction);
    wheels.frame.sample(layout,raw,held,128,pov,4,128);
    render(Section::wheel,L"wheel-all-buttons.png",true);
    wheels.devices.list[0]=base;
    button(RimEditor::cancel);
    button(RimEditor::erase);
    renderRim(L"wheel-rim-delete.png",2);
    button(RimEditor::accept);
    require(rims.size()==1 && rims.name()==L"Formula v2.5","Delete failed");
    button(RimEditor::defaults);
    button(RimEditor::accept);
    require(rims.buttons(standard)==standard && draft.steeringWheel.gain==80 &&
            draft.steeringWheel.calibration.axes[2].outer==8,"Reset affected shared preferences");
    button(Buttons::primary(Buttons::shiftUp));
    button(RimEditor::clear);
    require(!rims.buttons(standard).codes[Buttons::primary(Buttons::shiftUp)],"Unassign failed");
    require(rims.buttons(standard).codes[Buttons::primary(Buttons::up)]==129,
            "Clearing a paddle changed D-pad Up");
    button(Buttons::primary(Buttons::b));
    wheels.frame.sample(layout,raw,held,108,pov,1,29);
    require(rim.capture(wheels.frame,rims,standard) && rim.mode==RimEditor::mapping,"B assignment");
    button(Buttons::primary(Buttons::a));
    wheels.frame.sample(layout,raw,held,108,pov,1,29);
    require(rim.capture(wheels.frame,rims,standard) && rim.mode==RimEditor::conflict,"Move missed");
    button(RimEditor::accept);
    require(!rims.buttons(standard).codes[Buttons::primary(Buttons::b)] &&
            rims.buttons(standard).codes[Buttons::primary(Buttons::a)]==29,"Move failed");
    button(Buttons::primary(Buttons::b));
    wheels.frame.sample(layout,raw,held,108,pov,1,5);
    wheels.frame.sample(layout,raw,held,108,pov,1,6);
    require(!rim.capture(wheels.frame,rims,standard) && rim.ambiguous,"Ambiguous press accepted");
    wheels.sample({f355::wheel::MonitorFrame::Status::unavailable},900);
    require(!rim.pending(),"Capture survived a disconnect");
    wheelButtons.assign(5,Command::wheelPage);
    wheels.frame = {f355::wheel::MonitorFrame::Status::unavailable};
    render(Section::wheel,L"wheel-input-lost.png",true);
    wheels.tab = WheelTab::feedback;
    wheelButtons.insert(wheelButtons.end(),{Command::resetWheel,Command::wheelGain,
        Command::road,Command::kerb,Command::impact,Command::damping,Command::wheelOverlay});
    draft.steeringWheel = {85,{60,85,50,40},false};
    render(Section::wheel,L"wheel-paused.png",true);
    wheels.tab = WheelTab::device;
    auto other = base;
    other.name = L"USB racing wheel";
    other.id = std::wstring(44,L'b');
    other.mapping.vendor = 42;
    other.mapping.brakeAxis = 2;
    other.force = false;
    companion.legacy = true;
    wheels.devices.list = {base,other,companion};
    wheels.devices.filterCompanions();
    require(wheels.devices.list.size()==3,"Lost other base or custom profile");
    wheels.devices.list.pop_back();
    wheels.browse(draft.wheelChoice,-1);
    require(wheels.preview==other.id && draft.wheelChoice.id==base.id,"Browsing changed the active wheel");
    wheelButtons.assign(4,Command::wheelPage);
    wheelButtons.insert(wheelButtons.end(),{Command::browseWheel,Command::browseWheel,Command::useWheel});
    render(Section::wheel,L"wheel-switch.png");
    draft.wheelChoice = {other.id,true,false};
    wheelButtons.push_back(Command::sourceAction);
    wheelButtons.push_back(Command::wheelOverlay);
    render(Section::wheel,L"wheel-input.png");
    wheels.devices.list.clear();
    wheelButtons.clear();
    render(Section::wheel,L"wheel-disconnected.png");
    draft = saved;
    draft.fitSuperwide = false;
    require(!draft.samePreferences(saved) && screen.drivingHeight(draft) == 960, "Manual resolution");
    require(screen.explanation(draft).find(L"3414 × 960") != Text::npos, "Uncapped comparison");
    render(Section::display,L"unlimited.png");
    draft = saved;
    draft.fullscreen = false;
    require(screen.client(draft).width == 1856 && screen.drivingHeight(draft) == 522, "Windowed estimate");
    draft = saved;
    DisplayArea ultra{{5120,1440},{5120,1400},1.5f};
    require(ultra.drivingHeight(draft) == 960, "Avoid upscaling past the requested resolution");
    draft.view = View::wide;
    require(screen.drivingHeight(draft) == 960 && draft.renderSize(960) == L"1706 × 960", "Wide view");
    render(Section::display,L"wide.png");
    render(Section::display,L"paused.png",true);
    screen.window = {1856,522};
    screen.windowView = View::superwide;
    draft.fullscreen = false;
    require(screen.client(draft).width == 1280 && screen.client(draft).height == 720,
            "Switching from 32:9 must preview the new 16:9 window");
    require(screen.drivingHeight(draft) == 960,"Wide view ignores Superwide limit");
    draft.view = View::original;
    require(screen.client(draft).width == 960 && screen.client(draft).height == 720,
            "Switching to 4:3 must preview the original window");
    screen.window = {1600,900};
    draft.view = View::superwide;
    require(screen.drivingHeight(draft) == 450,"Resized game window");
    render(Section::display,L"paused-superwide.png",true);
    screen.windowView = View::wide;
    require(screen.drivingHeight(draft) == 522,"New 32:9 limit must use the fitted window");
    require(ultra.client(draft).width == 3840 && ultra.client(draft).height == 1080,
            "Window dimensions must follow monitor DPI");
    screen.window = {};
    draft.fullscreen = true;
    draft.view = View::original;
    require(draft.renderSize(960) == L"1280 × 960", "Original view");
    render(Section::display,L"original.png");
    draft = saved;
    render(Section::controls,L"disconnected.png");
    panel.devices.active = 1;
    panel.devices.connected = {true,false,true,false};
    panel.devices.pad = {0,12779,0,173,0};
    render(Section::controls,L"controls.png");
    auto& pad = draft.bindings.gamepad;
    require(panel.open(pad,Controls::device,7) == 0 && panel.options(pad,Controls::device) == std::vector<int>{0,1,3},
            "Available gamepads");
    render(Section::controls,L"devices.png");
    render(Section::controls,nullptr,true);
    panel.choose(pad,3);
    require(pad.slot == 3 && panel.open(pad,Controls::device,7) == 2, "Gamepad selection");
    panel.choose(pad,0);
    panel.page = Controls::mapping;
    render(Section::controls,L"mapping.png");
    for (int field = Controls::steering; field < Controls::start; ++field) {
        panel.open(pad,field,0);
        render(Section::controls,nullptr);
    }
    panel.open(pad,Controls::start,0);
    render(Section::controls,L"buttons.png");
    panel.choose(pad,0);
    require(pad.buttons[0] == 6 && pad.buttons[4] == 0, "Start and A swap");
    require(panel.open(pad,Controls::lookBehind,0)==8, "Default look behind control");
    render(Section::controls,L"look-behind.png");
    panel.choose(pad,5);
    require(pad.map({0x200}).buttons==f355::input::LookBehind, "Assign look behind to RB");
    require(panel.open(pad,Controls::lookRight,0)==8, "Right stick click after swap");
    panel.choose(pad,8);
    require(panel.open(pad,Controls::lookLeft,0)==4, "LB looks left");
    panel.choose(pad,4);
    panel.open(pad,Controls::brake,0);
    panel.choose(pad,0);
    require(panel.selected(pad,Controls::throttle) == 1, "Trigger swap");
    panel.page = Controls::advanced;
    panel.testing = true;
    panel.devices.pad = {0x2004,-32768,0,255,0};
    render(Section::controls,L"advanced.png");
    draft = saved;
    panel = {};
    panel.page = Controls::keyboard;
    render(Section::controls,L"keyboard.png");
    render(Section::audio,L"audio.png");
    render(Section::launcher,L"launcher.png");
    require(!draft.recordGameplay && draft.samePreferences(saved), "Rendering modified settings");
    draft.playIntro = true;
    render(Section::launcher,L"launcher-playing.png",true);
    require(!draft.samePreferences(saved), "Opening preference was ignored");
}
}

// Pass a directory to capture native previews. No installation is required.
int wmain(int argc, wchar_t** argv) {
    using namespace f355::app;
    using namespace f355::app::ui;
    using Command = HomeMenu::Command;
    if (argc > 2) return 2;
    GraphicsSession graphics;
    const bool preview = argc == 2;
    LauncherArt art;
    Bitmap background(width,homeFooter,PixelFormat32bppPARGB);
    {
        Canvas c(background,1);
        art.setup(c);
    }
    checkMotegi(background,{180,22,500,96},{530,200,370,140});
    {
        Canvas c(background,1);
        art.home(c);
    }
    checkMotegi(background,{48,54,570,110},{500,260,370,160});
    HomeMenu menu;
    Settings draft;
    draft.profile = "sid";
    DriverName driver{"SID","US"};
    HomeView::FileCheck files;
    auto render = [&](const wchar_t* name, std::initializer_list<Command> expected) {
        Bitmap image(width,height,PixelFormat32bppPARGB);
        std::vector<Command> commands;
        {
            Canvas c(image,1);
            c.g.DrawImage(&background,RectF(0,0,width,homeFooter));
            HomeView view{c,menu,draft,driver,[&](RectF rect,Command cmd,int) {
                require(rect.X >= 0 && rect.Y >= 0 && rect.GetRight() <= width && rect.GetBottom() <= height,
                        "Offscreen home control");
                if (menu.panel != HomeMenu::Panel::none)
                    require(menu.bounds().Contains(rect), "Active control outside modal panel");
                commands.push_back(cmd);
                return false;
            },files};
            view.draw();
        }
        require(std::equal(commands.begin(),commands.end(),expected.begin(),expected.end()),
                "Unexpected home controls or focus order");
        if (preview) {
            constexpr CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
            require(image.Save((fs::path(argv[1])/name).c_str(),&png) == Ok,"Cannot save home preview");
        }
    };
    render(L"home.png",{Command::play,Command::drivers,Command::settings,Command::files});
    menu.panel = HomeMenu::Panel::drivers;
    menu.entries = {{"default",{}},{"sid",driver},{"racer",{"ALEX","CA"}}};
    render(L"drivers.png",{Command::select,Command::select,Command::select,Command::manage,Command::back});
    menu.pages = 2;
    menu.entries.push_back({"driver",{"MEX","MX"}});
    menu.entries.push_back({"unnamed",{"","--"}});
    render(L"pages.png",{Command::select,Command::select,Command::select,Command::select,Command::select,
                         Command::page,Command::page,Command::manage,Command::back});
    menu = HomeMenu{};
    menu.panel = HomeMenu::Panel::files;
    files = {L"C:\\Games\\F355\\game",L"All 467 game files and system data verified.",false,false,true};
    render(L"files.png",{Command::verify,Command::browse,Command::back,Command::back});
    files = {files.folder,L"F355 Challenge (USA).chd",true,true,false,false,42};
    render(L"check.png",{Command::back,Command::back});
    settingsPages(art,preview ? argv[1] : L"");
    std::puts("Launcher home, driver selection, game files and settings pages passed");
}
