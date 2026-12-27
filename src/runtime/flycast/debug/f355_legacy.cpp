// SPDX-License-Identifier: GPL-2.0-or-later
// Read-only F355QS01 import. Ordering follows the pinned Flycast
// serialize.cpp and sh4_mmr.cpp for the standalone V59 console profile.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#include "../../machine/holly.h"
#include "../../av/graphics.h"
#include "../../av/sound.h"
#endif
#include "f355_machine.h"
#include "f355_arrays.h"
#include "f355_serial.h"
#include "f355_control_registers.h"
#include "f355_onchip.h"
#ifdef F355_MACHINE
#include "../../machine/records.h"
#else
#include "serialize.h"
#endif
#ifndef F355_MACHINE
#include "hw/aica/aica_if.h"
#include "hw/holly/sb.h"
#endif
#include "f355_firmware.h"
#include "f355_media.h"
#include "f355_accessories.h"
#ifndef F355_MACHINE
#include "hw/pvr/pvr.h"
#include "hw/sh4/sh4_interrupts.h"
#include "hw/sh4/sh4_sched.h"
#include "hw/sh4/sh4_mmr.h"
#endif
#include "f355_boot.h"
#include "f355_console.h"

namespace f355::snapshot {
void importLegacy(Deserializer& in) {
#ifdef F355_MACHINE
    sound::load(in);
#else
    aica::deserialize(in);
#endif
    sb_deserialize(in);
    firmware::load(in);
    media::load(in);
    accessories::load(in);
#ifdef F355_MACHINE
    graphics::load(in);
#else
    pvr::deserialize(in);
#endif

    in >> onChip::bytes >> CCN >> UBC >> BSC >> DMAC >> CPG >> RTC >> INTC >> TMU >> SCI >> SCIF;
    serial::load(in);
    arrays::load(in);
    in.deserialize(machine.ram(), cpu::mainRamSize);
    interrupts_deserialize(in);
    control::restore();
#ifdef F355_MACHINE
    // The old record was a fixed 512-byte union. Skip its saved code
    // pointer and padding without constructing any host CPU objects.
    struct LegacyCpu {
        u8 sq_buffer[64];
        float xf[16], fr[16];
        u32 r[16];
        struct { u32 l, h; } mac;
        u32 r_bank[8], gbr, ssr, spc, sgr, dbr, vbr, pr, fpul, pc, jdyn;
        struct { u32 status, T; } sr;
        struct { u32 full; } fpscr;
        struct { u32 status; } old_sr;
        struct { u32 full; } old_fpscr;
        u32 CpuRunning;
        int sh4_sched_next;
        u32 interrupt_pend, temp_reg;
        int cycle_counter;
    } wire{};
    static_assert(sizeof(wire) == 376);
#else
    Sh4Context wire{};
#endif
    in >> wire;
#ifdef F355_MACHINE
    in.skip(512 - sizeof(wire));
#endif
    machine.restore(cpu::Machine<>::capture(wire, {cpu::timing::CO, 0}));
    sh4_sched_deserialize(in);

    bool broadband;
    in >> broadband;
    if (broadband) throw f355::Error("Unsupported F355 network snapshot");
    // V59 console-only records, verified against the previous writer.
    offline::inactiveTimer(in);
    in.skip(33 + 4096 + 2 * sizeof(u32) + sizeof(u64)); // modem, DSP, state and dial time
    control::Timers::deserialize(in);
    in >> arrays::translation;
    in.skip(sizeof(u32) + 96); // empty drive and Q subchannel
    offline::inactiveTimer(in);
    in.skip(78); // two board serial ports and Atomiswave counters
    offline::inactiveTimer(in);
    u32 broadcast, cable, region;
    in >> broadcast >> cable >> region;
    if (broadcast > 4 || cable > 3 || region > 3)
        throw f355::Error("Invalid legacy F355 console settings");
    console::cable = int(cable);
    // No cartridge or arcade attachments. Offline achievements are empty.
    reios_deserialize(in);
    u32 progress;
    in >> progress;
    if (progress) throw f355::Error("Unsupported achievements in F355 snapshot");
    sh4_sched_ffts();
}
} // namespace f355::snapshot
