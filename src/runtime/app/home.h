// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "first_run.h"
#include "home_art.h"

namespace f355::app::ui {
struct HomeMenu {
    enum class Panel { none, drivers, files };
    enum class Command { play, drivers, settings, files, verify, browse, select, page, manage, back };
    Panel panel = Panel::none;
    struct Entry { std::string key; DriverName driver; };
    static constexpr int perPage = 5;
    std::vector<Entry> entries;
    int page = 0, pages = 1;

    RectF bounds() const {
        const float h = panel == Panel::files ? 510.f :
                        203.f + 65*entries.size() + (pages > 1 ? 58 : 0);
        return {274,(height-h)/2,572,h};
    }
};

struct HomeView {
    using Panel = HomeMenu::Panel;
    using Command = HomeMenu::Command;
    static constexpr ARGB yellow = 0xffffda05, deck = 0xff16181b, steel = 0xff292c31, silver = 0xffbec2ca;
    Canvas& c;
    const HomeMenu& menu;
    const Settings& draft;
    const DriverName& driver;
    std::function<bool(RectF,Command,int)> add;
    struct FileCheck {
        Text folder, message;
        bool busy = false, image = false, verified = false, cancelling = false;
        unsigned percent = 0;
    } files;

    void helmet(ARGB color) {
        auto state = c.g.Save();
        c.g.TranslateTransform(51,643);
        GraphicsPath shell;
        shell.AddBezier(3,35,-3,13,8,2,26,2);
        shell.AddBezier(26,2,37,2,46,9,48,17);
        Point visor[]{{48,17},{28,19},{32,28},{50,26},{50,37},{42,41},{13,41},{3,38}};
        shell.AddLines(visor,8);
        SolidBrush paint(color);
        c.g.FillPath(&paint,&shell);
        Point stripe[]{{2,22},{20,17},{24,20},{2,29}};
        paint.SetColor(red);
        c.g.FillPolygon(&paint,stripe,4);
        c.line(3,31,15,27,red);
        c.line(3,35,19,34,deck);
        c.line(19,34,30,41,deck);
        c.circle(21,18,4.5f,deck);
        c.circle(21,18,2,color);
        Point glass[]{{31,21},{47,20},{48,24},{33,25}};
        paint.SetColor(0xff818b95);
        c.g.FillPolygon(&paint,glass,4);
        c.g.Restore(state);
    }
    void flag(float x, float y, const std::string& code) {
        if (code.empty() || code == "--") return;
        c.fill({x,y,30,17},white);
        if (code == "US") {
            for (int i=0; i<7; ++i) c.fill({x,y+i*34.f/13,30,17.f/13},0xffc52e42);
            c.fill({x,y,13,9},0xff304f91);
            for (int i=0; i<4; ++i) for (int j=0; j<3; ++j)
                c.circle(x+2+i*3,y+1.5f+j*3,.6f,white);
        } else if (code == "MX") {
            c.fill({x,y,10,17},0xff00845e);
            c.fill({x+20,y,10,17},red);
            c.circle(x+15,y+8.5f,2.6f,0xff977742);
        } else if (code == "CA") {
            c.fill({x,y,7,17},red);
            c.fill({x+23,y,7,17},red);
            PointF leaf[]{{x+15,y+1},{x+17,y+5},{x+18,y+4},{x+17,y+8},{x+21,y+6},
                           {x+20,y+9},{x+22,y+9},{x+18,y+12},{x+19,y+13},{x+15,y+12},
                           {x+11,y+13},{x+12,y+12},{x+8,y+9},{x+10,y+9},{x+9,y+6},
                           {x+13,y+8},{x+12,y+4},{x+13,y+5}};
            SolidBrush brush(red);
            c.g.FillPolygon(&brush,leaf,18);
            c.line(x+15,y+11,x+15,y+15,red,1);
        }
    }
    void navigation(float x, Command command, const Text& label) {
        const bool hot = menu.panel == Panel::none && add({x-32,homeFooter,216,height-homeFooter},command,0);
        const ARGB color = hot ? yellow : white;
        Pen pen(color,2.2f);
        pen.SetLineJoin(LineJoinRound);
        auto state = c.g.Save();
        c.g.TranslateTransform(x,666);
        c.g.DrawEllipse(&pen,-4,-4,8,8);
        if (command == Command::settings) {
            GraphicsPath gear;
            Point tooth[]{{-5,-9},{-3,-10},{-2,-13},{2,-13},{3,-10},{5,-9}};
            for (int i=0; i<6; ++i) {
                gear.AddLines(tooth,6);
                Matrix turn;
                turn.Rotate(60);
                gear.Transform(&turn);
            }
            gear.CloseFigure();
            c.g.DrawPath(&pen,&gear);
        } else {
            c.g.DrawEllipse(&pen,-12,-12,24,24);
            for (float a : {10.f,190.f}) c.g.DrawArc(&pen,-8,-8,16,16,a,70);
        }
        c.g.Restore(state);
        c.label(label,{x+25,homeFooter,157,height-homeFooter},21,color,true);
    }
    void draw() {
        const bool active = menu.panel == Panel::none;
        const bool play = active && add({57,454,286,86},Command::play,0);
        const ARGB fill = play ? white : yellow;
        auto state = c.g.Save();
        c.g.TranslateTransform(75,454);
        Matrix skew;
        skew.Shear(-.2126f,0);
        c.g.MultiplyTransform(&skew);
        c.fill({0,0,264,86},fill);
        c.fill({270,0,10,86},fill);
        c.fill({286,0,7,86},fill);
        c.g.Restore(state);
        Point arrow[]{{131,485},{151,497},{131,509}};
        SolidBrush brush(0xff101115);
        c.g.FillPolygon(&brush,arrow,3);
        state = c.g.Save();
        c.g.TranslateTransform(177,454);
        c.g.MultiplyTransform(&skew);
        c.label(L"PLAY",{0,0,144,84},36,0xff101115,false,StringAlignmentNear,L"Arial Black");
        c.g.Restore(state);
        c.fill({0,homeFooter,width,height-homeFooter},deck);
        c.line(0,homeFooter,width,homeFooter,0xff3d4146,1);
        for (int i=0; i<3; ++i)
            c.fill({55.f+31*i,599,31,4},i == 0 ? 0xff00ab61 : i == 1 ? white : red);
        const bool hot = active && add({35,610,514,112},Command::drivers,0);
        const ARGB color = hot ? yellow : white;
        helmet(color);
        c.label(L"A C T I V E   D R I V E R",{120,636,290,23},13,silver,true);
        Text name = driver.name.empty() ? fs::path(draft.profile).wstring() : Text(driver.name.begin(),driver.name.end());
        for (auto& ch : name) if (ch >= L'a' && ch <= L'z') ch -= L'a'-L'A';
        Font font(L"Arial Black",27,FontStyleRegular,UnitPixel);
        RectF size;
        c.g.MeasureString(name.c_str(),-1,&font,PointF(),&size);
        const float textWidth = (std::min)(size.Width,318.f);
        state = c.g.Save();
        c.g.TranslateTransform(123,658);
        c.g.MultiplyTransform(&skew);
        c.label(name,{0,0,textWidth+2,38},27,color,false,StringAlignmentNear,L"Arial Black");
        c.g.Restore(state);
        float right = 132+textWidth;
        if (!driver.country.empty() && driver.country != "--") {
            flag(right,669,driver.country);
            right += 30;
        }
        c.line(right+33,669,right+40,662,color,2.5f);
        c.line(right+40,662,right+47,669,color,2.5f);
        navigation(686,Command::settings,L"Settings");
        c.line(848,647,848,686,0xff414449,1);
        navigation(915,Command::files,L"Game files");
        if (!active) dialog();
    }

