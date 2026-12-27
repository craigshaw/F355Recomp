// SPDX-License-Identifier: GPL-2.0-or-later
// SH-4 P4 cache and translation array ports. Preserve the state layout and
// side effects of the pinned Flycast sh4_mmr.cpp and sh4_cache.h.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../boot/flash.h"
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#include "../../machine/memory.h"
#endif
#include "f355_device.h"
#include "f355_arrays.h"
#ifndef F355_MACHINE
#include "hw/mem/addrspace.h"
#include "hw/sh4/modules/mmu.h"
#include "hw/sh4/sh4_core.h"
#endif
#ifdef F355_NATIVE_CPU
#include "../../cpu/writeback.h"
#ifndef F355_MACHINE
#include "hw/sh4/sh4_sched.h"
#endif
#else
#ifndef F355_MACHINE
#include "hw/sh4/sh4_cycles.h"
#endif
#endif
#ifndef F355_MACHINE
#include "hw/sh4/sh4_mem.h"
#endif
#ifdef F355_MACHINE
#include "../../machine/records.h"
#else
#include "serialize.h"
#endif
#include <cstring>

#ifdef STRICT_MODE
// The optional cached interpreter memory handlers operate on these lines.
#ifndef F355_MACHINE
#include "hw/sh4/sh4_cache.h"
#endif
Sh4ICache icache;
Sh4OCache ocache;
#endif

#ifndef F355_MACHINE
namespace f355 { using CpuFault = SH4ThrownException; }
#endif

namespace f355::arrays {
#ifdef F355_NATIVE_DEVICES
cpu::arrays::TranslationState translation{};
void loadEntry() {
    const auto index = CCN_MMUCR.URC;
    translation.unified[index] = {CCN_PTEH.reg_data, CCN_PTEL.reg_data, CCN_PTEA.reg_data};
    translation.sync(index);
}
#endif
namespace {
namespace ports = cpu::arrays;

struct Tables {
    ports::Entry entry(bool unified, u32 i) const {
#ifdef F355_NATIVE_DEVICES
        return translation.entry(unified, i);
#else
        auto& e = unified ? UTLB[i] : ITLB[i];
        return {e.Address.reg_data, e.Data.reg_data, e.Assistance.reg_data};
#endif
    }
    u32 asid() const { return CCN_PTEH.ASID; }
    bool ignoreAsid() const { return f355::device::privileged() && CCN_MMUCR.SV; }
    void sync(bool unified, u32 i) const {
#ifdef F355_NATIVE_DEVICES
        if (unified) translation.sync(i);
#else
        if (unified) UTLB_Sync(i);
        else ITLB_Sync(i);
#endif
    }
};
constexpr Tables tables{};

#ifndef STRICT_MODE
ports::Cache<false> instructions;
ports::Cache<true> operands;
u64 writeBackEnd{}, writeThroughEnd{};
#ifndef F355_NATIVE_CPU
Sh4Cycles timing;
#endif

struct Effects {
    // Associative writes translate the supplied tag before testing the line.
    // The compiled game runs flat. Device clients can still see MMU faults.
    bool translate(bool operand, u32& physical) const {
        const u32 address = physical;
        const u32 area = address >> 29;
#ifdef F355_NATIVE_DEVICES
        if ((!device::privileged() && area >= 4) || (!operand && area == 7)) {
            CCN_TEA = address;
            CCN_PTEH.VPN = address >> 10;
            throw f355::CpuFault(device::pc() - 2, Sh4Ex_AddressErrorRead);
        }
        if (CCN_MMUCR.AT) throw f355::Error("Translated F355 cache access");
        return true;
#else
        const u32 access = operand ? MMU_TT_DREAD : MMU_TT_IREAD;
        const bool user = !f355::device::privileged();
        if ((user && area >= 4) || (!operand && area == 7))
            mmu_raise_exception(MmuError::BADADDR, address, access);
        if (!CCN_MMUCR.AT || (area >= 4 && area != 6) || (address & 0xfc000000) == 0x7c000000)
            return true;
        const TLB_Entry* entry;
        const auto error = operand ? mmu_full_lookup(address, &entry, physical)
                                   : mmu_instruction_lookup(address, &entry, physical);
        if (error == MmuError::TLB_MISS) return false;
        if (error != MmuError::NONE) mmu_raise_exception(error, address, access);
        if (user && !(entry->Data.PR & 2)) mmu_raise_exception(MmuError::PROTECTED, address, access);
        if (operand && (physical & 0x1c000000) == 0x1c000000) physical |= 0xf0000000;
        return true;
#endif
    }

