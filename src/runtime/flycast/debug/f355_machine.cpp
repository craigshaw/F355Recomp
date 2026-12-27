// SPDX-License-Identifier: GPL-2.0-or-later
// The renderer can protect VRAM directly. Only one copy of each memory
// bank is allocated, shared with the remaining hardware clients.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#include "../../machine/memory.h"
#include "../../av/graphics.h"
#include "../../av/sound.h"
#endif
#include "f355_machine.h"
#include "f355_device.h"
#ifndef F355_MACHINE
#include "hw/mem/addrspace.h"
#include "hw/aica/aica_if.h"
#include "hw/pvr/pvr_mem.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_core.h"
#include "hw/sh4/sh4_mmr.h"
#include "hw/sh4/sh4_interrupts.h"
#include "oslib/oslib.h"
#include "oslib/virtmem.h"
#endif
#include <float.h>

#if !defined(F355_MACHINE) && FEAT_SHREC != DYNAREC_NONE
#error F355 machine bindings require a static CPU
#endif

#ifdef F355_NATIVE_DEVICES
namespace f355 {
cpu::Machine<> machine;
bool device::translated() { return CCN_MMUCR.AT != 0; }
Registers& device::registers() { return machine.registers(); }
u8* device::ram() { return machine.ram(); }
}
#else
namespace f355 { cpu::Machine<Sh4RCB> machine; }
Sh4RCB* p_sh4rcb = nullptr;
#endif

namespace addrspace {
#ifdef F355_MACHINE
void initMappings() {
    f355::machine.start();
    f355::graphics::allocate();
    f355::sound::allocate();
}
void release() {
    if (!f355::machine.active()) return;
    f355::graphics::release();
    f355::sound::release();
    f355::machine.stop();
}
#else
u8* ram_base = nullptr; // No virtual mirrors or translated code cache.
bool reserve() { return true; }
void protectVram(u32 addr, u32 size) { virtmem::region_lock(&vram[addr & VRAM_MASK], size); }
void unprotectVram(u32 addr, u32 size) { virtmem::region_unlock(&vram[addr & VRAM_MASK], size); }
u32 getVramOffset(void* address) {
    if (!f355::machine.active()) return ~0u;
    const auto offset = reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(&vram[0]);
    return offset < VRAM_SIZE ? u32(offset) : ~0u;
}
void getAddress(void** base, void** ram, void** video, void** sound) {
    *base = *ram = *video = *sound = nullptr;
}

void initMappings() {
    if (RAM_SIZE != f355::cpu::mainRamSize || !settings.platform.isConsole())
        throw f355::Error("Expected F355 console memory");
    const bool first = !f355::machine.active();
    f355::machine.start();
#ifndef F355_NATIVE_DEVICES
    p_sh4rcb = f355::machine.control();
    mem_b.setRegion(f355::machine.ram(), RAM_SIZE);
#endif
    if (first) {
        vram.alloc(VRAM_SIZE);
        aica::aica_ram.alloc(ARAM_SIZE);
    } else {
        unprotectVram(0, VRAM_SIZE);
    }
    vram.zero();
    aica::aica_ram.zero();
}
void release() {
    if (!f355::machine.active()) return;
    unprotectVram(0, VRAM_SIZE);
    vram.free();
    aica::aica_ram.free();
#ifndef F355_NATIVE_DEVICES
    mem_b.setRegion(nullptr, 0);
    p_sh4rcb = nullptr;
#endif
    f355::machine.stop();
}
#endif
} // namespace addrspace

bool UpdateSR() {
    f355::cpu::selectBank(f355::device::registers());
    return SRdecode();
}

namespace {
void rounding(u32 mode) {
    _controlfp((mode & 3u) == 1 ? _RC_CHOP : _RC_NEAR, _MCW_RC);
    _controlfp((mode & 0x40000u) ? _DN_FLUSH : _DN_SAVE, _MCW_DN);
}
}
#ifdef F355_NATIVE_DEVICES
void f355::device::restoreRounding() { rounding(registers().fpscr.full); }
void f355::device::updateFp(Registers& c) {
#else
void Sh4Context::restoreHostRoundingMode() { rounding(fpscr.full); }
void DYNACALL Sh4Context::UpdateFPSCR(Sh4Context* ctx) {
    auto& c = *ctx;
#endif
    if ((c.fpscr.full ^ c.old_fpscr.full) & 0x200000u)
        std::swap_ranges(c.fr, c.fr+16, c.xf);
    c.old_fpscr = c.fpscr;
    rounding(c.fpscr.full);
}
void setDefaultRoundingMode() { rounding(0); }
