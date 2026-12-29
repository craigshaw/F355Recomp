// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/presentation/offline_menu.h"
#include "../../src/runtime/presentation/opening.h"
#include "../../src/runtime/presentation/wide_menu.h"
#include <stdexcept>
#include <vector>

using namespace f355::presentation;

static void check(bool condition) {
    if (!condition) throw std::runtime_error("Offline menu guard failed");
}

int main() {
    std::vector<std::uint8_t> ram(0x200000, 0xa5);
    auto store = [&](unsigned offset, std::uint32_t value) {
        std::memcpy(ram.data() + offset, &value, sizeof(value));
    };
    constexpr unsigned flag = 0x1f1c8c;
    store(0x3a0c4, 0x0c0a38a0);
    store(0x3a0c8, 0x0c18b0e8);
    store(0xa38b0, 0x0c1f1c8c);
    store(0xa3d8c, 0x0c1f1c8c);
    store(flag, 1);
    const auto original = ram;
    for (unsigned offset : {0x3a0c4, 0x3a0c8, 0xa38b0, 0xa3d8c}) {
        ram[offset] ^= 1;
        check(!offlineMenu(ram.data(), ram.size()));
        ram[offset] ^= 1;
        check(ram == original);
    }
    check(!offlineMenu(ram.data(), flag + 3));
    localMenus = false;
    check(!offlineMenu(ram.data(), ram.size()) && ram == original);
    localMenus = true;
    store(flag, 0x101);
    check(!offlineMenu(ram.data(), ram.size()));
    store(flag, 1);
    check(offlineMenu(ram.data(), ram.size()));
    check(!offlineMenu(ram.data(), ram.size()));
    auto expected = original;
    expected[flag] = 0;
    check(ram == expected);

    store(0xac254, 0x0c2a8ab8);
    store(0xac97c, 0x0c2a8ab8);
    store(0xac138, 0x6012d146);
    store(0xac890, 0x6012d13a);
    store(0x16ecb0, 0x0c0ac880);
    store(0x16e608, 1);
    expected = ram;
    check(!setWideRowLocked(ram.data(), 0x16ecb3, true));
    for (unsigned offset : {0xac254, 0xac97c, 0xac138, 0xac890, 0x16ecb0, 0x16e608}) {
        ram[offset] ^= 1;
        check(!setWideRowLocked(ram.data(), ram.size(), true));
        ram[offset] ^= 1;
        check(ram == expected);
    }
    const auto unlocked = ram;
    check(setWideRowLocked(ram.data(), ram.size(), true));
    check(!setWideRowLocked(ram.data(), ram.size(), true));
    std::uint32_t one = 0x0c16e608;
    for (unsigned offset : {0xac254, 0xac97c})
        std::memcpy(expected.data() + offset, &one, sizeof(one));
    check(ram == expected);
    check(setWideRowLocked(ram.data(), ram.size(), false));
    check(ram == unlocked && !setWideRowLocked(ram.data(), ram.size(), false));

    // Only select the exit on the first logo scene after the card load.
    ram.resize(0x300000, 0xa5);
    store(0x2ba30, 0x0c2bc20d);
    store(0x2ba48, 0x0c02c240);
    store(0x2c270, 0x0c2bc1f4);
    auto opening = [&] { return openingScene(ram.data(), ram.size()); };
    store(0x2bc1f0, 1);
    store(0x2bc1f4, 1);
    ram[0x2bc20d] = 0;
    store(0x2bc210, 120);
    check(opening() == Opening::loading);
    ram[0x2bc20d] = 1;
    check(opening() == Opening::loaded);
    ram[0x2bc20d] = 3;
    check(opening() == Opening::loading);
    store(0x2bc1f0, 2);
    store(0x2bc1f4, 2);
    store(0x2bc21c, 1);
    store(0x2bc218, 0);
    ram[0x2bc20d] = 0;
    store(0x2bc210, 0);
    expected = ram;
    check(openingScene(ram.data(), 0x2bc21f) == Opening::loading);
    for (unsigned offset : {0x2ba30, 0x2ba48, 0x2c270, 0x2bc1f0, 0x2bc1f4, 0x2bc21c, 0x2bc218}) {
        ram[offset] ^= 1;
        check(opening() == Opening::loading);
        ram[offset] ^= 1;
        check(ram == expected);
    }
    check(opening() == Opening::logos && ram == expected);
    exitLogos(ram.data());
    expected[0x2bc20d] = 5;
    check(ram == expected && opening() == Opening::loading);

    for (unsigned char phase = 0; phase <= 4; ++phase) {
        store(0x2bc1f4, 2);
        ram[0x2bc20d] = phase;
        store(0x2bc210, 85);
        expected = ram;
        check(opening() == Opening::logos && ram == expected);
        exitLogos(ram.data());
        expected[0x2bc1f4] = 4;
        check(ram == expected && opening() == Opening::loading);
    }
    store(0x2bc210, 0);
    for (auto scene : {4, 9}) {
        store(0x2bc1f0, scene);
        store(0x2bc1f4, scene);
        store(0x2bc21c, scene == 4 ? 2 : 4);
        ram[0x2bc20d] = scene == 4 ? 1 : 0;
        check(opening() == Opening::loading);
        store(0x2bc210, scene == 4 ? 2270 : 602);
        check(opening() == Opening::loading);
        store(0x2bc210, scene == 4 ? 2268 : 589);
        check(opening() == (scene == 4 ? Opening::movie : Opening::title));
        store(0x2bc1f4, scene + 1);
        check(opening() == Opening::loading);
        store(0x2bc210, 0);
    }
}
