// SPDX-License-Identifier: GPL-2.0-or-later
// Block-transfer entry points used by audio, graphics and legacy devices.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/memory.h"
#endif
#include "f355_device.h"
#ifndef F355_MACHINE
#include "hw/sh4/sh4_mem.h"
#endif
#include <cstring>

u8* GetMemPtr(u32 address, u32 size) {
    constexpr auto capacity = f355::cpu::mainRamSize;
    const auto offset = address & (capacity - 1);
    if (!IsOnRam(address) || size > capacity - offset) return nullptr;
    return f355::device::ram() + offset;
}

void WriteMemBlock_nommu_ptr(u32 dst, const u32* src, u32 size) {
    bool direct;
    void* out = addrspace::writeConst(dst, direct, size);
    if (direct) {
        std::memmove(out, src, size);
        return;
    }
    // Preserve device callback order and narrow trailing transfers.
    auto p = reinterpret_cast<const u8*>(src);
    while (size >= 4) {
        u32 value;
        std::memcpy(&value, p, 4);
        addrspace::write32(dst, value);
        p += 4;
        dst += 4;
        size -= 4;
    }
    if (size >= 2) {
        u16 value;
        std::memcpy(&value, p, 2);
        addrspace::write16(dst, value);
        p += 2;
        dst += 2;
    }
    if (size & 1) addrspace::write8(dst, *p);
}

void WriteMemBlock_nommu_dma(u32 dst, u32 src, u32 size) {
    if (!size) return;
    bool direct;
    auto p = static_cast<const u32*>(addrspace::readConst(src, direct, size));
    if (direct) return WriteMemBlock_nommu_ptr(dst, p, size);
    if (size & 3) throw f355::Error("Unaligned F355 device DMA");
    for (u32 i = 0; i < size; i += 4)
        addrspace::write32(dst + i, addrspace::read32(src + i));
}
