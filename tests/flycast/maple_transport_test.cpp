// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/maple/transport.h"
#include <initializer_list>

using namespace f355::maple;

static void check(bool ok) {
    if (!ok) throw std::runtime_error("Native Maple test failed");
}
template<class F> static void reject(F fn) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Invalid Maple DMA accepted");
}

int main() {
    constexpr Word table = ramBase + 0x1000, dest = ramBase + 0x4000;
    std::vector<Byte> ram(ramSize, 0xcc);
    Queue pending;
    Traffic stats;
    auto load = [&](std::initializer_list<Word> input) {
        std::memcpy(ram.data() + 0x1000, input.begin(), input.size() * 4);
    };
    auto word = [&](Word addr) {
        Word result;
        std::memcpy(&result, ram.data() + addr - ramBase, 4);
        return result;
    };
    auto discover = [](Word slot, const Word* data, Word bytes, Word* out) {
        check(slot == pad);
        return identify(data[0], bytes, out);
    };
    // One identification and three vacant sockets. The result buffers
    // stay untouched until completion, including across a snapshot copy.
    load({0, dest, 0x2001, 0x10000, dest+128, 0x00406001,
          0x20000, dest+160, 0x0080a001, 0x80030000, dest+192, 0x00c0e001});
    const auto ticks = submit(ram.data(), table, pending, stats, discover);
    check(ticks == 262897 && pending.size() == 4 && stats.missing == 3 && stats.controllers == 1);
    check(word(dest) == 0xcccccccc && word(dest+192) == 0xcccccccc);
    reject([&] { submit(ram.data(), table, pending, stats, discover); });
    Queue restored = pending;
    complete(ram.data(), pending, false, stats);
    check(word(dest) == 0xcccccccc && pending.empty() && stats.aborted == 1);
    complete(ram.data(), restored, true, stats);
    check(restored.empty() && stats.delivered == 1 && word(dest) == 0x1c230005);
    check(word(dest+4) == 0x01000000 && word(dest+8) == 0xfe060f00 && word(dest+112) == 0x01f401ae);
    check(std::memcmp(&ram[0x4016], "Dreamcast Controller", 20) == 0);
    check(word(dest+116) == 0xcccccccc && word(dest+128) == 0xffffffff && word(dest+192) == 0xffffffff);

    // Condition followed by a card read with padding in the command list.
    auto exchange = [](Word slot, const Word* data, Word bytes, Word* out) -> Word {
        if (slot == pad) {
            check(bytes == 8 && data[0] == 0x01002009);
            out[0] = 0x03230008;
            out[1] = data[1];
            out[2] = out[3] = 0;
            return 16;
        }
        check(slot == 0 && bytes == 12 && data[0] == 0x0200010b);
        out[0] = 0x82010008;
        for (Word i = 1; i < 131; ++i) out[i] = i;
        return 524;
    };
    load({1, dest, 0x01002009, 0x01000000, 0x700,
          0x80000002, dest+256, 0x0200010b, 0x02000000, 0});
    check(submit(ram.data(), table, pending, stats, exchange) == 1201340);
    check(stats.cards == 1 && stats.controllers == 2 && stats.lists == 2);
    complete(ram.data(), pending, true, stats);
    check(word(dest) == 0x03230008 && word(dest+256) == 0x82010008 && word(dest+776) == 130);
    check(duration(11, 19) == 49881 && duration(425, 33) == 411351);

    load({0x80000000, dest, 0x0204});
    auto second = [](Word slot, const Word*, Word, Word* out) -> Word {
        check(slot == 1);
        out[0] = 0x00020007;
        return 4;
    };
    submit(ram.data(), table, pending, stats, second);
    complete(ram.data(), pending, true, stats);
    check(word(dest) == 0x00020007);

    auto invalid = [&] { submit(ram.data(), table, pending, stats, discover); };
    load({0x80000001, dest, 0x2001, 0}); // inconsistent word counts
    reject(invalid);
    load({0x80000000, ramBase + ramSize - 32, 0x2001});
    reject(invalid);
    load({0x80000200}); // light gun
    reject(invalid);
    load({0x80010000, dest, 0x2001}); // wrong recipient bus
    reject(invalid);
    reject([&] { submit(ram.data(), table+4, pending, stats, discover); });
    reject([&] { submit(ram.data(), 0xffffffe0, pending, stats, discover); });
    std::vector<Word> nops(maxDescriptors, 0x700);
    std::memcpy(ram.data() + 0x1000, nops.data(), nops.size() * 4);
    reject(invalid);
    pending = {{dest, {123}}, {ramBase + ramSize, {456}}};
    reject([&] { complete(ram.data(), pending, true, stats); });
    check(word(dest) == 0x00020007);
}
