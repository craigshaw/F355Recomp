// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/control_registers.h"
#include <stdexcept>
#include <vector>

namespace {
namespace cr = f355::cpu::ccn;
using cr::Word;
static_assert(sizeof(cr::Storage) == 72);

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

// Capture the value visible to each callback, including self-clearing bits.
struct Fixture {
    cr::Storage words{};
    enum Event { asid, tlb, translation, instructions, operands, queue };
    using Log = std::vector<std::pair<Event, Word>>;
    Log events;
    void changeAsid() { events.emplace_back(asid, words[0]); }
    void invalidateTlb() { events.emplace_back(tlb, words[4]); }
    void changeTranslation() { events.emplace_back(translation, words[4]); }
    void invalidateInstructions() { events.emplace_back(instructions, words[7]); }
    void invalidateOperands() { events.emplace_back(operands, words[7]); }
    void bindQueues() { events.emplace_back(queue, words[14] | (words[15] << 8)); }
    void write(Word offset, Word value, unsigned size = 4) {
        cr::write(words, cr::base + offset, value, size, *this);
    }
    Word read(Word offset, unsigned size = 4) const {
        return cr::read(words, cr::base + offset, size);
    }
};

void layout() {
    Fixture f;
    constexpr Word expected[] = {
        0xfffffcff, 0x1ffffdff, 0xffffffff, 0xffffffff, 0xfcfcff01, 0xff, 0xff,
        0x81a7, 0x3fc, 0xfff, 0xfff, 0, 0x040205c1, 0xf, 0x1c, 0x1c, 0, 0
    };
    for (unsigned i = 0; i < 18; ++i) {
        const unsigned width = i == 5 || i == 6 ? 1 : 4;
        f.write(i * 4, 0xffffffff, width);
        for (unsigned page = 0; page < 256; ++page)
            check(f.read(page * 256 + i * 4, width) == expected[i], "register mask or mirror");
    }
    check(!f.words[11] && !f.words[12] && !f.words[16] && !f.words[17], "read-only writes");
    cr::reset(f.words);
    for (auto word : f.words) check(!word, "reset");
    check(f.read(0x30) == 0x040205c1, "CPU version after reset");
}

void widths() {
    Fixture f;
    f.write(0x14, 0x123, 1);
    f.write(0x14, 0x45, 4);
    f.write(0x15, 0x67, 1);
    check(f.read(0x14, 1) == 0x23 && !f.read(0x14) && !f.read(0x15, 1), "BASRA width");
    f.write(0x28, 0xabcd);
    f.write(0x28, 0, 2);
    check(f.read(0x28, 1) == 0xcd && f.read(0x28, 2) == 0xbcd, "INTEVT narrow reads");
    check(f.read(0x128) == 0xbcd && !f.read(0x128, 2), "INTEVT mirror width");
    f.write(0x138, 0x1c, 2);
    f.write(0x3d, 0x10, 1);
    f.write(0x38, 0x10, 8);
    f.write(0x10038, 0x10);
    f.write(0xfffc, 0x10);
    check(f.events.empty() && !f.read(0x38) && !f.read(0x3c), "invalid queue writes");
    f.write(0x38, 0xac, 1);
    f.write(0x3c, 0xf3, 2);
    f.write(0x13c, 0x10);
    check(f.read(0x38) == 12 && f.read(0x3c) == 16 && !f.read(0x38, 1), "QACR widths");
    check(f.events == Fixture::Log{{Fixture::queue, 12}, {Fixture::queue, 0x100c},
                                   {Fixture::queue, 0x100c}}, "queue binding order");
}

void commands() {
    Fixture f;
    f.write(0, 0x111);
    f.write(0, 0xfffffc11);
    f.write(0, 0x22);
    f.write(0x10, 0x105);
    f.write(0x10, 0x105);
    f.write(0x10, 0);
    f.write(0x1c, 0xa0);
    f.write(0x1c, 0x909);
    check(f.read(0x1c) == 0x101 && f.read(0x10) == 0, "self-clearing commands");
    check(f.events == Fixture::Log{
        {Fixture::asid, 0}, {Fixture::asid, 0xfffffc11},
        {Fixture::tlb, 0}, {Fixture::translation, 0x101}, {Fixture::tlb, 0x101},
        {Fixture::translation, 0}, {Fixture::instructions, 0xa0}, {Fixture::operands, 0xa0}
    }, "cache and MMU callback order");
}
} // namespace

int main() {
    layout();
    widths();
    commands();
}
