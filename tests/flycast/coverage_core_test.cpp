// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/flycast/debug/f355_coverage_core.h"
#include <cstdlib>
#include <iostream>

static void check(bool value, const char *message) {
    if (!value) { std::cerr << message << '\n'; std::exit(1); }
}
int main() {
    using f355coverage::Tracker;
    Tracker t(4, 16, 8, 8);
    t.enter(1, 0xac010000); t.enter(2, 0xac010018);
    t.enter(1, 0xac010000); t.enter(2, 0xac010018);
    check(t.blocks[1].hits == 2 && t.occupied.size() == 2, "Repeated edges must deduplicate");
    check(t.flows[t.occupied[0]].hits == 2, "Repeated edge count");
    t.enter(1, 0x8c010000); // same compiled version, different virtual alias
    check(t.occupied.size() == 3, "Alias must remain distinct");
    t.enter(3, 0xac010000); // new code version at same address
    check(t.firstBlocks.size() == 3, "Recompilations must remain distinct");
    t.event(true); t.enter(4, 0x8c010600);
    check(t.flows[t.occupied.back()].kind == 1, "Interrupt must label transition");
    t.event(false); t.enter(1, 0xac010000);
    check(t.flows[t.occupied.back()].kind == 2, "Exception must label transition");
    const auto before = t.occupied.size();
    t.enter(0, 0); t.enter(2, 0xac010018);
    check(t.occupied.size() == before && t.untrackedEntries == 1, "No fabricated edge across dropped block");
    check(t.prefix.size() == 8, "Prefix must be bounded");

    Tracker capped(2, 4, 1);
    capped.enter(1, 10); capped.enter(2, 20); capped.enter(1, 10); capped.enter(2, 20);
    check(capped.occupied.size() == 1 && capped.edgeDrops == 1, "New edges must report cap");
    check(capped.flows[capped.occupied[0]].hits == 2, "Existing edges still count after cap");
    std::cout << "Coverage tracker: all checks passed\n";
}
