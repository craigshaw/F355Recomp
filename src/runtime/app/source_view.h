// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "canvas.h"
#include "controls.h"
#include "rim_view.h"
#include <functional>

namespace f355::app::ui {
struct SourceView {
    using Editor=SourceEditor;
    Canvas& c;
    const WheelPanel& panel;
    const wheel::Device& base;
    const wheel::Sources& bindings;
    std::function<bool(RectF,int)> add;
    static constexpr const wchar_t* titles[]{L"Steering",L"Throttle",L"Brake",L"Rim buttons"};

    void button(RectF r,int op,const Text& label,bool enabled=true,bool primary=false) {
        const bool hot=enabled && add(r,op);
        c.fill(r,primary && enabled ? hot ? white : yellow : hot ? 0xff464b55 : charcoal);
        c.center(label,r,17,!enabled ? 0xffa5aab3 : primary ? ink : hot ? yellow : white);
    }
    Text name(const Text& id) const { return Editor::name(panel.devices,base,id); }
    void overview() {
        c.label(L"Input assignments",{304,104,520,48},26,white,true);
        button({937,106,145,44},Editor::close,L"Done");
        c.label(L"Choose a device for each input. Assignments apply to all rims on this base.",
                {304,157,785,32},17,silver);
        const auto& p=base.mapping;
        for (int i=0;i<4;++i) {
            const float y=200.f+i*86;
            auto s=i==3 ? wheel::AxisSource{bindings.buttons} : bindings.get(p,i);
            const auto* d=s.id.empty() ? &base : panel.devices.source(s.id);
            const bool ok=d && (i==3 || d->has(s.axis));
            c.line(307,y,1082,y,divider,1);
            c.label(titles[i],{304,y+19,157,46},20,white,true);
            c.label(name(s.id),{469,y+10,439,32},18,ok ? white : yellow,true);
            Text detail=i==3 ? L"Edit the layout in Buttons" : !ok ? L"Select an available axis" :
                Text(L"Axis ")+wheel::axisNames[s.axis]+(s.invert ? L"   /   Inverted" : L"")+
                (i && bindings.combined(p) ? L"   /   Combined" : L"");
            c.label(detail,{469,y+43,441,29},16,silver);
            button({921,y+21,161,44},i,L"Reassign");
        }
        wheel::SourcePlan plan;
        bool valid=plan.resolve(base,panel.devices,bindings);
        c.line(307,544,1082,544,divider,1);
        c.label(!valid ? L"Complete the assignments to use this wheel. Missing inputs prevent wheel play." :
                !bindings.originalSteering(p) && base.supportsFeedback() ?
                L"Force feedback requires the original steering axis and direction." :
                L"Check the live inputs in Steering, Pedals and Buttons before saving.",
                {304,558,785,52},17,valid ? silver : yellow);
    }
    void draw() {
        const auto& e=panel.source;
        if (!e.pending()) return overview();
        const bool rim=e.row==Editor::buttons, steer=e.row==Editor::steering;
        const auto& a=e.choice;
        const auto& p=base.mapping;
        const auto* f=Editor::reading(panel.readings,a.id);
        const bool live=e.available(panel.readings);
        const bool valid=e.canUse(panel.readings,bindings,p);
        const bool share=e.shared(bindings,p);
        const int other=e.conflict(bindings,p);
        c.label(Text(titles[e.row])+L" assignment",{304,105,540,46},26,white,true);
        if (!rim) button({900,106,182,44},Editor::detect,e.listening ? L"Select manually" : L"Detect again");
        const bool issue=e.movement.ambiguous;
        const bool moving=e.listening && e.movement.selected>=0;
        const Text help=rim ? L"Choose the controller that sends button presses and D-pad directions." :
            issue ? L"Input unclear. Select Detect again and move one control, or choose an axis below." :
            e.detected ? L"Movement detected. Check the live input below before confirming." :
            !e.listening ? L"Move the control to check the selected axis and direction." :
            e.movement.channels.empty() ? L"Keep the wheel centred and release the pedals." :
            moving ? steer ? L"Return the wheel to centre." : L"Release the pedal." :
            steer ? L"Turn the wheel to the right, then return to centre." :
            e.row==Editor::throttle ? L"Press the throttle, then release it." : L"Press the brake, then release it.";
        c.label(help,{304,159,785,38},18,issue ? yellow : silver);
        c.label(steer ? L"Wheel base" : L"Device",{304,209,300,32},17,silver,true);
        if (!steer) {
            button({307,245,52,48},Editor::previous,L"❮");
            button({1030,245,52,48},Editor::next,L"❯");
        }
        c.center(name(a.id),{steer ? 307.f : 363.f,245,steer ? 775.f : 663.f,48},20,white);
        if (rim) {
            const auto it=panel.readings.find(a.id);
            Text pressed=L"Press a rim button to test it.";
            if (live && it->second.lastControl) pressed=RimView::control(it->second.lastControl);
            c.center(live ? pressed : L"Waiting for input…",{307,333,775,80},24,yellow);
        } else {
            c.label(L"Axis",{304,316,188,30},17,silver,true);
            button({307,351,52,46},Editor::axisPrev,L"❮");
            button({496,351,52,46},Editor::axisNext,L"❯");
            c.center(wheel::axisNames[a.axis],{362,351,131,46},21,white);
            button({562,351,174,46},Editor::invert,a.invert ? L"Inverted" : L"Normal");
            const int n=live ? f->value(a.axis,a.invert) : 0;
            const int value=steer ? (n-32768)*100/32768 : n*100/65535;
            c.label(live ? Text(L"Raw   ")+std::to_wstring(f->raw[a.axis]) : L"No input",
                    {756,312,328,36},17,silver,false,StringAlignmentFar);
            const int amount=steer && n==65535 ? 100 : value;
            c.label(live ? std::to_wstring(amount)+L"%" : L"—",{753,350,332,50},31,yellow,true,StringAlignmentFar);
            c.fill({307,422,775,12},0xff414750);
            if (live) {
                float origin=steer ? 694.5f : 307.f, x=307.f+775.f*n/65535;
                if (origin!=x) c.fill({std::min(origin,x),422,std::abs(origin-x),12},yellow);
                if (steer) c.line(origin,415,origin,441,white,2);
            }
        }
        Text note=rim ? L"Existing button numbers stay assigned. Check them in Buttons." :
            L"Changing the axis or direction resets calibration for this input.";
        if (e.listening) note=L"Move one control at a time, or select the device and axis manually.";
        else if (!live) note=L"Choose an available input or check the connection.";
        else if (share) note=L"Combined pedals use opposite halves of one axis. You cannot press both together.";
        else if (other>=0) note=Text(L"Assigned to ")+titles[other]+
            (valid ? L". Swapping resets both calibrations." : L". Choose another axis.");
        else if (steer && !(a==wheel::AxisSource::preset(p,0)) && base.supportsFeedback())
            note=L"Changing the steering axis or direction disables force feedback.";
        c.label(note,{304,466,785,55},17,!e.listening && (!live || share || other>=0) ? yellow : silver);
        c.line(307,542,1082,542,divider,1);
        button({620,560,172,50},Editor::cancel,L"Go back");
        button({806,560,276,50},share ? Editor::combine : Editor::accept,
               share ? L"Use combined pedals" : other>=0 ? L"Swap axes" : rim ? L"Use device" : L"Use axis",valid,true);
    }
};
} // namespace f355::app::ui
