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
constexpr ARGB ink = 0xff101115, red = 0xffda1c15, white = 0xffffffff;
constexpr ARGB divider = 0xff363a40, charcoal = 0xff292c31;
constexpr ARGB yellow = 0xffffda05, deck = 0xff16181b, silver = 0xffbec2ca;
constexpr int width = 1120, height = 732;

struct GraphicsSession {
    ULONG_PTR token = 0;
    GraphicsSession() {
        GdiplusStartupInput input;
        if (GdiplusStartup(&token, &input, nullptr) != Ok)
            throw std::runtime_error("Cannot start the launcher graphics");
    }
    ~GraphicsSession() { GdiplusShutdown(token); }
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
    void action(RectF r, bool hot) {
        const auto state = g.Save();
        const float dx = r.Height * .2126f;
        g.TranslateTransform(r.X+dx,r.Y);
        Matrix skew;
        skew.Shear(-.2126f,0);
        g.MultiplyTransform(&skew);
        const ARGB color = hot ? white : yellow;
        const float w = r.Width-dx;
        fill({0,0,w-12,r.Height},color);
        fill({w-8,0,8,r.Height},color);
        g.Restore(state);
    }
    void tricolor(float x, float y) {
        fill({x,y,24,5},0xff008451);
        fill({x+24,y,24,5},white);
        fill({x+48,y,24,5},red);
    }
};
} // namespace f355::app::ui
