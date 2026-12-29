// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "dd1_stationary.h"
#include <windows.h>
#include <cstdio>

namespace f355::wheel::bench {

struct Panel {
    static constexpr int width = 904, height = 644;
    static constexpr COLORREF bg = RGB(15,20,27), card = RGB(25,33,44),
        key = RGB(41,54,68), ink = RGB(242,247,253), muted = RGB(168,185,202),
        gold = RGB(255,212,79), aqua = RGB(79,222,200), red = RGB(255,142,126);
    struct Control { RECT rect; Edit action; const char* label; };
    static constexpr RECT toggle{323,14,506,52};
    static constexpr Control controls[] = {
        {{30,180,156,224},Edit::left,"<   Left"}, {{160,180,286,224},Edit::right,"Right   >"},
        {{323,180,373,224},Edit::weaker,"-"}, {{529,180,579,224},Edit::stronger,"+"},
        {{616,180,666,224},Edit::shorter,"-"}, {{824,180,874,224},Edit::longer,"+"}
    };
    static const Control* hit(POINT point) {
        for (const auto& c : controls) if (PtInRect(&c.rect,point)) return &c;
        return nullptr;
    }

    HFONT body{}, caption{}, heading{}, value{};
    HDC dc{};
    Stationary recent, previous;
    LiveRun lastRun;
    unsigned number = 0, liveNumber = 0;
    char sensors[100] = "Checking the DD1 in PC mode";
    void fonts() {
        auto make = [](int px, int weight) {
            return CreateFontW(-px,0,0,0,weight,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
        };
        body = make(17,FW_NORMAL);
        caption = make(14,FW_SEMIBOLD);
        heading = make(25,FW_SEMIBOLD);
        value = make(21,FW_SEMIBOLD);
    }
    void release() {
        for (auto font : {body,caption,heading,value}) DeleteObject(font);
    }
    void fill(RECT rect, COLORREF color) {
        SetDCBrushColor(dc,color);
        FillRect(dc,&rect,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    void text(int x, int y, int w, const char* s, HFONT font, COLORREF color, UINT align=DT_LEFT) {
        SelectObject(dc,font);
        SetTextColor(dc,color);
        RECT r{x,y,x+w,y+34};
        DrawTextA(dc,s,-1,&r,align | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }

    // Before the first pulse show a rolling view relative to centre.
    // Align recorded runs to each shot's own pre-trigger X baseline.
    void graph(const Stationary& live) {
        const bool active = live.trace.triggered;
        const auto& main = active || !number ? live : recent;
        const auto& overlay = active ? recent : previous;
        const auto& trace = main.trace;
        const bool recorded = trace.triggered, compare = recorded && overlay.trace.triggered;
        const auto end = live.last;
        auto visit = [&](const force::PulseTrace& series, auto draw) {
            const int origin = recorded ? Response(series).origin : 32768;
            for (unsigned i=0;i<series.count;++i) {
                const auto& r = series.samples[(series.next+series.samples.size()-series.count+i)%series.samples.size()];
                const int t = int(std::int64_t(r.ms)-std::int64_t(recorded ? series.start : end));
                if (t < (recorded ? -100 : -350) || t > (recorded ? 250 : 0)) continue;
                draw(t,r.x-origin);
            }
        };
        int bound = 64;
        auto scale = [&](int, int dx) { while (std::abs(dx)>bound) bound*=2; };
        visit(trace,scale);
        if (compare) visit(overlay.trace,scale);
        auto x = [&](int t) { return 100+(t+(recorded ? 100 : 350))*746/350; };
        auto y = [&](int dx) { return 399-dx*72/bound; };
        fill({30,270,874,507},card);
        text(48,282,365,recorded ? "STEERING RESPONSE    /    X COUNTS" : "LIVE STEERING    /    X COUNTS",caption,ink);
        if (recorded) {
            fill({365,289,380,300},RGB(113,91,39));
            text(388,283,72,"Request",caption,muted);
            char tag[80];
            if (compare) {
                fill({467,293,488,296},RGB(143,157,184));
                sprintf_s(tag,"Prior   %s  %.1f%%  %u ms",overlay.settings.left?"L":"R",
                          std::abs(overlay.settings.command())/100.,overlay.settings.duration);
                text(497,283,185,tag,caption,muted);
            }
            fill({711,293,735,296},aqua);
            sprintf_s(tag,"#%u   %s",number+unsigned(active),main.settings.left?"Left":"Right");
            text(743,283,114,tag,caption,ink);
            fill({x(0),320,x(int(main.settings.duration)),479},RGB(68,60,37));
        } else text(500,282,346,"Right is positive   /   Left is negative",caption,muted,DT_RIGHT);
        for (int i=-1;i<=1;++i) {
            const int at = y(i*bound);
            fill({100,at,847,at+1},i==0 ? RGB(105,124,142) : RGB(49,63,79));
            char label[20];
            sprintf_s(label,i>0 ? "+%d" : "%d",i*bound);
            text(37,at-10,51,label,caption,muted,DT_RIGHT);
        }
        for (int i=0;i<=7;++i) {
            const int t = i*50-(recorded?100:350);
            char label[24];
            sprintf_s(label,i==7?"%d ms":"%d",t);
            const int p = x(t);
            fill({p,320,p+1,479},recorded && t==0 ? gold : RGB(48,61,77));
            text(p-30,480,60,label,caption,muted,DT_CENTER);
        }
        auto line = [&](const force::PulseTrace& series,COLORREF color,int thickness) {
            auto pen=CreatePen(PS_SOLID,thickness,color);
            auto old=SelectObject(dc,pen);
            int prev=-1000;
            visit(series,[&](int t,int dx) {
                if (t-prev>10) MoveToEx(dc,x(t),y(dx),nullptr);
                else LineTo(dc,x(t),y(dx));
                prev=t;
            });
            SelectObject(dc,old);
            DeleteObject(pen);
        };
        if (compare) line(overlay.trace,RGB(143,157,184),2);
        line(trace,aqua,3);
        if (!recorded) {
            text(32,526,833,"The graph will keep the last two pulses for comparison.",body,muted);
            text(32,553,833,"Each test sends one pulse. Press Ctrl + F7 again to disarm without firing.",body,ink);
            return;
        }
        const Response r(trace);
        char row[144];
        sprintf_s(row,"#%u   %s    %.1f%%   /   %u ms",number+unsigned(active),
            main.settings.left?"Left":"Right",std::abs(main.settings.command())/100.,main.settings.duration);
        text(32,521,320,row,value,ink);
        if (r.first) sprintf_s(row,"First move   %s at %d ms",r.first<0?"left":"right",r.firstMs);
        else strcpy_s(row,"No clear initial movement");
        text(359,524,274,row,body,aqua);
        sprintf_s(row,"Range   %+d to %+d",r.low,r.high);
        text(630,524,242,row,body,ink,DT_RIGHT);
        if (main.ended) sprintf_s(row,"Driver reported end at %llu ms     /     Largest sample gap %d ms",main.elapsed,r.maxGap);
        else sprintf_s(row,"%s",main.result);
        text(32,553,655,row,body,muted);
        text(690,553,182,active ? (live.phase==Phase::done ? "Stopped" : "Capturing") : "Saved to log",body,muted,DT_RIGHT);
    }

    void liveGraph(const Stationary& test) {
        const bool active = test.run.count != 0;
        const auto& data = active ? test.run : lastRun;
        fill({30,270,874,507},card);
        text(48,282,180,"WHEEL POSITION",caption,aqua);
        text(233,282,205,"FORCE COMMAND",caption,gold);
        text(460,282,388,"Right is positive   /   Left is negative",caption,muted,DT_RIGHT);
        for (int i=-1;i<=1;++i) {
            int y = 399-i*72;
            fill({100,y,803,y+1},i==0 ? RGB(105,124,142) : key);
            text(35,y-10,55,i>0 ? "+40%" : i<0 ? "-40%" : "0",caption,aqua,DT_RIGHT);
            text(815,y-10,53,i>0 ? "+2%" : i<0 ? "-2%" : "0",caption,gold);
        }
        for (unsigned i=0;i<=LiveRun::seconds;++i) {
            const int p = 100+i*702/LiveRun::seconds;
            fill({p,320,p+1,478},key);
            char label[12];
            sprintf_s(label,"%u s",i);
            text(p-30,480,60,label,caption,muted,DT_CENTER);
        }
        if (!data.count) {
            text(32,522,835,"Once armed, press F6. Turn slowly a little way to each side and guide the wheel back.",body,ink);
            text(32,552,835,"The graph shows steering and the command sent to the driver. It cannot measure torque.",body,muted);
            return;
        }
        for (bool wheel : {true,false}) {
            auto pen = CreatePen(PS_SOLID,wheel ? 3 : 2,wheel ? aqua : gold);
            auto old = SelectObject(dc,pen);
            for (unsigned i=0;i<data.count;++i) {
                const auto& r = data.rows[i];
                const int p = 100+r.ms*702/LiveRun::durationMs;
                const int y = 399-(wheel ? r.x*72/LiveRun::travel : -r.command*72/LiveRun::ceiling);
                if (i) LineTo(dc,p,y);
                else MoveToEx(dc,p,y,nullptr);
            }
            SelectObject(dc,old);
            DeleteObject(pen);
        }
        char row[144];
        sprintf_s(row,"Run #%u     /     Centring %.2f%%     /     Damping %.2f%%     /     Peak command %.2f%%",
            liveNumber+unsigned(active),data.settings.spring/100.,data.settings.damping/100.,data.peak/100.);
        text(32,521,840,row,value,ink);
        sprintf_s(row,"%u samples     /     %u force writes     /     %u reversals     /     Longest gap %u ms",
            data.count,data.writes,data.reversals,data.maxGap);
        text(32,553,699,row,body,muted);
        text(738,553,134,active ? (test.phase==Phase::done ? "Stopped" : "Capturing") : "Saved to log",
            body,muted,DT_RIGHT);
    }

    void draw(HDC target, const Stationary& live) {
        dc = target;
        int old = SaveDC(dc);
        SetBkMode(dc,TRANSPARENT);
        fill({0,0,width,height},bg);
        text(30,16,76,"F355",heading,gold);
        fill({103,21,105,46},key);
        const bool stream = live.liveMode;
        text(123,17,190,stream ? "DD1   /   Live 3A" : "DD1   /   Pulse",value,ink);
        text(520,22,354,sensors,caption,muted,DT_RIGHT);
        const bool idle = live.phase == Phase::idle, armed = live.phase == Phase::armed;
        const bool locked = live.phase == Phase::done;
        const bool running = live.phase==Phase::live;
        const auto accent = locked ? red : armed || running ? gold : aqua;
        fill(toggle,idle ? key : card);
        text(toggle.left,22,toggle.right-toggle.left,stream ? "Pulse test    [Tab]" : "Live test    [Tab]",
             caption,idle ? ink : muted,DT_CENTER);
        fill({30,66,874,130},card);
        fill({30,66,34,130},accent);
        text(48,80,601,live.result,heading,accent);
        char info[64];
        if (armed) sprintf_s(info,"%llu s remaining",(live.armed+15999-live.last)/1000);
        else if (running) sprintf_s(info,"%.1f s remaining",(LiveRun::durationMs-live.elapsed)/1000.);
        else strcpy_s(info,locked ? "OUTPUT LOCKED" : idle ? "DISARMED" :
            live.phase == Phase::observing ? "MEASURING" : live.phase == Phase::playing ? "PULSE" : "AT ZERO");
        text(640,87,213,info,caption,accent,DT_RIGHT);
        if (stream) {
            text(31,153,254,"LIVE TEST     /     2% LIMIT",caption,muted);
            text(31,185,254,"6 seconds   /   60 Hz",value,ink);
        } else text(31,153,254,"NEXT PULSE     /     LEFT   RIGHT",caption,muted);
        text(324,153,254,stream ? "CENTRING      /      UP   DOWN" : "STRENGTH      /      UP   DOWN",caption,muted);
        text(617,153,254,stream ? "DAMPING      /      [   ]" : "DURATION      /      [   ]",caption,muted);
        for (const auto& c : controls) {
            if (stream && (c.action==Edit::left || c.action==Edit::right)) continue;
            const bool selected = (c.action==Edit::left && live.settings.left) || (c.action==Edit::right && !live.settings.left);
            const bool enabled = live.canEdit(c.action);
            fill(c.rect,selected ? gold : enabled ? key : card);
            text(c.rect.left,c.rect.top+7,c.rect.right-c.rect.left,c.label,value,
                 selected ? bg : enabled ? ink : RGB(115,132,152),DT_CENTER);
        }
        const int command = std::abs(live.settings.command());
        if (stream) sprintf_s(info,"%.2f%%",live.run.settings.spring/100.);
        else sprintf_s(info,"%.1f%%",command/100.);
        text(373,185,156,info,heading,ink,DT_CENTER);
        if (stream) sprintf_s(info,"%.2f%%",live.run.settings.damping/100.);
        else sprintf_s(info,"%u ms",live.settings.duration);
        text(666,185,158,info,heading,ink,DT_CENTER);
        text(31,235,840,locked ? "Close the tester before retrying. Check the log for details."
             : stream ? "Use small, slow turns. Leave pedals and paddles alone. F6 ends a run early. F8 locks output off."
             : idle ? "Click controls or use the keys above. Above 2%, duration is limited to 40 ms."
             : "Settings locked during this test. F8 stops output.",body,muted);
        if (stream) liveGraph(live);
        else graph(live);
        fill({30,596,874,597},key);
        text(31,611,583,stream ? "Keep the physical stop within reach. Stop if the wheel pulls away."
            : "Keep hands clear. Use the physical stop for unexpected motion.",body,muted);
        text(620,611,251,"F8   Stop      /      Esc   Exit",body,red,DT_RIGHT);
        RestoreDC(dc,old);
        dc = nullptr;
    }
};
} // namespace f355::wheel::bench
