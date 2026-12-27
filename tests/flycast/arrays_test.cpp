// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/arrays.h"
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace f355::cpu::arrays;

void check(bool pass, const char* message) {
    if (!pass) throw std::runtime_error(message);
}

struct Effects {
    Word translations = 0, writes = 0, index = 0, address = 0, last = 0;
    bool miss = false;
    bool translate(bool, Word& physical) {
        ++translations;
        physical &= 0x1fffffff;
        return !miss;
    }
    void writeBack(Word i, Word addr, const std::array<Word, 8>& words) {
        ++writes;
        index = i;
        address = addr;
        last = words[7];
    }
};

template<bool Operand>
void cache() {
    Cache<Operand> c;
    Effects effects;
    constexpr Word base = Operand ? 0xf4000000 : 0xf0000000;
    constexpr Word data = base + 0x01000000;
    const Word count = Operand ? 512 : 256;
    for (Word i = 0; i < count; ++i) {
        c.write(base + 32 * i, 0xe00003ff | (i << 10), effects);
        for (Word j = 0; j < 8; ++j)
            c.write(data + 32 * i + j * 4, i * 8 + j + 1, effects);
    }
    for (Word i = 0; i < count; ++i) {
        check(c.read(base + (count + i) * 32) == ((i << 10) | (Operand ? 3 : 1)), "tag mirror");
        for (Word j = 0; j < 8; ++j)
            check(c.read(data + (count + i) * 32 + j * 4) == i * 8 + j + 1, "data mirror");
    }
    check(!effects.writes && !effects.translations, "indexed fill");
    c.invalidate();
    check(c.read(base + 32) == 1024 && c.read(data + 32) == 9, "invalidate keeps tag and bytes");
    c.write(base + 8, 1, effects);
    check(c.read(base) == 0, "invalid line cannot match");
    c.write(base, 0x8c123fff, effects);
    const Word old = c.read(base);
    c.write(base + 8, 0x8c123000, effects);
    check(c.read(base) == old, "associative miss");
    effects.miss = true;
    c.write(base + 8, 0x8c123c00, effects);
    check(c.read(base) == old, "translation miss");
    effects.miss = false;
    c.write(base + 8, 0x8c123c00, effects);
    check(c.read(base) == 0x0c123c00 && !effects.writes, "discard both flags");
    constexpr Word line = base + 37 * 32;
    c.write(line, 0x8c456403, effects);
    c.write(line + 8, 0xac456401, effects);
    check(c.read(line) == 0x0c456401 && effects.writes == (Operand ? 1 : 0), "associative clean");
    c.write(line, 0x8c456403, effects);
    c.write(line, 0x8c987001, effects);
    check(c.read(line) == 0x0c987001 && effects.writes == (Operand ? 2 : 0), "indexed eviction");
    if (Operand)
        check(effects.index == 37 && effects.address == 0x0c4564a0 && effects.last == 304,
              "write back the old physical line");
}

struct Tables {
    using Calls = std::vector<std::pair<bool, Word>>;
    std::array<std::array<Word, 3>, 64> unified{};
    std::array<std::array<Word, 3>, 4> instruction{};
    Calls calls;
    bool privilegedSingle = false;
    Word asid() const { return 0x57; }
    bool ignoreAsid() const { return privilegedSingle; }
    Entry entry(bool u, Word i) {
        auto& words = u ? unified.at(i) : instruction.at(i);
        return {words[0], words[1], words[2]};
    }
    void sync(bool u, Word i) { calls.emplace_back(u, i); }
};

void indexed() {
    Tables t;
    for (bool u : {true, false}) {
        const Word count = u ? 64 : 4;
        for (Word i = 0; i < count; ++i) {
            const Word address = (u ? 0xf6000000 : 0xf2000000) + i * 256;
            const Word data = address + 0x01000000;
            auto e = t.entry(u, i);
            t.calls.clear();
            writeTable(data, 0x45678001, t);
            writeTable(address, 0x12345700 | i, t);
            check(e.address == (0x12345400 | i), "VPN and ASID");
            check(e.data == (u ? 0x45678105 : 0x45678101), "V and D placement");
            check(readTable(address + count * 256, t) == ((u ? 0x12345700 : 0x12345500) | i),
                  "table mirror and address flags");
            writeTable(data + 0x800000, 0xfe, t);
            check(e.assistance == 14 && readTable(data + 0x800000, t) == e.data, "assistance write");
            check(t.calls == Tables::Calls{{u,i}, {u,i}, {u,i}}, "sync each write");
        }
    }
}

void translationStorage() {
    TranslationState state{};
    for (Word mode = 0; mode < 4; ++mode) {
        const auto shift = std::array<Word, 4>{10, 12, 16, 20}[mode];
        const Word mask = ~((1u << shift) - 1);
        const Word flags = 0x100 | ((mode & 1) << 4) | ((mode & 2) << 6);
        for (Word i = 0; i < 64; ++i) {
            auto row = state.entry(true, i);
            const Word tag = 0xe00ffc00 | (i << 20);
            row.address = tag | 0x7b;
            row.data = 0x1ffffc00 | flags;
            row.assistance = 3;
            state.sync(i);
            check(row.address == ((tag & mask) | 0x7b), "page alignment preserves ASID");
            check(row.data == ((0x1ffffc00 & mask) | flags) && row.assistance == 3, "physical page flags");
            check(state.remap[i] == (row.data & mask), "queue mapping");
            const Word previous = state.remap[i];
            row.address &= 0x1fffffff;
            row.data = flags;
            state.sync(i);
            check(state.remap[i] == previous, "ordinary mapping changed store queues");
        }
    }
}

void associative() {
    constexpr Word va = 0x34000000;
    for (Word size = 0; size < 4; ++size) {
        Tables t;
        const Word page = std::array<Word,4>{1024, 4096, 65536, 1048576}[size];
        const Word flags = 0x100 | ((size & 1) << 4) | ((size & 2) << 6);
        t.unified[0] = {va | t.asid(), flags, 0};
        t.unified[1] = {va | 3, flags, 0};
        t.unified[2] = {va | 3, flags | 2, 0};
        t.unified[3] = {va | t.asid(), 0, 0};
        t.unified[4] = {(va + page) | t.asid(), flags, 0};
        t.instruction[3] = t.unified[0];
        writeTable(0xf6000080, va + page - 1024 + 0x200 + 3, t);
        check(t.calls == Tables::Calls{{true,0}, {true,2}, {false,3}}, "ASID, shared, page and order");
        check((t.unified[0][1] & 0x104) == 4 && (t.instruction[3][1] & 0x104) == 4,
              "associative flags on both tables");
        t.calls.clear();
        t.privilegedSingle = true;
        writeTable(0xf6000080, va, t);
        check(t.calls == Tables::Calls{{true,1}}, "ignore ASID but skip invalid entries");
    }
}
}

int main() {
    check(contains(0xf0000000) && contains(0xf7ffffff) && !contains(0xefffffff)
          && !contains(0xf8000000) && !contains(0xff000000), "P4 range");
    cache<false>();
    cache<true>();
    translationStorage();
    indexed();
    associative();
}