    void writeBack(u32 index, u32 address, const std::array<u32, 8>& data) const {
        if (CCN_CCR.ORA && (index & 0x80)) return;
        // A physical writeback can target RAM mirrors or arbitrary devices.
        if (u8* ram = GetMemPtr(address, 32))
            std::memcpy(ram, data.data(), 32);
        else
            for (unsigned i = 0; i < data.size(); ++i) addrspace::write32(address + 4 * i, data[i]);
#ifdef F355_NATIVE_CPU
        const u64 now = sh4_sched_now64() + SH4_TIMESLICE - f355::device::cycles();
        if (writeBackEnd > now) f355::device::cycles() -= int(writeBackEnd - now);
#ifdef F355_MACHINE
        writeBackEnd = now + cpu::writebackCycles(address, boot::flashBytes);
#else
        writeBackEnd = now + cpu::writebackCycles(address, settings.platform.flash_size);
#endif
#else
        const u64 now = timing.now();
        if (writeBackEnd > now) timing.addCycles(int(writeBackEnd - now));
        writeBackEnd = now + timing.writeAccessCycles(address, 32);
#endif
    }
};
constexpr Effects effects{};
#endif

template<class T>
T DYNACALL readPort(u32 address) {
    if (!contains(address)) return 0;
    if (address & 0x02000000) return T(ports::readTable(address, tables));
    if constexpr (sizeof(T) != 4) return 0;
#ifdef STRICT_MODE
    switch (address >> 24) {
    case 0xf0: return icache.ReadAddressArray(address);
    case 0xf1: return icache.ReadDataArray(address);
    case 0xf4: return ocache.ReadAddressArray(address);
    default: return ocache.ReadDataArray(address);
    }
#else
    return (address & 0x04000000) ? operands.read(address) : instructions.read(address);
#endif
}

template<class T>
void DYNACALL writePort(u32 address, T value) {
    if (!contains(address)) return;
    if (address & 0x02000000) return ports::writeTable(address, value, tables);
    if constexpr (sizeof(T) != 4) return;
#ifdef STRICT_MODE
    switch (address >> 24) {
    case 0xf0: return icache.WriteAddressArray(address, value);
    case 0xf1: return icache.WriteDataArray(address, value);
    case 0xf4: return ocache.WriteAddressArray(address, value);
    default: return ocache.WriteDataArray(address, value);
    }
#else
    if (address & 0x04000000) operands.write(address, value, effects);
    else instructions.write(address, value, effects);
#endif
}
} // namespace

u64 read(u32 address, u32 size) {
    switch (size) {
    case 1: return readPort<u8>(address);
    case 2: return readPort<u16>(address);
    case 4: return readPort<u32>(address);
    case 8: {
        const u32 low = readPort<u32>(address);
        return low | (u64(readPort<u32>(address + 4)) << 32);
    }
    default: return 0;
    }
}

void write(u32 address, u64 value, u32 size) {
    switch (size) {
    case 1: return writePort(address, u8(value));
    case 2: return writePort(address, u16(value));
    case 4: return writePort(address, u32(value));
    case 8:
        writePort(address, u32(value));
        writePort(address + 4, u32(value >> 32));
    }
}

void map() {
    const auto handler = addrspaceRegisterHandlerTemplate(readPort, writePort);
    addrspace::mapHandler(handler, 0xf0, 0xf7);
}

#ifndef STRICT_MODE
#ifdef F355_NATIVE_CPU
void init(f355::Registers*) {}
#else
void init(f355::Registers* ctx) { timing.init(ctx); }
#endif

void reset(bool hard) {
    if (!hard) return;
    instructions.lines.fill({});
    operands.lines.fill({});
}

void invalidateInstructions() { instructions.invalidate(); }
void invalidateOperands() { operands.invalidate(); }

void save(Serializer& out) {
    out << instructions.lines << operands.lines << writeBackEnd << writeThroughEnd;
}

void load(Deserializer& in) {
    in >> instructions.lines >> operands.lines;
    if (in.version() >= Deserializer::V55) in >> writeBackEnd >> writeThroughEnd;
}
#else
void init(f355::Registers* ctx) { icache.init(ctx); ocache.init(ctx); }
void reset(bool hard) { icache.Reset(hard); ocache.Reset(hard); }
void invalidateInstructions() { icache.Invalidate(); }
void invalidateOperands() { ocache.Invalidate(); }
void save(Serializer& out) { icache.Serialize(out); ocache.Serialize(out); }
void load(Deserializer& in) { icache.Deserialize(in); ocache.Deserialize(in); }
#endif
} // namespace f355::arrays
