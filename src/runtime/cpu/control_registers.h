// SPDX-License-Identifier: GPL-2.0-or-later
// SH-4 cache and TLB controller (CCN). Widths, masks and command ordering
// follow the pinned host, including its two narrow-access shortcuts.
#pragma once
#include <cstdint>

namespace f355::cpu::ccn {
using Word = std::uint32_t;
using Storage = Word[18]; // Snapshot order, including the two reserved slots.
constexpr Word base = 0xff000000u;
enum Offset : Word {
    pteh = 0x00, ptel = 0x04, ttb = 0x08, tea = 0x0c, mmucr = 0x10,
    basra = 0x14, basrb = 0x18, ccr = 0x1c, tra = 0x20, expevt = 0x24,
    intevt = 0x28, version = 0x30, ptea = 0x34, qacr0 = 0x38, qacr1 = 0x3c,
    prr = 0x44
};

inline void reset(Storage& words) {
    for (auto& word : words) word = 0;
}

// Each 256-byte page repeats the bank. Even the byte registers start at
// word boundaries. The INTEVT and QACR shortcuts apply only on page zero.
constexpr bool accepts(Word address, unsigned size, bool writing) {
    if ((address >> 16) != (base >> 16) || (address & 3)) return false;
    const Word offset = address & 0xff;
    if (offset >= sizeof(Storage) || offset == 0x2c || offset == 0x40) return false;
    if (offset == basra || offset == basrb) return size == 1;
    if (size == 4) return true;
    if (size != 1 && size != 2) return false;
    return writing ? address == base + qacr0 || address == base + qacr1
                   : address == base + intevt;
}

inline Word read(const Storage& words, Word address, unsigned size) {
    if (!accepts(address, size, false)) return 0;
    const Word offset = address & 0xff;
    if (offset == version) return 0x040205c1;
    if (offset == prr) return 0;
    const Word value = words[offset / 4];
    return size == 1 ? value & 0xff : size == 2 ? value & 0xffff : value;
}

template<class Effects>
void write(Storage& words, Word address, Word value, unsigned size, Effects& effects) {
    if (!accepts(address, size, true)) return;
    const Word offset = address & 0xff;
    auto& reg = words[offset / 4];
    switch (offset) {
    case pteh:
        if ((reg ^ value) & 0xff) effects.changeAsid();
        reg = value & 0xfffffcff;
        break;
    case ptel: reg = value & 0x1ffffdff; break;
    case ttb: case tea: reg = value; break;
    case mmucr: {
        const bool changed = ((reg ^ value) & 1) != 0;
        if (value & 4) effects.invalidateTlb();
        reg = value & 0xfcfcff01; // TI clears before the new mapping takes effect.
        if (changed) effects.changeTranslation();
        break;
    }
    case basra: case basrb: reg = value & 0xff; break;
    case ccr:
        if (value & 0x800) effects.invalidateInstructions();
        if (value & 0x008) effects.invalidateOperands();
        reg = value & 0x81a7; // ICI and OCI are commands.
        break;
    case tra: reg = value & 0x3fc; break;
    case expevt: case intevt: reg = value & 0xfff; break;
    case ptea: reg = value & 0xf; break;
    case qacr0: case qacr1:
        reg = value & 0x1c;
        effects.bindQueues();
        break;
    case version: case prr: break;
    }
}
} // namespace f355::cpu::ccn
