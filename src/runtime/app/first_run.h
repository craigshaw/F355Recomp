// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "home_art.h"
#include "driver_name.h"
#include "settings.h"
#include <functional>

namespace f355::app::ui {
inline Text driverLabel(const DriverName& driver, const std::string& key) {
    Text label(driver.name.begin(),driver.name.end());
    if (label.empty()) label = key == "default" ? L"Default driver" : fs::path(key).wstring();
    if (!driver.country.empty()) label += L"   ·   " + Text(driver.country.begin(),driver.country.end());
    return label;
}

struct FirstRun {
    int dropdown = -1;
    static constexpr const wchar_t* cameras[]{L"4:3 Original", L"16:9 Wide", L"32:9 Superwide"};
    static constexpr const wchar_t* windows[]{L"Windowed", L"Fullscreen"};
    static constexpr int counts[]{3,2,4};

    static Text choice(const Settings& settings, int row, int index) {
        if (row == 0) return cameras[index];
        if (row == 1) return windows[index];
        return (settings.superwide() && settings.fitSuperwide ? L"Up to " : L"")
                + settings.renderSize(480*(index+1));
    }

    static int selected(const Settings& settings, int row) {
        return row == 0 ? int(settings.view) : row == 1 ? int(settings.fullscreen) : settings.scale-1;
    }
    void pick(Settings& settings, int index) const {
        if (dropdown == 0) settings.view = presentation::View(index);
        if (dropdown == 1) settings.fullscreen = index != 0;
        if (dropdown == 2) settings.scale = index+1;
    }

    enum class Step { choose, identifying, review, installing, problem, driver, ready };
    enum class Dialog { none, help, quick };
    enum class Command { browse, help, back, install, name, country, create, play, setup, save, launcher, field, pick };

    Step step = Step::choose;
    Dialog dialog = Dialog::none;
    fs::path source;
    Text problem, detail;
    bool fromProfiles = false;
    DriverName driver{"", "US"};
    Text error;

    bool busy() const { return step == Step::identifying || step == Step::installing; }
    bool acceptsDrop() const {
        return (step == Step::choose || step == Step::review || step == Step::problem) && dialog == Dialog::none;
    }

    void type(wchar_t ch) {
        error.clear();
        if (ch == L'\b') {
            if (!driver.name.empty()) driver.name.pop_back();
            return;
        }
        if (ch >= L'a' && ch <= L'z') ch -= L'a' - L'A';
        if (ch < 128 && DriverName::supported(driver.name + char(ch))) driver.name += char(ch);
        else error = L"Use up to 12 letters (A–Z) or digits (0–9).";
    }

    // Country is one Tab stop. Left and right change the selected code.
    static constexpr int countryCount = int(std::size(DriverName::countries));
    int countryFocus() const {
        const auto& codes = DriverName::countries;
        return 1 + int(std::find(std::begin(codes),std::end(codes),driver.country) - codes);
    }
};

// Painting and hit regions use the same coordinates. A modal registers only
// its own controls so keyboard and controller focus cannot reach the page below.
struct FirstRunView {
    using Step = FirstRun::Step;
    using Dialog = FirstRun::Dialog;
    using Command = FirstRun::Command;
    static constexpr ARGB bar = 0xff0e1013;
    static constexpr ARGB copy = 0xffcbcbcc, subtle = silver, green = 0xff8bdbb1;
    static constexpr int top = setupHeight, bottom = 667;
    Canvas& c;
    const FirstRun& page;
    const Settings& saved;
    const Settings& draft;
    std::function<bool(RectF,Command,int)> add;
    bool nameFocused = true;

