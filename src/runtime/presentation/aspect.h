// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "hud.h"
#include "view.h"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace f355::presentation {

inline bool nearValue(float a, float b, float tolerance = 0.001f) {
    return std::abs(a - b) < tolerance;
}

// The finish camera and credits outlive the player and the dial sprites.
// These three callbacks remain scheduled together across the race and
// track flybys, then disappear on the menu. Read only on the guest thread.
inline bool trackScene(const std::uint8_t* ram, std::size_t size, bool* player = nullptr,
                       bool includeSuspended = true) {
    if (player) *player = false;
    if (size < 0x2bbde4 + 256 * 4) return false;
    auto word = [ram](std::size_t offset) {
        std::uint32_t value;
        std::memcpy(&value, ram + offset, sizeof(value));
        return value;
    };
    const auto count = word(0x2b9bd0);
    if (count >= 256) return false;
    constexpr std::uint32_t playerCar = 0x0c2a40e0;
    constexpr std::uint32_t rollingStart = 0x0c03d1c0, playerUpdate = 0x0c03d420;
    constexpr std::uint32_t continueRestart = 0x0c041460, continueCountdown = 0x0c041680;
    constexpr std::size_t playerRecord = 0x2a9188;
    unsigned seen = 0;
    bool driving = false;
    for (unsigned i = 1; i < count; ++i) {
        auto task = word(0x2bbde4 + i * 4);
        if (!task) continue;
        if (task < 0x0c000000 || task - 0x0c000000 > size - 0x30) return false;
        const auto offset = task - 0x0c000000;
        switch (word(offset + 0x2c)) {
            case 0x0c055ec0: seen |= 1; break;
            case 0x0c05ab60: seen |= 2; break;
            case 0x0c049d60: seen |= 4; break;
            // Single Play uses the rolling start callback for both the
            // exterior camera and the countdown inside the cockpit.
            case rollingStart:
            case playerUpdate:
                if (player && word(offset + 0x10) == playerCar) driving = true;
                break;
            case continueRestart:
            case continueCountdown:
                // Accepting Continue keeps the player camera through the
                // restart, before look controls and wheel feedback resume.
                if (includeSuspended && player && word(offset + 0x10) == playerCar) driving = true;
                break;
            case 0x0c020ee0:
                // Pause suspends several tasks with the same idle callback.
                // Only accept the live player record for this task. The saved
                // callback alone survives resume and even retirement.
                if (includeSuspended && player && word(offset + 0x10) == playerCar
                    && word(playerRecord) == 1 && word(playerRecord + 4) == word(offset + 0x14)
                    && word(playerRecord + 0x0c) == playerCar
                    && (word(playerRecord + 0x18) == rollingStart || word(playerRecord + 0x18) == playerUpdate))
                    driving = true;
                break;
        }
    }
    if (player) *player = driving && seen == 7;
    return seen == 7;
}

// USA MK-0100. The three projection paths and the visibility calculation
// at 0x0c04a740 must agree. At 16:9 the latter rejects scenery still in
// view at 32:9. Only restore a set we previously changed ourselves.
class DrivingCamera {
    static constexpr std::size_t ratios[] = {0x46f9c, 0x47084, 0x47140, 0x4a814};
    static constexpr std::uint32_t wide = 0x3fe38e39, superwide = 0x40638e39; // 16/9, 32/9
    bool active = false;
public:
    bool isActive() const { return active; }

    // A validated 32:9 snapshot can come from either a menu or a race.
    // Reconstruct ownership only on restore, before resuming scanout.
    void restored(const std::uint8_t* ram, std::size_t size) {
        active = false;
        for (auto offset : ratios)
            if (size < offset + sizeof(superwide)
                || std::memcmp(ram + offset, &superwide, sizeof(superwide))) return;
        active = true;
    }

    bool update(std::uint8_t* ram, std::size_t size, bool enable) {
        if (size < 0x4a818) return false;
        auto word = [ram](std::size_t offset) {
            std::uint32_t value;
            std::memcpy(&value, ram + offset, sizeof(value));
            return value;
        };
        if (word(0x46f32) != 0xfc08c71a || word(0x47004) != 0xfc08c71f ||
            word(0x470d0) != 0xfc08c71b || word(0x4a784) != 0xfd09c723) return false;
        for (auto offset : ratios)
            if (word(offset) != (active ? superwide : wide)) return false;
        if (enable != active) {
            const auto next = enable ? superwide : wide;
            for (auto offset : ratios) std::memcpy(ram + offset, &next, sizeof(next));
            active = enable;
        }
        return active;
    }

