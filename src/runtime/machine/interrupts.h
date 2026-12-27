// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "types.h"

// Guest event codes, with the original DTME1/2 alias retained for saved state.
using Sh4ExceptionCode = u16;
inline constexpr u16 Sh4Ex_TlbMissRead=0x40, Sh4Ex_TlbMissWrite=0x60, Sh4Ex_AddressErrorRead=0xe0,
    Sh4Ex_Trap=0x160, Sh4Ex_ExtInterrupt9=0x320, Sh4Ex_ExtInterruptB=0x360, Sh4Ex_ExtInterruptD=0x3a0,
    Sh4Ex_TMU0=0x400, Sh4Ex_TMU1=0x420, Sh4Ex_TMU2=0x440, Sh4Ex_TMU2_TICPI2=0x460,
    Sh4Ex_RTC_ATI=0x480, Sh4Ex_RTC_PRI=0x4a0, Sh4Ex_RTC_CUI=0x4c0,
    Sh4Ex_SCI_ERI=0x4e0, Sh4Ex_SCI_RXI=0x500, Sh4Ex_SCI_TXI=0x520, Sh4Ex_SCI_TEI=0x540,
    Sh4Ex_WDT=0x560, Sh4Ex_REF_RCMI=0x580, Sh4Ex_REF_ROVI=0x5a0, Sh4Ex_HUDI=0x600, Sh4Ex_GPIO=0x620,
    Sh4Ex_DMAC_DTME0=0x640, Sh4Ex_DMAC_DTME1=0x680, Sh4Ex_DMAC_DTME2=0x680, Sh4Ex_DMAC_DTME3=0x6a0,
    Sh4Ex_DMAC_DMAE=0x6c0, Sh4Ex_SCIF_ERI=0x700, Sh4Ex_SCIF_RXI=0x720, Sh4Ex_SCIF_BRI=0x740,
    Sh4Ex_SCIF_TXI=0x760, Sh4Ex_FpuDisabled=0x800, Sh4Ex_SlotFpuDisabled=0x820;
namespace f355 {
struct CpuFault {
    u32 epc;
    Sh4ExceptionCode expEvn;
    CpuFault(u32 pc, Sh4ExceptionCode code) : epc(pc), expEvn(code) {}
};
}
using InterruptID = unsigned;
inline constexpr InterruptID sh4_IRL_9=0, sh4_IRL_11=1, sh4_IRL_13=2,
    sh4_DMAC_DMTE0=5, sh4_DMAC_DMTE1=6, sh4_DMAC_DMTE2=7, sh4_DMAC_DMTE3=8,
    sh4_TMU0_TUNI0=10, sh4_TMU1_TUNI1=11, sh4_TMU2_TUNI2=12,
    sh4_SCIF_ERI=21, sh4_SCIF_RXI=22, sh4_SCIF_BRI=23, sh4_SCIF_TXI=24, sh4_INT_ID_COUNT=28;
void SetInterruptPend(InterruptID);
void ResetInterruptPend(InterruptID);
void SetInterruptMask(InterruptID);
void ResetInterruptMask(InterruptID);
inline void InterruptPend(InterruptID id, bool on) { (on ? SetInterruptPend : ResetInterruptPend)(id); }
inline void InterruptMask(InterruptID id, bool on) { (on ? SetInterruptMask : ResetInterruptMask)(id); }
bool SRdecode();
bool UpdateSR();
void SIIDRebuild();
int UpdateINTC();
void Do_Exception(u32, Sh4ExceptionCode);
void interrupts_reset();
void interrupts_serialize(Serializer&);
void interrupts_deserialize(Deserializer&);
