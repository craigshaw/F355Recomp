// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone adapter for the device ABI and state stream in the pinned
// Flycast hw/sh4/sh4_sched.cpp. Research builds keep the original scheduler.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../av/graphics.h"
#include "../../av/sound.h"
#include "f355_audio_dma.h"
#endif
#include "f355_device.h"
#include "../../cpu/scheduler.h"
#include "f355_audio_registers.h"
#ifndef F355_MACHINE
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_sched.h"
#endif
#ifdef F355_MACHINE
#include "../../machine/records.h"
#else
#include "serialize.h"
#endif
#include <cstdio>

#ifndef F355_MACHINE
namespace aica {
extern int aica_schid, dma_sched_id;
}
#endif
#ifdef F355_NATIVE_DEVICES
#include "f355_media.h"
#else
extern int gdrom_schid;
#endif
#ifdef F355_MACHINE
extern int maple_schid;
#else
extern int maple_schid, render_end_schid, vblank_schid;
#endif
extern int tmu_sched[3];

namespace {
f355::cpu::Scheduler scheduler(SH4_MAIN_CLOCK);
struct DeviceEvents { int sample, dma, end, blank; };
DeviceEvents deviceEvents() {
#ifdef F355_MACHINE
    return {f355::sound::sampleEvent(), f355::audio::dmaSlot,
            f355::graphics::endEvent(), f355::graphics::blankEvent()};
#else
    return {aica::aica_schid, aica::dma_sched_id, render_end_schid, vblank_schid};
#endif
}
}

#ifdef F355_NATIVE_DEVICES
namespace f355::offline {
namespace { int ids[count]; }
void reserve(Slot s) { ids[s] = scheduler.reserve(); }
void release(Slot s) { scheduler.release(ids[s]); }
void inactiveTimer(snapshot::Reader& in) {
    int tag;
    u32 start, end;
    in >> tag >> start >> end;
    if (tag || end != cpu::Scheduler::inactive)
        throw f355::Error("Unexpected active peripheral in offline snapshot");
}
} // namespace f355::offline
#endif

int sh4_sched_register(int tag, sh4_sched_callback* callback, void* data) {
    return scheduler.attach(tag, callback, data);
}
void sh4_sched_unregister(int id) {
    if (id != -1) scheduler.detach(id, f355::device::countdown());
}
u64 sh4_sched_now64() { return scheduler.now(f355::device::countdown()); }
void sh4_sched_request(int id, int cycles) { scheduler.request(id, cycles, f355::device::countdown()); }
bool sh4_sched_is_scheduled(int id) { return scheduler.scheduled(id); }
void sh4_sched_tick(int cycles) { scheduler.tick(cycles, f355::device::countdown()); }
void sh4_sched_ffts() { scheduler.refresh(f355::device::countdown()); }
void sh4_sched_reset(bool hard) {
    if (hard) scheduler.reset(f355::device::countdown());
}

void sh4_sched_serialize(Serializer& ser, int id) {
    const auto timer = scheduler.timer(id);
    ser << timer.tag << timer.start << timer.end;
}
void sh4_sched_deserialize(Deserializer& deser, int id) {
    f355::cpu::Scheduler::Timer timer;
    deser >> timer.tag >> timer.start >> timer.end;
    scheduler.restore(id, timer);
}

// The CPU context carries the countdown. Keep the paired absolute deadline
// and device records in their original order. Other devices, including
// F355 file DMA, save their own timer through the single-timer API above.
void sh4_sched_serialize(Serializer& ser) {
    const auto devices = deviceEvents();
    ser << scheduler.deadline();
    sh4_sched_serialize(ser, devices.sample);
    sh4_sched_serialize(ser, f355::audio::clockSlot);
#ifdef F355_NATIVE_DEVICES
    ser << 0 << f355::cpu::Scheduler::inactive << f355::cpu::Scheduler::inactive;
#else
    sh4_sched_serialize(ser, gdrom_schid);
#endif
    for (int id : {maple_schid, devices.dma, devices.end, devices.blank})
        sh4_sched_serialize(ser, id);
}
void sh4_sched_deserialize(Deserializer& deser) {
    const auto devices = deviceEvents();
    u64 deadline;
    deser >> deadline;
    scheduler.restoreDeadline(deadline);
    if (deser.version() >= Deserializer::V19 && deser.version() <= Deserializer::V31)
        deser.skip<u32>();
    sh4_sched_deserialize(deser, devices.sample);
    sh4_sched_deserialize(deser, f355::audio::clockSlot);
#ifdef F355_NATIVE_DEVICES
    f355::offline::inactiveTimer(deser);
#else
    sh4_sched_deserialize(deser, gdrom_schid);
#endif
    sh4_sched_deserialize(deser, maple_schid);
    sh4_sched_deserialize(deser, devices.dma);
    if (deser.version() < Deserializer::V58)
        for (int id : tmu_sched) sh4_sched_deserialize(deser, id);
    sh4_sched_deserialize(deser, devices.end);
    sh4_sched_deserialize(deser, devices.blank);
}

void f355SchedulerReport(FILE* out) {
    const auto& audit = scheduler.events();
    fprintf(out, ",\"scheduler\":{\"name\":\"f355\",\"callbacks\":%llu,\"last_cycle\":%llu,"
        "\"max_late\":%u,\"fingerprint\":\"%016llx\"}",
        audit.callbacks, audit.lastCycle, audit.maxLate, audit.fingerprint);
}
