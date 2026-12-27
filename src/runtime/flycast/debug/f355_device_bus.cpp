// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef F355_MACHINE
#include "../../machine/memory.h"
#include "../../machine/holly.h"
#endif
#include "f355_device_bus.h"
#include "f355_arrays.h"
#include "f355_audio_registers.h"
#include "f355_control_registers.h"
#include "f355_onchip.h"
#include "f355_video_memory.h"
#include "../../audio/sound_ram.h"
#include "../../cpu/system_bus.h"
#ifndef F355_MACHINE
#include "hw/holly/sb.h"
#include "hw/sh4/sh4_mem.h"
#endif

#include "f355_memory_ports.h"

namespace f355::bus {
namespace sb = cpu::systemBus;

u64 read(u32 address, u32 size) {
    if (control::contains(address)) return control::read(address, size);
    if (arrays::contains(address)) return arrays::read(address, size);
    if (onChip::contains(address))
        return size == 8 ? onChip::readWide(address) : onChip::read(address, size);
    switch (sb::window(address, size)) {
    case sb::Window::system: return sb::readWords(address, size, sb_ReadMem);
    case sb::Window::graphics: return sb::readWords(address, size, f355::graphics::read);
    case sb::Window::mapped: break;
    }
    u64 value;
    if (video::read(address, size, value)) return value;
    if (audio::registerAccess(address, size)) return audio::readRegisters(address, size);
    if (ARAM_SIZE == audio::soundRamSize && audio::readSound(f355::sound::ram(), address, size, value))
        return value;

#ifdef F355_NATIVE_DEVICES
    switch (size) {
    case 1: return addrspace::read8(address);
    case 2: return addrspace::read16(address);
    case 4: return addrspace::read32(address);
    case 8: return addrspace::read64(address);
    default: return 0;
    }
#else
    switch (size) {
    case 1: return ReadMem8(address);
    case 2: return ReadMem16(address);
    case 4: return ReadMem32(address);
    case 8: return ReadMem64(address);
    default: return 0;
    }
#endif
}

void write(u32 address, u64 value, u32 size) {
    if (control::contains(address)) return control::write(address, value, size);
    if (arrays::contains(address)) return arrays::write(address, value, size);
    if (onChip::contains(address)) {
        if (size == 8) return onChip::writeWide(address, value);
        return onChip::write(address, u32(value), size);
    }
    switch (sb::window(address, size)) {
    case sb::Window::system: return sb::writeWords(address, value, size, sb_WriteMem);
    case sb::Window::graphics: return sb::writeWords(address, value, size, f355::graphics::write);
    case sb::Window::mapped: break;
    }
    if (video::write(address, value, size)) return;
    if (audio::registerAccess(address, size)) return audio::writeRegisters(address, value, size);
    if (ARAM_SIZE == audio::soundRamSize && audio::writeSound(f355::sound::ram(), address, value, size))
        return;

#ifdef F355_NATIVE_DEVICES
    switch (size) {
    case 1: return addrspace::write8(address, u8(value));
    case 2: return addrspace::write16(address, u16(value));
    case 4: return addrspace::write32(address, u32(value));
    case 8: return addrspace::write64(address, value);
    }
#else
    switch (size) {
    case 1: return WriteMem8(address, u8(value));
    case 2: return WriteMem16(address, u16(value));
    case 4: return WriteMem32(address, u32(value));
    case 8: return WriteMem64(address, value);
    }
#endif
}
} // namespace f355::bus
