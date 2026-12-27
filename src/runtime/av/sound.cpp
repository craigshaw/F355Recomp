// SPDX-License-Identifier: GPL-2.0-or-later
#include "sound.h"
#include "types.h"
#include "serialize.h"
#include "audio/audiostream.h"
#include "hw/aica/aica_if.h"
#include "hw/aica/sgc_if.h"
#include "hw/arm7/arm7_rec.h"
#include "hw/aica/aica.h"
#include "hw/aica/aica_mem.h"
#include "hw/aica/dsp.h"
#include "hw/arm7/arm7.h"
#include "hw/arm7/arm_mem.h"
#include "cfg/option.h"
#include "debug/f355_audio_registers.h"
#include <windows.h>

namespace {
HWND outputWindow;
}
HWND getNativeHwnd() { return outputWindow; }

namespace aica {
RamRegion aica_ram;
extern int aica_schid;

// The session drives the console clock independently of the sound chip.
void initRtc() {}
void resetRtc(bool) {}

// Chip-internal DMA uses the same register image as the system bus.
template<class T> T readAicaReg(u32 address) {
    return T(f355::audio::readRegisters(f355::audio::soundRegisters + (address & 0x7fff), sizeof(T)));
}
template<class T> void writeAicaReg(u32 address, T value) {
    f355::audio::writeRegisters(f355::audio::soundRegisters + (address & 0x7fff), value, sizeof(T));
}
template u32 readAicaReg<u32>(u32);
template void writeAicaReg(u32, u32);
} // namespace aica

namespace f355::sound {
void configure(void* window, int volume) {
    outputWindow = static_cast<HWND>(window);
    config::AudioVolume.set(volume);
}
u16 readChip(u32 offset, bool byte) {
    return byte ? aica::readRegInternal<u8>(offset) : aica::readRegInternal<u16>(offset);
}
void writeChip(u32 offset, u16 value, bool byte) {
    if (byte) aica::writeRegInternal(offset, u8(value));
    else aica::writeRegInternal(offset, value);
}
void enableArm(bool enabled) { aica::arm::enable(enabled); }
void allocate() {
    aica::aica_ram.alloc(ARAM_SIZE);
    aica::aica_ram.zero();
}
void release() { aica::aica_ram.free(); }
u8* ram() { return &aica::aica_ram[0]; }
void init() { aica::init(); }
void reset(bool hard) { aica::reset(hard); }
void term() { aica::term(); }
void startOutput() { InitAudio(); }
void stopOutput() { TermAudio(); }
void beep(int on, int period) { aica::sgc::vmuBeep(on, period); }
int sampleEvent() { return aica::aica_schid; }
void prepareLoad() {
#if FEAT_AREC == DYNAREC_JIT
    aica::arm::recompiler::flush();
#endif
}

// Full Dreamcast V59 record order from the pinned hw/aica/aica_if.cpp.
// Keep the four F355 control words in place for both QS01 and QS02.
void save(Serializer& out) {
    using namespace aica;
    out << arm::aica_interr << arm::aica_reg_L << arm::e68k_out << arm::e68k_reg_L << arm::e68k_reg_M;
    out.serialize(arm::arm_Reg, arm::RN_ARM_REG_COUNT - 1);
    out << arm::armIrqEnable << arm::armFiqEnable << arm::armMode << arm::Arm7Enabled << arm::arm7ClockTicks;
    dsp::state.serialize(out);
    for (const auto& timer : timers) out << timer.c_step << timer.m_step;
    aica_ram.serialize(out);
    audio::saveRegisters(out);
    out << aica_reg;
    sgc::serialize(out);
}
void load(Deserializer& in) {
    using namespace aica;
    in >> arm::aica_interr >> arm::aica_reg_L >> arm::e68k_out >> arm::e68k_reg_L >> arm::e68k_reg_M;
    in.deserialize(arm::arm_Reg, arm::RN_ARM_REG_COUNT - 1);
    in >> arm::armIrqEnable >> arm::armFiqEnable >> arm::armMode >> arm::Arm7Enabled >> arm::arm7ClockTicks;
    dsp::state.deserialize(in);
    for (auto& timer : timers) in >> timer.c_step >> timer.m_step;
    aica_ram.deserialize(in);
    audio::loadRegisters(in);
    in >> aica_reg;
    sgc::deserialize(in);
}
} // namespace f355::sound
