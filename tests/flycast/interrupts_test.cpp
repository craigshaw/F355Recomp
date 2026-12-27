// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/interrupts.h"
#include <stdexcept>

namespace {
using namespace f355::cpu;
using Controller = InterruptController;

void check(bool ok) {
    if (!ok) throw std::runtime_error("F355 interrupt test failed");
}

Controller::Sources sources() {
    Controller::Sources table{};
    for (unsigned i = 0; i < table.size(); ++i)
        table[i].event = static_cast<std::uint16_t>(i + 1);
    table[0] = {0x320, 6};
    table[1] = {0x360, 4};
    table[2] = {0x3a0, 2};
    table[10] = {0x400, 4};
    return table;
}

void maskAndAcknowledge() {
    Controller c;
    c.reset(sources());
    check(!c.status(false, 0));
    check(!c.signal(17, true)); // Priority zero is always masked.
    check(c.highest(c.signal(2, true)) == 0x3a0);
    check(!c.status(false, 2)); // Equal to IMASK is insufficient.
    check(c.highest(c.signal(1, true)) == 0x360);
    check(c.highest(c.signal(10, true)) == 0x400); // Same priority, higher ID.
    check(c.highest(c.signal(0, true)) == 0x320);
    check(!c.status(true, 0));
    check(c.highest(c.status(false, 0)) == 0x320);
    check(c.highest(c.enable(0, false)) == 0x400);
    check(c.highest(c.signal(10, false)) == 0x360);
    check(c.highest(c.enable(0, true)) == 0x320);
    check(!c.status(false, 15));
    c.reset(sources());
    check(!c.status(false, 0));
}

void reprioritizeAndRestore() {
    auto table = sources();
    Controller c;
    c.reset(table);
    c.status(false, 4);
    c.signal(0, true);
    c.signal(10, true);
    c.signal(17, true);
    c.enable(17, false);
    table[10].priority = 12;
    table[17].priority = 15;
    c.rebuild(table);
    check(c.highest(c.status(false, 4)) == 0x400);
    Controller loaded = c;
    check(loaded.highest(loaded.enable(17, true)) == table[17].event);
    check(loaded.highest(loaded.signal(17, false)) == 0x400);
    check(loaded.highest(loaded.signal(10, false)) == 0x320);
    check(!loaded.signal(0, false));
}

void deviceRouting() {
    Word normal = 0, external = 0, error = 0, secondary = 0;
    HollyLines lines{normal, external, error, secondary};
    lines.signal(3, true);
    lines.signal(0x101, true);
    lines.signal(0x202, true);
    check(lines.status() == 0xc0000008u);
    check(!lines.active(0, 0, 0) && lines.active(8, 0, 0));
    lines.acknowledge(0xffffffffu);
    check(lines.status() == 0xc0000000u && lines.active(0, 2, 0));
    lines.signal(0x101, false);
    check(lines.status() == 0x80000000u && lines.active(0, 0, 4));
    lines.clearErrors(4);
    check(!lines.status() && !lines.active(8, 2, 4));
    lines.signal(2, true, true);
    lines.acknowledge(4);
    check(secondary == 4 && lines.active(4, 0, 0) && lines.status() == 0);
}

void vectorEntry() {
    struct Context {
        struct {
            Word status = 0x40;
            Word getFull() const { return status | 1; }
        } sr;
        Word pc = 0xac123400, vbr = 0x8c008000, r[16]{}, spc = 0, ssr = 0, sgr = 0;
    };
    for (Word offset : {0x100u, 0x400u, 0x600u}) {
        Context ctx;
        ctx.r[15] = 0x8cfffe00;
        Word saved = offset == 0x600 ? ctx.pc : ctx.pc - 2;
        bool applied = false;
        enterVector(ctx, saved, offset, [&] {
            check(ctx.spc == saved && ctx.ssr == 0x41 && ctx.sgr == ctx.r[15]);
            check(ctx.sr.getFull() == 0x70000041 && ctx.pc == 0xac123400);
            applied = true;
        });
        check(applied && ctx.pc == ctx.vbr + offset);
    }
}
} // namespace

int main() {
    maskAndAcknowledge();
    reprioritizeAndRestore();
    deviceRouting();
    vectorEntry();
}
