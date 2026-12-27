// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../video/memory.h"

namespace f355::video {
// The only connection between CPU-side video memory and the renderer's
// allocation and framebuffer watch. No storage survives a device reset.
Memory currentMemory();
Layout currentLayout(Word address);
bool read(Word address, unsigned size, Wide& value);
bool write(Word address, Wide value, unsigned size);
bool writeLine(Word address, const Byte* bytes);
void installDma();
} // namespace f355::video
