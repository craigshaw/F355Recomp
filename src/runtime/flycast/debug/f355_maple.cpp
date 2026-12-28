// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone Maple register and scheduler adapter. F355 routes completion
// through Holly and preserves the queue and deadline across quick saves.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../input/wheel_command.h"
#include "../../machine/holly.h"
#endif
#include "f355_device.h"
#include "../../maple/transport.h"
#include "f355_menu.h"
#include "f355_accessories.h"
#ifdef F355_NATIVE_DEVICES
#include "../../app/snapshot_stream.h"
#else
#ifdef F355_MACHINE
#include "../../machine/records.h"
#else
#include "serialize.h"
#endif
#endif
#include "f355_system_bus.h"
#ifndef F355_MACHINE
#include "hw/maple/maple_if.h"
#include "hw/maple/maple_cfg.h"
#include "hw/holly/holly_intc.h"
#include "hw/holly/sb.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_sched.h"
#endif

#ifdef F355_NATIVE_DEVICES
static f355::PadSample localInput[4];
#else
std::shared_ptr<maple_device> MapleDevices[MAPLE_PORTS][6];
#endif
int maple_schid = -1;
bool maple_ddt_pending_reset = false;
bool SDCKBOccupied = false;
f355::maple::Queue mapleDmaOut;

namespace {
namespace bus = f355::maple;
static_assert(SH4_MAIN_CLOCK == bus::clockHz);
bus::Traffic traffic;

int deliver(int, int, int, void*) {
    const bool enabled = (SB_MDEN & 1) != 0;
    try {
        bus::complete(f355::device::ram(), mapleDmaOut, enabled, traffic);
    } catch (const std::exception& e) {
        throw f355::Error(e.what());
    }
    SB_MDST = 0;
#ifdef F355_MACHINE
    f355::wheel::steering.complete(enabled);
    if (enabled) f355menu::mapleDelivery(traffic.lists);
#endif
    if (enabled) asic_RaiseInterrupt(holly_MAPLE_DMA);
    return 0;
}

u32 transfer(u32 slot, const u32* request, u32 bytes, u32* reply) {
#ifdef F355_NATIVE_DEVICES
    if (slot == 1 && bus::wheelProbe() == bus::PortA::padVib)
        return bus::vibration(request, bytes, reply);
    return slot == bus::pad ? f355::accessories::controller(request, bytes, reply)
                            : f355::accessories::card(slot, request, bytes, reply);
#else
    const auto& device = MapleDevices[0][slot];
    if (!device || device->get_device_type() != (slot == bus::pad ? MDT_SegaController : MDT_SegaVMU))
        throw f355::Error("Expected F355 controller and cards on port A");
    return device->RawDma(request, bytes, reply);
#endif
}

void start() {
    if (RAM_SIZE != bus::ramSize || SB_MMSEL != 1 || SDCKBOccupied || SB_MDST)
        throw f355::Error("Unsupported F355 Maple DMA state");
    SB_MDST = 1;
    // Exactly one poll per list, including device discovery. The menu
    // handles live controls, recorded input and startup handoff here.
#ifdef F355_NATIVE_DEVICES
    f355menu::input(localInput);
#else
    f355menu::input(mapleInputState);
#endif
    try {
        const auto cycles = bus::submit(f355::device::ram(), SB_MDSTAR, mapleDmaOut, traffic,
                                        transfer, bus::wheelProbe());
        sh4_sched_request(maple_schid, cycles);
    } catch (const std::exception& e) {
        throw f355::Error(std::string(e.what()) + " (Maple list " + std::to_string(SB_MDSTAR) + ")");
    }
}

void trigger(u32, u32 data) {
    if (data & SB_MDEN & 1) start();
}
void enable(u32, u32 data) { SB_MDEN = data & 1; }
void clearTrigger(u32, u32 data) {
    if (data & 1) maple_ddt_pending_reset = false;
}
void protection(u32, u32 data) {
    if ((data >> 16) == 0x6155) SB_MDAPRO = data & 0x7f7f;
}
} // namespace

