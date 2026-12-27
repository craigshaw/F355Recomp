// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "region.h"
#include <array>

namespace f355::cpu::timing {
using namespace region;
enum Unit : std::uint8_t { MT, EX, BR, LS, FE, CO };
struct Opcode {
    Unit unit = CO;
    std::uint8_t cycles = 0;
    bool memory = false, floating = false;
};

inline const auto opcodes = [] {
    static constexpr struct { u16 value, mask; Opcode op; } rules[] = {
#include "issue_table.inc"
    };
    std::array<Opcode, 65536> table{};
    for (auto rule : rules) {
        const unsigned free = u16(~rule.mask);
        unsigned bits = free;
        do {
            table[rule.value | bits] = rule.op;
            if (!bits) break;
            bits = (bits-1) & free;
        } while (true);
    }
    return table;
}();

// Pair different execution units, except the control unit. MT can pair
// with itself. A paired instruction closes the pair without an issue cost.
struct Pairing {
    Unit next;
    std::uint8_t cycles;
};
constexpr Pairing pairing(int previous, Opcode op) {
    if (previous == CO || op.unit == CO || (previous == op.unit && op.unit != MT))
        return {op.unit, op.cycles};
    return {CO, 0};
}

// Decode once from the same opcode metadata as the FP guards. Keep all
// six possible predecessors together, avoiding a second dependent lookup.
struct IssueTable {
    struct Entry {
        Pairing previous[CO + 1];
        bool memory;
    };
    Entry entries[65536];

    IssueTable() {
        for (unsigned code = 0; code < opcodes.size(); ++code) {
            const auto op = opcodes[code];
            entries[code].memory = op.memory;
            for (int previous = MT; previous <= CO; ++previous)
                entries[code].previous[previous] = pairing(previous, op);
        }
    }
};
inline const IssueTable issueTable;

// Flat mapping only. The signed memory counter wraps on boot. Test the
// penalty after incrementing, independently of whether the units paired.
inline Transition issue(Pipeline state, u16 opcode) {
    const auto& entry = issueTable.entries[opcode];
    const auto pair = unsigned(state.unit) <= CO
        ? entry.previous[state.unit] : pairing(state.unit, opcodes[opcode]);
    const int memory = int(u32(state.memoryOps) + u32(entry.memory));
    const int penalty = 2 * (entry.memory & (memory < 4));
    return {penalty + pair.cycles, {pair.next, memory}};
}
} // namespace f355::cpu::timing
