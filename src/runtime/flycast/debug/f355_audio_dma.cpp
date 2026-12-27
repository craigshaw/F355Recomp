// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../machine/holly.h"
#include "../../machine/memory.h"
#endif
#include "f355_device.h"
#include "f355_audio_dma.h"
#include "f355_system_bus.h"
#include "../../audio/dma.h"
#include "../../audio/sound_ram.h"
#ifndef F355_MACHINE
#include "hw/holly/holly_intc.h"
#include "hw/holly/sb.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_sched.h"
#endif

#ifndef F355_MACHINE
namespace aica { extern int dma_sched_id; }
#endif

#include "f355_memory_ports.h"

namespace f355::audio {
#ifdef F355_MACHINE
int dmaSlot = -1;
#endif
namespace {
static_assert(Dma::cyclesPerByte == SH4_MAIN_CLOCK / 2 / G2_BUS_CLOCK);

Dma channel() {
    return {SB_ADSTAG, SB_ADSTAR, SB_ADLEN, SB_ADDIR, SB_ADEN, SB_ADST, SB_ADSUSP};
}

struct Bus {
    void copy(u32 system, u32 sound, u32 bytes, bool toSystem) {
        if (RAM_SIZE == cpu::mainRamSize && ARAM_SIZE == soundRamSize
            && copySound(f355::device::ram(), f355::sound::ram(), system, sound, bytes, toSystem))
            return;
        // Other G2 targets may be device registers. Preserve their callbacks.
        if (toSystem) WriteMemBlock_nommu_dma(system, sound, bytes);
        else WriteMemBlock_nommu_dma(sound, system, bytes);
    }
#ifdef F355_MACHINE
    void schedule(u32 cycles) { sh4_sched_request(dmaSlot, int(cycles)); }
#else
    void schedule(u32 cycles) { sh4_sched_request(aica::dma_sched_id, int(cycles)); }
#endif
    void interrupt() { asic_RaiseInterrupt(holly_SPU_DMA); }
};
Bus bus;

u32 readStart(u32) {
    return channel().poll((SB_ISTNRM & (1u << (u8)holly_SPU_DMA)) != 0);
}
void writeStart(u32, u32 value) { channel().start(value, bus); }
int finish(int, int, int, void*) {
    channel().complete(bus);
    return 0;
}
} // namespace

int installDma() {
    // The system bus already masks addresses and lengths to 32-byte units.
    f355::bus::registers.bind<SB_ADST_addr>(readStart, writeStart);
    return sh4_sched_register(0, finish);
}
} // namespace f355::audio
