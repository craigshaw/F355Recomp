// SPDX-License-Identifier: GPL-2.0-or-later
#include "canvas.h"
#include "settings.h"
#include <windowsx.h>
#include <Xinput.h>
#include <functional>
#include <future>
#include <set>
#ifdef F355_MACHINE
#include "driver_profile.h"
#include "home.h"
#include "settings_view.h"
#include "../media/import.h"
#include "../media/image.h"
#include <commdlg.h>
#include <shellapi.h>
#endif

namespace f355::app::ui {
enum Page { homePage = -1, display, controls, audio, profiles, files, firstRun, preferences };
constexpr const wchar_t* titles[]{L"Display", L"Controls", L"Audio", L"Profiles", L"Game files"};
#ifndef F355_MACHINE
constexpr const wchar_t* actions[]{
    L"A  /  Confirm", L"B  /  Cancel", L"X", L"Y", L"Start", L"D-pad up", L"D-pad down",
    L"D-pad left", L"D-pad right", L"Steer left", L"Steer right", L"Accelerate", L"Brake"
};
#endif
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
    Poster poster;
    std::unique_ptr<Bitmap> background;
    std::vector<ARGB> pixels;
    Page page = homePage;
    std::vector<Button> buttons;
    int hovered = -1, focus = 0, pressed = -1, capture = -1;
    bool keyboard = false, play = false;
    std::vector<std::string> drivers;
#ifdef F355_MACHINE
    DriverProfile profile;
    HomeMenu menu;
    using Section = SettingsView::Section;
    using Setting = SettingsView::Command;
    Section section = Section::display;
    Controls panel;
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
#else
    bool editing = false;
    std::string newName;
#endif
    std::future<void> audit;
    Text fileStatus;
    bool verified = false;
    WORD previousPad = 0;
#ifndef F355_MACHINE
    ULONGLONG nextPoll = 0;
#endif
    std::exception_ptr failure;

    Launcher(const fs::path& home, Settings& prefs) : home(home), saved(prefs), draft(prefs) {
#ifdef F355_MACHINE
        if (needsImport(home)) page = firstRun;
        else profile = readDriver(home,draft.profile);
#endif
    }

    void refresh() { InvalidateRect(window, nullptr, FALSE); }
    void resetFocus(int index = 0) {
        capture = hovered = pressed = -1;
        focus = index;
        buttons.clear();
        refresh();
    }
    void listDrivers() {
        std::set<std::string> names{"default", saved.profile, draft.profile};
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
        if (page == firstRun || next == firstRun) background.reset();
        page = next;
#ifdef F355_MACHINE
        menu = HomeMenu{};
        if (page == files) menu.panel = Panel::files;
        DragAcceptFiles(window,page == files);
        if (page == profiles || page == homePage) {
            profile = readDriver(home,draft.profile);
            presetPage = 0;
        }
#else
        editing = false;
        newName.clear();
#endif
        if (page == profiles) listDrivers();
        resetFocus();
    }

    void save() {
        draft.save(home / "settings.ini");
        saved = draft;
    }
    void back() {
#ifdef F355_MACHINE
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
#endif
        if (capture >= 0) capture = -1;
#ifndef F355_MACHINE
        else if (editing) editing = false;
#endif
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
#ifndef F355_MACHINE
        editing = false;
#endif
        invoke();
        refresh();
    }
    void option(Canvas& c, RectF r, const Text& name, bool selected, Action click) {
        bool hot = button(r,std::move(click));
        c.fill(r, hot ? red : selected ? ink : white);
        c.center(name,r,17,hot || selected ? white : ink);
    }

