// SPDX-License-Identifier: GPL-2.0-or-later
// Preserve the live SH-4 DMA words and registration ABI. Channel 2's
// graphics trigger lives in f355_graphics_dma.cpp.
#ifdef F355_MACHINE
#include "../../machine/memory.h"
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#endif
#include "../../cpu/dma.h"
#include "f355_video_memory.h"
#ifndef F355_MACHINE
#include "hw/mem/addrspace.h"
#include "hw/sh4/modules/dmac.h"
#include "hw/sh4/sh4_interrupts.h"
#include "hw/sh4/sh4_mmr.h"
#endif

#ifdef F355_NATIVE_DEVICES
#include "f355_control_registers.h"
#else
DMACRegisters dmac;
#endif

namespace {
u64 readUnit(u32 address, u32 size) {
    u64 value;
    if (f355::video::read(address, size, value)) return value;
    switch (size) {
    case 1: return addrspace::read8(address);
    case 2: return addrspace::read16(address);
    case 4: return addrspace::read32(address);
    default: return addrspace::read64(address);
    }
}

void copyUnit(u32 source, u32 destination, u32 size) {
    const u64 value = readUnit(source, size);
    if (f355::video::write(destination, value, size)) return;
    switch (size) {
    case 1: return addrspace::write8(destination, u8(value));
    case 2: return addrspace::write16(destination, u16(value));
    case 4: return addrspace::write32(destination, u32(value));
    default: return addrspace::write64(destination, value);
    }
}

template<unsigned Channel>
void control(u32, u32 value) {
    auto& reg = DMAC_CHCR(Channel);
    reg.full = value & (Channel < 2 ? 0xff0ffff7 : 0xff0afff7);
    if (reg.TE || !reg.DE || !DMAC_DMAOR.DME) return;
    if (reg.RS == 4) {
        u32 source = DMAC_SAR(Channel), destination = DMAC_DAR(Channel);
        f355::cpu::dma::manual(source, destination, DMAC_DMATCR(Channel), reg.TS,
                               reg.SM, reg.DM, copyUnit);
        reg.TE = 1;
        DMAC_SAR(Channel) = source;
        DMAC_DAR(Channel) = destination;
        DMAC_DMATCR(Channel) = 0;
    }
    constexpr InterruptID events[] = {sh4_DMAC_DMTE0, sh4_DMAC_DMTE1, sh4_DMAC_DMTE2, sh4_DMAC_DMTE3};
    InterruptPend(events[Channel], reg.TE);
    InterruptMask(events[Channel], reg.IE);
}

#ifdef F355_NATIVE_DEVICES
} // namespace

void f355::control::startDma(unsigned channel, u32 value) {
    constexpr void (*start[])(u32, u32) = {::control<0>, ::control<1>, ::control<2>, ::control<3>};
    start[channel](0, value);
}
#else
template<unsigned Channel>
void bindChannel() {
    constexpr u32 base = DMAC_SAR0_addr + Channel * 16;
    dmac.setRW<base>();
    dmac.setRW<base + 4>();
    dmac.setRW<base + 8, u32, 0x00ffffff>();
    dmac.setWriteHandler<base + 12>(control<Channel>);
}
} // namespace

void DMACRegisters::init() {
    super::init();
    bindChannel<0>();
    bindChannel<1>();
    bindChannel<2>();
    bindChannel<3>();
    setRW<DMAC_DMAOR_addr, u32, 0x00008307>();
    reset();
}
#endif
