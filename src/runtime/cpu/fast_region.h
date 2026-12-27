// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "region.h"
#include "store_queues.h"
#include "fast_fp.h"
#include "onchip.h"
#include <algorithm>
#include <array>
#include <limits>

namespace f355::cpu::fast {
using region::u16;
using region::u32;
using region::u64;
using s32 = std::int32_t;
using s64 = std::int64_t;
using region::Pipeline;
using region::Transition;
using region::Control;
using region::Result;

inline u32 sext(u32 value, unsigned bits) {
    const u32 sign = 1u << (bits-1);
    return ((value & (2*sign-1)) ^ sign) - sign;
}
inline std::int64_t signed32(u32 value) {
    return value < 0x80000000u ? value : std::int64_t(value) - 0x100000000ll;
}

// References into the active CPU. FR and XF are physical arrays. FRCHG
// exchanges their contents, so existing aliases survive a bank switch.
struct Registers {
    struct { u32& l; u32& h; } mac;
    u32* r_bank;
    u32& gbr;
    u32& ssr;
    u32& spc;
    u32& sgr;
    u32& dbr;
    u32& vbr;
    u32& statusBits;
    u32& fpul;
    u32& fpscr;
    u32& oldFpscr;
    float* fr;
    float* xf;

    u32 status() const { return statusBits & 0x700083f2u; }
    u32 q() const { return (statusBits >> 8) & 1; }
    u32 m() const { return (statusBits >> 9) & 1; }
    void division(u32 qBit, u32 mBit) {
        statusBits = (statusBits & ~0x300u) | (qBit << 8) | (mBit << 9);
    }
    bool disabled() const { return (statusBits & 0x8000u) != 0; }
    bool singleArithmetic() const { return (fpscr & 0x80002u) == 0; }
    bool wide() const { return (fpscr & 0x100000u) != 0; }
    bool denormalsZero() const { return (fpscr & 0x40000u) != 0; }
    FloatBits<u32> fr_hex(unsigned n) const { return {fr+n}; }
    FloatBits<u64> dr_hex(unsigned n) const { return {fr+2*n}; }
    FloatBits<u64> xd_hex(unsigned n) const { return {xf+2*n}; }

    // These two instructions never change rounding or denormal handling.
    // The caller has already installed the current modes on the CPU thread.
    void toggleFp(u32 mask) {
        fpscr ^= mask;
        if ((fpscr ^ oldFpscr) & 0x200000u)
            std::swap_ranges(fr, fr+16, xf);
        oldFpscr = fpscr;
    }
};

struct Devices {
    onChip::Storage& local;
    bool enabled, oix;
    u64 (*read)(u32, u32);
    void (*write)(u32, u64, u32);
};

// Timing is fixed for the lifetime of a generated unit. Query the backend
// only when building a plan, or to charge PREF after a device callback.
using Issue = Transition (*)(Pipeline, u16);
struct Context : region::Context {
    Registers regs;
    Devices io;
    std::uint8_t* queues;
    unsigned area;
    int ratio;
    Issue issue;
    void* device;
    void (*flush)(void*, u32, Pipeline&);
    bool checked = false, rejected = false;
    u32 delayed = 0;

