// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone SH-4 internal register bus. Keep the host's CCN symbol and
// snapshot layout so exception entry, queues and devices share live state.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#include "../../machine/memory.h"
#endif
#include "f355_control_registers.h"
#include "../../cpu/control_registers.h"
#ifndef F355_MACHINE
#include "hw/mem/addrspace.h"
#include "hw/sh4/modules/mmu.h"
#endif
#include "f355_arrays.h"
#include "f355_serial.h"
#include "../../cpu/ports.h"
#ifndef F355_MACHINE
#include "hw/sh4/sh4_core.h"
#include "hw/sh4/sh4_interrupts.h"
#include "hw/sh4/sh4_mmr.h"
#endif
#ifdef F355_NATIVE_DEVICES
#include "f355_console.h"
#else
#include "cfg/option.h"
#include "emulator.h"
#endif

f355::cpu::ccn::Storage CCN{};

namespace f355::control {
namespace {
namespace bank = cpu::ccn;

struct Effects {
#ifdef F355_NATIVE_DEVICES
    // No lookup cache exists to flush. The table ports retain their values.
    void changeAsid() {}
    void invalidateTlb() {}
    void changeTranslation() {
        if (CCN_MMUCR.AT) throw f355::Error("Translated F355 execution is unsupported");
    }
    void bindQueues() {} // Native PREF reads QACR at the point of use.
#else
    void changeAsid() {
#ifdef FAST_MMU
        mmuAddressLUTFlush(false);
#endif
    }
    void invalidateTlb() { mmu_flush_table(); }
    void changeTranslation() {
        mmu_set_state();
        emu.getSh4Executor()->ResetCache();
    }
    void bindQueues() { setSqwHandler(); }
#endif
#ifdef F355_NATIVE_DEVICES
    void invalidateInstructions() { arrays::invalidateInstructions(); }
    void invalidateOperands() { arrays::invalidateOperands(); }
#else
    void invalidateInstructions() {
        if (!config::DynarecEnabled) arrays::invalidateInstructions();
    }
    void invalidateOperands() {
        if (!config::DynarecEnabled) arrays::invalidateOperands();
    }
#endif
};

// Device banks still own their side effects, including timer reads and
// DMA starts. They expect physical addresses with the segment removed.
template<class T, bool Writing, class Device>
T access(Device& device, u32 address, T value) {
    if constexpr (Writing) {
        device.write(address, value);
        return 0;
    } else {
        return device.template read<T>(address);
    }
}

template<class T, bool Writing>
T transfer(u32 address, T value = 0) {
    if ((address >> 16) == (bank::base >> 16)) {
        if constexpr (Writing) {
            Effects effects;
            bank::write(CCN, address, value, sizeof(T), effects);
            return 0;
        } else {
            return T(bank::read(CCN, address, sizeof(T)));
        }
    }

    // The host exposes narrow reads of CHCR2 only at its exact address.
    if constexpr (!Writing)
        if (address == 0xffa0002c) return T(DMAC_CHCR(2).full);
    const u32 physical = address & 0x1fffffffu;
    switch (physical & 0xffff0000u) {
#ifdef F355_NATIVE_DEVICES
    case DMAC_BASE_addr: return cpu::ports::dma<Writing>(DMAC, physical, value, startDma);
    case INTC_BASE_addr: return cpu::ports::interrupts<Writing>(INTC, physical, value, SIIDRebuild);
    case TMU_BASE_addr: return T(Timers::transfer(physical, sizeof(T), Writing, value));
    case UBC_BASE_addr: return cpu::ports::access<Writing>(UBC, cpu::ports::ubc, physical, value);
    case BSC_BASE_addr:
        if (!Writing && sizeof(T) == 2 && (physical & 255) == 0x30)
            return T(cpu::ports::cablePins(BSC[11], BSC[12], console::cable));
        return cpu::ports::access<Writing>(BSC, cpu::ports::bsc, physical, value);
    case CPG_BASE_addr: return cpu::ports::access<Writing>(CPG, cpu::ports::cpg, physical, value);
    case RTC_BASE_addr: return cpu::ports::access<Writing>(RTC, cpu::ports::rtc, physical, value);
    case SCI_BASE_addr: return cpu::ports::access<Writing>(SCI, cpu::ports::sci, physical, value);
    case SCIF_BASE_addr:
        if constexpr (!Writing) return T(serial::read(physical, sizeof(T)));
        serial::write(physical, sizeof(T), value);
        return 0;
#else
    case DMAC_BASE_addr: return access<T, Writing>(dmac, physical, value);
    case INTC_BASE_addr: return access<T, Writing>(intc, physical, value);
    case TMU_BASE_addr:  return access<T, Writing>(tmu, physical, value);
    case UBC_BASE_addr:  return access<T, Writing>(ubc, physical, value);
    case BSC_BASE_addr:  return access<T, Writing>(bsc, physical, value);
    case CPG_BASE_addr:  return access<T, Writing>(cpg, physical, value);
    case RTC_BASE_addr:  return access<T, Writing>(rtc, physical, value);
    case SCI_BASE_addr:  return access<T, Writing>(sci, physical, value);
    case SCIF_BASE_addr: return access<T, Writing>(scif, physical, value);
#endif
    default: return 0; // Includes the ignored SDRAM mode writes and UDI.
    }
}

template<class T> T DYNACALL mappedRead(u32 address) {
    return transfer<T, false>(address);
}
template<class T> void DYNACALL mappedWrite(u32 address, T value) {
    transfer<T, true>(address, value);
}
} // namespace

u64 read(u32 address, u32 size) {
    switch (size) {
    case 1: return mappedRead<u8>(address);
    case 2: return mappedRead<u16>(address);
    case 4: return mappedRead<u32>(address);
    case 8: {
        // Match the map's low word first, including register side effects.
        const u32 low = mappedRead<u32>(address);
        return low | (u64(mappedRead<u32>(address + 4)) << 32);
    }
    default: return 0;
    }
}

void write(u32 address, u64 value, u32 size) {
    switch (size) {
    case 1: return mappedWrite(address, u8(value));
    case 2: return mappedWrite(address, u16(value));
    case 4: return mappedWrite(address, u32(value));
    case 8:
        mappedWrite(address, u32(value));
        mappedWrite(address + 4, u32(value >> 32));
    }
}

void mapRegisters() {
    const auto handler = addrspaceRegisterHandlerTemplate(mappedRead, mappedWrite);
    addrspace::mapHandler(handler, 0xff, 0xff);
}

void reset() { bank::reset(CCN); }

void restore() {
    // Apply the same address masks and queue routing as a live QACR write.
    write(bank::base + bank::qacr0, CCN_QACR0.reg_data, 4);
    write(bank::base + bank::qacr1, CCN_QACR1.reg_data, 4);
}
} // namespace f355::control
