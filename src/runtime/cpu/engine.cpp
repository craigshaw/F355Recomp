// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine.h"
#include <stdexcept>

namespace f355::cpu::guarded {
u32 Device::run(u32 budget, bool linked, u32& done) {
    Backend backend{*this};
    auto ctx = view(backend);
    Execution execution{ctx, budget, linked, done};
    struct Publish {
        u32& done;
        const Execution& execution;
        ~Publish() { done = execution.done; }
    } publish{done, execution};
    return generatedDispatch(execution);
}

u16 Backend::fetch() {
    auto& c = device.cpu;
    const u32 pc = c.pc;
    u16 op;
    if (!readOpcode(c.ram, pc, op)) stop("invalid_instruction_address", pc, 0, false);
    c.pc += 2;
    device.ports.fetched(pc, op, device.inSlot);
    return op;
}
void Backend::charge(u16 opcode) {
    auto& c = device.cpu;
    auto cost = timing::issue(c.pipeline, opcode);
    cost.cycles *= c.ratio;
    c.charge(cost, 1);
}
bool Backend::eligible() { return device.ports.eligible(); }
bool Backend::fastEnabled() { return device.enabled; }
u32 Backend::fast(u32 budget, u64 remaining) {
    if (!device.enabled) return 0;
    fast::Totals totals;
    totals.lastMemory = device.cpu.pipeline.memoryOps;
    const u32 steps = fast::dispatch(device.cpu, budget, remaining, totals);
    counts.native += totals.slots;
    device.ports.batch(totals, steps);
    return steps;
}

void Backend::delay(bool rte) {
    struct Scope {
        Device& d;
        ~Scope() { d.inSlot = d.returning = false; }
    } scope{device};
    device.inSlot = true;
    device.returning = rte;
    auto& c = device.cpu;
    const u16 op = fetch();
    // RTE latches the slot under the old bank and executes under SSR.
    // Bank switching follows the commit of the latched return target.
    if (rte) installStatus(c, c.regs.ssr);
    if (c.regs.disabled() && timing::opcodes[op].floating) disabled(c.pc-2);
    if (counts.native >= counts.limit) stop("instruction_limit", c.pc-2, op, true);
    auto ctx = device.view(*this);
    if (!generatedSlot(ctx, op)) stop("delay_slot_declined", c.pc-2, op, true);
    ++counts.native;
    charge(op);
    device.ports.slot(rte);
}
void Backend::record(u32 site, bool call) { device.ports.record(site, call); }
void Backend::updateStatus() { device.ports.statusChanged(); }
void Backend::setStatus(u32 value) {
    installStatus(device.cpu, value);
    updateStatus();
}
void Backend::updateFp() { device.ports.fpChanged(); }
void Backend::bios() { device.ports.bios(); }
void Backend::trap(u32 offset) { device.ports.trap(offset); }
void Backend::loadTlb() { device.ports.loadTlb(); }
void Backend::flush(u32 address) {
    auto& cpu = device.cpu;
    cpu.flush(cpu.device, address, cpu.pipeline);
}
bool Backend::localEnabled() { return device.cpu.io.enabled; }
u64 Backend::read(u32 address, u32 size) {
    auto& c = device.cpu;
    if (storeQueue::contains(address))
        return fast::Memory(c, 0, 0).readTransfer(address, size);
    return c.io.read(address, size);
}
void Backend::write(u32 address, u64 value, u32 size) {
    auto& c = device.cpu;
    if (storeQueue::contains(address))
        return fast::Memory(c, 0, 0).writeTransfer(address, value, size);
    c.io.write(address, value, size);
}
void Backend::disabled(u32 site) {
    device.ports.fault(site, device.inSlot, device.returning);
    throw std::logic_error("Fault handler returned");
}
void Backend::stop(const char* reason, u32 pc, u16 opcode, bool fetched) {
    device.ports.stop(reason, pc, opcode, fetched);
    throw std::logic_error("Stop handler returned");
}
} // namespace f355::cpu::guarded