    bool release(std::uint8_t* ram, std::size_t size) {
        if (active) update(ram, size, false);
        return !active;
    }
};
inline DrivingCamera drivingCamera;

// USA MK-0100. Wait for all four camera code paths to reference the same
// screen option before touching RAM. Keep the menus' 3D previews at 4:3.
inline constexpr std::uint32_t screenOption = 0x2a8aae;
inline bool validScreenOption(const std::uint8_t* ram, std::size_t size) {
    constexpr std::size_t literals[] = {0x46f90, 0x47078, 0x47134, 0x4a804};
    if (size <= screenOption || ram[screenOption] > 1) return false;
    for (auto offset : literals) {
        std::uint32_t address;
        std::memcpy(&address, ram + offset, sizeof(address));
        if (address != 0x0c000000 + screenOption) return false; // little-endian host
    }
    return true;
}

inline std::uint32_t sceneNumber(const std::uint8_t* ram, std::size_t size) {
    std::uint32_t scene = 0;
    if (size >= 0x2bc1f4) std::memcpy(&scene, ram + 0x2bc1f0, sizeof(scene));
    return scene;
}

inline bool openingDemo(std::uint32_t scene) {
    // The opening demos share the track tasks but their closing title
    // masks only the original 4:3 frame. Keep the whole sequence together.
    return scene >= 4 && scene <= 8;
}

inline bool canLookAround(const std::uint8_t* ram, std::size_t size) {
    bool player = false;
    return !openingDemo(sceneNumber(ram, size)) && trackScene(ram, size, &player, false) && player;
}

inline View selectView(std::uint8_t* ram, std::size_t size, DrivingCamera* camera = nullptr) {
    if (!validScreenOption(ram, size)) return View::original;
    const auto scene = sceneNumber(ram, size);
    bool driving = false;
    const bool onTrack = !openingDemo(scene) && trackScene(ram, size, camera ? &driving : nullptr);
    // GOAL (14), track credits (16) and GAME OVER (17) outlive the
    // player callback. Arcade rebuilds the track tasks during the fade
    // into credits. Keep an existing 32:9 camera through that gap.
    const bool finish = scene == 14 || scene == 16 || scene == 17;
    const bool creditFade = scene == 16 && camera && camera->isActive();
    ram[screenOption] = onTrack || creditFade ? 1 : 0;
    const bool enabled = camera && camera->update(ram, size, driving || (onTrack && finish) || creditFade);
    float aspect;
    std::memcpy(&aspect, ram + 0x1a3be0, sizeof(aspect));
    if (enabled && nearValue(aspect, 2 * 1.6235412f)) return View::superwide;
    return ram[screenOption] && nearValue(aspect, 1.6235412f) ? View::wide : View::original;
}

// Stop overriding the game's own screen option after returning to 4:3.
// Undo all four 32:9 projection and visibility edits before leaving it.
inline bool switchView(std::uint8_t* ram, std::size_t size, View next, DrivingCamera& camera) {
    if (next != View::superwide && !camera.release(ram, size)) return false;
    if (next == View::original && validScreenOption(ram, size)) ram[screenOption] = 0;
    return true;
}

inline bool selectTrackAspect(std::uint8_t* ram, std::size_t size) {
    return selectView(ram, size) == View::wide;
}

// Match complete sprite strips in the observed 640 x 480 race HUD. Menus
// also use depth 50, and the world can cross the radar and map depths.
template<class Vertex>
bool hudStrip(const Vertex* v, float left, float top, float right, float bottom) {
    for (int i = 0; i < 4; ++i) {
        if (v[i].z != 50.f || !nearValue(v[i].x, i % 2 ? right : left)
            || !nearValue(v[i].y, i < 2 ? bottom : top)) return false;
    }
    return true;
}

