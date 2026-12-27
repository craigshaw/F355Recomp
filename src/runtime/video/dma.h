// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "memory.h"

namespace f355::video {
// Channel 2 reports the selected CPU aperture plus the transfer length
// on a texture upload. FIFO submissions leave the destination unchanged.
constexpr Word textureAddress(Word destination, Word mode0, Word mode1) {
    const Word mode = (destination & 0x02000000) ? mode1 : mode0;
    return (mode == 0 ? 0xa4000000u : 0xa5000000u) | (destination & 0xffffff);
}

// Pass the renderer whole packets, split only where main RAM wraps.
template<class Submit>
void packets(const Byte* main, Word source, Word blocks, Submit submit) {
    constexpr Word blockSize = 32;
    while (blocks) {
        const Word start = source & (cpu::mainRamSize - 1) & ~31u;
        const Word run = std::min(blocks, (cpu::mainRamSize - start) / blockSize);
        submit(main + start, run);
        source += run * blockSize;
        blocks -= run;
    }
}

// Sort DMA consumes a table of 16- or 32-bit heads. Each packet can
// continue the chain, request another head (1), or finish the list (2).
template<class Submit>
bool sortedPackets(const Byte* main, Word table, Word base, bool wide, bool scaled,
                   Word& index, Submit submit) {
    constexpr Word mask = cpu::mainRamSize - 1;
    if ((base | table) & 31) return false;
    index = 0;
    auto next = [&]() -> Word {
        const Word entry = index++;
        if (wide) return cpu::loadRam<Word>(main, table + entry * 4);
        return cpu::loadRam<std::uint16_t>(main, table + entry * 2);
    };
    Word link = next();
    // A corrupt list must not stall the CPU forever or pass the renderer
    // a count larger than physical RAM.
    Word remaining = cpu::mainRamSize / 32;
    while (link != 2) {
        if (!remaining--) return false;
        const Word offset = scaled ? link * 32 : link & ~31u;
        const Word address = (base + offset) & mask;
        const Word blocks = cpu::loadRam<Word>(main, address + 24);
        link = cpu::loadRam<Word>(main, address + 28);
        if (blocks > cpu::mainRamSize / 32) return false;
        packets(main, address, blocks, submit);
        if (link == 1) link = next();
    }
    return true;
}
} // namespace f355::video
