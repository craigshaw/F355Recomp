// SPDX-License-Identifier: GPL-2.0-or-later
#include "canvas.h"
#include "settings.h"
#include <windowsx.h>
#include <Xinput.h>
#include <functional>
#include <future>
#include <set>
#include "driver_profile.h"
#include "home.h"
#include "settings_view.h"
#ifdef F355_MACHINE
#include "../input/wheel_windows.h"
#endif
#include "../media/import.h"
#include "../media/image.h"
#include <commdlg.h>
#include <shellapi.h>

namespace f355::app::ui {
enum Page { homePage, profiles, files, firstRun, preferences };
using Action = std::function<void()>;
struct Button {
    RectF rect;
    Action click;
    int* slider = nullptr;
    int maximum = 0, step = 5;
};

static Text keyName(int key) {
    if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) return L"Num " + std::to_wstring(key - VK_NUMPAD0);
    if (key >= '0' && key <= 'Z') return Text(1, wchar_t(key));
    wchar_t name[64]{};
    LONG code = MapVirtualKeyW(key, MAPVK_VK_TO_VSC) << 16;
    if (key >= VK_LEFT && key <= VK_DOWN) code |= 1 << 24;
    return GetKeyNameTextW(code, name, 64) ? name : L"?";
}

struct Launcher {
    HWND window = nullptr;
    float scale = 1;
    const fs::path home;
    Settings& saved;
    Settings draft;
    const bool playing;
    LauncherArt art;
    std::unique_ptr<Bitmap> background;
    std::vector<ARGB> pixels;
    Page page = homePage;
    std::vector<Button> buttons;
    int hovered = -1, focus = 0, pressed = -1, capture = -1;
    bool keyboard = false;
    LauncherResult result = LauncherResult::cancel;
    std::vector<std::string> drivers;
    DriverProfile profile;
    std::string deleteNext;
    Text deleteStatus, deleteError;
    int deleteFocus = 0;
    HomeMenu menu;
    using Section = SettingsView::Section;
    using Setting = SettingsView::Command;
    Section section = Section::display;
    Controls panel;
    std::future<wheel::Devices> wheelScan;
#ifdef F355_MACHINE
    std::map<Text,std::unique_ptr<wheel::Monitor>> monitors;
    Text monitored;
#endif
    ULONGLONG scanAfter = 0;
    DisplayArea screen{};
    std::unique_ptr<Bitmap> settingsArt;
    using Panel = HomeMenu::Panel;
    using HomeCommand = HomeMenu::Command;
    unsigned presetPage = 0;
    media::Progress progress; // outlives the async job
    FirstRun intro;
    using Step = FirstRun::Step;
    using Dialog = FirstRun::Dialog;
    using Command = FirstRun::Command;
    bool checkingImage = false;
    unsigned displayed = 0, copied = 0;
    std::future<void> audit;
    Text fileStatus;
    bool verified = false;
    WORD previousPad = 0;
    WPARAM dismissKey = 0;
    std::exception_ptr failure;

    Launcher(const fs::path& home, Settings& prefs, bool inGame = false)
        : home(home), saved(prefs), draft(prefs), playing(inGame) {
        if (playing) {
            page = preferences;
            previousPad = 0xffff;
            keyboard = true;
#ifdef F355_MACHINE
            // Pausing keeps the same base. The game reader is suspended until
            // this dialog and its nonexclusive monitor have closed.
            auto& view = panel.wheelPanel;
            view.scanned = true;
            if (wheel::live) {
                view.devices.list.push_back(wheel::activeDevice());
                view.devices.inputs=wheel::activeInputs().inputs;
                if (draft.wheelChoice.feedback && wheel::activeDevice().supportsFeedback())
                    view.tab = WheelTab::feedback;
            }
#endif
        } else if (needsImport(home)) page = firstRun;
        else profile = readDriver(home,draft.profile);
    }

