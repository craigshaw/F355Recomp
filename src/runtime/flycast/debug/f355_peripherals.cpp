// SPDX-License-Identifier: GPL-2.0-or-later
// Local console's low 64 MiB. These callbacks service DMA and mapped
// accesses outside the CPU's guarded system-bus and audio fast paths.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/memory.h"
#include "../../machine/holly.h"
#endif
#include "f355_console.h"
#include "f355_audio_registers.h"
#ifndef F355_MACHINE
#include "hw/holly/sb.h"
#include "hw/mem/addrspace.h"
#endif
#include "f355_firmware.h"
#include "f355_media.h"

#include "f355_memory_ports.h"

namespace f355::console {
namespace {
template<class T>
T DYNACALL read(u32 address) {
    const u32 a = address & 0x01ffffff;
    if (a < 0x200000) return (address & 0x02000000) ? 0 : T(firmware::image.readRom(a, sizeof(T)));
    if (a < 0x220000) return (address & 0x02000000) ? 0 : T(firmware::image.readFlash(a, sizeof(T)));
    if (a >= 0x5f7000 && a < 0x5f7100) return T(media::read(a));
    if (a >= 0x5f6800 && a < 0x5f7d00) return T(sb_ReadMem(address));
    if (a >= 0x5f8000 && a < 0x5fa000) return sizeof(T) == 4 ? T(f355::graphics::read(address)) : 0;
    // The disconnected USA modem exposes its ID and powered-off registers.
    if (a >= 0x600000 && a < 0x600400) return (a & 4) ? 0x10 : 2;
    if ((a >= 0x700000 && a < 0x708000) || (a >= 0x710000 && a < 0x71000c))
        return T(audio::readRegisters(a, sizeof(T)));
    if (a >= 0x800000 && a < 0x1000000) return ReadMemArr<T>(f355::sound::ram(), a & ARAM_MASK);
    return 0;
}

template<class T>
void DYNACALL write(u32 address, T value) {
    const u32 a = address & 0x01ffffff;
    if (a >= 0x200000 && a < 0x220000 && !(address & 0x02000000))
        firmware::image.writeFlash(a, value, sizeof(T));
    else if (a >= 0x5f7000 && a < 0x5f7100) media::write(a, value, sizeof(T));
    else if (a >= 0x5f6800 && a < 0x5f7d00) sb_WriteMem(address, value);
    else if (a >= 0x5f8000 && a < 0x5fa000 && sizeof(T) == 4) f355::graphics::write(address, value);
    else if (a >= 0x600400 && a < 0x600484 && value)
        throw f355::Error("Modem unavailable in offline F355");
    else if ((a >= 0x700000 && a < 0x708000) || (a >= 0x710000 && a < 0x71000c))
        audio::writeRegisters(a, value, sizeof(T));
    else if (a >= 0x800000 && a < 0x1000000)
        WriteMemArr(f355::sound::ram(), a & ARAM_MASK, value);
}
}
void mapPeripherals() {
    const auto ports = addrspaceRegisterHandlerTemplate(read, write);
    for (unsigned base = 0; base < 256; base += 32)
        addrspace::mapHandler(ports, base, base + 3);
}
} // namespace f355::console
