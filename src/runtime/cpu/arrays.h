// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>

namespace f355::cpu::arrays {
using Word = std::uint32_t;
using Wide = std::uint64_t;
constexpr bool contains(Word address) { return (address & 0xf8000000u) == 0xf0000000u; }

// Keep the 40-byte line format used by existing snapshots. The instruction
// cache has three padding bytes after valid and never uses the dirty byte.
struct Line {
    std::uint8_t valid, dirty;
    std::uint16_t reserved;
    Word tag;
    std::array<Word, 8> data;
};
static_assert(sizeof(Line) == 40);

template<bool Operand>
struct Cache {
    std::array<Line, Operand ? 512 : 256> lines{};

    void invalidate() {
        for (auto& line : lines) {
            line.valid = 0;
            if constexpr (Operand) line.dirty = 0;
        }
    }

    Word read(Word address) const {
        const auto& line = lines[(address >> 5) & (lines.size() - 1)];
        if (address & 0x01000000) return line.data[(address >> 2) & 7];
        return (line.tag << 10) | line.valid | (Operand ? line.dirty << 1 : 0);
    }

    template<class Effects>
    void write(Word address, Word value, Effects& effects) {
        const Word index = (address >> 5) & (lines.size() - 1);
        auto& line = lines[index];
        if (address & 0x01000000) {
            line.data[(address >> 2) & 7] = value;
            return;
        }
        const bool associative = (address & 8) != 0;
        Word physical = value & ~0x3ffu;
        if (associative && !effects.translate(Operand, physical)) return;
        const Word tag = (physical >> 10) & 0x7ffff;
        if (associative && (!line.valid || tag != line.tag)) return;

        if constexpr (Operand) {
            // Indexed replacement evicts the old dirty line. An associative
            // write clearing both flags discards its contents instead.
            if (line.valid && line.dirty && (!associative || (value & 3)))
                effects.writeBack(index, (line.tag << 10) | ((index & 31) << 5), line.data);
            line.dirty = (value >> 1) & 1;
        }
        if (!associative) line.tag = tag;
        line.valid = value & 1;
    }
};

// Views over the same three words used by translation, store queues and saves.
struct Entry {
    Word& address;
    Word& data;
    Word& assistance;

    static constexpr Word valid = 1u << 8;
    static constexpr Word dirty = 1u << 2;

    bool matches(Word value, Word asid, bool ignoreAsid) const {
        if (!(data & valid)) return false;
        if (!(data & 2) && !ignoreAsid && (address & 0xff) != asid) return false;
        constexpr Word shifts[] = {10, 12, 16, 20};
        const Word size = ((data >> 4) & 1) | ((data >> 6) & 2);
        return ((address ^ value) >> shifts[size]) == 0;
    }

    void flags(Word value, bool setDirty) {
        data = (data & ~valid) | (value & valid);
        if (setDirty) data = (data & ~dirty) | ((value >> 7) & dirty);
    }
};

// F355 runs with flat addressing. LDTLB and P4 writes still change the
// visible entries, align page numbers and populate the queue remap image.
// Keep the original 68 triples and 64 words for both snapshot generations.
struct TranslationState {
    struct Record { Word address, data, assistance; };
    Record unified[64], instruction[4];
    Word remap[64];

    Entry entry(bool u, Word i) {
        auto& row = u ? unified[i] : instruction[i];
        return {row.address, row.data, row.assistance};
    }
    void sync(Word i) {
        auto& row = unified[i];
        constexpr Word masks[] = {0, 0xc00, 0xfc00, 0xffc00};
        const Word size = ((row.data >> 4) & 1) | ((row.data >> 6) & 2);
        row.address &= ~masks[size];
        row.data &= ~masks[size];
        if ((row.address & 0xfc000000u) == 0xe0000000u)
            remap[(row.address >> 20) & 63] = row.data & 0x1ffffc00u;
    }
};
static_assert(sizeof(TranslationState) == (68 * 3 + 64) * sizeof(Word));

constexpr Word index(Word address, bool unified) {
    return (address >> 8) & (unified ? 63 : 3);
}

template<class Tables>
Word readTable(Word address, Tables& tables) {
    const bool unified = (address & 0x04000000) != 0;
    const Entry e = tables.entry(unified, index(address, unified));
    // The assistance selector only affects writes.
    if (address & 0x01000000) return e.data;
    return e.address | (e.data & Entry::valid) | (unified ? (e.data & Entry::dirty) << 7 : 0);
}

template<class Tables>
void writeTable(Word address, Word value, Tables& tables) {
    const bool unified = (address & 0x04000000) != 0;
    const bool data = (address & 0x01000000) != 0;
    if (unified && !data && (address & 0x80)) {
        // Associative address writes update *all* matching entries in both
        // tables, using the current ASID, not the ASID in the written word.
        for (bool u : {true, false}) {
            for (Word i = 0; i < (u ? 64u : 4u); ++i) {
                auto e = tables.entry(u, i);
                if (!e.matches(value, tables.asid(), tables.ignoreAsid())) continue;
                e.flags(value, true);
                tables.sync(u, i);
            }
        }
        return;
    }
    const Word i = index(address, unified);
    auto e = tables.entry(unified, i);
    if (!data) {
        e.address = value & 0xfffffcff;
        e.flags(value, unified);
    } else if (address & 0x00800000) {
        e.assistance = value & 15;
    } else {
        e.data = value;
    }
    tables.sync(unified, i);
}
} // namespace f355::cpu::arrays
