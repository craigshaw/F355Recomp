// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../audio/registers.h"
#include "f355_types.h"

#include "../../av/sound.h"

namespace f355::audio {
extern int clockSlot;
void initClock();
void resetClock(bool hard);
void termClock();
u64 readRegisters(u32 address, u32 size);
void writeRegisters(u32 address, u64 value, u32 size);
void initializeInterrupts();
void saveRegisters(Serializer& out);
void loadRegisters(Deserializer& in);
} // namespace f355::audio
