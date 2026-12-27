// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/onchip.h"
#include <stdexcept>

namespace {
namespace oc = f355::cpu::onChip;
static_assert(sizeof(oc::Storage) == 8192);

void check(bool result) {
    if (!result) throw std::runtime_error("SH-4 on-chip RAM mismatch");
}

void addresses() {
    for (unsigned page = 0; page < 256; ++page) {
        const bool expected = page >= 0x7c && page <= 0x7f;
        check(oc::contains(page << 24) == expected);
        check(oc::contains((page << 24) | 0xffffff) == expected);
    }
    // All 16,384 page aliases, including the independent bank selectors.
    for (unsigned page = 0; page < 16384; ++page) {
        for (unsigned byte : {0u, 1u, 4092u, 4095u}) {
            const auto address = 0x7c000000u + page * 4096 + byte;
            check(oc::offset(address, false) == byte + (page % 4 >= 2 ? 4096 : 0));
            check(oc::offset(address, true) == byte + (page >= 8192 ? 4096 : 0));
        }
    }
}

void bankSwitch() {
    oc::Storage ram{};
    constexpr auto a = 0x7c000040u, b = 0x7c002040u, c = 0x7e000040u;
    oc::write(ram, a, 0x11112222, 4, true, false);
    oc::write(ram, b, 0x33334444, 4, true, false);
    check(oc::read(ram, b, 4, true, true) == 0x11112222);
    check(oc::read(ram, c, 4, true, true) == 0x33334444);
    const auto before = ram;
    oc::write(ram, b, 0x55556666, 4, false, false);
    check(oc::read(ram, b, 4, false, false) == 0);
    check(oc::read(ram, b, 4, true, false) == 0x33334444 && before == ram);
    oc::write(ram, c + 1, 0xff80, 1, true, true);
    oc::write(ram, b + 2, 0xffffabcd, 2, true, false);
    check(oc::read(ram, c, 4, true, true) == 0xabcd8044);
    check(oc::read(ram, b + 1, 1, true, false) == 128);
    check(oc::read(ram, b + 2, 2, true, false) == 0xabcd);
    check(oc::read(ram, c, 4, true, false) == 0x11112222);
}

void boundaries() {
    for (bool oix : {false, true}) {
        oc::Storage ram{};
        oc::write(ram, 0x7ffffffc, 0x89abcdef, 4, true, oix);
        check(oc::read(ram, 0x7fffffff, 1, true, oix) == 0x89);
        check(oc::read(ram, 0x7ffffffe, 2, true, oix) == 0x89ab);
        const auto before = ram;
        for (auto size : {0u, 2u, 3u, 4u, 8u, 0xffffffffu}) {
            oc::write(ram, 0x7fffffff, 0, size, true, oix);
            check(oc::read(ram, 0x7fffffff, size, true, oix) == 0 && before == ram);
        }
        // Two word transfers straddling a page must select the bank again.
        oc::write(ram, 0x7c001ffc, 0x12345678, 4, true, oix);
        oc::write(ram, 0x7c002000, 0xcafebabe, 4, true, oix);
        check(oc::read(ram, 0x7c000ffc, 4, true, false) == 0x12345678);
        check(oc::read(ram, oix ? 0x7c000000 : 0x7c002000, 4, true, false) == 0xcafebabe);
        ram = {};
        check(oc::read(ram, 0x7ffffffc, 4, true, oix) == 0);
    }
}
} // namespace

int main() {
    addresses();
    bankSwitch();
    boundaries();
}
