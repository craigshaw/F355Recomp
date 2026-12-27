// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_registers.h"
#ifdef F355_NATIVE_DEVICES
#include "../../cpu/machine.h"
#else
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/modules/mmu.h"
#endif

// Devices borrow storage for the duration of a callback. Only execution,
// exceptions and tracing need the full bank. No pointers survive a restart.
namespace f355::device {
#ifdef F355_NATIVE_DEVICES
bool translated();
Registers& registers();
std::uint8_t* ram();
void restoreRounding();
void updateFp(Registers&);
void flushQueue(std::uint32_t address, Registers&);
#else
inline bool translated() { return mmu_enabled(); }
inline Registers& registers() { return Sh4cntx; }
inline u8* ram() { return &mem_b[0]; }
inline void restoreRounding() { registers().restoreHostRoundingMode(); }
inline void updateFp(Registers& c) { Registers::UpdateFPSCR(&c); }
inline void flushQueue(u32 address, Registers& c) { c.doSqWrite(address, &c); }
#endif
inline auto pc() { return registers().pc; }
inline int& countdown() { return registers().sh4_sched_next; }
inline int& cycles() { return registers().cycle_counter; }
inline bool privileged() { return (registers().sr.status & 0x40000000u) != 0; }
inline auto& arguments() { return registers().r; }
} // namespace f355::device

#ifdef F355_NATIVE_DEVICES
void reios_trap(f355::Registers*, std::uint32_t);
#endif
