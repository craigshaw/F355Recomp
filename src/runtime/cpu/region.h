// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "ram.h"

// A borrowed view of the integer state used by the first isolated regions.
// The caller owns the flat 16 MiB RAM and supplies the timing transitions.
namespace f355::cpu::region {
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

struct Pipeline { int unit, memoryOps; };
struct Transition { int cycles; Pipeline next; };
enum class Exit { Complete, Budget, Deadline, InstructionLimit, ChangedOpcode, CodeGuard, Unsupported };
enum class Result { Applied, Memory, Delay };
struct Control { u32 target; bool taken, delay, call, ret; };

struct Context {
    u32* r;
    u32& pc;
    u32& pr;
    u32& condition;
    int& cycle_counter;
    Pipeline& pipeline;
    std::uint8_t* ram;
    Exit exit = Exit::Complete;
    u32 retired = 0, slots = 0;

    void charge(const Transition& cost, u32 count) {
        cycle_counter -= cost.cycles;
        pipeline = cost.next;
        retired += count;
    }
};

// Operations see the post-fetch PC. A fast region advances that PC locally
// until it commits a prefix. All register writes affect the live bank.
struct State {
    u32* r;
    u32& pr;
    u32 pc;
    Context& ctx;
    explicit State(Context& c) : r(c.r), pr(c.pr), pc(c.pc), ctx(c) {}
    u32 t() const { return ctx.condition; }
    void set_t(bool v) { ctx.condition = v; }
};

struct Ram {
    Context& ctx;
    u32 first = 0, last = 0;
    bool allowed(u32 address, u32 size) const {
        const u32 physical = address & 0x1fffffff;
        return size <= 4 && ramAccess(address, size) &&
               (physical + size <= first || physical >= last);
    }
    u32 read(u32 address, u32 size) const {
        u32 value = 0;
        std::memcpy(&value, ctx.ram + (address & (mainRamSize-1)), size);
        return value;
    }
    void write(u32 address, u32 value, u32 size) {
        std::memcpy(ctx.ram + (address & (mainRamSize-1)), &value, size);
    }
};

template<class Clock>
struct Guarded {
    Context& ctx;
    const Clock& clock;
    u32 budget, done = 0;

    bool fetch(u16 expected) {
        u16 actual;
        if (done >= budget) ctx.exit = Exit::Budget;
        else if (done && ctx.cycle_counter <= 0) ctx.exit = Exit::Deadline;
        else if (!readOpcode(ctx.ram, ctx.pc, actual)) ctx.exit = Exit::Unsupported;
        else {
            ctx.pc += 2;
            if (actual == expected) return true;
            ctx.exit = Exit::ChangedOpcode;
        }
        return false;
    }
    bool retire(u16 opcode) {
        ctx.charge(clock.issue(ctx.pipeline, opcode), 1);
        ++done;
        return true;
    }
    template<bool Direct, class Operation>
    bool step(u16 opcode, Operation operation) {
        static_assert(Direct, "Device access requires a host adapter");
        if (!fetch(opcode)) return false;
        State s(ctx);
        Ram memory{ctx};
        if (operation(s, memory, false) != Result::Applied) {
            ctx.exit = Exit::Unsupported;
            return false;
        }
        return retire(opcode);
    }
    template<class Operation>
    bool branch(u16 opcode, Operation operation) {
        if (!fetch(opcode)) return false;
        const Control flow = operation(State(ctx));
        if (flow.delay || flow.call || flow.ret) {
            ctx.exit = Exit::Unsupported;
            return false;
        }
        if (flow.taken) ctx.pc = flow.target;
        return retire(opcode);
    }
};

} // namespace f355::cpu::region
