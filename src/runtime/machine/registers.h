// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "types.h"
#include "../cpu/control_registers.h"

// Physical order is also the order of the register arrays in both slots.
extern f355::cpu::ccn::Storage CCN;
extern u32 UBC[9], BSC[19], DMAC[17], CPG[5], RTC[16], INTC[5], TMU[12], SCI[8], SCIF[10];
inline constexpr u32 CCN_BASE_addr = 0x1f000000, UBC_BASE_addr = 0x1f200000, BSC_BASE_addr = 0x1f800000,
    DMAC_BASE_addr = 0x1fa00000, CPG_BASE_addr = 0x1fc00000, RTC_BASE_addr = 0x1fc80000,
    INTC_BASE_addr = 0x1fd00000, TMU_BASE_addr = 0x1fd80000, SCI_BASE_addr = 0x1fe00000,
    SCIF_BASE_addr = 0x1fe80000;
inline constexpr u32 DMAOR_MASK = 0xffff8201;

// Named fields share the words used by byte/halfword MMIO and snapshots.
// Avoid compiler-specific bitfield ordering and casts between unrelated types.
namespace f355::ports {
template<unsigned Shift, unsigned Width = 1>
struct Field {
    u32& word;
    static constexpr u32 mask = (1u << Width) - 1;
    operator u32() const { return (word >> Shift) & mask; }
    void operator=(u32 value) { word = (word & ~(mask << Shift)) | ((value & mask) << Shift); }
};
struct Page {
    u32& reg_data;
    Field<0,8> ASID{reg_data};
    Field<10,22> VPN{reg_data};
};
struct Translation {
    u32& reg_data;
    Field<0> AT{reg_data};
    Field<8> SV{reg_data};
    Field<10,6> URC{reg_data};
};
struct Cache {
    u32& reg_data;
    Field<5> ORA{reg_data};
    Field<7> OIX{reg_data};
};
struct Queue {
    u32& reg_data;
    Field<2,3> Area{reg_data};
};
struct Channel {
    u32& full;
    Field<0> DE{full};
    Field<1> TE{full};
    Field<2> IE{full};
    Field<4,3> TS{full};
    Field<8,4> RS{full};
    Field<12,2> SM{full};
    Field<14,2> DM{full};
};
struct Transfer {
    u32& full;
    Field<0> DME{full};
    Field<2> AE{full};
};
struct Full { u32& full; };
struct Word { u32& reg_data; };
struct PriorityA {
    Field<0,4> RTC{INTC[1]};
    Field<4,4> TMU2{INTC[1]};
    Field<8,4> TMU1{INTC[1]};
    Field<12,4> TMU0{INTC[1]};
};
struct PriorityB {
    Field<4,4> SCI1{INTC[2]};
    Field<8,4> REF{INTC[2]};
    Field<12,4> WDT{INTC[2]};
};
struct PriorityC {
    Field<0,4> Hitachi_UDI{INTC[3]};
    Field<4,4> SCIF{INTC[3]};
    Field<8,4> DMAC{INTC[3]};
    Field<12,4> GPIO{INTC[3]};
};
} // namespace f355::ports

inline f355::ports::Page CCN_PTEH{CCN[0]};
inline f355::ports::Word CCN_PTEL{CCN[1]};
inline u32& CCN_TTB = CCN[2];
inline u32& CCN_TEA = CCN[3];
inline f355::ports::Translation CCN_MMUCR{CCN[4]};
inline f355::ports::Cache CCN_CCR{CCN[7]};
inline u32& CCN_TRA = CCN[8];
inline u32& CCN_EXPEVT = CCN[9];
inline u32& CCN_INTEVT = CCN[10];
inline f355::ports::Word CCN_PTEA{CCN[13]};
inline f355::ports::Queue CCN_QACR0{CCN[14]}, CCN_QACR1{CCN[15]};
inline f355::ports::Full BSC_PCTRA{BSC[11]};
inline u32& DMAC_SAR(unsigned n) { return DMAC[4*n]; }
inline u32& DMAC_DAR(unsigned n) { return DMAC[4*n+1]; }
inline u32& DMAC_DMATCR(unsigned n) { return DMAC[4*n+2]; }
inline f355::ports::Channel& DMAC_CHCR(unsigned n) {
    static f355::ports::Channel channels[] = {{DMAC[3]}, {DMAC[7]}, {DMAC[11]}, {DMAC[15]}};
    return channels[n];
}
inline f355::ports::Transfer DMAC_DMAOR{DMAC[16]};
inline f355::ports::PriorityA INTC_IPRA;
inline f355::ports::PriorityB INTC_IPRB;
inline f355::ports::PriorityC INTC_IPRC;
