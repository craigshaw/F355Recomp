// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone Dreamcast system bus. Preserve the machine entry points and
// serialized register order used by the pinned Flycast hw/holly/sb.cpp.
#ifdef F355_MACHINE
#include "../../machine/holly.h"
#include "../../machine/input.h"
#include "../../machine/memory.h"
#include "../../machine/clock.h"
#include "f355_audio_dma.h"
#endif
#include "f355_system_bus.h"
#include "f355_video_memory.h"
#ifndef F355_MACHINE
#include "hw/holly/sb.h"
#include "hw/holly/holly_intc.h"
#include "hw/aica/aica_if.h"
#include "hw/maple/maple_if.h"
#endif
#ifdef F355_NATIVE_DEVICES
#include "f355_media.h"
#else
#ifndef F355_MACHINE
#include "hw/bba/bba.h"
#include "hw/gdrom/gdrom_if.h"
#include "hw/modem/modem.h"
#include "hw/naomi/naomi.h"
#endif
#endif
#include "f355_session.h"
#ifdef F355_MACHINE
#include "../../machine/records.h"
#else
#include "serialize.h"
#endif

static_assert(SB_BASE == f355::cpu::systemBus::base);
f355::cpu::systemBus::Storage sb_regs{};
u32 SB_ISTNRM1{};
namespace f355::bus {
cpu::systemBus::Bank registers(sb_regs);
}

// The research host keeps its original device registry.
#ifndef F355_MACHINE
HollyRegisters hollyRegs;
void HollyRegisters::init() { super::init(); }
#endif

namespace {
using f355::bus::registers;

void requestReset(u32, u32 value) {
    if (u16(value) == 0x7611) f355::session.requestReset();
}

#ifdef F355_MACHINE
void writeProtection(u32, u32 value) {
    if ((value >> 16) == 0x4659) SB_G2APRO = value & 0x7f7f;
}

// EXT1, EXT2 and DDEV complete synchronously in the pinned desktop profile.
// As in aica_if.cpp, only the audio channel has a scheduled completion.
template<u32 Base, u32 Interrupt>
void startExternal(u32, u32 value) {
    auto& enable = SB_REGN_32(Base + 0x14);
    if (!(value & 1) || !enable) return;
    auto& external = SB_REGN_32(Base);
    auto& system = SB_REGN_32(Base + 4);
    auto& length = SB_REGN_32(Base + 8);
    const u32 bytes = length & 0x7fffffff;
    if (SB_REGN_32(Base + 0x0c) == 1)
        WriteMemBlock_nommu_dma(system, external, bytes);
    else
        WriteMemBlock_nommu_dma(external, system, bytes);
    enable = (length >> 31) ^ 1;
    system += bytes;
    external += bytes;
    SB_REGN_32(Base + 0x18) = 0;
    length = 0;
    asic_RaiseInterrupt(Interrupt);
}
#else
u32 hostRead(u32 address) { return hollyRegs.read<u32>(address); }
void hostWrite(u32 address, u32 value) { hollyRegs.write(address, value); }
#endif

void installDevices() {
    registers.bind<SB_SFRES_addr>(nullptr, requestReset, false);
#ifdef F355_MACHINE
    // The bank handles all six address ports and preserves their readback.
    registers.bind<SB_G2APRO_addr>(nullptr, writeProtection, false);
    registers.bind<SB_E1ST_addr>(nullptr, startExternal<SB_E1STAG_addr, holly_EXT_DMA1>);
    registers.bind<SB_E2ST_addr>(nullptr, startExternal<SB_E2STAG_addr, holly_EXT_DMA2>);
    registers.bind<SB_DDST_addr>(nullptr, startExternal<SB_DDSTAG_addr, holly_DEV_DMA>);
#else
#ifndef F355_NATIVE_DEVICES
    registers.bind<SB_GDEN_addr>(hostRead, hostWrite);
    registers.bind<SB_GDST_addr>(hostRead, hostWrite);
#endif
    registers.bind<SB_G2APRO_addr>(hostRead, hostWrite);
    registers.bind<SB_E1STAG_addr>(hostRead, hostWrite);
    registers.bind<SB_E1STAR_addr>(hostRead, hostWrite);
    registers.bind<SB_E1ST_addr>(hostRead, hostWrite);
    registers.bind<SB_E2STAG_addr>(hostRead, hostWrite);
    registers.bind<SB_E2STAR_addr>(hostRead, hostWrite);
    registers.bind<SB_E2ST_addr>(hostRead, hostWrite);
    registers.bind<SB_DDSTAG_addr>(hostRead, hostWrite);
    registers.bind<SB_DDSTAR_addr>(hostRead, hostWrite);
    registers.bind<SB_DDST_addr>(hostRead, hostWrite);
#ifdef STRICT_MODE
    // This optional host configuration uses its original AICA DMA handlers.
    registers.bind<SB_ADSTAG_addr>(hostRead, hostWrite);
    registers.bind<SB_ADSTAR_addr>(hostRead, hostWrite);
    registers.bind<SB_ADST_addr>(hostRead, hostWrite);
#endif
#endif
}
} // namespace

