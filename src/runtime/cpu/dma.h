// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace f355::cpu::dma {
using Word = std::uint32_t;

constexpr Word stride(Word mode, Word width) {
    return mode == 1 ? width : mode == 2 ? 0u - width : 0;
}

// Manual SH-4 DMA is ordered, including when a port is fixed or the
// source and destination overlap. A block comprises eight word transfers.
template<class Copy>
void manual(Word& source, Word& destination, Word count, Word sizeCode,
            Word sourceMode, Word destinationMode, Copy copy) {
    const Word width = sizeCode == 0 ? 8 : sizeCode == 1 ? 1 : sizeCode == 2 ? 2 : 4;
    if (sizeCode == 4) count *= 8;
    const Word inputStep = stride(sourceMode, width);
    const Word outputStep = stride(destinationMode, width);
    while (count--) {
        copy(source, destination, width);
        source += inputStep;
        destination += outputStep;
    }
}
} // namespace f355::cpu::dma
