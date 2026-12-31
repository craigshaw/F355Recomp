// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace f355::presentation {

// USA MK-0100, widescreen driving views. The decoded coordinates still span
// 640 x 480. Scissors use inclusive 32-pixel tiles, even at 2560 x 720.
struct Mirror {
    static constexpr std::uint32_t window = 13 | (18 << 6) | (1 << 12) | (2 << 17);
    static constexpr std::uint32_t reflection = (2u << 28) | window;
    static constexpr std::uint32_t world = (3u << 28) | window;
    static std::uint32_t clip(std::uint32_t value) {
        // Shrink both the reflection and the hole in the world from six
        // tiles to three, centred at x=368. Preserve the mode and rows.
        if (value != reflection && value != world) return value;
        return (value & ~0xfffu) | 10 | (12 << 6);
    }
    static float x(float position) { return 368.f + (position - 512.f) * 0.5f; }
};

struct Radar {
    static constexpr std::uint32_t window = (2u << 28) | 9 | (11 << 6) | (1 << 12) | (2 << 17);
    static std::uint32_t clip(std::uint32_t value) {
        return value == window ? (value & ~0xfffu) | 8 | (8 << 6) : value;
    }
    // The 3D cars and road already use the wide projection. Only the
    // painted 96 units of the padded grid need fitting to a single tile.
    template<class Vertex>
    static void place(Vertex& v) {
        v.x = 272.f + (v.x - 336.f);
        // The windscreen surround can pitch across the whole radar.
        // Scale reciprocal depths near 2 to 8, ahead of the scene (<= 5)
        // but below the grid (50), preserving road and car depth ratios.
        v.z *= 4.f;
    }
    static float grid(float position) { return 272.f + (position - 336.f) / 3.f; }
};

struct CourseMap {
    // The opaque markers and translucent outline have distinct materials
    // with the mirror clip disabled. The marker depth depends on the course.
    // Even a single Long Beach outline spans 3.333275 to 3.333382.
    static constexpr std::uint32_t outline = 0x941804c0, markers = 0x20080440;
    float left = 0, top = 0, right = 0, bottom = 0;
    bool measured = false, valid = true;

    static bool matches(std::uint32_t clip, std::uint32_t material) {
        return clip == Mirror::window && (material == outline || material == markers);
    }

    // Validate the whole set before moving anything. Never leave an
    // individual endpoint in the original coordinate system.
    template<class Vertex>
    void include(std::uint32_t material, const Vertex& v) {
        if (material == markers) {
            valid &= v.z > 3.34f && v.z < 3.4f;
            return;
        }
        valid &= std::abs(v.z - 3.333333f) < 0.001f;
        if (!measured || v.x < left) left = v.x;
        if (!measured || v.x > right) right = v.x;
        if (!measured || v.y < top) top = v.y;
        if (!measured || v.y > bottom) bottom = v.y;
        measured = true;
    }
    template<class Vertices, class Indices>
    void place(Vertices& vertices, const Indices& indices, bool superwide) const {
        if (!measured || !valid) return;
        if (!superwide) {
            // Keep the 16:9 player anchor unless the rotating outline
            // would run into the screen edge, mirror or speed readout.
            auto x = [](float p) { return 562 + (p - 500) * 0.75f; };
            auto y = [](float p) { return 277 + (p - 377) * 0.75f; };
            const float dx = x(right) > 628 ? 628 - x(right) : 0;
            float dy = 0;
            if (y(top) < 110) dy = 110 - y(top);
            else if (y(bottom) > 388) dy = 388 - y(bottom);
            for (auto index : indices) {
                auto& v = vertices[index];
                v.x = x(v.x) + dx;
                v.y = y(v.y) + dy;
            }
            return;
        }
        // Same factor on both axes. Keep the original line colour but
        // raise its opacity over the stands and fencing.
        const float cx = (left + right) * 0.5f, cy = (top + bottom) * 0.5f;
        for (auto index : indices) {
            auto& v = vertices[index];
            v.x = 552.f + (v.x - cx) * 0.84f;
            v.y = 144.f + (v.y - cy) * 0.84f;
            if (v.z < 3.34f) v.col[3] = 192;
        }
    }
};

