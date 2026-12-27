// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone adapter for the register, lifecycle and snapshot entry points
// of Flycast's hw/aica/aica_if.cpp. Keep a single image for all bus masters.
#include "f355_audio_registers.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../machine/records.h"
#include "f355_trace.h"
#else
#include "hw/aica/aica.h"
#include "hw/aica/aica_if.h"
#include "hw/aica/aica_mem.h"
#include "hw/arm7/arm7.h"
#include "hw/sh4/sh4_sched.h"
#include "profiler/dc_profiler.h"
#include "serialize.h"
#endif

namespace f355::audio {
int clockSlot = -1;
namespace {
Registers ports;

struct Chip {
#ifdef F355_MACHINE
    u16 read(u32 offset, bool byte) { return sound::readChip(offset, byte); }
    void write(u32 offset, u16 value, bool byte) { sound::writeChip(offset, value, byte); }
    void enableArm(bool enabled) { sound::enableArm(enabled); }
#else
    u16 read(u32 offset, bool byte) {
        return byte ? aica::readRegInternal<u8>(offset) : aica::readRegInternal<u16>(offset);
    }
    void write(u32 offset, u16 value, bool byte) {
        if (byte) aica::writeRegInternal(offset, u8(value));
        else aica::writeRegInternal(offset, value);
    }
    void enableArm(bool enabled) { aica::arm::enable(enabled); }
#endif
};
Chip chip;

int second(int, int, int, void*) {
    ports.rtc.tick();
#ifndef F355_MACHINE
    dc_prof_periodical();
#endif
    return SH4_MAIN_CLOCK;
}
} // namespace

u64 readRegisters(u32 address, u32 size) { return ports.read(address, size, chip); }
void writeRegisters(u32 address, u64 value, u32 size) { ports.write(address, value, size, chip); }

void initializeInterrupts() {
#ifdef F355_MACHINE
    constexpr u32 SCIEB_addr = 0x289c, SCILV0_addr = 0x28a8, SCILV1_addr = 0x28ac, SCILV2_addr = 0x28b0;
#endif
    writeRegisters(soundRegisters + SCIEB_addr, 0x48, 2);
    writeRegisters(soundRegisters + SCILV0_addr, 0x18, 1);
    writeRegisters(soundRegisters + SCILV1_addr, 0x50, 1);
    writeRegisters(soundRegisters + SCILV2_addr, 0x08, 1);
}

void saveRegisters(Serializer& out) {
    out << ports.display << ports.armReset << ports.rtc.writeEnabled << ports.rtc.seconds;
}
void loadRegisters(Deserializer& in) {
    // The ARM and scheduler load their own state. Replaying writes here
    // could reset the sound CPU or move the next tick.
    in >> ports.display >> ports.armReset >> ports.rtc.writeEnabled >> ports.rtc.seconds;
}

void initClock() {
    // Like flash, the clock takes the launcher's seed. Reseeding preserves
    // a pending write latch. Register before the first AICA sample slot.
#ifdef F355_MACHINE
    if (!f355trace::rtcSeed(ports.rtc.seconds)) throw Error("Missing F355 clock seed");
#else
    ports.rtc.seconds = aica::GetRTC_now();
#endif
    if (clockSlot == -1) clockSlot = sh4_sched_register(0, second);
}
void resetClock(bool hard) {
    if (hard) {
        initClock();
        sh4_sched_request(clockSlot, SH4_MAIN_CLOCK);
    }
    ports.reset();
}
void termClock() {
    sh4_sched_unregister(clockSlot);
    clockSlot = -1;
}
} // namespace f355::audio

#ifndef F355_MACHINE
namespace aica {
namespace audio = f355::audio;
void initRtc() { audio::initClock(); }
void resetRtc(bool hard) { audio::resetClock(hard); }
void termRtc() { audio::termClock(); }

// Mapped DMA and the chip's internal transfers still use these entry points.
template<class T> T readRtcReg(u32 address) {
    return T(audio::ports.rtc.read(address & 0xff));
}
template<class T> void writeRtcReg(u32 address, T value) {
    audio::ports.rtc.write(address & 0xff, value);
}
template<class T> T readAicaReg(u32 address) {
    return T(audio::readRegisters(audio::soundRegisters + (address & 0x7fff), sizeof(T)));
}
template<class T> void writeAicaReg(u32 address, T value) {
    audio::writeRegisters(audio::soundRegisters + (address & 0x7fff), value, sizeof(T));
}
template u8 readRtcReg<u8>(u32);
template u16 readRtcReg<u16>(u32);
template u32 readRtcReg<u32>(u32);
template void writeRtcReg(u32, u8);
template void writeRtcReg(u32, u16);
template void writeRtcReg(u32, u32);
template u8 readAicaReg<u8>(u32);
template u16 readAicaReg<u16>(u32);
template u32 readAicaReg<u32>(u32);
template void writeAicaReg(u32, u8);
template void writeAicaReg(u32, u16);
template void writeAicaReg(u32, u32);
} // namespace aica
#endif
