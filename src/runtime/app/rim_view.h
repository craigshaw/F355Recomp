// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "canvas.h"
#include "rim_editor.h"
#include <functional>

namespace f355::app::ui {

struct RimView {
    using Editor = RimEditor;
    using Buttons = wheel::RimButtons;
    Canvas& c;
    const Editor& editor;
    const wheel::Rims& rims;
    const wheel::MonitorFrame& frame;
    const wheel::RimButtons layout;
    const Text& device;
    std::function<bool(RectF,int)> add;

    static constexpr const wchar_t* actions[Buttons::count]{
        L"A",L"B",L"Start",L"D-pad Up",L"D-pad Down",L"D-pad Left",L"D-pad Right",
        L"Shift up",L"Shift down",L"Look behind",L"Look left",L"Look right"
    };
    static constexpr const wchar_t* functions[Buttons::count]{
        L"Confirm / Toggle assist",L"Back / Select assist",L"Start / Pause",
        L"Navigate up in menus",L"Navigate down in menus",L"Navigate left",L"Navigate right",
        L"Next gear on track",L"Previous gear on track",L"Hold for rear view",
        L"Hold to look left",L"Hold to look right"
    };
    static constexpr float rowHeight=28;
    static Text slotName(int slot) {
        return Text(actions[Buttons::action(slot)])+(slot%2 ? L" (secondary)" : L" (primary)");
    }

    static Text control(unsigned code) {
        if (!code) return L"Unassigned";
        if (code<=128) return L"Button "+std::to_wstring(code);
        constexpr const wchar_t* arrows[]{L"up",L"right",L"down",L"left"};
        const unsigned i=code-129;
        return (i<4 ? Text(L"D-pad ") : L"Hat "+std::to_wstring(i/4+1)+L" ")+arrows[i%4];
    }
    static Text bindings(const Buttons& layout, unsigned code) {
        const int slot=layout.find(code);
        return slot<0 ? L"Unassigned" : slotName(slot);
    }
    void button(RectF r, int op, const Text& title, bool enabled=true, bool primary=false) {
        const bool hot=add(r,op) && enabled;
        c.fill(r,!enabled ? charcoal : primary ? (hot ? white : yellow) : hot ? 0xff464b55 : charcoal);
        c.center(title,r,17,!enabled ? 0xff9299a4 : primary ? ink : hot ? yellow : white);
    }
    void row(Buttons::Action action, float y) {
        const bool listening=editor.mode==Editor::listen;
        bool highlight=false;
        for (int j=0;j<2;++j) {
            const int slot=Buttons::primary(action)+j;
            const auto code=layout.codes[slot];
            const bool selected=listening && editor.slot==slot;
            const bool held=!listening && frame.down(code);
            const float x=751.f+170*j;
            const bool hot=!listening && add({x,y,161,rowHeight},slot);
            highlight|=hot || selected || held;
            RectF r{x,y+2,161,rowHeight-4};
            c.fill(r,held ? yellow : hot ? 0xff464b55 : charcoal);
            if (selected) c.outline(r,yellow,2);
            c.center(selected ? L"Listening…" : control(code),r,17,
                     held ? ink : selected || hot ? yellow : code ? white : silver,code!=0 || selected);
        }
        const float cy=y+rowHeight/2;
        const ARGB colour=highlight ? yellow : white;
        if (action==Buttons::a || action==Buttons::b) {
            c.circle(325,cy,14,action==Buttons::a ? 0xffc93933 : 0xff2868b5);
            c.center(actions[action],{311,cy-15,28,29},18,white);
        } else {
            if (action==Buttons::start) {
                PointF points[]{{317,cy-9},{317,cy+9},{334,cy}};
                SolidBrush fill(colour);
                c.g.FillPolygon(&fill,points,3);
            } else if (action==Buttons::lookBehind) {
                c.line(325,cy-10,325,cy+9,colour,2);
                c.line(317,cy+1,325,cy+9,colour,2);
                c.line(333,cy+1,325,cy+9,colour,2);
            } else if (action==Buttons::lookLeft || action==Buttons::lookRight) {
                float dx=action==Buttons::lookLeft ? -12.f : 12.f;
                c.line(325-dx,cy,325+dx,cy,colour,2);
                c.line(325+dx/3,cy-8,325+dx,cy,colour,2);
                c.line(325+dx/3,cy+8,325+dx,cy,colour,2);
            } else if (Buttons::shift(action)) {
                c.fill({312,cy-12,26,24},charcoal);
                c.fill({318,cy-1,14,2},colour);
                if (action==Buttons::shiftUp) c.fill({324,cy-7,2,14},colour);
            } else {
                c.fill({312,cy-4,26,8},0xff676d77);
                c.fill({321,cy-13,8,26},0xff676d77);
                const int dx=int(action==Buttons::right)-int(action==Buttons::left);
                const int dy=int(action==Buttons::down)-int(action==Buttons::up);
                c.fill({321.f+9*dx,cy-4+9*dy,8,8},colour);
            }
            c.label(actions[action],{346,y,132,rowHeight},17,colour,true);
        }
        c.label(functions[action],{482,y,261,rowHeight},17,highlight ? white : silver);
    }
    void prompt() {
        const bool naming=editor.naming(), creating=editor.mode==Editor::create;
        const bool deleting=editor.mode==Editor::remove;
        c.label(rims.name(),{304,130,775,45},21,silver,true);
        c.line(307,193,1082,193,divider,1);
        const auto title=creating ? L"New rim profile" : naming ? L"Rename rim profile" :
            deleting ? L"Delete this profile?" : editor.mode==Editor::reset ?
            L"Reset this button layout?" : L"Control already assigned";
        c.label(title,{302,217,775,57},30,white,true);
        Text confirm;
        bool valid=true;
        if (naming) {
            valid=rims.available(editor.name,creating);
            c.label(creating ? L"Copy the current buttons to a new profile on this wheel base." :
                    L"Type a new name for this rim. The button assignments stay the same.",
                    {304,278,775,34},18,silver);
            c.fill({307,338,775,62},editor.replace ? 0xff45432b : ink);
            c.line(307,399,1082,399,yellow,2);
            c.label(editor.name.empty() ? L"Enter a name" : editor.name+(editor.replace ? L"" : L"│"),
                    {322,338,681,62},23,editor.name.empty() ? silver : white,true);
            c.label(std::to_wstring(editor.name.size())+L" / 24",{980,338,88,62},16,silver,false,StringAlignmentFar);
            c.label(editor.name.empty() || valid ? L"Use up to 24 characters. Press Enter to confirm." :
                    editor.name.back()==L' ' ? L"Remove the space at the end." : L"That name is already in use.",
                    {304,411,775,33},17,valid || editor.name.empty() ? silver : yellow);
            confirm=creating ? L"Create profile" : L"Rename";
        } else if (editor.mode==Editor::conflict) {
            const int other=layout.conflict(editor.slot,editor.candidate);
            const auto old=layout.codes[editor.slot];
            c.label(control(editor.candidate)+L" is assigned to "+slotName(other)+L".",
                    {304,282,775,38},19,silver);
            c.label(slotName(editor.slot)+L"   →   "+control(editor.candidate),
                    {304,344,769,40},21,yellow,true);
            c.label(slotName(other)+L"   →   "+control(old),{304,391,769,40},21,white,true);
            confirm=old ? L"Swap buttons" : L"Move button";
        } else {
            c.label(deleting ? L"This removes the selected rim and its button assignments." :
                    L"This restores the wheel's original button assignments for this rim.",
                    {304,282,775,38},19,silver);
            c.label(L"Your other rims, axis calibration and force feedback settings stay the same.",
                    {304,327,775,38},18,silver);
            confirm=deleting ? L"Delete profile" : L"Reset layout";
        }
        button({657,486,168,52},Editor::cancel,L"Go back");
        button({839,486,243,52},Editor::accept,confirm,valid,true);
    }

