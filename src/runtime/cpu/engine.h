// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "dispatch.h"
#include "guarded.h"
#include "timing.h"

namespace f355::cpu::guarded {
// One CPU thread. The caller supplies the device side of the bus and
// observes trace events. Register and RAM operations use the live view.
struct Services {
    virtual void fetched(u32 pc, u16 opcode, bool slot) = 0;
    virtual bool eligible() = 0;
    virtual void record(u32 site, bool call) = 0;
    virtual void statusChanged() = 0;
    virtual void fpChanged() = 0;
    virtual void bios() = 0;
    virtual void trap(u32 offset) = 0;
    virtual void loadTlb() = 0;
    virtual void fault(u32 site, bool slot, bool rte) = 0;
    virtual void stop(const char*, u32 pc, u16 opcode, bool fetched) = 0;
    virtual void slot(bool rte) = 0;
    virtual void batch(const fast::Totals&, u32 steps) = 0;
protected:
    ~Services() = default;
};

struct Device {
    fast::Context& cpu;
    Services& ports;
    bool direct, enabled;
    bool inSlot = false, returning = false;

    Context view(Backend& b) {
        return {b, cpu.r, cpu.pc, cpu.pr, cpu.condition, cpu.cycle_counter, cpu.ram, cpu.regs, direct};
    }
    u32 run(u32 budget, bool linked, u32& done);
};

inline void installStatus(fast::Context& c, u32 value) {
    c.regs.statusBits = value & 0x700083f2u;
    c.condition = value & 1;
}
} // namespace f355::cpu::guarded