    void arrow(float x, float y, ARGB color, int dir = 1) {
        c.line(x-9*dir,y,x+9*dir,y,color);
        c.line(x+2*dir,y-7,x+9*dir,y,color);
        c.line(x+2*dir,y+7,x+9*dir,y,color);
    }
    void folder(float x, float y, ARGB color) {
        c.line(x,y+16,x,y,color);
        c.line(x,y,x+8,y,color);
        c.line(x+8,y,x+11,y+3,color);
        c.line(x+11,y+3,x+19,y+3,color);
        c.line(x+19,y+3,x+19,y+6,color);
        PointF points[]{{x,y+16},{x+3,y+6},{x+22,y+6},{x+19,y+16}};
        Pen pen(color,2);
        pen.SetLineJoin(LineJoinRound);
        c.g.DrawPolygon(&pen,points,4);
    }
    void heading(const Text& caption, const Text& title, float y, ARGB color = 0xffd1d2d5) {
        if (color == green) {
            c.line(57,y+10,62,y+15,green);
            c.line(62,y+15,73,y+4,green);
        } else {
            for (float x : {59.f,68.f,77.f}) c.line(x,y+17,x+7,y+3,yellow,5);
        }
        c.label(caption,{color == green ? 86.f : 96.f,y,419,20},14,color,true);
        c.label(title,{52,y+24,519,59},43,white,true);
    }
    void fileName() {
        Pen pen(subtle,1.6f);
        c.g.DrawEllipse(&pen,58,601,17,17);
        c.g.DrawEllipse(&pen,64,607,5,5);
        c.label(page.source.filename().wstring(),{83,591,453,36},16,subtle);
    }
    bool active(RectF r, Command action) {
        return page.dialog == Dialog::none && add(r,action,0);
    }
    void primary(const Text& title, Command action) {
        RectF r{664,484,340,61};
        c.action(r,active(r,action));
        c.label(title,{691,483,261,61},20,ink,true);
        if (action == Command::play) {
            Point triangle[]{{959,505},{976,515},{959,525}};
            SolidBrush brush(ink);
            c.g.FillPolygon(&brush,triangle,3);
        } else if (action == Command::browse) folder(953,506,ink);
        else arrow(964,515,ink);
    }
    void secondary(const Text& text, Command action) {
        RectF r{664,555,340,45};
        const bool hot = active(r,action);
        if (hot) c.fill(r,0xff2c2d31);
        if (action == Command::setup) {
            sliders(763,568,subtle);
            r.X += 15;
        }
        c.center(text,r,17,hot ? white : 0xffe7e7e7,false);
    }
    void sliders(float x, float y, ARGB color) {
        for (int i=0; i<3; ++i) {
            const float cy = y+3+i*6;
            c.line(x,cy,x+18,cy,color,1.5f);
            c.circle(x+(i == 1 ? 13 : 5),cy,2.7f,color);
        }
    }
    void foot(const Text& text, const Text& action, Command command) {
        if (command == Command::launcher) sliders(57,690,subtle);
        else if (command == Command::help) {
            Pen pen(subtle,1.6f);
            Point drive[]{{57,700},{60,692},{75,692},{78,700},{78,707},{57,707}};
            c.g.DrawPolygon(&pen,drive,6);
            c.line(57,700,78,700,subtle,1.5f);
            c.circle(61,704,1,subtle);
            c.circle(65,704,1,subtle);
        } else folder(57,691,subtle);
        c.label(text,{86,bottom,680,64},16,subtle);
        RectF r{command == Command::help ? 799.f : 883.f,675,command == Command::help ? 270.f : 186.f,48};
        const bool hot = active(r,command);
        if (hot) c.fill(r,charcoal);
        if (command == Command::help) {
            Pen pen(subtle,1.6f);
            c.g.DrawEllipse(&pen,821,690,18,18);
            c.center(L"?",{821,688,18,21},14,subtle);
        } else if (command == Command::launcher) {
            arrow(1050,699,white);
            r.Width -= 32;
        } else if (page.step == Step::review) arrow(994,699,white,-1);
        c.label(action,{r.X,675,r.Width-6,48},16,white,true,StringAlignmentFar);
    }

    void driverForm() {
        heading(page.fromProfiles ? L"P R O F I L E S" : L"G A M E   F I L E S   I N S T A L L E D",
                L"Create your driver",450,page.fromProfiles ? subtle : green);
        c.paragraph(L"Each driver gets two memory cards. Your name and country are saved on card A1.",
                  {54,544,435,98},18.5f,copy);

        c.label(L"Driver name",{600,438,202,32},17,white,true);
        c.label(L"1–12 letters or digits",{817,438,249,32},15,subtle,false,StringAlignmentFar);
        RectF field{602,477,462,51};
        const bool hot = active(field,Command::name);
        c.fill(field,bar);
        c.outline(field,nameFocused || hot ? white : 0xff65666b,1.5f);
        Text value(page.driver.name.begin(),page.driver.name.end());
        if (nameFocused) value += L"|";
        c.label(value.empty() ? L"Enter a name" : value,{615,476,429,51},21,value.empty() ? subtle : white,true);

        c.label(L"Country",{600,541,200,32},17,white,true);
        constexpr const wchar_t* labels[]{L"United States",L"Canada",L"Mexico",L"Unspecified"};
        for (int i = 0; i < FirstRun::countryCount; ++i) {
            const auto& code = DriverName::countries[i];
            const bool current = page.driver.country == code;
            if (current) c.label(labels[i],{815,541,251,32},15,subtle,false,StringAlignmentFar);
            RectF r{602.f+i*117,580,111,49};
            const bool hover = add(r,Command::country,i);
            c.fill(r,current ? white : hover ? 0xff393a3e : charcoal);
            if (!current) c.outline(r,hover ? white : 0xff57585d,1);
            c.center(Text(code.begin(),code.end()),r,18,current ? ink : white);
        }
        c.label(page.error.empty() ? L"Change these later in Options → Game Settings." : page.error,
                {54,bottom,550,64},16,page.error.empty() ? subtle : 0xffff948a);
        RectF create{832,676,232,47};
        c.action(create,active(create,Command::create));
        c.label(L"Create driver",{852,675,160,47},18,ink,true);
        arrow(1022,699,ink);
        RectF skip{605,676,212,47};
        if (active(skip,Command::back)) c.fill(skip,charcoal);
        c.center(page.fromProfiles ? L"Cancel" : saved.profile == "default" ? L"Use default driver" :
                 L"Keep current driver",skip,17,white,false);
    }

