// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/executor.h"
#include <stdexcept>
#include <vector>

using namespace f355::cpu;

namespace {
void check(bool ok) {
    if (!ok) throw std::runtime_error("Native executor check failed");
}
struct Fault { int pc; };
struct Machine {
    bool active = true, empty = false, fail = false;
    int left = 448, blocks = 0, stopAt = 1, faults = 0;
    std::vector<int> deadlines;
    bool running() const { return active; }
    int remaining() const { return left; }
    unsigned dispatch(unsigned budget) {
        check(budget == 4096);
        if (empty) return 0;
        if (fail) {
            fail = false;
            throw Fault{123};
        }
        if (++blocks == stopAt) active = false;
        left -= 150;
        return 10;
    }
    void advance(int slice) {
        check(slice == 448 && left <= 0);
        deadlines.push_back(left);
        left += slice;
    }
    void exception(const Fault& fault) {
        check(fault.pc == 123);
        left -= 5;
        ++faults;
    }
};
} // namespace

int main() {
    Machine m;
    run<Fault>(m, 448);
    // A pause on the first block still completes the current timeslice.
    check(m.blocks == 3 && m.deadlines == std::vector<int>{-2} && m.left == 446);
    m.active = true;
    m.stopAt = 6;
    run<Fault>(m, 448);
    check(m.blocks == 6 && m.left == 444 && m.deadlines.back() == -4);
    Machine uninterrupted;
    uninterrupted.stopAt = 6;
    run<Fault>(uninterrupted, 448);
    check(uninterrupted.deadlines == m.deadlines && uninterrupted.left == m.left);

    Machine fault;
    fault.fail = true;
    run<Fault>(fault, 448);
    check(fault.faults == 1 && fault.blocks == 3 && fault.left == 441);
    Machine invalid;
    invalid.empty = true;
    bool rejected = false;
    try { run<Fault>(invalid, 448); }
    catch (const std::runtime_error&) { rejected = true; }
    check(rejected && invalid.deadlines.empty() && invalid.faults == 0);

    for (bool rte : {false, true}) {
        int stage = 0;
        delay(rte, [&] { check(stage++ == 0); return 0x1234; },
              [&] { check(stage++ == 1); },
              [&](int op) { check(op == 0x1234 && stage++ == (rte ? 2 : 1)); });
        check(stage == (rte ? 3 : 2));
    }
    bool restored = false;
    try {
        delay(true, []() -> int { throw Fault{42}; },
              [&] { restored = true; }, [](int) { check(false); });
        check(false);
    } catch (const Fault& ex) { check(ex.pc == 42 && !restored); }
}
