// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone SH-4 timer register, scheduler and snapshot adapter.
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#endif
#include "f355_device.h"
#include "../../cpu/timers.h"
#ifndef F355_MACHINE
#include "hw/sh4/sh4_interrupts.h"
#include "hw/sh4/sh4_mmr.h"
#include "hw/sh4/sh4_sched.h"
#endif
#ifdef F355_MACHINE
#include "../../machine/records.h"
#else
#include "serialize.h"
#endif

#ifdef F355_NATIVE_DEVICES
#include "f355_control_registers.h"
#include "../../cpu/ports.h"
using TimerBank = f355::control::Timers;
#else
TMURegisters tmu;
using TimerBank = TMURegisters;
#endif
// Older snapshots carry these three deadlines in the main scheduler stream.
int tmu_sched[3] = {-1, -1, -1};

namespace {
constexpr InterruptID lines[] = {sh4_TMU0_TUNI0, sh4_TMU1_TUNI1, sh4_TMU2_TUNI2};
struct TimerBus {
    u64 now() const {
        // A counter read can occur between scheduler slices.
        return sh4_sched_now64() + SH4_TIMESLICE - f355::device::cycles();
    }
    void request(unsigned ch, int cycles) { sh4_sched_request(tmu_sched[ch], cycles); }
    void pending(unsigned ch, bool high) { InterruptPend(lines[ch], high); }
    void enabled(unsigned ch, bool on) { InterruptMask(lines[ch], on); }
};
TimerBus bus;
f355::cpu::TimerUnit<TimerBus> timers(TMU, bus, SH4_MAIN_CLOCK);

int tick(int channel, int, int, void*) {
    timers.tick(channel);
    return 0; // The counter has already set its next deadline.
}

#ifndef F355_NATIVE_DEVICES
template<unsigned Channel>
void installChannel(TMURegisters& bank) {
    constexpr u32 offset = Channel * 12;
    bank.setRW<TMU_TCOR0_addr + offset>();
    bank.setHandlers<TMU_TCNT0_addr + offset>(
        +[](u32) -> u32 { return timers.readCounter(Channel); },
        +[](u32, u32 value) { timers.writeCounter(Channel, value); });
    bank.setWriteHandler<TMU_TCR0_addr + offset>(
        +[](u32, u16 value) { timers.writeControl(Channel, value); });
}
#endif
} // namespace

#ifdef F355_NATIVE_DEVICES
u32 TimerBank::transfer(u32 address, unsigned width, bool writing, u32 value) {
    return cpu::ports::timer(timers, TMU, address, width, writing, value);
}
#endif

void TimerBank::init() {
#ifndef F355_NATIVE_DEVICES
    super::init();
    setRW<TMU_TOCR_addr, u8, 1>();
    setWriteHandler<TMU_TSTR_addr>(+[](u32, u8 value) { timers.writeStart(value); });
    installChannel<0>(*this);
    installChannel<1>(*this);
    installChannel<2>(*this);
    // The Dreamcast host has no external capture source.
    setHandlers<TMU_TCPR2_addr>(+[](u32) -> u32 { return 0; }, +[](u32, u32) {});
#endif
    for (int i = 0; i < 3; ++i) tmu_sched[i] = sh4_sched_register(i, tick);
    reset();
}

void TimerBank::reset() { timers.reset(); }

void TimerBank::term() {
    for (int& id : tmu_sched) {
        sh4_sched_unregister(id);
        id = -1;
    }
}

void TimerBank::serialize(Serializer& ser) {
    const auto& s = timers.state;
    ser << s.shift << s.mask << s.mode << s.base;
    for (int id : tmu_sched) sh4_sched_serialize(ser, id);
}

void TimerBank::deserialize(Deserializer& deser) {
    auto& s = timers.state;
    deser >> s.shift;
    deser.skip(sizeof(u32) * 3, Deserializer::V58);
    deser >> s.mask >> s.mode;
    deser.skip(sizeof(u32) * 3, Deserializer::V58);
    deser >> s.base;
    if (deser.version() >= Deserializer::V58)
        for (int id : tmu_sched) sh4_sched_deserialize(deser, id);
}
