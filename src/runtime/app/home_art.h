// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "canvas.h"
#include <algorithm>
#include <cmath>

namespace f355::app::ui {
constexpr int homeFooter = 600, setupHeight = 410;

// One rendered launcher background, including the title. It must also work
// before the player has installed any files, and during installation repair.
struct LauncherArt {
    struct Release { void operator()(IStream* stream) { stream->Release(); } };
    std::unique_ptr<IStream, Release> stream;
    std::unique_ptr<Bitmap> image;

    LauncherArt() {
        auto module = GetModuleHandleW(nullptr);
        auto info = FindResourceW(module, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10));
        if (info) {
            auto bytes = static_cast<const BYTE*>(LockResource(LoadResource(module, info)));
            if (bytes) stream.reset(SHCreateMemStream(bytes, SizeofResource(module, info)));
        }
        if (stream) image.reset(Bitmap::FromStream(stream.get()));
        if (!image || image->GetLastStatus() != Ok || image->GetWidth() != 2016 || image->GetHeight() != 1080)
            throw std::runtime_error("Cannot load the Motegi launcher background");
    }

    void home(Canvas& c) const {
        c.g.DrawImage(image.get(),RectF(0,0,width,homeFooter));
    }

    void setup(Canvas& c) const {
        // Keep the title and the wheels inside the shorter setup header.
        c.fill({0,0,width,setupHeight},0xff0b0e10);
        c.g.DrawImage(image.get(),RectF(146,-26,974,522),4.f,0.f,2012.f,1080.f,UnitPixel);
    }

    void title(Canvas& c, RectF area) const {
        // Let the dark panel show through the sky at the edge of the title.
        ImageAttributes matte;
        matte.SetColorKey(Color(0,0,0),Color(55,55,55));
        c.g.DrawImage(image.get(),area,86.f,101.f,1014.f,201.f,UnitPixel,&matte);
    }
};
} // namespace f355::app::ui