    void draw(unsigned percent, unsigned copied, bool cancelling) {
        c.fill({0,top,width,bottom-top},deck);
        c.fill({0,bottom,width,height-bottom},bar);
        c.line(0,bottom,width,bottom,divider,1);
        c.tricolor(56,top);
        const Text destination = L"Installs beside F355.exe in the game folder";
        switch (page.step) {
        case Step::choose: {
            heading(L"F I R S T - T I M E   S E T U P",L"Install game files",450);
            c.paragraph(L"Use a disc image of the original US Dreamcast release of F355 Challenge. You’ll only need it for this installation.",
                      {54,544,440,98},18.5f,copy);
            RectF drop{602,447,462,184};
            bool hot = active(drop,Command::browse);
            c.fill(drop,hot ? 0xff34383e : charcoal);
            Pen dash(hot ? 0xffabaeb4 : 0xff72747c,1.5f);
            dash.SetDashStyle(DashStyleDash);
            c.g.DrawRectangle(&dash,drop);
            c.action({671,476,324,61},hot);
            folder(728,498,ink);
            c.label(L"Choose disc image",{761,475,224,61},20,ink,true);
            c.center(L"or drag and drop it here",{602,545,462,32},16,copy,false);
            c.center(L"CHD   ·   GDI   ·   CUE   ·   CDI   ·   ISO",{602,579,462,30},14,subtle);
            foot(L"250 MiB free space required",L"Which file should I choose?",Command::help);
            break;
        }
        case Step::review:
            heading(L"D I S C   S E L E C T E D",L"Ready to install",448);
            c.label(L"F355 Challenge – Passione Rossa",{54,538,482,28},18.5f,copy);
            c.label(L"Dreamcast   ·   USA   ·   MK-0100",{54,566,482,27},18,copy);
            fileName();
            primary(L"Install game files",Command::install);
            secondary(L"Choose a different image",Command::browse);
            foot(destination,L"Back",Command::back);
            break;
        case Step::identifying:
        case Step::installing: {
            const bool reading = page.step == Step::identifying;
            heading(L"F I R S T - T I M E   S E T U P",reading ? L"Checking disc image" : L"Installing game files",472);
            c.label(L"Your original disc image stays untouched.",{54,563,502,36},18.5f,copy);
            Text phase = cancelling ? L"Cancelling…" : reading || !copied ? L"Reading disc image" :
                         copied == 467 ? L"Verifying installation" : L"Copying game files";
            c.label(phase,{600,475,347,49},18,white);
            c.label(std::to_wstring(percent)+L"%",{944,475,122,49},30,white,true,StringAlignmentFar);
            auto state = c.g.Save();
            c.g.TranslateTransform(605,535);
            Matrix skew;
            skew.Shear(-.32f,0);
            c.g.MultiplyTransform(&skew);
            c.fill({0,0,459,13},0xff424348);
            if (percent) c.fill({0,0,4.59f*percent,13},yellow);
            c.g.Restore(state);
            Text info = reading ? page.source.filename().wstring() : std::to_wstring(copied)+L" of 467 files copied";
            c.label(info,{600,558,465,34},16,copy);
            foot(destination,L"Cancel",Command::back);
            break;
        }
        case Step::problem:
            heading(L"I M A G E   U N A V A I L A B L E",page.problem,433,0xffff877c);
            c.paragraph(page.detail,{54,522,491,72},17.5f,copy);
            if (!page.source.empty()) fileName();
            primary(L"Choose another image",Command::browse);
            secondary(L"Back",Command::back);
            foot(L"No files changed",L"Which file should I choose?",Command::help);
            break;
        case Step::driver:
            driverForm();
            break;
        case Step::ready:
            heading(L"I N S T A L L A T I O N   C O M P L E T E",L"Ready to race",460,green);
            c.label(driverLabel(page.driver,saved.profile),{54,550,490,30},19,white,true);
            c.label(L"All 467 game files verified. You can play without the disc.",{54,582,490,30},18,copy);
            primary(L"Play now",Command::play);
            secondary(L"Quick setup",Command::setup);
            foot(Text(FirstRun::cameras[int(saved.view)])+L"   ·   "+FirstRun::windows[saved.fullscreen]+
                 L"   ·   "+FirstRun::choice(saved,2,saved.scale-1),L"Open launcher",Command::launcher);
            break;
        }
        if (page.dialog != Dialog::none) dialog();
    }

