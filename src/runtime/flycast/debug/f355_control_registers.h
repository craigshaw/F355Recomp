// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_types.h"

namespace f355::control {
// SH-4 internal registers. Guarded code admits aligned scalar accesses
// and pairs of words. Device clients enter through the same handlers.
inline bool contains(u32 address) { return address >= 0xff000000u; }
u64 read(u32 address, u32 size);
void write(u32 address, u64 value, u32 size);

#ifdef F355_NATIVE_DEVICES
void startDma(unsigned channel, u32 value);
struct Timers {
    static void init();
    static void reset();
    static void term();
    static u32 transfer(u32 address, unsigned width, bool writing, u32 value);
    static void serialize(Serializer&);
    static void deserialize(Deserializer&);
};
#endif

void mapRegisters();
void reset();
void restore();
} // namespace f355::control