    void draw() {
        if (editor.pending() && editor.mode!=Editor::listen) return prompt();
        const bool listening=editor.mode==Editor::listen;
        c.label(L"Rim profile   "+std::to_wstring(rims.selected+1)+L" / "+std::to_wstring(rims.size()),
                {304,99,345,29},16,silver);
        c.label(device,{654,99,431,29},16,silver,false,StringAlignmentFar);
        if (!listening) {
            button({307,135,44,45},Editor::previous,L"❮",rims.size()>1);
            button({650,135,44,45},Editor::next,L"❯",rims.size()>1);
            button({714,135,112,45},Editor::add,L"New",rims.size()<wheel::Rims::maxCount);
            button({836,135,126,45},Editor::changeName,L"Rename");
            button({972,135,110,45},Editor::erase,L"Delete",rims.size()>1);
        }
        c.center(rims.name(),{354,135,293,45},20,yellow);
        c.label(L"Control",{304,180,172,30},17,white,true);
        c.label(L"Dreamcast · Type A",{482,180,252,30},17,white,true);
        c.center(L"Primary",{751,180,161,30},17,white);
        c.center(L"Secondary",{921,180,161,30},17,white);
        float y=210;
        for (int i=0;i<Buttons::count;++i) {
            if (i==Buttons::shiftUp) {
                c.line(307,y+4,1082,y+4,divider,1);
                y+=8;
            }
            row(Buttons::Action(i),y);
            y+=rowHeight;
        }
        if (listening) {
            button({307,563,169,48},Editor::cancel,L"Stop listening");
            if (layout.codes[editor.slot]) button({486,563,136,48},Editor::clear,L"Unassign");
            c.label(editor.ambiguous ? Text(L"More than one input detected") : L"Assign "+slotName(editor.slot),
                    {643,559,440,28},17,yellow,true);
            c.label(L"Press one button or D-pad direction. Esc cancels.",{643,588,440,28},16,silver);
        } else {
            button({307,563,150,48},Editor::inspect,L"Test inputs");
            button({467,563,155,48},Editor::defaults,L"Reset layout");
            c.label(frame.lastControl ? control(frame.lastControl)+L"   /   "+bindings(layout,frame.lastControl) :
                    L"Select a slot, then press a control.",{643,559,441,28},17,frame.lastControl ? yellow : white,true);
            c.label(L"Either slot activates the same control.",{643,588,441,28},16,silver);
        }
    }
};
} // namespace f355::app::ui