    bool control(RectF r, Command command, int arg = 0) {
        return add(r,command,arg);
    }
    void check(float x, float y, ARGB color) {
        c.line(x,y,x+6,y+6,color,3);
        c.line(x+6,y+6,x+18,y-7,color,3);
    }
    void dialog() {
        const auto box = menu.bounds();
        const float top = box.Y;
        c.fill({0,0,width,height},0xb7040608);
        c.fill(box,deck);
        c.fill({box.X,top,box.Width,5},yellow);
        const auto title = menu.panel == Panel::drivers ? L"SWITCH DRIVER" : L"GAME FILES";
        c.label(title,{305,top+26,425,48},27,white,false,StringAlignmentNear,L"Arial Black");
        if (menu.panel == Panel::drivers) switcher(top+92);
        else installation(top+92);
        const auto cross = control({775,top+27,44,44},Command::back) ? yellow : white;
        c.line(789,top+41,805,top+57,cross);
        c.line(805,top+41,789,top+57,cross);
    }
    void installation(float y) {
        c.fill({308,y,504,111},steel);
        c.label(L"F355 Challenge — Passione Rossa",{323,y+8,467,33},20,white,true);
        c.label(L"Dreamcast   ·   USA   ·   MK-0100",{324,y+41,467,27},17,silver);
        c.label(files.folder,{324,y+70,467,29},16,silver);
        if (!files.busy) {
            RectF verify{308,y+129,242,50}, browse{570,y+129,242,50};
            c.fill(verify,steel);
            c.fill(browse,steel);
            c.center(L"Verify files",verify,18,control(verify,Command::verify) ? yellow : white);
            c.center(L"Check disc image",browse,18,control(browse,Command::browse) ? yellow : white);
        } else if (files.image) {
            c.label(files.cancelling ? L"Cancelling…" : L"Checking disc image",{306,y+123,395,36},18,white,true);
            c.label(std::to_wstring(files.percent)+L"%",{710,y+123,102,36},18,white,true,StringAlignmentFar);
            c.fill({308,y+169,504,8},steel);
            c.fill({308,y+169,5.04f*files.percent,8},yellow);
        } else {
            c.center(L"Verifying 467 game files and system data…",{308,y+129,504,50},18,white);
        }
        c.paragraph(L"Drop a CHD, GDI, CUE, CDI or high-density ISO here to check it. Keep the track files beside the GDI or CUE.",
                    {306,y+196,510,64},16,silver);
        if (!files.busy || files.image)
            c.paragraph(files.message,{306,y+256,510,65},16,files.busy ? white : files.verified ? 0xff85dfaa : 0xffff9188);
        RectF back{308,y+331,504,53};
        c.fill(back,control(back,Command::back) ? white : yellow);
        c.center(files.image ? L"Cancel check" : L"Back to launcher",back,18,ink);
    }
    void switcher(float y) {
        for (int i=0; i<int(menu.entries.size()); ++i,y+=65) {
            const auto& row = menu.entries[i];
            RectF r{308,y,504,54};
            const bool hot = control(r,Command::select,i);
            const bool selected = row.key == draft.profile;
            c.fill(r,hot ? 0xff41454b : steel);
            const auto& code = row.driver.country;
            const Text country = code == "US" ? L"United States" : code == "MX" ? L"Mexico" :
                                 code == "CA" ? L"Canada" : code == "--" ? L"Unspecified" : L"";
            Text key = fs::path(row.key).wstring();
            Text name = row.driver.name.empty() ? (row.key == "default" ? L"Default driver" : key) :
                        Text(row.driver.name.begin(),row.driver.name.end());
            const bool renamed = !row.driver.name.empty() && _wcsicmp(name.c_str(),key.c_str()) != 0;
            c.label(name,{324,y,274,renamed ? 32.f : 54.f},18,selected ? yellow : white,true);
            if (renamed) c.label(key,{324,y+27,274,23},14,silver);
            c.label(country,{600,y,149,54},17,silver);
            if (selected) check(766,y+27,yellow);
        }
        if (menu.pages > 1) {
            for (int delta : {-1,1}) {
                RectF r{delta < 0 ? 308.f : 754.f,y,58,44};
                c.fill(r,control(r,Command::page,delta) ? 0xff41454b : steel);
                c.center(delta < 0 ? L"‹" : L"›",r,24,white);
            }
            c.center(std::to_wstring(menu.page+1)+L" / "+std::to_wstring(menu.pages),{390,y,340,44},17,silver);
            y+=58;
        }
        RectF manage{308,y+9,504,52};
        c.fill(manage,control(manage,Command::manage) ? white : yellow);
        c.center(L"Manage profiles",manage,18,ink);
    }
};
} // namespace f355::app::ui
