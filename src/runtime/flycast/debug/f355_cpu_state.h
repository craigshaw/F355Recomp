// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "hw/sh4/sh4_if.h"
#include <cstdint>

// Types shared by the generated operations, fast paths and research AOT.
namespace f355aot {
struct State {
    u32* r;
    u32& pr;
    u32& macl;
    u32 pc; // PC after the original instruction fetch
    Sh4Context& ctx;
    explicit State(Sh4Context& c):r(c.r),pr(c.pr),macl(c.mac.l),pc(c.pc),ctx(c) {}
    u32 t() const { return ctx.sr.T; }
    void set_t(bool value) { ctx.sr.T=value; }
};
enum class Result { Applied, Memory, Delay, FpMode, FpSpecial };
struct Memory {
    bool shadow;
    bool written = false;
    u32 address = 0, value = 0, width = 0;
    u32 valueHigh = 0;
    u32 checkedAddress = 0;
    bool allowed(u32 addr, u32 size);
    u32 read(u32 addr, u32 size) const;
    void write(u32 addr, u32 data, u32 size);
    u64 readWide(u32 addr) const;
    void writeWide(u32 addr,u64 data);
};
inline u32 sext(u32 value, unsigned bits) {
    const u32 mask=(1u<<bits)-1, sign=1u<<(bits-1);
    return ((value&mask)^sign)-sign;
}
inline int64_t signed32(u32 value) { return value<0x80000000u ? int64_t(value) : int64_t(value)-0x100000000ll; }
using Function = Result(*)(State&, Memory&, bool);
// target/return address are latched before the delay slot. Calls commit PR
// after the slot, matching the accepted execution contract.
struct Control { u32 target; bool taken, delay, call, ret; };
} // namespace f355aot
