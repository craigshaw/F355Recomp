// SPDX-License-Identifier: GPL-2.0-or-later
// Dreamcast device interrupt routing for standalone F355.
#ifdef F355_MACHINE
#include "../../machine/holly.h"
#include "../../machine/interrupts.h"
#endif
#include "../../cpu/interrupts.h"
#include "f355_system_bus.h"
#ifndef F355_MACHINE
#include "hw/holly/holly_intc.h"
#include "hw/holly/sb.h"
#include "hw/sh4/sh4_interrupts.h"
#endif

namespace {
f355::cpu::HollyLines lines() { return {SB_ISTNRM, SB_ISTEXT, SB_ISTERR, SB_ISTNRM1}; }

template<InterruptID Line, u32 Base>
struct Route {
    static void refresh() {
        InterruptPend(Line, lines().active(SB_REGN_32(Base), SB_REGN_32(Base + 4), SB_REGN_32(Base + 8)));
    }
    template<u32 Address>
    static void writeMask(u32, u32 value) {
        SB_REGN_32(Address) = value;
        refresh();
    }
    static void install() {
        f355::bus::registers.bind<Base>(nullptr, writeMask<Base>);
        f355::bus::registers.bind<Base + 4>(nullptr, writeMask<Base + 4>);
        f355::bus::registers.bind<Base + 8>(nullptr, writeMask<Base + 8>);
    }
};

using Level2 = Route<sh4_IRL_13, SB_IML2NRM_addr>;
using Level4 = Route<sh4_IRL_11, SB_IML4NRM_addr>;
using Level6 = Route<sh4_IRL_9, SB_IML6NRM_addr>;

void refresh() {
    Level2::refresh();
    Level4::refresh();
    Level6::refresh();
}
u32 readStatus(u32) { return lines().status(); }
void acknowledge(u32, u32 mask) {
    lines().acknowledge(mask);
    refresh();
}
void clearErrors(u32, u32 mask) {
    lines().clearErrors(mask);
    refresh();
}
void ignoreExternalWrite(u32, u32) {}
} // namespace

void asic_RaiseInterrupt(HollyInterruptID event) {
    lines().signal(event, true);
    refresh();
}
void asic_RaiseInterruptBothCLX(HollyInterruptID event) {
    lines().signal(event, true, true);
    refresh();
}
void asic_CancelInterrupt(HollyInterruptID event) {
    lines().signal(event, false);
    refresh();
}

void asic_reg_Init() {}
void asic_reg_Term() {}
void asic_reg_Reset(bool hard) {
    if (!hard) return;
    f355::bus::registers.bind<SB_ISTNRM_addr>(readStatus, acknowledge);
    f355::bus::registers.bind<SB_ISTEXT_addr>(nullptr, ignoreExternalWrite);
    f355::bus::registers.bind<SB_ISTERR_addr>(nullptr, clearErrors);
    Level2::install();
    Level4::install();
    Level6::install();
}