    void refresh() { InvalidateRect(window, nullptr, FALSE); }
    int sidebarButtons() const {
        // Exit follows the available sections only while the game is paused.
        return SettingsView::sections - (panel.wheelPanel.available() ? 0 : 1) + int(playing);
    }
    void stopMonitor() {
#ifdef F355_MACHINE
        monitors.clear();
        panel.wheelPanel.readings.clear();
        monitored.clear();
#endif
        panel.wheelPanel.edit();
        panel.wheelPanel.frame = {};
    }
    void pollMonitor() {
#ifdef F355_MACHINE
        auto& wheels = panel.wheelPanel;
        const auto* d = page==preferences && section==Section::wheel && wheels.monitoring()
            ? wheels.shown(draft.wheelChoice) : nullptr;
        if (!d || !d->usable || !wheel::validDeviceId(d->id) || GetForegroundWindow()!=window) {
            if (!monitors.empty()) stopMonitor();
            return;
        }
        if (!monitored.empty() && monitored!=d->id) stopMonitor();
        monitored=d->id;
        const bool selected=playing || wheels.devices.selected(draft.wheelChoice)==d;
        const auto bindings=selected ? draft.steeringWheel.sources : wheel::Sources{};
        auto watch=[&](const Text& id,const wheel::Device& device) {
            auto& reader=monitors[id];
            if (!reader) reader=wheel::monitor(window,device);
            if (reader) wheels.readings[id]=reader->read();
        };
        wheels.readings.clear();
        watch({},*d);
        for (const auto& input : wheels.devices.inputs) {
            if (input.id==d->id) continue;
            if ((wheels.source.pending() && wheels.source.row!=SourceEditor::steering) ||
                input.id==bindings.buttons || input.id==bindings.axes[1].id || input.id==bindings.axes[2].id)
                watch(input.id,input);
        }
        for (auto i=monitors.begin();i!=monitors.end();) {
            if (!wheels.readings.count(i->first)) i=monitors.erase(i);
            else ++i;
        }
        const auto frame=wheels.merge(*d,bindings);
        const bool changed=wheels.source.active() || !frame.sameReading(wheels.frame);
        const bool live = wheels.frame.status==wheel::MonitorFrame::Status::live;
        const bool ready = wheels.range.ready(), capturing = wheels.range.active();
        const bool listening=wheels.source.listening;
        wheels.sample(frame,GetTickCount64());
        if (listening && !wheels.source.listening) {
            resetFocus(sidebarButtons()+WheelPanel::tabCount(*d,true));
            return;
        }
        if (wheels.rim.mode==RimEditor::listen) {
            const int slot=wheels.rim.slot;
            const auto base=SourceEditor::defaults(*d,bindings);
            if (wheels.rim.capture(frame,draft.steeringWheel.rims,base)) {
                resetFocus(sidebarButtons()+WheelPanel::tabCount(*d,true)+
                           (wheels.rim.mode==RimEditor::mapping ? 5+slot : 0));
                return;
            }
        }
        if (live!=(frame.status==wheel::MonitorFrame::Status::live) || capturing!=wheels.range.active())
            resetFocus(sidebarButtons()+int(wheels.tab));
        else if (changed || ready!=wheels.range.ready()) refresh();
#endif
    }
    void pollWheels() {
#ifdef F355_MACHINE
        if (playing) return;
        if (wheelScan.valid()) {
            if (wheelScan.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
            auto& wheels = panel.wheelPanel;
            const auto* before = wheels.shown(draft.wheelChoice);
            const Text previous = before ? before->id : L"";
            stopMonitor();
            try { wheels.devices = wheelScan.get(); }
            catch (const std::exception&) { wheels.devices = {{},true}; }
            wheels.scanned = true;
            if (!wheels.devices.find(wheels.preview)) wheels.preview.clear();
            const auto* after = wheels.shown(draft.wheelChoice);
            if (!after || after->id!=previous || !after->usable ||
                (wheels.tab==WheelTab::feedback && !after->supportsFeedback())) wheels.tab = WheelTab::device;
            if (page==preferences && panel.dropdown<0) {
                // A hotplug can change the number of buttons before the
                // current page. Never deliver a pending click to a new row.
                int index = int(section);
                if (!wheels.available() && index>=int(Section::wheel)) --index;
                resetFocus(index);
            }
        }
        if (page!=preferences || GetTickCount64()<scanAfter || panel.dropdown>=0) return;
        scanAfter = ~ULONGLONG(0);
        wheelScan = std::async(std::launch::async,wheel::discover,home/"wheel.ini");
#endif
    }
    void resetFocus(int index = 0) {
        capture = hovered = pressed = -1;
        focus = index;
        buttons.clear();
        refresh();
    }
    void listDrivers() {
        // Default is the starting selection. Once another driver is in use,
        // only list Default if it actually has cards.
        std::set<std::string> names{saved.profile, draft.profile};
        if (fs::is_directory(home / "saves")) {
            for (const auto& entry : fs::directory_iterator(home / "saves")) {
                auto path = entry.path();
                auto stem = path.stem().u8string();
                if (path.extension() != ".sav" || stem.rfind("player-", 0) != 0 || !entry.is_regular_file())
                    continue;
                auto value = stem.substr(7);
                if (validName(value)) names.insert(token(value));
            }
        }
        drivers.assign(names.begin(), names.end());
    }
    void change(Page next) {
        if (page==preferences) stopMonitor();
        if (page == firstRun || next == firstRun) background.reset();
        page = next;
        menu = HomeMenu{};
        if (page == files) menu.panel = Panel::files;
        DragAcceptFiles(window,page == files);
        if (page == profiles || page == homePage) {
            profile = readDriver(home,draft.profile);
            presetPage = 0;
        }
        if (page == profiles) listDrivers();
        resetFocus();
    }

    void save() {
        draft.save(home / "settings.ini");
        draft.pendingWheels.clear();
        saved = draft;
    }
    void close() {
        // Re-enable the game before Windows chooses the next active window.
        if (playing) EnableWindow(GetWindow(window,GW_OWNER),TRUE);
        DestroyWindow(window);
    }
    void leaveSettings(bool apply) {
        if (apply && (panel.wheelPanel.range.active() || panel.wheelPanel.rim.pending() ||
                      panel.wheelPanel.source.pending())) return;
        if (apply) {
            try {
                // Pin a unique legacy profile only on an explicit save.
                // Preserve edits already made in this dialog, including F10.
                if (draft.wheelChoice.id.empty()) {
                    const auto* d = panel.wheelPanel.devices.selected(draft.wheelChoice);
                    if (d && wheel::validDeviceId(d->id))
                        draft.wheelChoice = {d->id,true,d->manualForce};
                }
                save();
            }
            catch (const std::exception& e) {
                MessageBoxA(window,e.what(),"Could not save settings",MB_ICONERROR | MB_OK);
                return;
            }
        } else draft = saved;
        if (playing) {
            result = apply ? LauncherResult::saveAndResume : LauncherResult::cancel;
            close();
        } else change(homePage);
    }
    void back() {
        if (page == profiles && !deleteNext.empty()) {
            deleteNext.clear();
            resetFocus(deleteFocus);
            return;
        }
        auto& wheels = panel.wheelPanel;
        if (page==preferences && section==Section::wheel && wheels.source.active()) {
            setting(Setting::sourceAction,wheels.source.pending() ? SourceEditor::cancel : SourceEditor::close);
            return;
        }
        if (page==preferences && section==Section::wheel && wheels.rim.mode!=RimEditor::mapping) {
            setting(Setting::rimAction,RimEditor::cancel);
            return;
        }
        if (page==preferences && section==Section::wheel && wheels.editing>=0) {
            if (wheels.range.active()) wheels.range = {};
            else wheels.edit();
            resetFocus(sidebarButtons()+int(wheels.tab));
            return;
        }
        if (page == preferences && section == Section::controls) {
            if (panel.dropdown >= 0) {
                panel.dropdown = -1;
                resetFocus(panel.returnFocus);
                return;
            }
            if (panel.testing) {
                panel.testing = false;
                refresh();
                return;
            }
            if (panel.page == Controls::mapping || panel.page == Controls::advanced) {
                panel.page = Controls::gamepad;
                resetFocus(panel.parentFocus);
                return;
            }
        }
        if (page == homePage && menu.panel != Panel::none) {
            resetFocus(1);
            menu = HomeMenu{};
            return;
        }
        if (page == files) {
            if (checkingImage) progress.cancel = true;
            else {
                change(homePage);
                focus = 3;
            }
            return;
        }
        if (page == firstRun) {
            if (intro.busy()) progress.cancel = true;
            else if (intro.dropdown >= 0) {
                int field = intro.dropdown;
                intro.dropdown = -1;
                resetIntro(field);
            } else if (intro.dialog != Dialog::none) {
                intro.dialog = Dialog::none;
                draft = saved;
                resetIntro(intro.step == Step::problem ? 2 : 1);
            } else if (intro.step == Step::driver) {
                if (intro.fromProfiles) change(profiles);
                else ready();
            } else if (intro.step == Step::ready) change(homePage);
            else if (intro.step == Step::choose) DestroyWindow(window);
            else showStep(Step::choose);
            refresh();
            return;
        }
        if (capture >= 0) capture = -1;
        else if (page == preferences) { leaveSettings(false); return; }
        else if (page != homePage) {
            draft = saved;
            change(homePage);
        } else DestroyWindow(window);
        refresh();
    }
    bool button(RectF r, Action click) {
        int id = int(buttons.size());
        buttons.push_back({r,std::move(click)});
        return keyboard ? focus == id : hovered == id;
    }
    int hit(LPARAM point) const {
        for (size_t i = 0; i < buttons.size(); ++i)
            if (buttons[i].rect.Contains(GET_X_LPARAM(point)/scale, GET_Y_LPARAM(point)/scale)) return int(i);
        return -1;
    }
    void activate(int index) {
        if (index < 0 || size_t(index) >= buttons.size()) return;
        auto invoke = buttons[index].click; // A page change invalidates all buttons.
        focus = index;
        capture = -1;
        invoke();
        refresh();
    }
    void option(Canvas& c, RectF r, const Text& name, Action click) {
        bool hot = button(r,std::move(click));
        c.fill(r,hot ? yellow : charcoal);
        c.center(name,r,17,hot ? ink : white);
    }

    void startGame() {
        if (!fs::exists(home / "settings.ini")) save();
        result = LauncherResult::play;
        DestroyWindow(window);
    }
    void driverPage(int number) {
        menu.panel = Panel::drivers;
        menu.entries.clear();
        constexpr int count = HomeMenu::perPage;
        menu.pages = (int(drivers.size())+count-1)/count;
        menu.page = (number+menu.pages)%menu.pages;
        const int begin = menu.page*count;
        int selected = 0;
        for (int i=begin; i<begin+count && i<int(drivers.size()); ++i) {
            const auto& key = drivers[i];
            menu.entries.push_back({key,readDriver(home,key).driver});
            if (key == saved.profile) selected = i-begin;
        }
        resetFocus(selected);
    }
    void homeCommand(HomeCommand command, int value) {
        switch (command) {
        case HomeCommand::play: startGame(); break;
        case HomeCommand::drivers:
            listDrivers();
            driverPage(int(std::find(drivers.begin(),drivers.end(),saved.profile)-drivers.begin())/HomeMenu::perPage);
            break;
        case HomeCommand::settings:
            draft = saved;
            panel.wheelPanel.preview.clear();
            panel.wheelPanel.tab = WheelTab::device;
            scanAfter = 0;
            section = Section::display;
            panel.page = Controls::gamepad;
            screen = DisplayArea::measure(nullptr,saved);
            change(preferences);
            break;
        case HomeCommand::files: change(files); break;
        case HomeCommand::verify: checkFiles(); resetFocus(); break;
        case HomeCommand::browse: browse(); break;
        case HomeCommand::select:
            draft.profile = menu.entries.at(value).key;
            save();
            change(homePage);
            break;
        case HomeCommand::page: driverPage(menu.page+value); break;
        case HomeCommand::manage: change(profiles); break;
        case HomeCommand::back: back(); break;
        }
    }
    void setting(Setting command, int value) {
        auto& pad = draft.bindings.gamepad;
        if (command != Setting::test) panel.testing = false;
        switch (command) {
        case Setting::section:
            if (Section(value)!=Section::wheel) stopMonitor();
            section = Section(value);
            resetFocus(focus);
            break;
        case Setting::camera: draft.view = presentation::View(value); break;
        case Setting::window: draft.fullscreen = value != 0; break;
        case Setting::resolution: draft.scale = value; break;
        case Setting::limit: draft.fitSuperwide = !draft.fitSuperwide; break;
        case Setting::vsync: draft.vsync = !draft.vsync; break;
        case Setting::fps: draft.showFPS = !draft.showFPS; break;
        case Setting::bind: capture = value; break;
        case Setting::inputPage: {
            const auto next = Controls::Page(value);
            const bool child = next == Controls::mapping || next == Controls::advanced;
            const bool returning = panel.page == Controls::mapping || panel.page == Controls::advanced;
            if (child) panel.parentFocus = focus;
            panel.page = next;
            // The sidebar, two tabs and Reset precede the optional slot picker.
            if (child) resetFocus(sidebarButtons() + (panel.devices.active || pad.slot ? 4 : 3));
            else if (returning && next == Controls::gamepad) resetFocus(panel.parentFocus);
            else resetFocus(sidebarButtons()+value);
            break;
        }
        case Setting::open: resetFocus(panel.open(pad,value,focus)); break;
        case Setting::choose:
            panel.choose(pad,value);
            panel.devices.pollWindows(pad.slot);
            previousPad = panel.devices.pad.buttons;
            resetFocus(panel.returnFocus);
            break;
        case Setting::test: panel.testing = !panel.testing; break;
        case Setting::reset:
            if (panel.page == Controls::keyboard) draft.bindings.keys = input::Bindings{}.keys;
            else {
                const auto slot = pad.slot;
                pad = {};
                pad.slot = slot;
            }
            break;
        case Setting::wheelPage:
            panel.wheelPanel.edit();
            panel.wheelPanel.tab = WheelTab(value);
            if (!panel.wheelPanel.monitoring()) stopMonitor();
            resetFocus(focus);
            break;
        case Setting::browseWheel: {
            auto& wheels = panel.wheelPanel;
            wheels.browse(draft.wheelChoice,value);
            const auto* d = wheels.shown(draft.wheelChoice);
            const int tabs = d ? WheelPanel::tabCount(*d,d==wheels.devices.selected(draft.wheelChoice)) : 1;
            resetFocus(sidebarButtons()+tabs+int(value>0));
            break;
        }
        case Setting::useWheel:
        case Setting::enableForce: {
            const auto& wheels = panel.wheelPanel;
            const auto* d = wheels.shown(draft.wheelChoice);
            if (!d || !d->usable) break;
            if (playing) {
                if (command==Setting::enableForce && d->supportsFeedback())
                    draft.wheelChoice.feedback = !draft.wheelChoice.feedback;
                break;
            }
            const bool active = wheels.devices.selected(draft.wheelChoice)==d;
            draft.selectWheel(home/"settings.ini",*d);
            if (command==Setting::useWheel) draft.wheelChoice.enabled = !active;
            else if (active && d->supportsFeedback()) draft.wheelChoice.feedback = !draft.wheelChoice.feedback;
            const int tabs = WheelPanel::tabCount(*d,draft.wheelChoice.enabled);
            resetFocus(sidebarButtons()+tabs+(wheels.devices.list.size()>1 ? 2 : 0)+2*int(command==Setting::enableForce));
            break;
        }
        case Setting::wheelOverlay: draft.steeringWheel.overlay = !draft.steeringWheel.overlay; break;
        case Setting::resetWheel: {
            auto& w = draft.steeringWheel;
            const wheel::Preferences defaults;
            w.gain = defaults.gain;
            w.mix = defaults.mix;
            w.overlay = defaults.overlay;
            break;
        }
        case Setting::sourceAction: {
            auto& wheels=panel.wheelPanel;
            const auto* d=wheels.devices.selected(draft.wheelChoice);
            if (playing || !d || wheels.shown(draft.wheelChoice)!=d) break;
            auto& editor=wheels.source;
            if (!editor.active()) wheels.edit();
            editor.command(value,*d,wheels.devices,wheels.readings,draft.steeringWheel);
            if (!wheels.monitoring()) stopMonitor();
            resetFocus(sidebarButtons()+WheelPanel::tabCount(*d,true));
            break;
        }
        case Setting::rimAction: {
            auto& wheels=panel.wheelPanel;
            auto& editor=wheels.rim;
            const auto* d=wheels.shown(draft.wheelChoice);
            if (!d || (!playing && d!=wheels.devices.selected(draft.wheelChoice)) ||
                wheels.tab!=WheelTab::buttons || wheels.frame.status!=wheel::MonitorFrame::Status::live) break;
            auto serial=wheels.frame.presses;
#ifdef F355_MACHINE
            // Don't bind a press delivered between the last timer tick and the click.
            auto it=monitors.find(draft.steeringWheel.sources.buttons);
            if (it!=monitors.end() && it->second && value<wheel::RimButtons::slots)
                serial=it->second->read().presses;
#endif
            const int row=editor.slot;
            editor.command(value,draft.steeringWheel.rims,
                           SourceEditor::defaults(*d,draft.steeringWheel.sources),serial);
            int target=sidebarButtons()+WheelPanel::tabCount(*d,true);
            if (editor.naming()) ++target;
            else if (editor.mode==RimEditor::mapping) {
                if (row>=0) target+=5+row;
                else if (value==RimEditor::next) ++target;
            }
            resetFocus(target);
            break;
        }
        case Setting::editAxis: {
            auto& wheels = panel.wheelPanel;
            const auto* d = wheels.shown(draft.wheelChoice);
            if (!d || (!playing && d!=wheels.devices.selected(draft.wheelChoice))) break;
            const int parent = wheels.editing==2 ? 1 : 0;
            wheels.edit(value);
            resetFocus(sidebarButtons()+WheelPanel::tabCount(*d,true)+(value<0 ? parent : 0));
            break;
        }
        case Setting::captureRange:
        case Setting::cancelRange:
        case Setting::resetAxis:
        case Setting::invertAxis: {
            auto& wheels = panel.wheelPanel;
            if (wheels.editing<0) break;
            auto& axis = draft.steeringWheel.calibration.axes[wheels.editing];
            if (command==Setting::captureRange) {
                if (!wheels.range.advance(wheels.editing==0,axis,GetTickCount64())) break;
                wheels.rangeSet = !wheels.range.active();
                resetFocus(focus);
            } else if (command==Setting::cancelRange) {
                wheels.range = {};
                resetFocus(focus-1);
            } else if (command==Setting::resetAxis) {
                axis = {};
                wheels.rangeSet = false;
            } else axis.reverse = !axis.reverse;
            break;
        }
        case Setting::mute: draft.volume = 0; break;
        case Setting::full: draft.volume = 100; break;
        case Setting::innerZone:
        case Setting::outerZone:
        case Setting::deadZone:
        case Setting::sensitivity:
        case Setting::throttleDead:
        case Setting::brakeDead:
        case Setting::wheelGain:
        case Setting::road:
        case Setting::kerb:
        case Setting::impact:
        case Setting::damping:
        case Setting::volume: break; // Adjusted by dragging or pressing Left/Right.
        case Setting::skip: draft.skip = !draft.skip; break;
        case Setting::playIntro: draft.playIntro = !draft.playIntro; break;
        case Setting::record: draft.recordGameplay = !draft.recordGameplay; break;
        case Setting::cancel: leaveSettings(false); break;
        case Setting::save: leaveSettings(true); break;
        case Setting::exitToDesktop:
            result = LauncherResult::exitToDesktop;
            close();
            break;
        }
    }
    void preferencesPage(Canvas& c) {
        if (!settingsArt) {
            settingsArt = std::make_unique<Bitmap>(int(width*scale+.5f),int(height*scale+.5f),PixelFormat32bppPARGB);
            Canvas bg(*settingsArt,scale);
            SettingsView::artwork(bg,art);
        }
        SettingsView view{c,section,draft,saved,screen,capture,panel,[this](RectF r,Setting command,int arg) {
            const auto hot = button(r,[this,command,arg]{ setting(command,arg); });
            auto& b = buttons.back();
            auto& pad = draft.bindings.gamepad;
            switch (command) {
            case Setting::innerZone:
            case Setting::outerZone: {
                auto& axis = draft.steeringWheel.calibration.axes[panel.wheelPanel.editing];
                b.slider = command==Setting::innerZone ? &axis.inner : &axis.outer;
                break;
            }
            case Setting::wheelGain: b.slider = &draft.steeringWheel.gain; break;
            case Setting::road: b.slider = &draft.steeringWheel.mix.road; break;
            case Setting::kerb: b.slider = &draft.steeringWheel.mix.kerb; break;
            case Setting::impact: b.slider = &draft.steeringWheel.mix.impact; break;
            case Setting::damping: b.slider = &draft.steeringWheel.mix.damping; break;
            case Setting::volume: b.slider = &draft.volume; break;
            case Setting::deadZone: b.slider = &pad.deadPercent; break;
            case Setting::sensitivity: b.slider = &pad.sensitivity; break;
            case Setting::throttleDead: b.slider = &pad.throttleDead; break;
            case Setting::brakeDead: b.slider = &pad.brakeDead; break;
            default: break;
            }
            if (b.slider) {
                b.maximum = arg;
                b.step = command == Setting::volume ? 5 : 1;
            }
            return hot;
        },keyName,playing};
        view.draw(*settingsArt);
    }
    bool slide(LPARAM point) {
        if (pressed < 0 || size_t(pressed) >= buttons.size()) return false;
        const auto& b = buttons[pressed];
        if (!b.slider) return false;
        const float x = (GET_X_LPARAM(point)/scale-b.rect.X-10)/(b.rect.Width-20);
        *b.slider = int(std::clamp(x,0.f,1.f)*(b.maximum/b.step)+.5f)*b.step;
        focus = pressed;
        capture = -1;
        keyboard = false;
        refresh();
        return true;
    }
    void welcome(Canvas& c) {
        HomeView view{c,menu,draft,profile.driver,[this](RectF r,HomeCommand command,int value) {
            return button(r,[this,command,value]{ homeCommand(command,value); });
        }};
        if (page == files)
            view.files = {(home/"game").wstring(),fileStatus,audit.valid(),checkingImage,verified,progress.cancel,displayed};
        view.draw();
    }
    void cycle(int delta) {
        auto current = std::find(drivers.begin(),drivers.end(),draft.profile);
        const auto n = int(drivers.size());
        draft.profile = drivers[(int(current-drivers.begin())+n+delta)%n];
        profile = readDriver(home,draft.profile);
        presetPage = 0;
    }
    void beginDriver(bool fromProfiles) {
        intro = FirstRun{};
        intro.fromProfiles = fromProfiles;
        if (fromProfiles) change(firstRun);
        showStep(Step::driver);
    }
    void ready() {
        intro.driver = readDriver(home,saved.profile).driver;
        showStep(Step::ready);
    }
    void submitDriver() {
        std::string key;
        try {
            key = createDriver(home,intro.driver,saved.profile);
        } catch (const std::exception& e) {
            intro.error = fs::u8path(e.what()).wstring();
            resetIntro();
            return;
        }
        // The pair is now a complete profile, even if settings.ini is locked.
        auto previous = draft.profile;
        draft.profile = key;
        try {
            save();
        } catch (const std::exception&) {
            draft.profile = previous;
            intro.error = L"Driver created. Select it in Profiles when settings.ini is writable.";
            resetIntro();
            return;
        }
        if (intro.fromProfiles) change(profiles);
        else ready();
    }
    void askDeleteDriver() {
        deleteNext = driverAfterDelete(drivers,saved.profile,draft.profile);
        if (draft.profile != saved.profile) deleteStatus = L"Your active driver will stay the same.";
        else if (drivers.size() == 1) deleteStatus = L"You’ll start with a fresh Default driver.";
        else deleteStatus = L"New active driver  ·  " + driverLabel(readDriver(home,deleteNext).driver,deleteNext);
        deleteError.clear();
        deleteFocus = focus;
        resetFocus(); // Cancel is the first action, including on a gamepad.
    }
    void confirmDeleteDriver() {
        try {
            deleteDriver(home,draft.profile,deleteNext,saved);
        } catch (const std::exception& e) {
            deleteError = fs::u8path(e.what()).wstring();
            resetFocus();
            return;
        }
        deleteNext.clear();
        draft = saved;
        change(profiles);
    }
    void deletionPrompt(Canvas& c) {
        c.label(L"Delete driver?",{58,144,962,44},28,white,true);
        c.fill({58,211,962,76},charcoal);
        c.label(driverLabel(profile.driver,draft.profile),{76,216,926,36},21,yellow,true);
        c.label(L"player-" + fs::path(draft.profile).wstring() + L".sav",{76,251,926,28},16,silver);
        c.label(L"This permanently deletes both memory cards, car setups, the previous save and quick saves.",
                {58,312,962,36},19,white);
        c.label(deleteStatus,{58,357,962,36},19,white,true);
        if (!deleteError.empty()) c.paragraph(deleteError,{58,426,962,128},18,0xffff9188);
        RectF cancel{58,628,166,55}, confirm{803,628,217,55};
        option(c,cancel,L"Cancel",[this]{ back(); });
        const bool hot = button(confirm,[this]{ confirmDeleteDriver(); });
        c.fill(confirm,hot ? red : charcoal);
        c.center(L"Delete driver",confirm,18,hot ? white : 0xffff9188);
    }
    void driver(Canvas& c) {
        c.label(saved.profile == draft.profile ? L"Active driver" : L"Switch driver",{58,144,280,40},23,white,true);
        c.label(L"Each driver has two independent memory cards.",{58,186,455,32},17,silver);
        if (drivers.size() > 1) {
            option(c,{555,143,51,52},L"‹",[this]{ cycle(-1); });
            option(c,{969,143,51,52},L"›",[this]{ cycle(1); });
        }
        const auto& identity = profile.driver;
        c.center(driverLabel(identity,draft.profile),{609,143,357,52},20,white);
        const Text info = !profile.published && !profile.unavailable ? L"Cards created when you first play" :
                          L"player-" + fs::path(draft.profile).wstring() + L".sav";
        c.center(info,{555,198,465,29},15,silver,false);
        option(c,{806,53,214,48},L"+   New driver",[this]{ beginDriver(true); });
        c.line(58,251,1020,251,divider,1);
        c.label(L"Saved car setups",{58,267,495,40},23,white,true);
        if (profile.unavailable) {
            c.label(L"Couldn’t read these cards. Check the save and verify the game files.",{58,329,962,38},17,red);
            return;
        }
        if (profile.presets.empty()) {
            c.label(L"No setups saved yet.",{58,327,962,38},18,white,true);
            c.label(L"Use Car Settings → Save in the game to keep a car number, colour and tuning together.",
                    {58,365,962,36},17,silver);
            return;
        }
        constexpr unsigned rows = 4;
        const unsigned pages = (unsigned(profile.presets.size()) + rows - 1) / rows;
        if (pages > 1) {
            option(c,{848,270,43,36},L"‹",[this,pages]{ presetPage = (presetPage+pages-1)%pages; });
            c.center(std::to_wstring(presetPage+1)+L" / "+std::to_wstring(pages),{891,270,86,36},16,white);
            option(c,{977,270,43,36},L"›",[this,pages]{ presetPage = (presetPage+1)%pages; });
        }
        for (unsigned i=0; i<rows; ++i) {
            const auto index = presetPage*rows+i;
            if (index >= profile.presets.size()) break;
            const auto& entry = profile.presets[index];
            const auto& s = entry.setup;
            const float y = 321.f+i*47;
            c.fill({58,y,962,44},charcoal);
            c.label(L"A"+std::to_wstring(entry.card),{74,y,75,44},16,silver,true);
            c.label(Text(s.name.begin(),s.name.end()),{155,y,368,44},18,white,true);
            c.label(L"#"+std::to_wstring(s.number),{530,y,112,44},18,white,true);
            c.label(fs::path(car_settings::colours[s.colour]).wstring(),{660,y,337,44},17,white);
        }
        c.label(L"Choose Car Settings → Load in the game to use a saved setup.",{58,521,962,36},16,silver);
    }

    void checkFiles() {
        fileStatus = L"Checking installation\u2026";
        verified = false;
        audit = std::async(std::launch::async,[path=home]{ verifyInstallation(path); });
    }
    void resetIntro(int index = 0) {
        DragAcceptFiles(window,intro.acceptsDrop());
        resetFocus(index);
    }
    void showStep(Step next) {
        intro.step = next;
        intro.dialog = Dialog::none;
        intro.dropdown = -1;
        if (next == Step::choose) intro.source.clear();
        resetIntro();
    }
    void problem(const Text& title, const Text& detail) {
        if (page == firstRun) {
            intro.problem = title;
            intro.detail = detail;
            showStep(Step::problem);
        } else {
            verified = false;
            fileStatus = detail;
        }
    }
    void startImageJob(fs::path source, media::Action action) {
        if (audit.valid()) return;
        if (page == firstRun) {
            intro.source = source;
            showStep(action == media::Action::identify ? Step::identifying : Step::installing);
        }
        progress.percent = displayed = 0;
        progress.copied = copied = 0;
        progress.cancel = false;
        verified = false;
        checkingImage = true;
        fileStatus = source.filename().wstring();
        resetFocus();
        audit = std::async(std::launch::async,[path=home,source,action,&state=progress] {
            media::importImage(path,source,action,state,locations().install / "setup");
        });
        refresh();
    }
    void selectImage(const fs::path& source) {
        startImageJob(source,page == firstRun ? media::Action::identify : media::Action::check);
    }
    void introCommand(Command command, int value) {
        switch (command) {
        case Command::browse:
            if (intro.dialog == Dialog::help) back();
            browse();
            break;
        case Command::help:
            intro.dialog = Dialog::help;
            resetIntro();
            break;
        case Command::back: back(); break;
        case Command::install: startImageJob(intro.source,media::Action::install); break;
        case Command::name: break;
        case Command::country:
            intro.driver.country = DriverName::countries[value];
            break;
        case Command::create: submitDriver(); break;
        case Command::play: startGame(); break;
        case Command::launcher: change(homePage); break;
        case Command::setup:
            draft = saved;
            intro.dialog = Dialog::quick;
            resetIntro();
            break;
        case Command::field:
            intro.dropdown = value;
            resetIntro(FirstRun::selected(draft,value));
            break;
        case Command::pick:
            intro.pick(draft,value);
            back();
            break;
        case Command::save:
            save();
            intro.dialog = Dialog::none;
            resetIntro();
            break;
        }
    }
    void browse() {
        wchar_t path[32768]{};
        OPENFILENAMEW dialog{sizeof(dialog)};
        dialog.hwndOwner = window;
        dialog.lpstrFile = path;
        dialog.nMaxFile = 32768;
        dialog.lpstrTitle = L"Select your F355 Challenge USA disc image";
        dialog.lpstrFilter = L"Dreamcast disc images (*.chd, *.gdi, *.cue, *.cdi, *.iso)\0*.chd;*.gdi;*.cue;*.cdi;*.iso\0";
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
        if (GetOpenFileNameW(&dialog)) selectImage(path);
        else if (CommDlgExtendedError()) {
            problem(L"File picker unavailable",L"Could not open the file picker. Drop the image onto this page instead.");
        }
    }

    void profilesPage(Canvas& c) {
        c.fill({0,0,width,height},deck);
        c.tricolor(59,35);
        c.label(L"Profiles",{55,45,400,61},40,white,true);
        art.title(c,{453,52,264,52});
        c.fill({0,582,width,height-582},0xff0e1013);
        c.line(0,582,width,582,divider,1);
        if (!deleteNext.empty()) return deletionPrompt(c);
        driver(c);
        const bool changed = draft.profile != saved.profile;
        RectF cancel{58,628,166,55};
        const bool hot = button(cancel,[this]{ back(); });
        c.outline(cancel,hot ? yellow : silver);
        c.center(changed ? L"Cancel" : L"Back",cancel,18,white);
        if (profile.published) {
            RectF remove{555,628,203,55};
            const bool active = button(remove,[this]{ askDeleteDriver(); });
            c.outline(remove,active ? yellow : divider);
            c.center(L"Delete driver",remove,18,active ? yellow : 0xffff9188);
        }
        if (changed) {
            RectF apply{803,628,217,55};
            c.action(apply,button(apply,[this]{ save(); change(homePage); }));
            c.center(L"Use driver",apply,18,ink);
        }
    }
    void draw(Canvas& c) {
        buttons.clear();
        if (page == firstRun) {
            if (!background) {
                background = std::make_unique<Bitmap>(int(width*scale+.5f),int(FirstRunView::top*scale+1),PixelFormat32bppPARGB);
                Canvas bg(*background,scale);
                art.setup(bg);
            }
            c.g.DrawImage(background.get(),RectF(0,0,width,FirstRunView::top));
            FirstRunView view{c,intro,saved,draft,[this](RectF r,Command cmd,int arg) {
                return button(r,[this,cmd,arg]{ introCommand(cmd,arg); });
            },focus == 0};
            view.draw(displayed,copied,progress.cancel);
        } else if (page == preferences) {
            preferencesPage(c);
        } else if (page == homePage || page == files) {
            if (!background) {
                background = std::make_unique<Bitmap>(int(width*scale+.5f),int(homeFooter*scale+.5f),PixelFormat32bppPARGB);
                Canvas bg(*background,scale);
                art.home(bg);
            }
            c.g.DrawImage(background.get(),RectF(0,0,width,homeFooter));
            welcome(c);
        } else profilesPage(c);
        if ((page != firstRun || intro.dialog == Dialog::none) && menu.panel == Panel::none && panel.dropdown < 0) {
            if (!playing) {
                bool mini = button({1016,0,52,43},[this]{ ShowWindow(window,SW_MINIMIZE); });
                c.fill({1016,0,52,43},mini ? charcoal : 0xec151619);
                c.line(1035,24,1049,24,white,1.6f);
            }
            bool exitHot = button({1068,0,52,43},[this]{ close(); });
            c.fill({1068,0,52,43},exitHot ? red : 0xec151619);
            c.line(1088,15,1100,27,white,1.6f);
            c.line(1088,27,1100,15,white,1.6f);
        }
        if (keyboard && focus >= 0 && size_t(focus) < buttons.size()) {
            // Play already changes colour along its angled silhouette.
            if (page == homePage && menu.panel == Panel::none && focus == 0) return;
            auto r = buttons[focus].rect;
            r.Inflate(-3,-3);
            c.outline(r,yellow,2);
        }
    }
    void paint(HDC dc) {
        RECT r{};
        GetClientRect(window,&r);
        if (!r.right || !r.bottom) return;
        pixels.resize(size_t(r.right) * r.bottom);
        {
            Bitmap buffer(r.right,r.bottom,r.right*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(pixels.data()));
            Canvas c(buffer,scale);
            draw(c);
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = r.right;
        info.bmiHeader.biHeight = -r.bottom;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        SetDIBitsToDevice(dc,0,0,r.right,r.bottom,0,0,0,r.bottom,pixels.data(),&info,DIB_RGB_COLORS);
    }

    void key(int vk) {
        if (vk == VK_ESCAPE) { back(); return; }
        if (panel.wheelPanel.rim.naming() && (vk==VK_SPACE || vk==VK_BACK)) return;
        if (capture >= 0) {
            if (bindable(vk)) {
                draft.bind(capture,vk);
                capture = -1;
            }
        }
        else if (page == firstRun && intro.step == Step::driver && focus == 0 &&
                 (vk == VK_RETURN || vk == VK_BACK)) {
            if (vk == VK_RETURN) submitDriver();
            else intro.type(L'\b');
        }
        else if (vk == VK_RETURN || vk == VK_SPACE) {
            activate(focus);
        } else if (!buttons.empty() && (vk == VK_TAB || (vk >= VK_LEFT && vk <= VK_DOWN))) {
            int n = int(buttons.size());
            bool reverse = vk == VK_LEFT || vk == VK_UP || (vk == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000));
            int next = (focus+n+(reverse ? -1 : 1))%n;
            if (focus >= 0 && focus < n && buttons[focus].slider && (vk == VK_LEFT || vk == VK_RIGHT)) {
                auto& b = buttons[focus];
                *b.slider = std::clamp(*b.slider+(reverse ? -b.step : b.step),0,b.maximum);
                next = focus;
            }
            if (page == firstRun && intro.step == Step::driver) {
                constexpr int count = FirstRun::countryCount;
                if (focus >= 1 && focus <= count) {
                    if (vk == VK_LEFT || vk == VK_RIGHT) {
                        next = 1 + (next + count - 1) % count;
                        intro.driver.country = DriverName::countries[next-1];
                    } else next = reverse ? 0 : count + 1;
                } else if (next >= 1 && next <= count) next = intro.countryFocus();
            }
            focus = next;
            keyboard = true;
        }
        refresh();
    }

    void tick() {
        pollWheels();
        pollMonitor();
        if (checkingImage && (progress.percent != displayed || progress.copied != copied)) {
            displayed = progress.percent;
            copied = progress.copied;
            refresh();
        }
        if (audit.valid() && audit.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                audit.get();
                fileStatus = L"All 467 game files and system data verified.";
                if (page == firstRun) {
                    if (intro.step == Step::installing) beginDriver(false);
                    else showStep(progress.cancel ? Step::choose : Step::review);
                    fileStatus.clear();
                } else if (checkingImage) fileStatus = L"Compatible USA disc image. All 467 game files match.";
                verified = true;
            } catch (const media::MissingTrack& e) {
                problem(L"Track file missing",fs::u8path(e.what()).wstring());
            } catch (const media::WrongRelease& e) {
                problem(L"US disc required",fs::u8path(e.what()).wstring());
            } catch (const std::exception& e) {
                if (page == firstRun && progress.cancel) showStep(Step::choose);
                else problem(intro.step == Step::installing ? L"Installation failed" : L"Check the image",
                             fs::u8path(e.what()).wstring());
            }
            checkingImage = false;
            refresh();
        }
        if (GetForegroundWindow() != window) return;
        auto& devices = panel.devices;
        const auto before = devices;
        devices.pollWindows(draft.bindings.gamepad.slot);
        const auto& pad = devices.pad;
        const bool changed = before.active != devices.active;
        const WORD edge = changed ? 0 : pad.buttons & ~previousPad;
        previousPad = pad.buttons;
        if (page == preferences && section == Section::controls && panel.page != Controls::keyboard) {
            if (changed || before.connected != devices.connected) {
                if (changed) panel.testing = false;
                panel.dropdown = -1;
                panel.parentFocus = sidebarButtons();
                resetFocus(sidebarButtons());
            } else if (before.pad.buttons != pad.buttons || before.pad.lx != pad.lx || before.pad.rx != pad.rx ||
                       before.pad.rt != pad.rt || before.pad.lt != pad.lt) refresh();
            if (panel.testing) {
                // View is outside the game's configurable buttons.
                if (edge & XINPUT_GAMEPAD_BACK) back();
                return;
            }
        }
        // Some wheels are also visible as XInput pads. A test press
        // must not navigate out of the button monitor or save settings.
        if (page==preferences && section==Section::wheel &&
            (panel.wheelPanel.source.active() || panel.wheelPanel.tab==WheelTab::buttons || panel.wheelPanel.editing>=0)) return;
        if (capture >= 0) {
            if (edge & XINPUT_GAMEPAD_B) back();
            return;
        }
        if (edge & XINPUT_GAMEPAD_B) key(VK_ESCAPE);
        else if (edge & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START)) key(VK_RETURN);
        else if (edge & XINPUT_GAMEPAD_DPAD_LEFT) key(VK_LEFT);
        else if (edge & XINPUT_GAMEPAD_DPAD_RIGHT) key(VK_RIGHT);
        else if (edge & XINPUT_GAMEPAD_DPAD_UP) key(VK_UP);
        else if (edge & XINPUT_GAMEPAD_DPAD_DOWN) key(VK_DOWN);
    }

    LRESULT event(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
#ifdef F355_MACHINE
        case WM_ACTIVATEAPP:
            if (playing && !wp) wheel::interruptSettings();
            break;
#endif
        case WM_DEVICECHANGE:
#ifdef F355_MACHINE
            if (playing) wheel::interruptSettings();
#endif
            scanAfter = GetTickCount64()+350;
            break;
        case WM_KILLFOCUS:
            stopMonitor();
            panel.wheelPanel.frame.status = wheel::MonitorFrame::Status::paused;
            dismissKey = 0;
            panel.testing = false;
            panel.devices.pad = {};
            previousPad = 0xffff;
            refresh();
            break;
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            if (page == preferences) {
                screen = DisplayArea::measure(GetWindow(window,GW_OWNER),saved);
                refresh();
            }
            break;
        case WM_DROPFILES: {
            auto drop = reinterpret_cast<HDROP>(wp);
            wchar_t path[32768]{};
            const bool single = DragQueryFileW(drop,0xffffffff,nullptr,0) == 1
                && DragQueryFileW(drop,0,path,32768);
            DragFinish(drop);
            if ((page == files || (page == firstRun && intro.acceptsDrop())) && !audit.valid()) {
                if (single) selectImage(path);
                else {
                    intro.source.clear();
                    problem(L"Choose one file",L"Drop just one image or descriptor. Keep its track files in the same folder.");
                    refresh();
                }
            }
            return 0;
        }
        case WM_CLOSE: close(); return 0;
        case WM_DESTROY:
            stopMonitor();
            progress.cancel = true;
            // A synchronous WM_CLOSE can arrive inside GetMessage. Wake it
            // without leaving a quit event for the game.
            PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            auto dc = BeginPaint(window,&ps);
            paint(dc);
            EndPaint(window,&ps);
            return 0;
        }
        case WM_PRINT:
        case WM_PRINTCLIENT: paint(reinterpret_cast<HDC>(wp)); return 0;
        case WM_NCHITTEST: {
            POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            ScreenToClient(window,&pt);
            return pt.y < 45*scale && pt.x < 1016*scale ? HTCAPTION : HTCLIENT;
        }
        case WM_MOUSEMOVE: {
            if ((wp & MK_LBUTTON) && slide(lp)) return 0;
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};
            TrackMouseEvent(&track);
            int target = hit(lp);
            SetCursor(LoadCursor(nullptr,target >= 0 ? IDC_HAND : IDC_ARROW));
            if (hovered != target || keyboard) {
                hovered = target;
                keyboard = false;
                refresh();
            }
            return 0;
        }
        case WM_MOUSELEAVE: hovered = -1; refresh(); return 0;
        case WM_LBUTTONDOWN:
            pressed = hit(lp);
            SetCapture(window);
            slide(lp);
            return 0;
        case WM_LBUTTONUP: {
            int target = hit(lp);
            if (slide(lp)) { pressed = -1; ReleaseCapture(); return 0; }
            ReleaseCapture();
            if (page == preferences && panel.dropdown >= 0 && target == -1 && pressed == -1) {
                back();
                return 0;
            }
            if (menu.panel != Panel::none && target == -1 && pressed == -1 &&
                !menu.bounds().Contains(GET_X_LPARAM(lp)/scale,GET_Y_LPARAM(lp)/scale)) {
                back();
                return 0;
            }
            if (page == firstRun && target == -1 && pressed == -1 &&
                (intro.dropdown >= 0 || (intro.dialog != Dialog::none &&
                !RectF(228,108,664,516).Contains(GET_X_LPARAM(lp)/scale,GET_Y_LPARAM(lp)/scale)))) {
                back();
                return 0;
            }
            if (pressed == target) activate(target);
            pressed = -1;
            return 0;
        }
        case WM_SYSKEYDOWN:
        case WM_KEYDOWN:
            // Don't send a held Esc or F10 to SDL as a fresh press when
            // focus returns. Ignore the release of the opening key.
            if (playing && (wp == VK_F10 || wp == VK_ESCAPE)) {
                if (!(lp & (1LL << 30))) dismissKey = wp;
                return 0;
            }
            if (msg == WM_SYSKEYDOWN) break;
            if (!(lp & (1LL << 30)) || wp == VK_BACK) key(int(wp));
            return 0;
        case WM_SYSKEYUP:
        case WM_KEYUP:
            if (playing && wp == dismissKey && dismissKey) {
                dismissKey = 0;
                if (wp == VK_F10) leaveSettings(false);
                else back();
                return 0;
            }
            break;
        case WM_CHAR:
            if (page==preferences && section==Section::wheel && panel.wheelPanel.rim.naming()) {
                panel.wheelPanel.rim.type(wchar_t(wp));
                refresh();
                return 0;
            }
            if (page == firstRun && intro.step == Step::driver && focus == 0 && wp >= 32) {
                intro.type(wchar_t(wp));
                refresh();
            }
            return 0;
        case WM_TIMER: tick(); return 0;
        }
        return DefWindowProcW(window,msg,wp,lp);
    }

    static LRESULT CALLBACK route(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto self = static_cast<Launcher*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->window = hwnd;
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        auto self = reinterpret_cast<Launcher*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if (!self) return DefWindowProcW(hwnd,msg,wp,lp);
        try {
            return self->event(msg,wp,lp);
        } catch (...) {
            self->failure = std::current_exception();
            self->close();
            return 0;
        }
    }
    LauncherResult run(HWND owner = nullptr) {
        WNDCLASSW wc{};
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"F355Launcher";
        wc.lpfnWndProc = route;
        wc.hCursor = LoadCursor(nullptr,IDC_ARROW);
        require(RegisterClassW(&wc) != 0,"Cannot register launcher");
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTOPRIMARY),&monitor);
        RECT area = monitor.rcWork;
        int w = area.right-area.left, h = area.bottom-area.top;
        float dpi = owner ? GetDpiForWindow(owner) : GetDpiForSystem();
        scale = (std::min)({dpi/96.f, w*.96f/width, h*.96f/height});
        int cx = int(width*scale+.5f), cy = int(height*scale+.5f);
        RECT anchor = area;
        if (owner) {
            screen = DisplayArea::measure(owner,saved);
            GetWindowRect(owner,&anchor);
        }
        int x = std::clamp((anchor.left+anchor.right-cx)/2,area.left,area.right-cx);
        int y = std::clamp((anchor.top+anchor.bottom-cy)/2,area.top,area.bottom-cy);
        if (!CreateWindowExW(owner ? 0 : WS_EX_APPWINDOW,wc.lpszClassName,
                owner ? L"F355 Settings" : L"F355 Launcher",
                WS_POPUP | WS_SYSMENU | (owner ? 0 : WS_MINIMIZEBOX),x,y,cx,cy,owner,nullptr,wc.hInstance,this)) {
            UnregisterClassW(wc.lpszClassName,wc.hInstance);
            throw std::runtime_error("Cannot create launcher");
        }
        if (owner) EnableWindow(owner,FALSE);
        SetTimer(window,1,40,nullptr);
        DragAcceptFiles(window,page == firstRun);
        ShowWindow(window,SW_SHOWDEFAULT);
        UpdateWindow(window);
        // SDL reuses this thread. Preserve any quit already addressed to the game.
        MSG message{};
        while (IsWindow(window)) {
            int status = GetMessageW(&message,nullptr,0,0);
            if (status <= 0) {
                close();
                if (!status && owner) PostQuitMessage(int(message.wParam));
                break;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        UnregisterClassW(wc.lpszClassName,wc.hInstance);
        if (failure) std::rethrow_exception(failure);
        return result;
    }
};
} // namespace f355::app::ui

namespace f355::app {
bool launch(const fs::path& home, Settings& settings) {
    ui::GraphicsSession graphics;
    ui::Launcher launcher(home,settings);
    return launcher.run() == LauncherResult::play;
}
LauncherResult editSettings(HWND owner, Settings& preferences) {
    require(owner != nullptr,"Cannot locate the game window");
    ui::GraphicsSession graphics;
    ui::Launcher launcher(locations().home,preferences,true);
    return launcher.run(owner);
}
} // namespace f355::app
