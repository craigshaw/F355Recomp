// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "types.h"
#include "../cpu/system_bus.h"

extern f355::cpu::systemBus::Storage sb_regs;
extern u32 SB_ISTNRM1;
constexpr u32 SB_BASE = f355::cpu::systemBus::base;
inline u32& SB_REGN_32(u32 address) { return sb_regs[(address - SB_BASE) / 4]; }

// Offsets in the F355 system bus. DMA and the CPU use one backing bank.
#define F355_PORT(name, offset) \
    inline constexpr u32 SB_##name##_addr = SB_BASE + offset; \
    inline u32& SB_##name = SB_REGN_32(SB_##name##_addr)
F355_PORT(C2DSTAT, 0x000);
F355_PORT(C2DLEN, 0x004);
F355_PORT(C2DST, 0x008);
F355_PORT(SDSTAW, 0x010);
F355_PORT(SDBAAW, 0x014);
F355_PORT(SDWLT, 0x018);
F355_PORT(SDLAS, 0x01c);
F355_PORT(SDST, 0x020);
F355_PORT(SDDIV, 0x060);
F355_PORT(LMMODE0, 0x084);
F355_PORT(LMMODE1, 0x088);
F355_PORT(SFRES, 0x090);
F355_PORT(ISTNRM, 0x100);
F355_PORT(ISTEXT, 0x104);
F355_PORT(ISTERR, 0x108);
F355_PORT(IML2NRM, 0x110);
F355_PORT(IML4NRM, 0x120);
F355_PORT(IML6NRM, 0x130);
F355_PORT(MDSTAR, 0x404);
F355_PORT(MDTSEL, 0x410);
F355_PORT(MDEN, 0x414);
F355_PORT(MDST, 0x418);
F355_PORT(MSYS, 0x480);
F355_PORT(MSHTCL, 0x488);
F355_PORT(MDAPRO, 0x48c);
F355_PORT(MMSEL, 0x4e8);
F355_PORT(GDEN, 0xc14);
F355_PORT(GDST, 0xc18);
F355_PORT(GDSTARD, 0xcf4);
F355_PORT(ADSTAG, 0x1000);
F355_PORT(ADSTAR, 0x1004);
F355_PORT(ADLEN, 0x1008);
F355_PORT(ADDIR, 0x100c);
F355_PORT(ADEN, 0x1014);
F355_PORT(ADST, 0x1018);
F355_PORT(ADSUSP, 0x101c);
F355_PORT(E1STAG, 0x1020);
F355_PORT(E1STAR, 0x1024);
F355_PORT(E1ST, 0x1038);
F355_PORT(E2STAG, 0x1040);
F355_PORT(E2STAR, 0x1044);
F355_PORT(E2ST, 0x1058);
F355_PORT(DDSTAG, 0x1060);
F355_PORT(DDSTAR, 0x1064);
F355_PORT(DDST, 0x1078);
F355_PORT(G2APRO, 0x10bc);
F355_PORT(PDSTAP, 0x1400);
F355_PORT(PDSTAR, 0x1404);
F355_PORT(PDLEN, 0x1408);
F355_PORT(PDDIR, 0x140c);
F355_PORT(PDST, 0x1418);
#undef F355_PORT

using HollyInterruptID = u32;
inline constexpr u32 holly_PVR_DMA=11, holly_MAPLE_DMA=12, holly_SPU_DMA=15,
    holly_EXT_DMA1=16, holly_EXT_DMA2=17, holly_DEV_DMA=18,
    holly_CH2_DMA=19, holly_PVR_SortDMA=20, holly_GDROM_CMD=0x100;
void asic_RaiseInterrupt(u32);
void asic_RaiseInterruptBothCLX(u32);
void asic_CancelInterrupt(u32);
void asic_reg_Init();
void asic_reg_Reset(bool);
void asic_reg_Term();
void sb_Init();
void sb_Reset(bool);
void sb_Term();
u32 sb_ReadMem(u32);
void sb_WriteMem(u32, u32);
void sb_serialize(Serializer&);
void sb_deserialize(Deserializer&);
