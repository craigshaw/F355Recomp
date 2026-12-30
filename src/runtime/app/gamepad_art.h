// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "canvas.h"
#include "../input/controller.h"

namespace f355::app::ui {
// Draw in local coordinates so the compact tuning view can use the same
// diagram. The diagram shows physical travel, the meters show mapped input.
struct GamepadArt {
    Canvas& c;
    const input::PadSample& pad;
    static constexpr ARGB gold = 0xffffda05, green = 0xff50dd9c, coral = 0xffff6c61;
    static constexpr ARGB dark = 0xff101116, rim = 0xff53565e;

    void disc(float x, float y, float radius, ARGB top, ARGB bottom) {
        RectF r{x-radius,y-radius,radius*2,radius*2};
        LinearGradientBrush brush(r,top,bottom,LinearGradientModeVertical);
        c.g.FillEllipse(&brush,r);
    }
    void stick(float x, float y, int value, bool engaged) {
        c.circle(x,y+2,40,white);
        c.circle(x,y,40,engaged ? gold : dark);
        disc(x,y,36,dark,0xff565960);
        x += value/4096.f;
        c.circle(x,y+3,31,0x98000000);
        disc(x,y,30,rim,dark);
        Pen grip(0xff6a6c71,2.8f);
        grip.SetDashStyle(DashStyleDot);
        c.g.DrawEllipse(&grip,x-26,y-26,52.f,52.f);
        disc(x,y,23,dark,0xff393c40);
    }
    void shoulder(bool right, bool throttle) {
        auto state = c.g.Save();
        if (right) {
            c.g.TranslateTransform(428,0);
            c.g.ScaleTransform(-1,1);
        }
        GraphicsPath trigger;
        trigger.AddBezier(75,45,79,16,85,8,105,8);
        trigger.AddBezier(105,8,127,8,134,13,140,43);
        trigger.CloseFigure();
        const bool held = (right ? pad.rt : pad.lt) != 0;
        SolidBrush fill(held ? (throttle ? green : coral) : 0xff30333a);
        Pen edge(0xff808590,1.2f);
        c.g.FillPath(&fill,&trigger);
        c.g.DrawPath(&edge,&trigger);
        GraphicsPath shoulder;
        shoulder.AddBezier(62,77,63,43,97,35,146,40);
        shoulder.AddLine(146,40,169,58);
        shoulder.CloseFigure();
        SolidBrush bumper((pad.buttons & (right ? 0x200 : 0x100)) ? gold : dark);
        c.g.FillPath(&bumper,&shoulder);
        c.g.DrawPath(&edge,&shoulder);
        c.g.Restore(state);
        c.center(right ? L"RT" : L"LT",{right ? 295.f : 83.f,8,50,31},17,held ? dark : white);
    }
    void body() {
        GraphicsPath shell;
        shell.AddBezier(108,49,79,49,62,67,49,99);
        shell.AddBezier(49,99,34,137,13,207,13,243);
        shell.AddBezier(13,243,13,268,24,284,43,284);
        shell.AddBezier(43,284,64,284,85,254,105,235);
        shell.AddBezier(105,235,112,228,120,225,132,225);
        shell.AddLine(132,225,296,225);
        shell.AddBezier(296,225,308,225,316,228,323,235);
        shell.AddBezier(323,235,343,254,364,284,385,284);
        shell.AddBezier(385,284,404,284,415,268,415,243);
        shell.AddBezier(415,243,415,207,394,137,379,99);
        shell.AddBezier(379,99,366,67,349,49,320,49);
        shell.AddBezier(320,49,277,48,249,55,214,55);
        shell.AddBezier(214,55,179,55,151,48,108,49);
        shell.CloseFigure();
        SolidBrush shadow(0x99000000);
        auto state = c.g.Save();
        c.g.TranslateTransform(0,5);
        c.g.FillPath(&shadow,&shell);
        c.g.Restore(state);
        LinearGradientBrush coat(Point(0,46),Point(0,286),white,0xff91969d);
        Color colours[]{white,0xffe9ecf0,0xffd9dce1,0xff91969d};
        const REAL stops[]{0,.32f,.62f,1};
        coat.SetInterpolationColors(colours,stops,4);
        Pen lip(0xffd5d8df,1.6f), seam(0x480d1220,1.2f);
        c.g.FillPath(&coat,&shell);
        c.g.DrawPath(&lip,&shell);
        c.g.DrawBezier(&seam,68,97,53,149,94,204,130,224);
        c.g.DrawBezier(&seam,360,97,375,149,334,204,298,224);
        disc(214,85,20,0xff9fa3a9,white);
        disc(214,85,17,rim,dark);
        c.fill({204,80,7,10},0xff12bd79);
        c.fill({211,80,6,10},white);
        c.fill({217,80,7,10},red);
    }
    void face(int index, float x, float y, const wchar_t* letter, ARGB color) {
        const bool down = pad.buttons & input::Gamepad::masks[index];
        c.circle(x,y,18,dark);
        disc(x,y,16,down ? white : rim,down ? color : dark);
        c.center(letter,{x-17,y-19,34,36},21,down ? dark : color);
    }
    void draw(float x, float y, float scale, const input::Gamepad& mapping) {
        auto state = c.g.Save();
        c.g.TranslateTransform(x,y);
        c.g.ScaleTransform(scale,scale);
        shoulder(false,mapping.swapTriggers);
        shoulder(true,!mapping.swapTriggers);
        body();
        stick(112,122,pad.lx,(pad.buttons & 0x40) || (!mapping.rightStick && mapping.turn(pad.lx)));
        stick(266,184,pad.rx,(pad.buttons & 0x80) || (mapping.rightStick && mapping.turn(pad.rx)));
        disc(161,185,36,dark,rim);
        c.fill({149,153,24,64},dark);
        c.fill({129,173,64,24},dark);
        c.fill({151,155,20,60},0xff35373c);
        c.fill({131,175,60,20},0xff35373c);
        if (pad.buttons & 1) c.fill({151,155,20,20},gold);
        if (pad.buttons & 2) c.fill({151,195,20,20},gold);
        if (pad.buttons & 4) c.fill({131,175,20,20},gold);
        if (pad.buttons & 8) c.fill({171,175,20,20},gold);
        const bool view = pad.buttons & 0x20, menu = pad.buttons & 0x10;
        c.circle(177,122,12,view ? gold : dark);
        c.outline({172,118,7,6},view ? dark : white,1.4f);
        c.outline({175,121,7,6},view ? dark : white,1.4f);
        c.circle(251,122,12,menu ? gold : dark);
        for (float line : {118.f,122.f,126.f}) c.line(246,line,256,line,menu ? dark : white,1.4f);
        face(0,320,155,L"A",0xff86e049);
        face(1,355,120,L"B",0xffff6558);
        face(2,285,120,L"X",0xff67c6ff);
        face(3,320,85,L"Y",0xffffda19);
        c.g.Restore(state);
    }
};
} // namespace f355::app::ui
