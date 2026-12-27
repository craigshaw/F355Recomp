// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/registers.h"
#include "../../machine/holly.h"
#include "../../machine/memory.h"
#include "../../av/graphics.h"
#endif
#include "f355_device.h"
#include "f355_system_bus.h"
#include "f355_video_memory.h"
#include "../../video/dma.h"
#ifndef F355_MACHINE
#include "hw/holly/holly_intc.h"
#include "hw/holly/sb.h"
#include "hw/pvr/pvr_mem.h"
#include "hw/pvr/ta.h"
#include "hw/sh4/modules/dmac.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_mmr.h"
#endif

namespace f355::video {
namespace {
#ifndef F355_MACHINE
static_assert(sizeof(SQBuffer) == 32);
#endif

void checkMemory(Word bytes) {
    if (RAM_SIZE != cpu::mainRamSize || VRAM_SIZE != ramSize || (bytes & 31))
        throw f355::Error("Unsupported F355 graphics DMA layout");
}

void channel2(u32, u32 value) {
    if (!(value & 1)) return;
    SB_C2DST = 1;
    if ((DMAC_DMAOR.full & DMAOR_MASK) != 0x8201) return;
    const Word source = DMAC_SAR(2) & 0x1fffffe0;
    if ((source >> 26) != 3) {
        DMAC_DMAOR.AE = 1;
        asic_RaiseInterrupt(holly_CH2_DMA);
        return;
    }

    const Word destination = SB_C2DSTAT & 0x03ffffe0;
    const Word bytes = SB_C2DLEN;
    checkMemory(bytes);
    if ((destination & 0x01000000) == 0) {
        const Word fifo = destination & 0x01ffffe0;
        packets(f355::device::ram(), source, bytes / 32, [fifo](const Byte* data, Word blocks) {
#ifdef F355_MACHINE
            graphics::packets(fifo, data, blocks);
#else
            TAWrite(fifo, reinterpret_cast<const SQBuffer*>(data), blocks);
#endif
        });
    } else {
        const Word address = textureAddress(destination, SB_LMMODE0, SB_LMMODE1);
        const auto view = currentLayout(address);
        currentMemory().transfer(view, address, f355::device::ram(), source, bytes, false);
        SB_C2DSTAT = address + bytes;
    }
    // The source register retains the original address on channel 2.
    DMAC_CHCR(2).TE = 1;
    DMAC_DMATCR(2) = 0;
    SB_C2DST = SB_C2DLEN = 0;
    asic_RaiseInterrupt(holly_CH2_DMA);
}

void pvrDma(u32, u32 value) {
    if (!(value & 1)) return;
    SB_PDST = 1;
    if ((DMAC_DMAOR.full & DMAOR_MASK) != 0x8201) return;
    const Word system = SB_PDSTAR, address = SB_PDSTAP, bytes = SB_PDLEN;
    checkMemory(bytes);
    const auto view = currentLayout(address);
    const bool reverse = SB_PDDIR != 0;
    // A transfer outside the two memory windows can target another device.
    if (((system | address) & 31) == 0 && (system >> 26) == 3 && bytes <= 0x10000000 - system &&
        view != Layout::other && bytes <= 0x1000000 - (address & 0xffffff)) {
        currentMemory().transfer(view, address, f355::device::ram(), system, bytes, reverse);
    } else if (reverse) {
        WriteMemBlock_nommu_dma(system, address, bytes);
    } else {
        WriteMemBlock_nommu_dma(address, system, bytes);
    }
    DMAC_SAR(0) = system + bytes;
    DMAC_CHCR(0).TE = 1;
    DMAC_DMATCR(0) = 0;
    SB_PDST = 0;
    asic_RaiseInterrupt(holly_PVR_DMA);
}

void sortDma(u32, u32 value) {
    if (!(value & 1)) return;
    checkMemory(0);
    if (!sortedPackets(f355::device::ram(), SB_SDSTAW, SB_SDBAAW, SB_SDWLT != 0, SB_SDLAS == 1,
                       SB_SDDIV, [](const Byte* data, Word blocks) {
#ifdef F355_MACHINE
                           graphics::vertices(data, blocks);
#else
                           ta_vtx_data(reinterpret_cast<const SQBuffer*>(data), blocks);
#endif
                       }))
        throw f355::Error("Invalid graphics sort DMA list");
    SB_SDST = 0;
    SB_SDSTAW += 32;
    asic_RaiseInterrupt(holly_PVR_SortDMA);
}
} // namespace

void installDma() {
    bus::registers.bind<SB_C2DST_addr>(nullptr, channel2);
    bus::registers.bind<SB_PDST_addr>(nullptr, pvrDma);
    bus::registers.bind<SB_SDST_addr>(nullptr, sortDma);
}
} // namespace f355::video