    void prefetch(u32 address, u16 opcode) {
        pc += 2;
        if (storeQueue::contains(address)) flush(device, address, pipeline);
        auto cost = issue(pipeline, opcode);
        cost.cycles *= ratio;
        charge(cost, 1);
    }
};
using Handler = u32 (*)(Context&, u32, u64);

struct State : region::State {
    u32& macl;
    const u32 area;
    Registers& cpu;
    explicit State(Context& c) : region::State(c), macl(c.regs.mac.l), area(c.area), cpu(c.regs) {}
};

struct Memory : region::Ram {
    Context& machine;
    Memory(Context& c, u32 begin, u32 end) : Ram{c, begin, end}, machine(c) {}
    bool allowed(u32 address, u32 size) const {
        return Ram::allowed(address, size) ||
               (size == 4 && !(address & 3) && storeQueue::contains(address));
    }
    u32 read(u32 address, u32 size) const {
        if (!storeQueue::contains(address)) return Ram::read(address, size);
        u32 value;
        std::memcpy(&value, machine.queues + (address & 63), sizeof(value));
        return value;
    }
    void write(u32 address, u32 value, u32 size) {
        if (!storeQueue::contains(address)) return Ram::write(address, value, size);
        std::memcpy(machine.queues + (address & 63), &value, sizeof(value));
    }
    bool allowedTransfer(u32 address, u32 size) const {
        if (size != 4 && size != 8) return false;
        if (storeQueue::contains(address)) return !(address & 3);
        return Ram::allowed(address, 4) && (size == 4 || Ram::allowed(address+4, 4));
    }
    // The SH-4 host masks only the starting queue address. The upper word
    // at offset 60 aliases XF0. Express that explicitly without overrunning
    // either queue or depending on the enclosing CPU layout.
    u64 readTransfer(u32 address, u32 size) const {
        const u32 low = read(address, 4);
        if (size == 4) return low;
        const u32 high = storeQueue::contains(address) && (address & 63) == 60
            ? u32(FloatBits<u32>{machine.regs.xf}) : read(address+4, 4);
        return low | (u64(high) << 32);
    }
    void writeTransfer(u32 address, u64 value, u32 size) {
        write(address, u32(value), 4);
        if (size == 4) return;
        if (storeQueue::contains(address) && (address & 63) == 60)
            FloatBits<u32>{machine.regs.xf} = u32(value >> 32);
        else write(address+4, u32(value >> 32), 4);
    }
};

struct OnChipMemory : Memory {
    using Memory::Memory;
    bool allowed(u32 address, u32 size) const {
        if (!onChip::contains(address)) return Memory::allowed(address, size);
        return (size == 1 || size == 2 || size == 4) && !(address & (size-1)) && machine.io.enabled;
    }
    u32 read(u32 address, u32 size) const {
        if (!onChip::contains(address)) return Memory::read(address, size);
        const auto& io = machine.io;
        return onChip::read(io.local, address, size, io.enabled, io.oix);
    }
    void write(u32 address, u32 value, u32 size) {
        if (!onChip::contains(address)) return Memory::write(address, value, size);
        const auto& io = machine.io;
        onChip::write(io.local, address, value, size, io.enabled, io.oix);
    }
};

inline bool deviceAlias(u32 address) {
    const auto page = address >> 29;
    return page == 0 || page == 4 || page == 5;
}

struct VramMemory : Memory {
    using Memory::Memory;
    static bool vram32(u32 address) {
        return deviceAlias(address) && (address & 0x1f000000u) == 0x05000000u;
    }
    bool allowed(u32 address, u32 size) const {
        if (!vram32(address)) return Memory::allowed(address, size);
        return (size == 2 || size == 4) && !(address & (size-1));
    }
    u32 read(u32 address, u32 size) const {
        if (!vram32(address)) return Memory::read(address, size);
        return u32(machine.io.read(address, size));
    }
    void write(u32 address, u32 value, u32 size) {
        if (!vram32(address)) return Memory::write(address, value, size);
        machine.io.write(address, value, size);
    }
};

struct PollMemory : Memory {
    using Memory::Memory;
    static bool status(u32 address, u32 size) {
        return size == 4 && deviceAlias(address) && (address & 0x1fffffffu) == 0x005f6900u;
    }
    bool allowed(u32 address, u32 size) const {
        return status(address, size) || Memory::allowed(address, size);
    }
    u32 read(u32 address, u32 size) const {
        if (!status(address, size)) return Memory::read(address, size);
        return u32(machine.io.read(address, size));
    }
};

// Store the memory-op delta for each prefix. Negative counters occur after
// wraparound. Values below -N or above 3 have the same costs as the endpoints.
template<std::size_t N>
struct CyclePlan {
    using Row = std::array<Transition, N+1>;
    std::array<std::array<Row, N+4>, 6> states{};
    CyclePlan(const u16 (&ops)[N], Issue issue) {
        for (int unit = 0; unit < 6; ++unit) {
            for (int m = -int(N); m <= 3; ++m) {
                auto& row = states[unit][m+N];
                row[0] = {0, {unit, 0}};
                Pipeline state{unit, m};
                for (std::size_t i = 0; i < N; ++i) {
                    auto cost = issue(state, ops[i]);
                    state = cost.next;
                    row[i+1] = {row[i].cycles + cost.cycles, {state.unit, state.memoryOps-m}};
                }
            }
        }
    }
    const Row& row(const Pipeline& state) const {
        const int m = state.memoryOps < -int(N) ? -int(N) : state.memoryOps > 3 ? 3 : state.memoryOps;
        return states[state.unit][m+N];
    }
};

template<std::size_t N>
struct Block {
    Context& ctx;
    u32 pc;
    const typename CyclePlan<N>::Row& timing;
    Block(Context& c, const CyclePlan<N>& plan) : ctx(c), pc(c.pc), timing(plan.row(c.pipeline)) {}

    bool matches(const u16 (&code)[N]) const {
        ctx.checked = true;
        const u32 offset = pc & (mainRamSize-1);
        return inMainRam(pc) && !(pc & 1) && offset <= mainRamSize - sizeof(code) &&
               std::memcmp(ctx.ram + offset, code, sizeof(code)) == 0;
    }
    u32 commit(u32 count) {
        auto cost = timing[count];
        cost.next.memoryOps = int(u32(ctx.pipeline.memoryOps) + u32(cost.next.memoryOps));
        cost.cycles *= ctx.ratio;
        ctx.charge(cost, count);
        ctx.pc = pc + 2*count;
        return count;
    }
    u32 sideExit(u32 count) {
        ctx.rejected = true;
        return commit(count);
    }
};
} // namespace f355::cpu::fast