// Mapped device traffic and compiled CPU operations share the same bank.
u32 sb_ReadMem(u32 address) { return registers.read(address); }
void sb_WriteMem(u32 address, u32 value) { registers.write(address, value); }

void sb_Init() {
    registers.init();
#ifndef F355_MACHINE
    hollyRegs.init();
#endif
    installDevices();
    // Keep device registration order stable for saved scheduler slots.
    asic_reg_Init();
#ifdef F355_NATIVE_DEVICES
    f355::offline::reserve(f355::offline::drive);
    f355::offline::reserve(f355::offline::cartridge);
#else
    gdrom_reg_Init();
    naomi_reg_Init();
#endif
    f355::video::installDma();
    maple_Init();
#ifdef F355_MACHINE
    f355::audio::dmaSlot = f355::audio::installDma();
#else
    aica::sbInit();
#endif
#ifdef F355_NATIVE_DEVICES
    f355::offline::reserve(f355::offline::broadband);
    f355::offline::reserve(f355::offline::modem);
#else
    bba_Init();
    ModemInit();
#endif
}

void sb_Reset(bool hard) {
    registers.reset(hard, SB_ISTNRM1);
#ifndef F355_NATIVE_DEVICES
    bba_Reset(hard);
    ModemReset();
#endif
    asic_reg_Reset(hard);
#ifdef F355_NATIVE_DEVICES
    f355::media::reset(hard);
#else
    gdrom_reg_Reset(hard);
#endif
    maple_Reset(hard);
#ifndef F355_MACHINE
    aica::sbReset(hard);
#endif
}

void sb_Term() {
#ifdef F355_NATIVE_DEVICES
    f355::offline::release(f355::offline::modem);
    f355::offline::release(f355::offline::broadband);
#else
    bba_Term();
    ModemTerm();
#endif
#ifdef F355_MACHINE
    sh4_sched_unregister(f355::audio::dmaSlot);
    f355::audio::dmaSlot = -1;
#else
    aica::termRtc();
    aica::sbTerm();
#endif
    maple_Term();
#ifdef F355_NATIVE_DEVICES
    f355::offline::release(f355::offline::cartridge);
    f355::offline::release(f355::offline::drive);
#else
    gdrom_reg_Term();
    naomi_reg_Term();
#endif
    asic_reg_Term();
#ifndef F355_MACHINE
    hollyRegs.term();
#endif
}

void sb_serialize(Serializer& out) {
    out << sb_regs;
    out << SB_ISTNRM1;
}

void sb_deserialize(Deserializer& in) {
    in >> sb_regs;
    // Older images stored interrupt status and the DMA latch separately.
    if (in.version() < Deserializer::V33) in >> SB_ISTNRM;
    if (in.version() >= Deserializer::V24) in >> SB_ISTNRM1;
    else SB_ISTNRM1 = 0;
    if (in.version() < Deserializer::V33) {
        if (in.version() < Deserializer::V30) {
            in.skip<u32>();
            in.skip<u32>();
        }
        in >> SB_ADST;
    }
}