// Match a complete row before the HUD rules can mistake its left edge
// for a lap time or the Continue countdown for part of the mirror.
template<class Vertex>
unsigned layoutRaceMessage(Vertex* v, std::size_t remaining, float scale) {
    if (remaining < 4 || v->z != 50) return 0;
    const float bottom = v->y;
    auto at = [bottom](float y) { return std::abs(bottom - y) <= 0.001f; };
    unsigned width, strip = 128, height = 32;
    float centre = 320;
    if (at(132) || at(172)) width = 256; // TIME EXTENSION, REVERSE
    else if (at(141)) { width = 32; centre = 570; } // Continue countdown
    else if (at(240)) { width = 352; strip = 256; height = 64; } // CONTINUE?
    else if (at(253)) width = 400;       // ROLLING START
    else if (at(292)) { width = 272; height = 40; } // press Start Button
    else if (at(325)) width = 128;       // STEP ON GAS
    else return 0;

    const unsigned count = 4 * ((width + strip - 1) / strip);
    if (remaining < count) return 0;
    const float left = centre - width * 0.5f;
    for (unsigned j = 0; j < count; ++j) {
        const float x = left + std::min(width, strip * (j / 4 + j % 2));
        if (v[j].z != 50 || std::abs(v[j].x - x) > 0.001f
            || std::abs(v[j].y - (j % 4 < 2 ? bottom : bottom - height)) > 0.001f) return 0;
    }
    for (unsigned j = 0; j < count; ++j) v[j].x = 320 + (v[j].x - 320) * scale;
    return count;
}

// With both dials present, the high-depth HUD consists of four-vertex
// strips. Pick one transform per strip, including rotated needles.
template<class Vertex>
void layoutSuperwideSprites(Vertex* vertices, std::size_t count, bool solo = false) {
    static constexpr float sprite = 3.f / 8.f; // square pixels at 32:9
    for (std::size_t i = 0; i + 4 <= count; ++i) {
        auto* v = vertices + i;
        const auto z = v->z;
        if (z <= 5.001f || v[1].z != z || v[2].z != z || v[3].z != z) continue;
        if (const auto message = layoutRaceMessage(v, count - i, sprite)) {
            i += message - 1;
            continue;
        }
        const float x = (v[0].x + v[3].x) * 0.5f;
        const float y = (v[0].y + v[3].y) * 0.5f;
        auto move = [v](auto horizontal, float dy = 0) {
            for (int j = 0; j < 4; ++j) {
                v[j].x = horizontal(v[j].x);
                v[j].y += dy;
            }
        };
        if (z == 50 && x < 260 && y < 310) {
            // Solo times already fit below LAP. Only Race needs a second
            // column to clear the position and countdown.
            if (solo || y < 160)
                move([](float p) { return 32 + (p - 16) * sprite; });
            else
                move([](float p) { return 136 + (p - 16) * sprite; }, -132);
        } else if (z == 50 && y < 100 && x >= 270 && x <= 402)
            move(Radar::grid);
        else if (z == 50 && x > 412 && x < 612 && y > 28 && y < 158)
            move(Mirror::x);
        else if (z == 50 && x < 180 && y > 380) // assists
            move([](float p) { return 211 + (p - 48) * sprite; }, 10);
        else if (z == 50 && x > 445 && y >= 380) // speed and unit
            move([](float p) { return 388 + (p - 452) * sprite; }, 10);
        else if ((z == 50 || std::abs(z - 10) < 0.001f) && x > 309 && x < 331 && y > 330)
            move([](float p) { return 320 + (p - 320) * sprite; }, 14); // gear
        else if ((z == 100 && y < 250) || z > 100)
            // The pause panel, text and cursor sit above the start banner.
            // Centre them as one square-pixel overlay.
            move([](float p) { return 320 + (p - 320) * sprite; });
        else // dials and needles already have 16:9 proportions
            move([](float p) { return 320 + (p - 320) * 0.5f; }, y >= 300 ? 14 : 0);
        i += 3;
    }
}
} // namespace f355::presentation
