// SPDX-License-Identifier: GPL-2.0-or-later
// F355QS02. Own the CPU/RAM layout and selection of device records. The
// host still prepares the renderer and sound processor around state loads.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../machine/holly.h"
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#include "../../presentation/aspect.h"
#include "../../av/graphics.h"
#include "../../av/sound.h"
#endif
#include "f355_snapshot.h"
#include "f355_machine.h"
#include "f355_arrays.h"
#include "f355_serial.h"
#include "f355_control_registers.h"
#include "f355_onchip.h"
#ifdef F355_MACHINE
#include "../../machine/records.h"
#else
#include "serialize.h"
#endif
#ifdef F355_NATIVE_DEVICES
#include "../../app/events.h"
#else
#include "emulator.h"
#endif
#ifndef F355_MACHINE
#include "hw/aica/aica_if.h"
#include "hw/holly/sb.h"
#endif
#ifdef F355_NATIVE_DEVICES
#include "f355_firmware.h"
#include "f355_media.h"
#include "f355_accessories.h"
#else
#ifndef F355_MACHINE
#include "hw/flashrom/nvmem.h"
#include "hw/gdrom/gdrom_if.h"
#include "hw/maple/maple_cfg.h"
#endif
#endif
#ifndef F355_MACHINE
#include "hw/pvr/pvr.h"
#include "hw/sh4/sh4_sched.h"
#include "hw/sh4/sh4_mmr.h"
#include "hw/sh4/sh4_interrupts.h"
#include "hw/sh4/modules/mmu.h"
#endif
#ifndef F355_NATIVE_DEVICES
#include "hw/mem/mem_watch.h"
#endif
#ifndef F355_MACHINE
#include "hw/arm7/arm7_rec.h"
#endif
#ifndef F355_NATIVE_DEVICES
#include "rend/CustomTexture.h"
#endif

void f355SaveDrive(Serializer&);
void f355LoadDrive(Deserializer&);

namespace f355::snapshot {
void importLegacy(Deserializer& in);

static void save(Serializer& out) {
    out << machine.capture();
    out.serialize(machine.ram(), cpu::mainRamSize);
    out << onChip::bytes << CCN << UBC << BSC << DMAC << CPG << RTC << INTC << TMU << SCI << SCIF;
#ifdef F355_NATIVE_DEVICES
    serial::save(out);
#else
    SCIFSerialPort::Instance().serialize(out);
#endif
    arrays::save(out);
    interrupts_serialize(out);
    sh4_sched_serialize(out);
#ifdef F355_NATIVE_DEVICES
    control::Timers::serialize(out);
    out << arrays::translation;
#else
    sh4::serialize2(out);
#endif
    f355SaveDrive(out);
#ifdef F355_NATIVE_DEVICES
    firmware::save(out);
    media::save(out);
    accessories::save(out);
#else
    nvmem::serialize(out);
    gdrom::serialize(out);
    mcfg_SerializeDevices(out);
#endif
    sb_serialize(out);
#ifdef F355_MACHINE
    sound::save(out);
#else
    aica::serialize(out);
#endif
#ifdef F355_MACHINE
    graphics::save(out);
#else
    pvr::serialize(out);
#endif
}

static void restoreDevices(Deserializer& in) {
    cpu::CpuImage image{};
    in >> image;
    machine.restore(image);
    in.deserialize(machine.ram(), cpu::mainRamSize);
    in >> onChip::bytes >> CCN >> UBC >> BSC >> DMAC >> CPG >> RTC >> INTC >> TMU >> SCI >> SCIF;
#ifdef F355_NATIVE_DEVICES
    serial::load(in, false);
#else
    SCIFSerialPort::Instance().deserialize(in);
#endif
    arrays::load(in);
    interrupts_deserialize(in);
    control::restore();
    sh4_sched_deserialize(in);
#ifdef F355_NATIVE_DEVICES
    control::Timers::deserialize(in);
    in >> arrays::translation;
#else
    sh4::deserialize2(in);
#endif
    f355LoadDrive(in);
#ifdef F355_NATIVE_DEVICES
    firmware::load(in);
    media::load(in);
    accessories::load(in);
#else
    nvmem::deserialize(in);
    gdrom::deserialize(in);
    mcfg_DeserializeDevices(in);
#endif
    sb_deserialize(in);
#ifdef F355_MACHINE
    sound::load(in);
#else
    aica::deserialize(in);
#endif
#ifdef F355_MACHINE
    graphics::load(in);
#else
    pvr::deserialize(in);
#endif
#ifndef F355_NATIVE_DEVICES
    setSqwHandler();
#endif
    sh4_sched_ffts();
}

static void restoreHardware(Deserializer& in, bool legacy) {
    // Invalidate renderer, ARM and device state before publishing new buffers.
#ifndef F355_NATIVE_DEVICES
    if (!custom_texture.preloaded()) {
        custom_texture.terminate();
        custom_texture.init();
    }
#endif
#ifdef F355_MACHINE
    sound::prepareLoad();
#elif FEAT_AREC == DYNAREC_JIT
    aica::arm::recompiler::flush();
#endif
#ifdef F355_NATIVE_DEVICES
    if (legacy) importLegacy(in);
    else restoreDevices(in);
    if (CCN_MMUCR.AT) throw f355::Error("Translated F355 snapshot");
#else
    mmu_flush_table();
    memwatch::unprotect();
    memwatch::reset();
    if (legacy) dc_deserialize(in);
    else restoreDevices(in);
    mmu_set_state();
    EventManager::event(Event::LoadState);
#endif
}

std::string capture(std::size_t limit) {
    Serializer size;
    save(size);
    if (size.size() >= limit) throw std::runtime_error("Snapshot too large");
    std::string bytes(size.size(), 0);
    Serializer out(bytes.data(), bytes.size());
    save(out);
    // Graphics reserves the maximum TA context during the sizing pass.
    bytes.resize(out.size());
    return bytes;
}

void restore(const char* data, std::size_t length, bool legacy) {
    Deserializer in(data, length);
    restoreHardware(in, legacy);
    if (legacy) {
        f355LoadDrive(in);
        cpu::region::Pipeline old{};
        in >> old;
        if (unsigned(old.unit) > cpu::timing::CO)
            throw std::runtime_error("Invalid legacy pipeline");
        machine.pipeline = old;
#ifndef F355_NATIVE_DEVICES
        setSqwHandler();
#endif
    }
    if (in.size() != length) throw std::runtime_error("Wrong snapshot length");
#ifdef F355_MACHINE
    if (presentation::requestedView == presentation::View::superwide)
        presentation::drivingCamera.restored(machine.ram(), cpu::mainRamSize);
#endif
#ifdef F355_NATIVE_DEVICES
    // Do not notify the audio and video clients until the legacy suffix
    // and the exact record length have also been validated.
    events().publish(Event::LoadState);
#endif
}
} // namespace f355::snapshot

#ifndef F355_NATIVE_DEVICES
void Emulator::loadstate(Deserializer& in) {
    f355::snapshot::restoreHardware(in, true);
}
#endif
