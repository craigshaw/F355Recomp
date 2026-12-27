// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/saves/card.h"
#include <algorithm>

using namespace f355::saves;

static void check(bool ok) {
    if (!ok) throw std::runtime_error("F355 card test failed");
}

int main() {
    Card card;
    Word in[256]{}, out[256]{};
    auto send = [&](Word cmd, Word count, Word slot = 0) {
        in[0] = (count << 24) | 0x200000 | (0x100 << slot) | cmd;
        return card.transfer(in, 4 * (count + 1), out, slot);
    };
    auto reject = [&](Word cmd, Word count) {
        try { send(cmd, count); }
        catch (const std::runtime_error&) { return; }
        check(false);
    };
    check(send(1, 0, 1) == 116 && out[0] == 0x1c022005 && out[1] == 0x0e000000);
    check(!std::memcmp(out + 5, "\xff\0Visual Memory", 15));
    in[1] = Card::storage;
    card.data[255 * 512 + 64] = 42;
    check(send(10, 2) == 32 && out[2] == 42);
    reject(11, 1);
    reject(12, 33);
    reject(99, 0);
    in[2] = 0x00010000;
    reject(11, 2);
    in[2] = 0xff000100;
    reject(12, 34);
    for (Word phase = 0; phase < 4; ++phase) {
        in[2] = 0xff000000 | phase << 8;
        std::fill_n(in + 3, 32, 0x76543210 + phase);
        check(send(12, 34) == 4 && out[0] == 0x00012007);
        if (phase < 3) {
            check(!card.idle());
            reject(12, 34); // repeated phase
            in[2] = (phase + 1) << 8;
            reject(12, 34); // switched block
            reject(13, 2);
        }
    }
    in[2] = 0xff000400;
    check(send(13, 2) == 4 && card.idle() && card.blocks == 1 && card.writes == 4);
    in[2] = 0xff000000;
    check(send(11, 2) == 524 && out[0] == 0x82012008 && out[2] == in[2]);
    for (Word i = 0; i < 128; ++i) check(out[3+i] == 0x76543210 + i / 32);
    check(card.reads == 1 && card.data[255 * 512 - 1] == 0);
    in[1] = Card::screen;
    in[2] = 0;
    reject(12, 49);
    check(send(12, 50) == 4 && card.lcd[0] == 0x13 && card.writes == 4);
    in[1] = Card::clock;
    check(send(14, 2) == 4);
    check(send(4, 0) == 4);
}
