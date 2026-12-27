// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shlwapi.h>
#include <string>
#include <memory>
#include <stdexcept>

namespace f355::app::ui {
using namespace Gdiplus;
using Text = std::wstring;
constexpr ARGB ink = 0xff191a1d, muted = 0xff5d5e62, red = 0xffda1c15, white = 0xffffffff;
constexpr ARGB paper = 0xfffaf6ef, rule = 0xffd9d5cf, charcoal = 0xff242529;
constexpr int width = 1120, height = 732, footer = 582;

struct GraphicsSession {
    ULONG_PTR token = 0;
    GraphicsSession() {
        GdiplusStartupInput input;
        if (GdiplusStartup(&token, &input, nullptr) != Ok)
            throw std::runtime_error("Cannot start the launcher graphics");
    }
    ~GraphicsSession() { GdiplusShutdown(token); }
};

struct Poster {
    struct Release { void operator()(IStream* stream) { stream->Release(); } };
    std::unique_ptr<IStream, Release> stream;
    std::unique_ptr<Bitmap> image;

    explicit Poster(int resource = 101) {
        auto module = GetModuleHandleW(nullptr);
        auto info = FindResourceW(module, MAKEINTRESOURCEW(resource), MAKEINTRESOURCEW(10));
        if (info) {
            auto bytes = static_cast<const BYTE*>(LockResource(LoadResource(module, info)));
            if (bytes) stream.reset(SHCreateMemStream(bytes, SizeofResource(module, info)));
        }
        if (stream) image.reset(Bitmap::FromStream(stream.get()));
        if (!image || image->GetLastStatus() != Ok) {
            image.reset();
            if (resource == 101) throw std::runtime_error("Cannot load embedded launcher artwork");
        }
    }
};

// All measurements in the launcher use a single logical canvas.
struct Canvas {
    Graphics g;
    Canvas(Bitmap& buffer, float scale) : g(&buffer) {
        g.ScaleTransform(scale, scale);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
    }
    void fill(const RectF& r, ARGB color) {
        SolidBrush brush(color);
        g.FillRectangle(&brush, r);
    }
    void line(float x, float y, float x2, float y2, ARGB color, float weight = 2) {
        Pen pen(color, weight);
        g.DrawLine(&pen, x, y, x2, y2);
    }
    void outline(RectF r, ARGB color, float weight = 1) {
        Pen pen(color, weight);
        g.DrawRectangle(&pen, r);
    }
    void circle(float x, float y, float radius, ARGB color) {
        SolidBrush brush(color);
        g.FillEllipse(&brush, x-radius, y-radius, 2*radius, 2*radius);
    }
    void label(const Text& text, RectF r, float size, ARGB color = ink, bool bold = false,
               StringAlignment align = StringAlignmentNear, const wchar_t* family = L"Segoe UI") {
        Font font(family, size, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
        SolidBrush brush(color);
        StringFormat fmt(StringFormatFlagsNoWrap);
        fmt.SetAlignment(align);
        fmt.SetLineAlignment(StringAlignmentCenter);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        g.DrawString(text.c_str(), -1, &font, r, &fmt, &brush);
    }
    void center(const Text& text, RectF r, float size, ARGB color = ink, bool bold = true) {
        label(text, r, size, color, bold, StringAlignmentCenter);
    }
    void paragraph(const Text& text, RectF rect, float size, ARGB color) {
        Font font(L"Segoe UI",size,FontStyleRegular,UnitPixel);
        StringFormat format;
        format.SetTrimming(StringTrimmingEllipsisCharacter);
        SolidBrush brush(color);
        g.DrawString(text.c_str(),-1,&font,rect,&format,&brush);
    }
    void tricolor(float x, float y) {
        fill({x,y,24,5},0xff008451);
        fill({x+24,y,24,5},white);
        fill({x+48,y,24,5},red);
    }
    void wordmark() {
        GraphicsPath mark;
        FontFamily family(L"Arial Black");
        mark.AddString(L"F355", -1, &family, FontStyleRegular, 100.f, PointF(0,0), nullptr);
        RectF bounds;
        mark.GetBounds(&bounds);
        Matrix matrix;
        matrix.Translate(74,61);
        matrix.Shear(-0.21f,0);
        matrix.Scale(345/bounds.Width,100/bounds.Height);
        matrix.Translate(-bounds.X,-bounds.Y);
        mark.Transform(&matrix);
        SolidBrush brush(ink);
        g.FillPath(&brush,&mark);
        const Text name = L"CHALLENGE";
        for (size_t i = 0; i < name.size(); ++i)
            label(name.substr(i,1),{48+i*39.3f,163,36,42},28,red,false,StringAlignmentCenter,L"Arial Black");
        tricolor(56,221);
        label(L"P A S S I O N E   R O S S A",{139,208,240,29},15,ink,true);
    }
    void icon(int index, float x, float y, ARGB color) {
        auto state = g.Save();
        g.TranslateTransform(x,y);
        Pen p(color,2.2f);
        p.SetLineJoin(LineJoinRound);
        switch (index) {
        case 0: // monitor
            g.DrawRectangle(&p,0,3,32,21);
            g.DrawLine(&p,16,24,16,29);
            g.DrawLine(&p,7,30,25,30);
            break;
        case 1: { // steering wheel
            g.DrawEllipse(&p,1,1,30,30);
            g.DrawEllipse(&p,12,12,8,8);
            g.DrawLine(&p,1,13,12,15);
            g.DrawLine(&p,20,15,31,13);
            g.DrawLine(&p,16,20,16,31);
            break;
        }
        case 2: {
            Point speaker[]{{2,11},{8,11},{16,4},{16,28},{8,21},{2,21}};
            g.DrawPolygon(&p,speaker,6);
            g.DrawArc(&p,12,9,12,14,-55.f,110.f);
            g.DrawArc(&p,8,3,23,26,-53.f,106.f);
            break;
        }
        case 3:
            g.DrawEllipse(&p,9,2,14,14);
            g.DrawArc(&p,3,20,26,20,180.f,180.f);
            g.DrawLine(&p,3,30,29,30);
            break;
        case 4: {
            Point folder[]{{1,5},{12,5},{16,9},{31,9},{31,28},{1,28}};
            g.DrawPolygon(&p,folder,6);
            g.DrawLine(&p,1,14,31,14);
            break;
        }
        }
        g.Restore(state);
    }
};
} // namespace f355::app::ui
