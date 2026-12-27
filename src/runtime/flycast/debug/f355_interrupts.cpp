// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone SH-4 interrupt and exception adapter. Register semantics,
// event codes and snapshot ordering follow the pinned Flycast host.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/interrupts.h"
#include "../../machine/registers.h"
#endif
#include "f355_device.h"
#include "../../cpu/interrupts.h"
#include "f355_interrupt_audit.h"
#include "f355_trace.h"
#ifndef F355_MACHINE
#include "hw/sh4/sh4_interrupts.h"
#include "hw/sh4/sh4_core.h"
#include "hw/sh4/sh4_mmr.h"
#endif
#ifdef F355_MACHINE
#include "../../machine/records.h"
#else
#include "serialize.h"
#endif

#ifndef F355_NATIVE_DEVICES
INTCRegisters intc;
#endif

namespace {
using Controller = f355::cpu::InterruptController;
static_assert(Controller::count == sh4_INT_ID_COUNT);
static_assert(sizeof(Sh4ExceptionCode) == sizeof(u16));
Controller controller;
f355::cpu::InterruptAudit audit;

Controller::Sources priorities() {
    const auto& a = INTC_IPRA;
    const auto& b = INTC_IPRB;
    const auto& c = INTC_IPRC;
    // Indexed by InterruptID. Preserve the pinned event codes and the
    // reference controller's IPRA[11:8] priority for REF_ROVI.
    return {{
        {Sh4Ex_ExtInterrupt9, 6}, {Sh4Ex_ExtInterruptB, 4}, {Sh4Ex_ExtInterruptD, 2},
        {Sh4Ex_HUDI, c.Hitachi_UDI}, {Sh4Ex_GPIO, c.GPIO},
        {Sh4Ex_DMAC_DTME0, c.DMAC}, {Sh4Ex_DMAC_DTME1, c.DMAC},
        {Sh4Ex_DMAC_DTME2, c.DMAC}, {Sh4Ex_DMAC_DTME3, c.DMAC}, {Sh4Ex_DMAC_DMAE, c.DMAC},
        {Sh4Ex_TMU0, a.TMU0}, {Sh4Ex_TMU1, a.TMU1},
        {Sh4Ex_TMU2, a.TMU2}, {Sh4Ex_TMU2_TICPI2, a.TMU2},
        {Sh4Ex_RTC_ATI, a.RTC}, {Sh4Ex_RTC_PRI, a.RTC}, {Sh4Ex_RTC_CUI, a.RTC},
        {Sh4Ex_SCI_ERI, b.SCI1}, {Sh4Ex_SCI_RXI, b.SCI1},
        {Sh4Ex_SCI_TXI, b.SCI1}, {Sh4Ex_SCI_TEI, b.SCI1},
        {Sh4Ex_SCIF_ERI, c.SCIF}, {Sh4Ex_SCIF_RXI, c.SCIF},
        {Sh4Ex_SCIF_BRI, c.SCIF}, {Sh4Ex_SCIF_TXI, c.SCIF},
        {Sh4Ex_WDT, b.WDT}, {Sh4Ex_REF_RCMI, b.REF}, {Sh4Ex_REF_ROVI, a.TMU1}
    }};
}

#ifndef F355_NATIVE_DEVICES
template<u32 Address>
void writePriority(u32, u16 value) {
    auto& reg = SH4IO_REGN(INTC, Address);
    if (reg != value) {
        reg = value;
        SIIDRebuild();
    }
}
#endif

void enter(u32 pc, Sh4ExceptionCode event, bool interrupt) {
    auto& ctx = f355::device::registers();
    audit.record(pc, event, interrupt);
    f355trace::exception(pc, event, interrupt);
    u32 offset;
    if (interrupt) {
        CCN_INTEVT = event;
        offset = 0x600;
    } else {
        if (ctx.sr.status & 0x10000000u) throw f355::Error("SH-4 exception while blocked");
        CCN_EXPEVT = event;
        offset = event == Sh4Ex_TlbMissRead || event == Sh4Ex_TlbMissWrite ? 0x400 : 0x100;
    }
    f355::cpu::enterVector(ctx, pc, offset, [] { UpdateSR(); });
}
} // namespace

void f355InterruptReport(FILE* out) { audit.report(out, "f355"); }

void SetInterruptPend(InterruptID id) { f355::device::registers().interrupt_pend = controller.signal(id, true); }
void ResetInterruptPend(InterruptID id) { f355::device::registers().interrupt_pend = controller.signal(id, false); }
void SetInterruptMask(InterruptID id) { f355::device::registers().interrupt_pend = controller.enable(id, true); }
void ResetInterruptMask(InterruptID id) { f355::device::registers().interrupt_pend = controller.enable(id, false); }

bool SRdecode() {
    auto& ctx = f355::device::registers();
    ctx.interrupt_pend = controller.status((ctx.sr.status & 0x10000000u) != 0, (ctx.sr.status >> 4) & 15);
    return ctx.interrupt_pend != 0;
}
void SIIDRebuild() {
    controller.rebuild(priorities());
    SRdecode();
}
int UpdateINTC() {
    const auto event = controller.highest(f355::device::registers().interrupt_pend);
    if (!event) return 0;
    enter(f355::device::pc(), static_cast<Sh4ExceptionCode>(event), true);
    return 1;
}
void Do_Exception(u32 epc, Sh4ExceptionCode event) { enter(epc, event, false); }

void interrupts_init() {}
void interrupts_term() {}
void interrupts_reset() {
    controller.reset(priorities());
    SRdecode();
}

#ifndef F355_NATIVE_DEVICES
void INTCRegisters::init() {
    super::init();
    setRW<INTC_ICR_addr, u16, 0x4380>();
    setWriteHandler<INTC_IPRA_addr>(writePriority<INTC_IPRA_addr>);
    setWriteHandler<INTC_IPRB_addr>(writePriority<INTC_IPRB_addr>);
    setWriteHandler<INTC_IPRC_addr>(writePriority<INTC_IPRC_addr>);
    setReadOnly<INTC_IPRD_addr>(+[](u32) -> u16 { return 0; });
    reset();
}
void INTCRegisters::reset() {
    super::reset();
    interrupts_reset();
}
void INTCRegisters::term() { super::term(); }
#endif

// The CPU pending word is restored separately with the SH-4 context.
void interrupts_serialize(Serializer& ser) {
    ser << controller.events << controller.sourceBit << controller.through
        << controller.asserted << controller.enabled << controller.allowed;
}
void interrupts_deserialize(Deserializer& deser) {
    deser >> controller.events >> controller.sourceBit >> controller.through
          >> controller.asserted >> controller.enabled >> controller.allowed;
}
