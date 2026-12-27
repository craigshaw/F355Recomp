// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/system_bus.h"
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace f355::cpu::systemBus;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void routing() {
    for (Word alias : {0u, 0x80000000u, 0xa0000000u}) {
        for (Word size : {1, 2, 4, 8}) {
            check(window(alias + base, size) == Window::system, "SB alias");
            check(window(alias + 0x5f7100, size) == Window::system, "past GD-ROM");
            check(window(alias + 0x5f7000, size) == Window::mapped, "GD-ROM priority");
            check(window(alias + 0x5f8000, size) == (size < 4 ? Window::mapped : Window::graphics),
                  "PVR width");
        }
    }
    for (Word a : {0x005f67fcu, 0x005f6ffcu, 0x005f70fcu, 0x005f7cfcu, 0x005f7ffcu,
                   0x005f9ffcu, 0x005fa000u, 0x025f6800u, 0x205f6800u, 0xc05f6800u, 0xfffffffcu})
        check(window(a, 8) == Window::mapped, "pair must fit the same window");
    check(window(0x805f7cfc, 4) == Window::system, "last SB word");
    check(window(0xa05f9ff8, 8) == Window::graphics, "last PVR pair");
    check(window(base + 2, 2) == Window::mapped && window(base, 3) == Window::mapped, "bad lane");
}

void widths() {
    std::vector<Word> reads;
    auto input = [&](Word address) {
        reads.push_back(address);
        return reads.size() == 1 ? 0x89abcdefu : 0x76543210u;
    };
    check(readWords(base, 8, input) == 0x7654321089abcdefull &&
          reads == std::vector<Word>{base, base + 4}, "ordered read side effects");
    check(readWords(base, 1, input) == 0x10 && readWords(base, 2, input) == 0x3210,
          "truncate read after callback");
    using Calls = std::vector<std::pair<Word, Word>>;
    Calls writes;
    auto output = [&](Word a, Word v) { writes.emplace_back(a, v); };
    for (Word size : {1, 2, 4, 8}) writeWords(base, 0xabcd1234fedc5678ull, size, output);
    check(writes == Calls{{base, 0x78}, {base, 0x5678}, {base, 0xfedc5678},
                          {base, 0xfedc5678}, {base + 4, 0xabcd1234}}, "ordered writes");
}

Word received, calls;
void registers() {
    Storage words{};
    Bank bus(words);
    Word second = 1;
    bus.init();
    bus.reset(true, second);
    auto at = [&](Word a) -> Word& { return words[(a - base) / 4]; };
    check(!second && bus.read(0x5f689c) == 11 && bus.read(0x5f7880) == 18 &&
          bus.read(0x5f6880) == 8 && bus.read(0x5f74b0) == 1, "hard reset");
    bus.write(0x5f6880, 0);
    check(bus.read(0x5f6880) == 8, "read-only FIFO");
    bus.write(0x5f7c80, 0xffffffff);
    check(!bus.read(0x5f7c80) && at(0x5f7c80) == 0xffffffff, "write-only storage");
    bus.write(base, ~0u);
    bus.write(base + 2, 0);
    check(bus.read(0xa05f6800) == 0x13ffffe0 && !bus.read(base + 1), "channel 2 mask and alias");
    bus.write(0x805f6c04, ~0u);
    bus.write(0x5f6c80, ~0u);
    check(at(0x5f6c04) == 0x1fffffe0 && at(0x5f6c80) == 0xffff130f, "Maple masks");
    check(at(0x5f78bc) == 0x7f00 && !bus.read(0x5f78bc), "G2 protection reset");
    at(0x5f78bc) = 0x404f;
    for (Word a = 0x5f7800; a < 0x5f7880; a += 32) {
        bus.write(a, ~0u);
        bus.write(a + 4, ~0u);
        check(bus.read(a) == 0x1fffffe0 && bus.read(a + 4) == 0x1fffffe0, "G2 address masks");
        bus.write(a + 8, ~0u);
        check(bus.read(a + 8) == 0x81ffffe0, "G2 length");
        at(a + 28) = 0x10;
        bus.write(a + 28, ~0u);
        check(bus.read(a + 28) == 0x11, "suspend preserves idle");
        at(a + 28) = 1;
        bus.write(a + 28, 0x10);
        check(!bus.read(a + 28), "suspend cannot set idle");
    }
    bus.write(0x5f7000, 1);
    bus.write(base - 4, ~0u);
    check(!bus.read(0x5f7000) && !at(0x5f7000) && !bus.read(base + sizeof words), "holes");
    bus.bind<0x5f6900>([](Word a) { ++calls; return a; },
                       [](Word, Word value) { ++calls; received = value; });
    at(0x5f6900) = second = 1;
    bus.reset(false, second);
    check(at(0x5f78bc) == 0x404f && bus.read(0x5f7864) == 0x1fffffe0, "G2 soft reset");
    check(!second && !at(0x5f6900) && at(0x5f6c04) == 0x1fffffe0, "soft reset");
    bus.write(0x5f6900, 7);
    bus.reset(true, second);
    check(at(0x5f78bc) == 0x7f00 && !bus.read(0x5f7864), "G2 hard reset");
    check(!at(0x5f6c04) && bus.read(0xa05f6900) == 0xa05f6900 && received == 7 && calls == 2,
          "one callback per operation across reset");
    bus.init();
    check(!bus.read(0x5f6900) && calls == 2, "new machine clears bindings");
}
} // namespace

int main() {
    routing();
    widths();
    registers();
}