    void dialog() {
        const bool help = page.dialog == Dialog::help;
        c.fill({0,0,width,height},0xaa0a0a0e);
        c.fill({228,108,664,516},deck);
        c.label(help ? L"Which file should I choose?" : L"Quick setup",{264,139,533,46},30,white,true);
        if (help) {
            c.paragraph(L"Use a disc image of F355 Challenge – Passione Rossa for Dreamcast. The US release has product code MK-0100.",
                      {264,201,584,64},17,silver);
            c.line(266,271,852,271,divider,1);
            auto row = [&](float y, const Text& tag, const Text& text) {
                c.label(tag,{264,y,120,25},16,white,true);
                c.paragraph(text,{380,y,475,49},16,silver);
            };
            row(289,L"CHD",L"Choose the single CHD v5 file.");
            row(328,L"GDI or CUE",L"Choose the GDI or CUE file. Keep all its BIN and RAW tracks beside it.");
            row(387,L"CDI",L"The original disc layout must be intact. Modified self-boot images may fail verification.");
            row(448,L"ISO",L"Choose the complete high-density data track.");
            c.line(266,505,852,505,divider,1);
        } else {
            const wchar_t* fields[]{L"Driving view",L"Window mode",L"Render resolution"};
            for (int i=0; i<3; ++i) {
                const float y = 208.f+68*i;
                c.label(fields[i],{264,y,190,50},18,white,true);
                RectF box{466,y,386,50};
                const bool hot = page.dropdown < 0 && add(box,Command::field,i);
                c.fill(box,charcoal);
                c.outline(box,hot || page.dropdown == i ? yellow : divider,1.5f);
                c.label(FirstRun::choice(draft,i,FirstRun::selected(draft,i)),{480,y,315,50},18,white);
                c.line(818,y+22,825,y+29,white);
                c.line(825,y+29,832,y+22,white);
            }
            c.label(L"Use the left stick to steer, RT to accelerate and LT to brake.",{264,424,590,30},17,silver);
            c.label(L"On a keyboard use J, L, V and B.",{264,455,590,30},17,silver);
        }
        RectF submit{266,535,help ? 257.f : 202.f,53};
        bool active = page.dropdown < 0 && add(submit,help ? Command::browse : Command::save,0);
        c.action(submit,active);
        c.label(help ? L"Choose disc image" : L"Save changes",{289,535,submit.Width-50,53},18,ink,true);
        if (help) arrow(482,561,ink);
        else {
            c.line(416,561,422,567,ink);
            c.line(422,567,434,555,ink);
        }
        RectF x{812,142,40,40};
        bool close = page.dropdown < 0 && add(x,Command::back,0);
        c.outline(x,close ? yellow : silver,1.5f);
        c.line(826,156,838,168,white);
        c.line(826,168,838,156,white);
        if (page.dropdown >= 0) {
            const int field = page.dropdown;
            const int count = FirstRun::counts[field];
            const float start = 259.f+68*field;
            c.fill({466,start,386,45.f*count},charcoal);
            for (int i=0; i<count; ++i) {
                RectF item{466,start+i*45,386,45};
                bool hot = add(item,Command::pick,i);
                bool current = FirstRun::selected(draft,field) == i;
                if (hot || current) c.fill(item,hot ? white : yellow);
                c.label(FirstRun::choice(draft,field,i),{480,item.Y,320,45},18,hot || current ? ink : white);
            }
            c.outline({466,start,386,45.f*count},divider,1);
        }
    }
};
} // namespace f355::app::ui
