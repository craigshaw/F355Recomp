// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef F355_MACHINE
#include "../../av/graphics.h"
#include "../../av/sound.h"
#else
// The comparison host still provides these ports directly.
#include "hw/aica/aica_if.h"
#include "hw/pvr/pvr_mem.h"
namespace f355::sound { inline u8* ram() { return &aica::aica_ram[0]; } }
namespace f355::graphics {
inline u32 read(u32 address) { return pvr_ReadReg(address); }
inline void write(u32 address, u32 value) { pvr_WriteReg(address, value); }
}
#endif
