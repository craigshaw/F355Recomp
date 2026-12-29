// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "canvas.h"
#include "controls.h"
#include "rim_view.h"
#include "../presentation/force_meter.h"

namespace f355::app::ui {

// Read-only instrument pages. All values in a paint come from one sample.
struct WheelView {
    Canvas& c;
    const wheel::Device& device;
    const wheel::MonitorFrame& f;
    const wheel::Calibration& calibration;
    bool active;
    wheel::RimButtons layout;
    const wheel::Sources& sources;
    const wheel::Devices& devices;

    static constexpr float left=307, right=1082, span=right-left;
    static constexpr ARGB green=0xff64d9b2, brake=0xffff786e, track=0xff414750;
    static constexpr const wchar_t* axes[]{L"X",L"Y",L"Z",L"Rx",L"Ry",L"Rz",L"S0",L"S1"};

    bool profileInverted(int i) const {
        return sources.get(device.mapping,i).invert;
    }
    bool inverted(int i) const {
        return calibration.axes[i].inverted(profileInverted(i));
    }

    void hint(const Text& text) {
        c.line(left,552,right,552,divider,1);
        c.label(text,{left-3,561,span+3,50},17,silver);
    }

    void draw(WheelTab page) {
        using Status = wheel::MonitorFrame::Status;
        c.label(page==WheelTab::buttons ? SourceEditor::name(devices,device,sources.buttons) : device.name,{left-3,104,span-146,41},21,white,true);
        if (f.status!=Status::live) {
            const bool paused = f.status==Status::paused, waiting = f.status==Status::waiting;
            c.label(paused ? L"Input test paused" : waiting ? L"Connecting to wheel…" : L"Input unavailable",
                    {left-3,211,span,47},26,white,true);
            c.label(paused ? L"Return to this window to continue testing." :
                    waiting ? L"Waiting for the first reading from this device." :
                    L"Check the wheel, pedals and rim. Reconnect missing devices or review their assignments.",
                    {left-3,263,span,36},17,silver);
            return;
        }
        c.circle(right-95,125,5,green);
        c.label(L"Live input",{right-85,104,88,41},17,green,true);
        if (page==WheelTab::steering) steering();
        else if (page==WheelTab::pedals) pedals();
        else buttons();
    }

    // Match the cockpit's 240 degree sweep. The driver reports an axis,
    // not the physical lock setting of the base.
    void rim(float fraction) {
        const float angle=120.f*fraction;
        auto outer = c.g.Save();
        c.g.TranslateTransform(465,310);
        Pen sweep(track,4), marker(yellow,4);
        c.g.DrawArc(&sweep,-132,-132,264,264,-210,240);
        if (angle) c.g.DrawArc(&marker,-132.f,-132.f,264.f,264.f,-90.f,angle);
        for (int i=-12;i<=12;++i) {
            auto tick = c.g.Save();
            c.g.RotateTransform(10.f*i);
            c.line(0,-139,0,i%3 ? -144.f : -150.f,i ? silver : yellow,i%3 ? 1.f : 2.5f);
            c.g.Restore(tick);
        }
        c.g.RotateTransform(angle);
        c.circle(0,0,114,0xff69707a);
        c.circle(0,0,112,0xff30353c);
        c.circle(0,0,94,ink);
        c.circle(0,0,91,0xff17191d);
        for (int i : {-1,1}) {
            PointF spoke[]{{0,-19},{i*96.f,-6},{i*96.f,18},{0,32}};
            SolidBrush metal(0xff525963);
            c.g.FillPolygon(&metal,spoke,4);
            c.line(i*51.f,5,i*77.f,7,ink,6);
        }
        PointF spoke[]{{-25,20},{25,20},{13,100},{-13,100}};
        SolidBrush metal(0xff525963);
        c.g.FillPolygon(&metal,spoke,4);
        c.line(0,49,0,79,ink,6);
        c.circle(0,0,39,0xff636b76);
        c.circle(0,0,36,charcoal);
        c.circle(0,0,23,ink);
        for (int i=0;i<6;++i) {
            c.circle(0,29,2.4f,silver);
            c.g.RotateTransform(60);
        }
        c.fill({-5,-114,10,21},yellow);
        c.g.Restore(outer);
    }