    void startGame() {
        if (!fs::exists(home / "settings.ini")) save();
        play = true;
        DestroyWindow(window);
    }
#ifdef F355_MACHINE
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
            section = Section::display;
            panel.page = Controls::gamepad;
            screen = DisplayArea::primary();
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
        case Setting::section: section = Section(value); resetFocus(value); break;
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
            // Four sections, two tabs and Reset precede the optional slot picker.
            if (child) resetFocus(panel.devices.active || pad.slot ? 8 : 7);
            else if (returning && next == Controls::gamepad) resetFocus(panel.parentFocus);
            else resetFocus(4+value);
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
        case Setting::mute: draft.volume = 0; break;
        case Setting::full: draft.volume = 100; break;
        case Setting::deadZone:
        case Setting::sensitivity:
        case Setting::throttleDead:
        case Setting::brakeDead:
        case Setting::volume: break; // Adjusted by dragging or pressing Left/Right.
        case Setting::skip: draft.skip = !draft.skip; break;
        case Setting::record: draft.recordGameplay = !draft.recordGameplay; break;
        case Setting::cancel: draft = saved; change(homePage); break;
        case Setting::save: save(); change(homePage); break;
        }
    }
    void preferencesPage(Canvas& c) {
        if (!settingsArt) {
            Poster motegi(102);
            settingsArt = std::make_unique<Bitmap>(int(width*scale+.5f),int(height*scale+.5f),PixelFormat32bppPARGB);
            Canvas bg(*settingsArt,scale);
            SettingsView::artwork(bg,motegi.image.get(),poster.image.get(),home/"game");
        }
        SettingsView view{c,section,draft,saved,screen,capture,panel,[this](RectF r,Setting command,int arg) {
            const auto hot = button(r,[this,command,arg]{ setting(command,arg); });
            auto& b = buttons.back();
            auto& pad = draft.bindings.gamepad;
            switch (command) {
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
        },keyName};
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
#else
    void welcome(Canvas& c) {
        RectF r{56,270,218,65};
        bool hot = button(r,[this]{ startGame(); });
        c.fill(r,hot ? ink : red);
        PointF arrow[]{{85,292},{85,313},{102,302.5f}};
        SolidBrush brush(white);
        c.g.FillPolygon(&brush,arrow,3);
        c.label(L"PLAY",{119,268,110,65},26,white,false,StringAlignmentNear,L"Arial Black");
        for (float x : {227.f,237.f,247.f}) c.line(x,315,x+8,290,0x99ffffff,3);
        c.fill({0,footer,width,94},ink);
        for (int i = 0; i < 5; ++i) {
            float x = 224.f*i;
            RectF nav{x,footer,224,94};
            if (button(nav,[this,i] { change(Page(i)); })) {
                c.fill(nav,charcoal);
                c.fill({x,footer,224,4},red);
            }
            if (i) c.line(x,607,x,651,0xff414246,1);
            float offset = x + (i == files ? 38.f : i == audio ? 58.f : 48.f);
            c.icon(i,offset,613,white);
            c.label(titles[i],{offset+49,footer,136,92},19,white,true);
        }
        c.fill({0,676,width,56},charcoal);
        c.circle(41,704,4.5f,0xff75d7a0);
        c.label(L"Driver",{56,676,60,54},15,0xffbfc0c3);
        Text name = fs::path(draft.profile).wstring();
        c.label(name,{111,676,139,54},16,white,true);
        c.line(259,695,259,713,0xff565659,1);
        Text mode = draft.superwide() ? L"32:9" : draft.wide() ? L"16:9" : L"4:3";
        mode += draft.fullscreen ? L"   /   Fullscreen" : L"   /   Windowed";
        c.label(mode,{280,676,225,54},15,0xffdfdfe0);
        auto checkbox = [&](float x, float w, const Text& label, bool& value) {
            bool hover = button({x-8,676,w,56},[this,&value] { value = !value; save(); });
            RectF box{x,695,18,18};
            c.outline(box,hover ? white : 0xffbfc0c3,1.5f);
            if (value) {
                c.fill(box,red);
                c.line(x+3,704,x+7,708,white);
                c.line(x+7,708,x+15,699,white);
            }
            c.label(label,{x+30,676,w-38,54},15,white,true);
        };
        checkbox(504,185,L"Record gameplay",draft.recordGameplay);
        c.label(L"Hold Shift to show launcher",{690,676,229,54},14,0xffbfc0c3,false,StringAlignmentFar);
        checkbox(947,162,L"Skip launcher",draft.skip);
    }

    void video(Canvas& c) {
        auto row = [&](float y, const Text& title, const Text& description, bool& value,
                       const Text& first, const Text& second) {
            c.label(title,{58,y,375,32},21,ink,true);
            c.label(description,{58,y+32,463,29},16,muted);
            option(c,{545,y+7,235,47},first,!value,[&value] { value = false; });
            option(c,{785,y+7,235,47},second,value,[&value] { value = true; });
        };
        using presentation::View;
        c.label(L"Camera",{58,119,375,32},21,ink,true);
        c.label(draft.superwide() ? L"32:9 while driving. Menus stay at 4:3."
                                  : L"Show more of the track with a wider camera.",{58,151,463,29},16,muted);
        auto camera = [&](float x, float w, const Text& label, View view) {
            option(c,{x,126,w,47},label,draft.view == view,[this,view] { draft.view = view; });
        };
        camera(545,235,L"4:3   Original",View::original);
        camera(785,235,L"16:9   Wide",View::wide);
        const float step = draft.superwide() ? 77.f : 92.f;
        row(119+step,L"Window",L"Alt+Enter toggles fullscreen. F11 saves. F12 resumes.",draft.fullscreen,L"Windowed",L"Fullscreen");
        float y = 119+2*step;
        const bool fitting = draft.superwide() && draft.fitSuperwide;
        c.label(fitting ? L"Maximum resolution" : L"Rendering resolution",{58,y,388,32},21,ink,true);
        const Text resolution = (fitting ? L"Up to " : L"") + draft.renderSize(draft.scale*480) + L" while driving.";
        c.label(draft.superwide() ? resolution : L"Higher resolutions use more GPU power.",{58,y+32,454,29},16,muted);
        for (int i = 1; i <= 4; ++i)
            option(c,{545.f+120*(i-1),y+7,115,47},std::to_wstring(480*i)+L"p",draft.scale == i,
                   [this,i] { draft.scale = i; });
        if (draft.superwide()) {
            y += step;
            row(y,L"32:9 rendering",L"Fit display limits rendering to the visible image.",
                draft.fitSuperwide,L"Fixed",L"Fit display");
        }
        row(y+step,L"VSync",L"Synchronise frames with the display.",draft.vsync,L"Off",L"On");
        row(y+2*step,L"FPS counter",L"Press F during play to show or hide the counter.",draft.showFPS,L"Off",L"On");
    }

    void stepper(Canvas& c, float x, float y, int& value, int limit) {
        option(c,{x,y,48,45},L"\u2212",false,[&value]{ value = (std::max)(0,value-5); });
        c.center(std::to_wstring(value)+L"%",{x+48,y,97,45},18);
        option(c,{x+145,y,48,45},L"+",false,[&value,limit]{ value = (std::min)(limit,value+5); });
    }
    void sound(Canvas& c) {
        c.label(L"Master volume",{58,200,470,41},24,ink,true);
        c.label(L"Changes take effect when the game starts.",{58,245,550,33},17,muted);
        stepper(c,827,211,draft.volume,100);
        for (int i = 0; i < 20; ++i) {
            const float x = 59.f+48.2f*i;
            int value = 5*(i+1);
            bool hot = button({x,307,48.2f,63},[this,value]{ draft.volume = value; });
            c.fill({x,307,45,63},hot ? ink : draft.volume >= value ? red : rule);
        }
        option(c,{58,408,160,46},L"Mute",draft.volume == 0,[this]{ draft.volume = 0; });
        option(c,{226,408,160,46},L"Full volume",draft.volume == 100,[this]{ draft.volume = 100; });
    }

    void bindings(Canvas& c) {
        c.label(capture >= 0 ? L"Press a letter (except F), number, arrow, Enter, Space, Ctrl or Shift. Esc cancels."
                             : L"Select a key to change it. Assigning an occupied key swaps the two bindings.",
                {58,102,953,36},16,capture >= 0 ? red : muted);
        for (int i = 0; i < 13; ++i) {
            int id = (i + 9) % 13;
            float x = i < 7 ? 58.f : 570.f;
            float y = 157.f + 49*(i%7);
            c.label(actions[id],{x,y,244,38},17,ink,true);
            option(c,{x+253,y,197,38},capture == id ? L"Press a key" : keyName(draft.bindings.keys[id]),
                   capture == id,[this,id] { capture = id; });
        }
        option(c,{823,451,197,38},L"Reset controls",false,[this]{ draft.bindings = {}; });
        c.line(58,509,1020,509,rule,1);
        c.label(L"XInput steering dead zone",{58,520,367,48},18,ink,true);
        stepper(c,416,522,draft.bindings.gamepad.deadPercent,40);
        c.label(L"Left stick to steer    /    RT to accelerate    /    LT to brake",{625,520,442,48},15,muted);
    }

#endif
    void cycle(int delta) {
        auto current = std::find(drivers.begin(),drivers.end(),draft.profile);
        const auto n = int(drivers.size());
        draft.profile = drivers[(int(current-drivers.begin())+n+delta)%n];
#ifdef F355_MACHINE
        profile = readDriver(home,draft.profile);
        presetPage = 0;
#endif
    }
#ifdef F355_MACHINE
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
    void driver(Canvas& c) {
        c.label(saved.profile == draft.profile ? L"Active driver" : L"Switch driver",{58,144,280,40},23,ink,true);
        c.label(L"Each driver has two independent memory cards.",{58,186,455,32},17,muted);
        if (drivers.size() > 1) {
            option(c,{555,143,51,52},L"‹",false,[this]{ cycle(-1); });
            option(c,{969,143,51,52},L"›",false,[this]{ cycle(1); });
        }
        const auto& identity = profile.driver;
        c.center(driverLabel(identity,draft.profile),{609,143,357,52},20);
        const Text info = identity.country.empty() && !profile.unavailable ? L"Cards created when you first play" :
                          L"player-" + fs::path(draft.profile).wstring() + L".sav";
        c.center(info,{555,198,465,29},15,muted,false);
        option(c,{806,53,214,48},L"+   New driver",false,[this]{ beginDriver(true); });
        c.line(58,251,1020,251,rule,1);
        c.label(L"Saved car setups",{58,267,495,40},23,ink,true);
        if (profile.unavailable) {
            c.label(L"Couldn’t read these cards. Check the save and verify the game files.",{58,329,962,38},17,red);
            return;
        }
        if (profile.presets.empty()) {
            c.label(L"No setups saved yet.",{58,327,962,38},18,ink,true);
            c.label(L"Use Car Settings → Save in the game to keep a car number, colour and tuning together.",
                    {58,365,962,36},17,muted);
            return;
        }
        constexpr unsigned rows = 4;
        const unsigned pages = (unsigned(profile.presets.size()) + rows - 1) / rows;
        if (pages > 1) {
            option(c,{848,270,43,36},L"‹",false,[this,pages]{ presetPage = (presetPage+pages-1)%pages; });
            c.center(std::to_wstring(presetPage+1)+L" / "+std::to_wstring(pages),{891,270,86,36},16);
            option(c,{977,270,43,36},L"›",false,[this,pages]{ presetPage = (presetPage+1)%pages; });
        }
        for (unsigned i=0; i<rows; ++i) {
            const auto index = presetPage*rows+i;
            if (index >= profile.presets.size()) break;
            const auto& entry = profile.presets[index];
            const auto& s = entry.setup;
            const float y = 321.f+i*47;
            c.fill({58,y,962,44},white);
            c.label(L"A"+std::to_wstring(entry.card),{74,y,75,44},16,muted,true);
            c.label(Text(s.name.begin(),s.name.end()),{155,y,368,44},18,ink,true);
            c.label(L"#"+std::to_wstring(s.number),{530,y,112,44},18,ink,true);
            c.label(fs::path(car_settings::colours[s.colour]).wstring(),{660,y,337,44},17,ink);
        }
        c.label(L"Choose Car Settings → Load in the game to use a saved setup.",{58,521,962,36},16,muted);
    }
#else
    bool unique() const {
        return validName(newName) && std::find(drivers.begin(),drivers.end(),newName) == drivers.end();
    }
    void addDriver() {
        draft.profile = newName;
        drivers.push_back(newName);
        newName.clear();
        editing = false;
    }
    void driver(Canvas& c) {
        c.label(L"Active driver",{58,158,450,39},23,ink,true);
        c.label(L"Each driver has two independent memory cards.",{58,199,510,32},17,muted);
        if (drivers.size() > 1) {
            option(c,{555,163,51,52},L"\u2039",false,[this]{ cycle(-1); });
            option(c,{969,163,51,52},L"\u203a",false,[this]{ cycle(1); });
        }
        c.center(fs::path(draft.profile).wstring(),{609,163,357,52},19);
        c.line(58,270,1020,270,rule,1);
        c.label(L"New driver",{58,294,397,39},23,ink,true);
        c.label(L"Use letters, numbers, underscores or hyphens. Start with a letter or number.",
                {58,338,921,29},17,muted);
        RectF field{58,385,723,51};
        bool hot = button(field,[this]{ editing = true; });
        c.fill(field,white);
        c.outline(field,editing || hot ? red : rule,2);
        Text text = fs::path(newName).wstring();
        if (editing) text += L"|";
        c.label(text.empty() ? L"Enter a name" : text,{71,385,703,51},18,text.empty() ? muted : ink);
        if (unique()) option(c,{790,385,230,51},L"Select new driver",false,[this]{ addDriver(); });
        else c.center(L"Select new driver",{790,385,230,51},17,muted);
        if (!newName.empty() && !unique())
            c.label(L"That driver already exists. Use the arrows above to select them.",{58,444,896,34},16,red);
        c.label(L"New saves are created when you exit the game normally.",{58,508,966,37},16,muted);
    }
#endif

    void checkFiles() {
        fileStatus = L"Checking installation\u2026";
        verified = false;
        audit = std::async(std::launch::async,[path=home]{ verifyInstallation(path); });
    }
#ifdef F355_MACHINE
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
            media::importImage(path,source,action,state);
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
#endif
#ifndef F355_MACHINE
    void installation(Canvas& c) {
        c.label(L"F355 Challenge    /    Passione Rossa    /    USA",{58,168,934,53},25,ink,true);
        c.label((home / "game").wstring(),{58,225,965,36},17,muted);
        c.line(58,284,1020,284,rule,1);
        c.label(L"Check the index, 467 game files, console flash and starting cards.",
                {58,310,976,37},18,ink);
        c.label(L"This leaves your saves untouched.",{58,352,975,34},17,muted);
        if (!audit.valid()) option(c,{58,427,220,52},L"Verify files",false,[this]{ checkFiles(); });
        c.label(fileStatus,{295,427,752,52},17,verified ? 0xff00754d : audit.valid() ? muted : red,true);
    }
#endif

    void settings(Canvas& c) {
        c.fill({0,0,width,height},paper);
        c.tricolor(59,35);
        c.label(titles[page],{55,45,700,61},40,ink,true);
        switch (page) {
#ifndef F355_MACHINE
        case display: video(c); break;
        case controls: bindings(c); break;
        case audio: sound(c); break;
        case files: installation(c); break;
#endif
        case profiles: driver(c); break;
        default: break;
        }
        c.fill({0,footer,width,height-footer},ink);
        RectF cancel{58,628,166,55};
        bool hot = button(cancel,[this]{ back(); });
        c.outline(cancel,hot ? white : 0xff606165);
        bool applyChanges = page != files;
        Text applyLabel = L"Save changes";
        Text backLabel = page == files ? L"Back" : L"Cancel";
#ifdef F355_MACHINE
        if (page == profiles) {
            applyChanges = draft.profile != saved.profile;
            if (!applyChanges) backLabel = L"Back";
            applyLabel = L"Use driver";
        }
#endif
        c.center(backLabel,cancel,18,white);
        if (applyChanges) {
            RectF apply{803,628,217,55};
            hot = button(apply,[this] {
                save();
                change(homePage);
            });
            c.fill(apply,hot ? white : red);
            c.center(applyLabel,apply,18,hot ? ink : white);
        }
    }
    void draw(Canvas& c) {
        buttons.clear();
#ifdef F355_MACHINE
        if (page == firstRun) {
            if (!background) {
                background = std::make_unique<Bitmap>(int(width*scale+.5f),int(FirstRunView::top*scale+1),PixelFormat32bppPARGB);
                Canvas bg(*background,scale);
                firstRunPoster(bg,poster.image.get());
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
                Poster motegi(102);
                background = std::make_unique<Bitmap>(int(width*scale+.5f),int(homeFooter*scale+.5f),PixelFormat32bppPARGB);
                Canvas bg(*background,scale);
                homePoster(bg,motegi.image.get(),poster.image.get(),home/"game");
            }
            c.g.DrawImage(background.get(),RectF(0,0,width,homeFooter));
#else
        if (page == homePage) {
            if (!background) {
                background = std::make_unique<Bitmap>(int(width*scale+0.5f),int(footer*scale+1),PixelFormat32bppPARGB);
                Canvas bg(*background,scale);
                bg.g.DrawImage(poster.image.get(),RectF(-1,-14,width+2,632));
                bg.wordmark();
            }
            c.g.DrawImage(background.get(),RectF(0,0,width,footer));
#endif
            welcome(c);
        } else settings(c);
#ifdef F355_MACHINE
        if ((page != firstRun || intro.dialog == Dialog::none) && menu.panel == Panel::none && panel.dropdown < 0)
#endif
        {
            bool mini = button({1016,0,52,43},[this]{ ShowWindow(window,SW_MINIMIZE); });
            bool close = button({1068,0,52,43},[this]{ DestroyWindow(window); });
            c.fill({1016,0,52,43},mini ? charcoal : 0xec151619);
            c.fill({1068,0,52,43},close ? red : 0xec151619);
            c.line(1035,24,1049,24,white,1.6f);
            c.line(1088,15,1100,27,white,1.6f);
            c.line(1088,27,1100,15,white,1.6f);
        }
        if (keyboard && focus >= 0 && size_t(focus) < buttons.size()) {
#ifdef F355_MACHINE
            // Play already changes colour along its angled silhouette.
            if (page == homePage && menu.panel == Panel::none && focus == 0) return;
#endif
            auto r = buttons[focus].rect;
            r.Inflate(-3,-3);
            c.outline(r,0xffebaf32,2);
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
        if (capture >= 0) {
            if (bindable(vk)) {
                draft.bind(capture,vk);
                capture = -1;
            }
        }
#ifdef F355_MACHINE
        else if (page == firstRun && intro.step == Step::driver && focus == 0 &&
                 (vk == VK_RETURN || vk == VK_BACK)) {
            if (vk == VK_RETURN) submitDriver();
            else intro.type(L'\b');
        }
#else
        else if (editing) {
            if (vk == VK_RETURN && unique()) addDriver();
            else if (vk == VK_BACK && !newName.empty()) newName.pop_back();
            else if (vk == VK_TAB) editing = false;
        }
#endif
        else if (vk == VK_RETURN || vk == VK_SPACE) {
            activate(focus);
        } else if (!buttons.empty() && (vk == VK_TAB || (vk >= VK_LEFT && vk <= VK_DOWN))) {
            int n = int(buttons.size());
            bool reverse = vk == VK_LEFT || vk == VK_UP || (vk == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000));
            int next = (focus+n+(reverse ? -1 : 1))%n;
#ifdef F355_MACHINE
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
#endif
            focus = next;
            keyboard = true;
        }
        refresh();
    }

    void tick() {
#ifdef F355_MACHINE
        if (checkingImage && (progress.percent != displayed || progress.copied != copied)) {
            displayed = progress.percent;
            copied = progress.copied;
            refresh();
        }
#endif
        if (audit.valid() && audit.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                audit.get();
                fileStatus = L"All 467 game files and system data verified.";
#ifdef F355_MACHINE
                if (page == firstRun) {
                    if (intro.step == Step::installing) beginDriver(false);
                    else showStep(progress.cancel ? Step::choose : Step::review);
                    fileStatus.clear();
                } else if (checkingImage) fileStatus = L"Compatible USA disc image. All 467 game files match.";
#endif
                verified = true;
#ifdef F355_MACHINE
            } catch (const media::MissingTrack& e) {
                problem(L"Track file missing",fs::u8path(e.what()).wstring());
            } catch (const media::WrongRelease& e) {
                problem(L"US disc required",fs::u8path(e.what()).wstring());
#endif
            } catch (const std::exception& e) {
#ifdef F355_MACHINE
                if (page == firstRun && progress.cancel) showStep(Step::choose);
                else problem(intro.step == Step::installing ? L"Installation failed" : L"Check the image",
                             fs::u8path(e.what()).wstring());
#else
                fileStatus = fs::u8path(e.what()).wstring();
#endif
            }
#ifdef F355_MACHINE
            checkingImage = false;
#endif
            refresh();
        }
#ifdef F355_MACHINE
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
                panel.parentFocus = 4;
                resetFocus(4);
            } else if (before.pad.buttons != pad.buttons || before.pad.lx != pad.lx || before.pad.rx != pad.rx ||
                       before.pad.rt != pad.rt || before.pad.lt != pad.lt) refresh();
            if (panel.testing) {
                // View is outside the game's configurable buttons.
                if (edge & XINPUT_GAMEPAD_BACK) back();
                return;
            }
        }
        if (capture >= 0) {
            if (edge & XINPUT_GAMEPAD_B) back();
            return;
        }
#else
        auto now = GetTickCount64();
        if (GetForegroundWindow() != window || now < nextPoll) return;
        XINPUT_STATE pad{};
        if (XInputGetState(0,&pad) != ERROR_SUCCESS) {
            nextPoll = now+1000;
            previousPad = 0;
            return;
        }
        WORD edge = pad.Gamepad.wButtons & ~previousPad;
        previousPad = pad.Gamepad.wButtons;
#endif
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
        case WM_KILLFOCUS:
            panel.testing = false;
            panel.devices.pad = {};
            previousPad = 0xffff;
            refresh();
            break;
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            if (page == preferences) {
                screen = DisplayArea::primary();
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
#endif
        case WM_DESTROY:
#ifdef F355_MACHINE
            progress.cancel = true;
#endif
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
#ifdef F355_MACHINE
            if ((wp & MK_LBUTTON) && slide(lp)) return 0;
#endif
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
#ifdef F355_MACHINE
            slide(lp);
#endif
            return 0;
        case WM_LBUTTONUP: {
            int target = hit(lp);
#ifdef F355_MACHINE
            if (slide(lp)) { pressed = -1; ReleaseCapture(); return 0; }
#endif
            ReleaseCapture();
#ifdef F355_MACHINE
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
#endif
            if (pressed == target) activate(target);
            pressed = -1;
            return 0;
        }
        case WM_KEYDOWN:
            if (!(lp & (1LL << 30)) || wp == VK_BACK) key(int(wp));
            return 0;
        case WM_CHAR:
#ifdef F355_MACHINE
            if (page == firstRun && intro.step == Step::driver && focus == 0 && wp >= 32) {
                intro.type(wchar_t(wp));
                refresh();
            }
#else
            if (editing && wp < 128 && validName(newName + char(wp))) {
                newName = token(newName + char(wp));
                refresh();
            }
#endif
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
            DestroyWindow(hwnd);
            return 0;
        }
    }
    bool run() {
        WNDCLASSW wc{};
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"F355Launcher";
        wc.lpfnWndProc = route;
        wc.hCursor = LoadCursor(nullptr,IDC_ARROW);
        require(RegisterClassW(&wc) != 0,"Cannot register launcher");
        RECT area{};
        SystemParametersInfoW(SPI_GETWORKAREA,0,&area,0);
        int w = area.right-area.left, h = area.bottom-area.top;
        scale = (std::min)({GetDpiForSystem()/96.f, w*.96f/width, h*.96f/height});
        int cx = int(width*scale+.5f), cy = int(height*scale+.5f);
        require(CreateWindowExW(WS_EX_APPWINDOW,wc.lpszClassName,L"F355 Launcher",
            WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX,area.left+(w-cx)/2,area.top+(h-cy)/2,
            cx,cy,nullptr,nullptr,wc.hInstance,this) != nullptr,"Cannot create launcher");
        SetTimer(window,1,40,nullptr);
#ifdef F355_MACHINE
        DragAcceptFiles(window,page == firstRun);
#endif
        ShowWindow(window,SW_SHOWDEFAULT);
        UpdateWindow(window);
        // Never post WM_QUIT. SDL will reuse this thread and its message queue.
        MSG message{};
        while (IsWindow(window)) {
            int result = GetMessageW(&message,nullptr,0,0);
            if (result <= 0) { DestroyWindow(window); break; }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        UnregisterClassW(wc.lpszClassName,wc.hInstance);
        if (failure) std::rethrow_exception(failure);
        return play;
    }
};
} // namespace f355::app::ui

namespace f355::app {
bool launch(const fs::path& home, Settings& settings) {
    ui::GraphicsSession graphics;
    ui::Launcher launcher(home,settings);
    return launcher.run();
}
} // namespace f355::app
