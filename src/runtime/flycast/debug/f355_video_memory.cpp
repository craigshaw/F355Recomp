// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef F355_MACHINE
#include "../../machine/holly.h"
#include "../../av/graphics.h"
#endif
#include "f355_video_memory.h"
#ifndef F355_MACHINE
#include "hw/holly/sb.h"
#include "hw/pvr/pvr_mem.h"
#include "hw/pvr/Renderer_if.h"
#endif

namespace f355::video {
Memory currentMemory() {
#ifdef F355_MACHINE
    const auto watch = graphics::framebuffer();
    return {graphics::ram(), watch.first, watch.last, watch.dirty};
#else
    return {&vram[0], fb_watch_addr_start, fb_watch_addr_end, fb_dirty};
#endif
}

Layout currentLayout(Word address) {
#ifndef F355_MACHINE
    if (VRAM_SIZE != ramSize) return Layout::other;
#endif
    return layout(address, SB_LMMODE0, SB_LMMODE1);
}

bool read(Word address, unsigned size, Wide& value) {
    const auto view = currentLayout(address);
    if (view == Layout::other || !aligned(address, size)) return false;
    value = currentMemory().read(view, address, size);
    return true;
}

bool write(Word address, Wide value, unsigned size) {
    const auto view = currentLayout(address);
    if (view == Layout::other || !aligned(address, size)) return false;
    currentMemory().write(view, address, value, size);
    return true;
}

bool writeLine(Word address, const Byte* bytes) {
    const auto view = currentLayout(address);
    if (view == Layout::other) return false;
    currentMemory().line(view, address, bytes);
    return true;
}
} // namespace f355::video