    void steering() {
        presentation::ForceMeter meter;
        meter.steering = f.mapped.steering;
        const float fraction = meter.steeringFraction();
        const int percent = meter.steeringPercent();
        rim(fraction);
        c.label(L"Steering input",{657,192,420,36},21,silver,true);
        c.label(std::to_wstring(std::abs(percent))+L"%"+(percent<0 ? L" left" : percent>0 ? L" right" : L""),
                {653,226,432,84},52,yellow,true);
        constexpr float start=660, centre=(start+right)/2;
        const float x = centre + fraction*(centre-start);
        c.fill({start,339,right-start,10},track);
        c.fill({std::min(centre,x),339,std::abs(x-centre),10},yellow);
        c.line(centre,329,centre,359,white,2);
        c.circle(x,344,8,yellow);
        c.label(L"Left",{start-3,366,100,26},16,silver);
        c.center(L"Centre",{centre-60,366,120,26},16,silver,false);
        c.label(L"Right",{right-100,366,103,26},16,silver,false,StringAlignmentFar);
        c.line(left,465,right,465,divider,1);
        auto value=[&](float x,const Text& title,const Text& text) {
            c.label(title,{x,477,238,25},16,silver);
            c.label(text,{x,502,252,35},21,white,true);
        };
        value(left-3,L"Steering axis",Text(axes[sources.get(device.mapping,0).axis])+(inverted(0) ? L"   /   Inverted" : L""));
        value(571,L"Raw input",std::to_wstring(f.raw[0]));
        value(826,L"Device range",std::to_wstring(f.ranges[0].low)+L" to "+std::to_wstring(f.ranges[0].high));
        hint(active ? L"Turn both ways and return to centre. The preview matches the 240° cockpit wheel." :
             L"Turn on this wheel in Wheel & pedals to calibrate the steering.");
    }

    void pedals() {
        auto pedal=[&](float y,int i,const Text& name,unsigned input,unsigned axis,bool inverted,ARGB colour) {
            const unsigned percent=input*100/65535;
            c.label(name,{left-3,y,255,45},26,white,true);
            c.label(input && !percent ? L"<1%" : std::to_wstring(percent)+L"%",
                    {right-150,y-6,154,53},33,colour,true,StringAlignmentFar);
            c.fill({left,y+59,span,31},track);
            if (input) c.fill({left,y+59,span*input/65535.f,31},colour);
            for (int j=1;j<20;++j) {
                const float x=left+j*span/20;
                c.line(x,y+(j%5 ? 79 : 59),x,y+90,ink,j%5 ? 1.f : 2.f);
            }
            const auto source=sources.get(device.mapping,i);
            c.label(Text(L"Axis ")+axes[axis]+(inverted ? L"   /   Inverted" : L"")+
                    (sources.combined(device.mapping) ? L"   /   Combined" : L""),
                    {left-3,y+100,315,30},17,silver);
            if (!source.id.empty())
                c.label(SourceEditor::name(devices,device,source.id),{left-3,y+129,span,25},16,silver);
            c.label(L"Raw input  "+std::to_wstring(f.raw[i])+L"     Range  "+
                    std::to_wstring(f.ranges[i].low)+L" to "+std::to_wstring(f.ranges[i].high),
                    {left+245,y+100,span-242,30},17,silver,false,StringAlignmentFar);
        };
        pedal(178,1,L"Throttle",f.mapped.throttle,sources.get(device.mapping,1).axis,inverted(1),green);
        c.line(left,345,right,345,divider,1);
        pedal(375,2,L"Brake",f.mapped.brake,sources.get(device.mapping,2).axis,inverted(2),brake);
        hint(sources.combined(device.mapping) ? L"These pedals share one axis. Release both pedals before pressing the other." :
             active ? L"Press each pedal separately, then together. Both should return to 0% when released." :
             L"Turn on this wheel in Wheel & pedals to calibrate the pedals.");
    }

