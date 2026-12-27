// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "canvas.h"
#include "storage.h"
#include <cmath>

namespace f355::app::ui {
constexpr int homeFooter = 600;

// Read only the two title sprites from the player's installed USA files.
// The first is a 256-square VQ atlas. The script is a 512x64 strip of
// twiddled 64-square tiles. Both use bottom-up ARGB4444.
inline bool gameTitle(Canvas& c, const fs::path& game, RectF target = {50,59,560,111}) {
    std::string sprites;
    try {
        sprites = read(game / "SPRITE.001.adv_sprdata.bin",540800);
        if (digest(sprites) != "67ec08c2d834d48619a223a51f070857da1a4f7be04e9490a35ed8d169f31a56")
            return false;
    } catch (const std::exception&) {
        return false; // Keep Game files available to diagnose a broken install.
    }
    auto spread = [](unsigned n) {
        n = (n | (n << 4)) & 0x0f0f;
        n = (n | (n << 2)) & 0x3333;
        return (n | (n << 1)) & 0x5555;
    };
    constexpr int w = 616, h = 122;
    std::vector<ARGB> pixels(w*h);
    const auto data = reinterpret_cast<const Byte*>(sprites.data());
    auto part = [&](int dx, int dy, int sx, int sy, int count, bool script = false) {
        const int side = script ? 64 : 256;
        const auto src = data + (script ? 0x74080 : 0x59c00);
        for (int row = 0; row < 64; ++row) {
            const unsigned y = spread(side-1-sy-row);
            for (int i = 0; i < count; ++i) {
                const int x = sx+i;
                unsigned index = (x/side)*side*side + 2*spread(x%side) + y;
                if (!script) index = 4*src[2048+index/4] + (index%4);
                const unsigned texel = le16(src + 2*index);
                if (!(texel >> 12)) continue;
                pixels[(dy+row)*w+dx+i] = ((texel & 0xf000) << 12 | (texel & 0xf00) << 8 |
                                          (texel & 0xf0) << 4 | (texel & 15)) * 17u;
            }
        }
    };
    part(0,0,0,0,256);
    part(256,0,0,128,32);
    part(269,6,0,64,256);
    part(525,6,32,128,91);
    part(134,58,0,0,350,true);
    Bitmap title(w,h,4*w,PixelFormat32bppARGB,reinterpret_cast<BYTE*>(pixels.data()));
    c.g.DrawImage(&title,target);
    return true;
}

// Render once, at the window's actual scale. Frame 3960 is 32:9, with the
// red car on the left. Fade the race HUD into the title and Play areas.
inline void homePoster(Canvas& c, Bitmap* capture, Bitmap* fallback, const fs::path& game) {
    c.fill({0,0,width,homeFooter},0xff0b0e10);
    if (capture)
        c.g.DrawImage(capture,RectF(0,0,width,homeFooter),0.f,0.f,2016.f,1080.f,UnitPixel);
    else
        c.g.DrawImage(fallback,RectF(0,-12,width,632));
    auto fade = [](float x) { return std::clamp(x,0.f,1.f); };
    std::vector<ARGB> shade(width*homeFooter);
    for (int y=0; y<homeFooter; ++y) {
        const float v = float(y)/width;
        const float top = fade((v-.148f)/.074f);
        const float bottom = (homeFooter-y)/float(homeFooter);
        const float road = bottom < .09f ? bottom/.09f*.15f : .15f+.85f*fade((bottom-.09f)/.26f);
        for (int x=0; x<width; ++x) {
            const float u = float(x)/width;
            const float sky = top+(1-top)*fade((u-.47f)/.33f);
            const float edge = fade((std::hypot(u/.37f,(v-.07f)/.38f)-.88f)/.22f);
            const float side = .28f*fade(u/.17f)+.72f*fade((u-.17f)/.29f);
            shade[y*width+x] = (ARGB(255.5f-255*sky*edge*side*road) << 24) | 0x0b0e10;
        }
    }
    Bitmap overlay(width,homeFooter,width*4,PixelFormat32bppARGB,reinterpret_cast<BYTE*>(shade.data()));
    c.g.DrawImage(&overlay,RectF(0,0,width,homeFooter));
    if (!gameTitle(c,game)) {
        c.label(L"F355 Challenge",{52,48,575,86},52,white,false,StringAlignmentNear,L"Arial Black");
        c.label(L"P A S S I O N E   R O S S A",{55,130,550,39},21,white,true);
    }
}
} // namespace f355::app::ui
