// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace f355::presentation {
// The live request is consumed before it reaches port A. Keep its timing
// separately so playback can make the same transition without polling input.
inline bool interactiveOpening = false;
inline bool playIntro = false;
inline std::uint32_t testPress = 0;
inline std::uint32_t skipFrame = 0;

enum class Opening { loading, loaded, logos, movie, title };

// USA MK-0100. The scene number changes before its assets finish loading.
// Wait for the corresponding task's phase and countdown before pressing Start.
inline Opening openingScene(const std::uint8_t* ram, std::size_t size) {
    if (size < 0x2bc220) return Opening::loading;
    auto word = [ram](std::size_t offset) {
        std::uint32_t value;
        std::memcpy(&value, ram + offset, sizeof(value));
        return value;
    };
    const auto scene = word(0x2bc1f0), previous = word(0x2bc21c), timer = word(0x2bc210);
    const auto phase = ram[0x2bc20d];
    if (word(0x2bc1f4) != scene) return Opening::loading;
    // The success message follows the actual card read. Never dismiss a
    // card question or error, or interfere with the next scene's setup.
    if (scene == 1 && phase == 1 && timer > 0 && timer <= 120)
        return Opening::loaded;
    if (scene == 2 && previous == 1 && phase <= 4 && word(0x2bc218) == 0 &&
        word(0x2ba30) == 0x0c2bc20d && word(0x2ba48) == 0x0c02c240 &&
        word(0x2c270) == 0x0c2bc1f4) return Opening::logos;
    // The movie timer starts at 2270 and the title starts at 602.
    if (scene == 4 && previous == 2 && phase == 1 && timer > 0 && timer <= 2268)
        return Opening::movie;
    if (scene == 9 && previous == 4 && phase == 0 && timer > 0 && timer <= 589)
        return Opening::title;
    return Opening::loading;
}

// At entry we can select the logo task's own exit handler. During a
// splash the task is already inside a drawing loop. Request the same
// next scene as that handler (0x0c02c25e) and let the owner end the task.
inline void exitLogos(std::uint8_t* ram) {
    if (ram[0x2bc20d] == 0 && ram[0x2bc210] == 0) {
        ram[0x2bc20d] = 5;
    } else {
        constexpr std::uint32_t movie = 4;
        std::memcpy(ram + 0x2bc1f4, &movie, sizeof(movie));
    }
}
} // namespace f355::presentation
