// SPDX-License-Identifier: GPL-2.0-or-later
// Offline console serial events and V59 records. See pinned Flycast serial.cpp.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#endif
#include "f355_serial.h"
#include "../../cpu/serial.h"
#ifndef F355_MACHINE
#include "hw/sh4/sh4_mmr.h"
#include "hw/sh4/sh4_sched.h"
#include "hw/sh4/sh4_interrupts.h"
#endif
#ifdef F355_MACHINE
#include "../../machine/records.h"
#else
#include "serialize.h"
#endif

namespace f355::serial {
namespace {
struct Bus {
    int send = -1, brk = -1;
    void schedule(int cycles) { sh4_sched_request(send, cycles); }
    void cancelBreak() { sh4_sched_request(brk, -1); }
    void line(bool asserted, int period) {
        if (asserted != sh4_sched_is_scheduled(brk))
            sh4_sched_request(brk, asserted ? period : -1);
    }
    void interrupts(u32 status, u32 control) {
        InterruptPend(sh4_SCIF_TXI, (status & 0x20) != 0);
        InterruptMask(sh4_SCIF_TXI, (control & 0x80) != 0);
        InterruptPend(sh4_SCIF_RXI, (status & 3) != 0);
        InterruptMask(sh4_SCIF_RXI, (control & 0x40) != 0);
        InterruptPend(sh4_SCIF_BRI, (status & 0x10) != 0);
        InterruptMask(sh4_SCIF_BRI, (control & 0x48) != 0);
        InterruptPend(sh4_SCIF_ERI, (status & 0x8c) != 0);
        InterruptMask(sh4_SCIF_ERI, (control & 0x48) != 0);
    }
} bus;
cpu::Serial<Bus> port{SCIF, bus, SH4_MAIN_CLOCK};
int tick(int tag, int, int, void*) { return tag == 0 ? port.tick() : 0; }
}

void init() {
    bus.send = sh4_sched_register(0, tick);
    bus.brk = sh4_sched_register(1, tick);
    reset();
}
void reset() { port.reset(); }
void term() {
    sh4_sched_unregister(bus.send);
    sh4_sched_unregister(bus.brk);
    bus = {};
}
u32 read(u32 addr, unsigned width) { return port.read(addr, width); }
void write(u32 addr, unsigned width, u32 value) { port.write(addr, width, value); }

void save(Serializer& out) {
    sh4_sched_serialize(out, bus.send);
    sh4_sched_serialize(out, bus.brk);
    out << port.observed;
    for (auto* fifo : {&port.tx, &port.rx}) {
        out << int(fifo->size());
        for (u8 byte : *fifo) out << byte;
    }
    out << port.sending;
}
void load(Deserializer& in, bool restorePeriod) {
    sh4_sched_deserialize(in, bus.send);
    sh4_sched_deserialize(in, bus.brk);
    in >> port.observed;
    for (auto* fifo : {&port.tx, &port.rx}) {
        int count;
        in >> count;
        if (unsigned(count) > 16) throw f355::Error("Invalid serial FIFO");
        fifo->resize(count);
        for (auto& byte : *fifo) in >> byte;
    }
    in >> port.sending;
    SCIF[1] &= 255;
    // A native snapshot already contains both absolute deadlines. Re-arming
    // here would change the CPU countdown before the clock anchor is restored.
    if (restorePeriod) bus.schedule(port.period());
}
} // namespace f355::serial