    void calibrationMeter(int i, const wheel::RangeCapture& range) {
        const ARGB colour = i==0 ? yellow : i==1 ? green : brake;
        const auto& axis = calibration.axes[i];
        const int value = wheel::Calibration::position(f.mapped,i);
        const float start = i==0 ? (left+right)/2 : left;
        const float x = left+span*value/65535.f;
        presentation::ForceMeter meter;
        meter.steering = f.mapped.steering;
        const int percent = i ? value*100/65535 : std::abs(meter.steeringPercent());
        const Text side = i || !percent ? L"" : f.mapped.steering<0 ? L" left" : L" right";
        const auto& bounds = f.ranges[i];
        const int rest = range.active() ? range.origin : i==0 ? axis.centre : axis.reverse ? axis.high : axis.low;
        const int normal = profileInverted(i) ? 65535-rest : rest;
        const int input=i && sources.combined(device.mapping) ?
            (profileInverted(i) ? normal/2 : 32768+normal/2) : normal;
        const auto rawRest = bounds.low+((std::int64_t(bounds.high)-bounds.low)*input+32767)/65535;
        c.label(L"Raw input   "+std::to_wstring(f.raw[i]),{left-3,166,269,38},18,silver);
        c.label((i ? L"Rest   " : L"Centre   ")+std::to_wstring(rawRest),{590,166,263,38},18,silver);
        c.label(std::to_wstring(percent)+L"%"+side,{right-214,162,218,42},27,colour,true,StringAlignmentFar);
        c.fill({left,217,span,12},track);
        if (start!=x) c.fill({std::min(start,x),217,std::abs(x-start),12},colour);
        if (!i) c.line(start,210,start,236,white,2);
        c.circle(x,223,8,colour);
    }

    void rangeProgress(const wheel::RangeCapture& range) {
        using Step = wheel::RangeCapture::Step;
        const bool pedal = range.step==Step::pedal;
        const int current = range.step==Step::right ? 2 : 1;
        const wchar_t* names[]{pedal ? L"Released" : L"Centre",pedal ? L"Full pressure" : L"Left lock",L"Right lock"};
        for (int i=0;i<(pedal ? 2 : 3);++i) {
            const float y = 370.f+i*60;
            const bool complete = i<current || (i==current && range.ready());
            const ARGB colour = complete ? green : i==current ? yellow : silver;
            c.circle(left+14,y+20,13,colour);
            c.center(std::to_wstring(i+1),{left+1,y+6,26,26},16,ink);
            c.label(names[i],{left+51,y,280,38},20,white,true);
            c.label(complete ? L"Recorded" : i==current ? L"Measuring" : L"Waiting",
                    {right-222,y,225,38},18,colour,true,StringAlignmentFar);
        }
        hint(L"The game detects direction automatically. Cancel range keeps your previous calibration.");
    }

    void buttons() {
        const auto& p=device.mapping;
        const unsigned n=f.lastButton;
        c.label(L"Last press",{left-3,158,320,27},16,silver);
        c.label(n ? RimView::control(n)+L"   /   "+RimView::bindings(layout,n) : L"Press a button",
                {left-3,183,603,44},22,white,true);
        c.label(std::to_wstring(f.held.count())+L" held",{right-168,183,171,44},19,
                f.held.any() ? yellow : silver,true,StringAlignmentFar);
        const unsigned count=std::min(p.buttons,128u);
        for (unsigned i=0;i<count;++i) {
            RectF r{left+float(i%16)*49,239+float(i/16)*32,40,27};
            c.fill(r,f.held[i] ? yellow : charcoal);
            if (!f.held[i] && i+1==n) c.outline(r,yellow,1.5f);
            c.center(std::to_wstring(i+1),r,15,f.held[i] ? ink : white,f.held[i]);
        }
        if (!count) c.label(L"No numbered buttons reported.",{left-3,245,span,38},18,silver);
        constexpr const wchar_t* directions[]{L"Centre",L"Up",L"Up right",L"Right",L"Down right",
                                              L"Down",L"Down left",L"Left",L"Up left"};
        for (unsigned i=0;i<f.hatCount;++i) {
            const float x=left-3+i*196;
            c.label(i ? L"Hat "+std::to_wstring(i+1) : L"D-pad",{x,501,81,35},17,silver);
            c.label(directions[f.hats[i]],{x+70,501,122,35},17,f.hats[i] ? yellow : white,true);
        }
        if (!f.hatCount) c.label(L"No D-pad reported",{left-3,501,span,35},17,silver);
        hint(active ? L"Press a button to check its assignments. Esc returns to mapping." :
             L"Turn on this wheel in Wheel & pedals to assign controls and save rim profiles.");
    }
};
} // namespace f355::app::ui