void maple_Init() {
    f355::bus::registers.bind<SB_MDST_addr>(nullptr, trigger);
    f355::bus::registers.bind<SB_MDEN_addr>(nullptr, enable);
    f355::bus::registers.bind<SB_MSHTCL_addr>(nullptr, clearTrigger);
    f355::bus::registers.bind<SB_MDAPRO_addr>(nullptr, protection, false);
    maple_schid = sh4_sched_register(0, deliver);
    traffic = {};
}

void maple_Reset(bool) {
    maple_ddt_pending_reset = SDCKBOccupied = false;
    mapleDmaOut.clear();
#ifdef F355_MACHINE
    f355::wheel::steering = {};
#endif
    SB_MDTSEL = SB_MDEN = SB_MDST = SB_MSHTCL = 0;
    SB_MSYS = 0x3a980000;
    SB_MDAPRO = 0x7f00;
    SB_MMSEL = 1;
}

void maple_vblank() {
    if (!(SB_MDEN & 1)) return;
    if (!SB_MDTSEL) maple_ddt_pending_reset = false;
    else if (!maple_ddt_pending_reset) {
        start();
        maple_ddt_pending_reset = (SB_MSYS & 0x1000) != 0;
    }
}

void maple_Term() {
#ifndef F355_NATIVE_DEVICES
    mcfg_DestroyDevices();
#endif
    sh4_sched_unregister(maple_schid);
    maple_schid = -1;
}

#ifdef F355_NATIVE_DEVICES
namespace f355::accessories {
// V59 stores reply lengths in words. The typed serializer copies whole words.
// No card contents live in this record. Each attached device adds player 0.
constexpr auto topology = [] {
    std::array<u8, 27> bytes{};
    unsigned i = 0;
    for (unsigned socket = 0; socket < 24; ++socket) {
        if (socket <= 1 || socket == maple::pad) {
            bytes[i++] = socket == maple::pad ? MDT_SegaController : MDT_SegaVMU;
            bytes[i++] = 0;
        } else bytes[i++] = MDT_None;
    }
    return bytes;
}();
void save(snapshot::Writer& out) {
    if (maple::wheelProbe() != maple::PortA::standard)
        throw f355::Error("Wheel checks cannot create pad snapshots");
    out << maple_ddt_pending_reset << false << u32(mapleDmaOut.size());
    for (auto& reply : mapleDmaOut) {
        out << reply.first << u32(reply.second.size());
        out.serialize(reply.second.data(), reply.second.size());
    }
    out << topology;
}
void load(snapshot::Reader& in) {
    if (maple::wheelProbe() != maple::PortA::standard)
        throw f355::Error("Wheel checks require a cold start");
    bool pending, occupied;
    u32 count;
    in >> pending >> occupied >> count;
    if (occupied || count > maple::maxDescriptors) throw f355::Error("Invalid Maple queue");
    maple::Queue queue;
    while (count--) {
        u32 address, words;
        in >> address >> words;
        if (!words || words > maple::maxWords) throw f355::Error("Invalid Maple response");
        maple::offset(address, words * sizeof(u32));
        queue.emplace_back(address, std::vector<u32>(words));
        in.deserialize(queue.back().second.data(), words);
    }
    std::array<u8, topology.size()> devices;
    in >> devices;
    if (devices != topology) throw f355::Error("Expected F355 controller and cards A1 and A2");
    mapleDmaOut.swap(queue);
    maple_ddt_pending_reset = pending;
}
} // namespace f355::accessories
#else
// Physical pad changes are handled by the Windows input source. The guest
// always sees the same controller and two profile cards, including on F12.
void maple_ReconnectDevices() {}
void maple_ReconnectDevice(int, int) {}
#endif

int f355MapleReport(FILE* out) {
    return fprintf(out,
        "\"native_maple\":{\"lists\":%llu,\"delivered\":%llu,\"aborted\":%llu,"
        "\"pad\":%llu,\"cards\":%llu,\"empty\":%llu,\"cycles\":%llu},",
        traffic.lists, traffic.delivered, traffic.aborted,
        traffic.controllers, traffic.cards, traffic.missing, traffic.cycles);
}