// Training and Driving omit the Race position block. Require LAP and
// TOTAL at the same offset before moving any rows, in either draw order.
struct LapPanel {
    float top;
    bool lap = false, total = false;
    bool visible() const { return lap && total; }

    template<class Vertex>
    void observe(const Vertex* v) {
        lap |= hudStrip(v, 16, top, 64, top + 16);
        total |= hudStrip(v, 16, top + 40, 72, top + 64);
    }

    // The widest row ends at x=198, just before the placing graphic.
    template<class Vertex>
    bool contains(const Vertex* v) const {
        const float left = v[0].x, bottom = v[0].y, right = v[3].x, y = v[3].y;
        return left > 15 && right < 199 && left < right
            && (nearValue(y, top) || (y > top + 39 && nearValue(bottom - y, 24)))
            && hudStrip(v, left, y, right, bottom);
    }
};

// Apply once to the main scene, after vertex decoding.
template<class Vertex>
bool layoutRace(Vertex* vertices, std::size_t count, bool onTrack, bool superwide = false) {
    if (!onTrack || count == 0) return false;
    bool left = false, right = false;
    LapPanel race{124}, solo{32};
    for (std::size_t i = 0; i + 4 <= count; ++i) {
        if (vertices[i].z != 50.f) continue;
        left |= hudStrip(vertices + i, 200, 334, 304, 438);
        right |= hudStrip(vertices + i, 335, 334, 439, 438);
        if (superwide && nearValue(vertices[i].x, 16)) {
            race.observe(vertices + i);
            solo.observe(vertices + i);
        }
        if (left && right && (!superwide || race.visible() || solo.visible())) break;
    }
    if (!left || !right) {
        const auto& panel = solo.visible() ? solo : race;
        // At the observed 0.2 near plane the world ends at reciprocal
        // depth 5. Keep the finish graphic and credits in a 4:3 safe area.
        for (std::size_t i = 0; i < count; ++i) {
            auto& v = vertices[i];
            // GOAL fills the centre at 32:9. Move the LAP and TOTAL block
            // together, leaving the placing and result strips centred.
            if (panel.visible() && v.z == 50 && i + 4 <= count && panel.contains(&v)) {
                for (int j = 0; j < 4; ++j) {
                    auto& x = vertices[i + j].x;
                    x = 64 + (x - 16) * 0.375f;
                }
                i += 3;
                continue;
            }
            if (v.z > 5.001f) v.x = 320 + (v.x - 320) * (superwide ? 0.375f : 0.75f);
        }
        return true;
    }

    if (superwide) {
        layoutSuperwideSprites(vertices, count, solo.visible());
        return true;
    }

    // Most sprite widths still assume square pixels. The rotating map
    // is handled as a unit from the draw lists in both widescreen views.
    auto narrow = [](float x, float anchor) { return anchor + (x - anchor) * 0.75f; };
    for (std::size_t i = 0; i < count; ++i) {
        auto& v = vertices[i];
        if (v.z < 1.99999f) continue;
        if (v.z == 50.f) {
            if (const auto message = layoutRaceMessage(&v, count - i, 0.75f)) {
                i += message - 1;
                continue;
            }
            if ((v.x < 260 && v.y < 310) || (v.x < 180 && v.y > 380))
                v.x = narrow(v.x, 16); // standings, timing, driving aids
            else if (v.y < 100 && v.x >= 270 && v.x <= 402)
                v.x = narrow(v.x, 336); // radar grid
            else if (v.x > 445 && v.y >= 380)
                v.x = narrow(v.x, 452); // speed and unit
            else if (v.x > 309 && v.x < 331 && v.y > 330)
                v.x = narrow(v.x, 320); // selected gear
        } else if (v.z == 100.f && v.y < 250) {
            v.x = narrow(v.x, 320); // start message
        } else if (nearValue(v.z, 10) && v.x > 309 && v.x < 331 && v.y > 330) {
            v.x = narrow(v.x, 320); // gear strip
        } else if (v.x > 260 && v.x < 410 && v.y < 110 &&
                   (v.z == 2.f || nearValue(v.z, 2.0012007f, 1e-6f))) {
            v.x = narrow(v.x, 336); // radar cars
        }
    }
    return true;
}
} // namespace f355::presentation
