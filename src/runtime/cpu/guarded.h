// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "fast_region.h"

// The graph owns fetch guards, retirement, linking and delayed transfers.
// Borrow the same live register banks as the driving regions. Device and
// exception effects, including the pipeline, stay on the executor thread.
namespace f355::cpu::guarded {
using region::u16;
using region::u32;
using region::u64;
using region::Result;
using region::Control;
using fast::sext;
using fast::signed32;

struct Counters {
    u64 &native, &limit, &stale, &declined, &budgets, &deadlines;
    u64 &reads, &writes, &controlReads, &controlWrites, &dispatches, &directLinks;
};
extern const Counters counts;

struct Device;
struct Backend {
    Device& device;
    u16 fetch();
    void charge(u16 opcode);
    bool eligible();
    u32 fast(u32 budget, u64 remaining);
    bool fastEnabled();
    void delay(bool rte);
    void record(u32 site, bool call);
    void updateStatus();
    void setStatus(u32 value);
    void updateFp();
    void bios();
    void trap(u32 offset);
    void loadTlb();
    void flush(u32 address);
    bool localEnabled();
    u64 read(u32 address, u32 size);
    void write(u32 address, u64 value, u32 size);
    template<u16 opcode> bool floating();
    [[noreturn]] void disabled(u32 site);
    [[noreturn]] void stop(const char* reason, u32 pc, u16 opcode, bool fetched);
};

struct Context {
    Backend& backend;
    u32* r;
    u32 &pc, &pr, &condition;
    int& cycle_counter;
    std::uint8_t* ram;
    fast::Registers regs;
    bool direct;
};

struct State {
    u32* r;
    u32 &pr, &macl;
    u32 pc;
    fast::Registers& cpu;
    Context& ctx;
    explicit State(Context& c) : r(c.r), pr(c.pr), macl(c.regs.mac.l),
        pc(c.pc), cpu(c.regs), ctx(c) {}
    u32 t() const { return ctx.condition; }
    void set_t(bool value) { ctx.condition = value; }
    void requireFp() const { if (cpu.disabled()) ctx.backend.disabled(pc-2); }
};

struct Memory {
    Context& ctx;
    bool controlWritten = false;

    bool control(u32 address, u32 size) const {
        if (ctx.direct || (address & (size-1))) return false;
        if (storeQueue::contains(address) || (address >= 0xf0000000u && address < 0xf8000000u))
            return size == 4;
        if (address >= 0xff000000u) return true;
        const u32 physical = address & 0x1fffffffu;
        if (fast::deviceAlias(address) && (physical < 0x01000000u ||
            (physical >= 0x04000000u && physical < 0x06000000u) ||
            (physical >= 0x10000000u && physical < 0x14000000u))) return true;
        return onChip::contains(address) && ctx.backend.localEnabled();
    }
    bool allowed(u32 address, u32 size) const {
        return (size == 1 || size == 2 || size == 4) &&
               (ramAccess(address, size) || control(address, size));
    }
    bool allowedTransfer(u32 address, u32 size) const {
        if (size != 4 && size != 8) return false;
        if (inMainRam(address)) return ramAccess(address, size);
        if (!ctx.direct && storeQueue::contains(address)) return !(address & 3);
        return allowed(address, 4) && (size == 4 || allowed(address+4, 4));
    }
    // Callers validate the entire span before touching counters or memory.
    // A queue fill cannot change the mapping. Other device writes require
    // a fresh eligibility check before the next instruction.
    u64 readTransfer(u32 address, u32 size) const {
        const unsigned words = size == 8 ? 2 : 1;
        counts.reads += words;
        if (inMainRam(address)) {
            u64 value = 0;
            std::memcpy(&value, ctx.ram + (address & (mainRamSize-1)), size);
            return value;
        }
        counts.controlReads += words;
        return ctx.backend.read(address, size);
    }
    void writeTransfer(u32 address, u64 value, u32 size) {
        const unsigned words = size == 8 ? 2 : 1;
        counts.writes += words;
        if (inMainRam(address)) {
            std::memcpy(ctx.ram + (address & (mainRamSize-1)), &value, size);
            return;
        }
        counts.controlWrites += words;
        if (!storeQueue::contains(address)) controlWritten = true;
        ctx.backend.write(address, value, size);
    }
    u32 read(u32 address, u32 size) const { return u32(readTransfer(address, size)); }
    void write(u32 address, u32 value, u32 size) { writeTransfer(address, value, size); }
};

inline bool canonical(u32 pc) { return inMainRam(pc); }
struct Execution;
bool variant(Execution&, u16);
bool contains(u32);
bool admittedCall(u32, u32);
extern const char* identity;
u32 generatedDispatch(Execution&);
bool generatedSlot(Context&, u16);

struct Execution {
    Context& ctx;
    u32 budget;
    bool linked;
    u32 done = 0;

    u32 fast() {
        if (done >= budget) return 0;
        const u32 n = ctx.backend.fast(budget-done,
            counts.native < counts.limit ? counts.limit-counts.native : 0);
        counts.native += n;
        done += n;
        return n;
    }
    bool fetch(u16 expected) {
        if (done >= budget) { ++counts.budgets; return false; }
        if (done && ctx.cycle_counter <= 0) { ++counts.deadlines; return false; }
        if (counts.native >= counts.limit)
            ctx.backend.stop("instruction_limit", ctx.pc, expected, false);
        const u16 actual = ctx.backend.fetch();
        if (actual == expected) return true;
        if (variant(*this, actual)) return false;
        ++counts.stale;
        ctx.backend.stop("changed_opcode", ctx.pc-2, actual, true);
    }
    void retire(u16 opcode) {
        ++counts.native;
        ctx.backend.charge(opcode);
        ++done;
    }
    // Resolve each operation at compile time, even outside an inlined block.
    template<auto operation> bool apply(u16 opcode) {
        State state(ctx);
        Memory memory{ctx};
        if (operation(state, memory, false) != Result::Applied) {
            ++counts.declined;
            ctx.backend.stop("operation_declined", ctx.pc-2, opcode, true);
        }
        retire(opcode);
        return !memory.controlWritten || ctx.backend.eligible();
    }
    template<auto operation> bool step(u16 opcode) {
        return fetch(opcode) && apply<operation>(opcode);
    }
    template<auto operation> bool branch(u16 opcode) {
        if (!fetch(opcode)) return false;
        const Control flow = operation(State(ctx));
        const u32 site = ctx.pc-2;
        if (flow.call && !admittedCall(site & 0x1fffffffu, flow.target))
            ctx.backend.stop("unadmitted_call_target", site, opcode, true);
        const u32 link = ctx.pc+2;
        if (flow.taken && flow.delay) ctx.backend.delay(false);
        if (flow.taken) ctx.pc = flow.target;
        if (flow.call) ctx.pr = link;
        if (flow.call || flow.ret) ctx.backend.record(site, flow.call);
        retire(opcode);
        return ctx.backend.eligible();
    }
    bool rte() {
        if (!fetch(0x002b)) return false;
        const u32 site = ctx.pc-2, target = ctx.regs.spc;
        ctx.backend.delay(true);
        ctx.pc = target;
        ctx.backend.updateStatus();
        ctx.backend.record(site, false);
        retire(0x002b);
        return ctx.backend.eligible();
    }
};
} // namespace f355::cpu::guarded
