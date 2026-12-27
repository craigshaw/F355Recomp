// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../cpu/arrays.h"
#include "f355_types.h"

#include "f355_registers.h"

namespace f355::arrays {
using cpu::arrays::contains;
#ifdef F355_NATIVE_DEVICES
extern cpu::arrays::TranslationState translation;
void loadEntry();
#endif
u64 read(u32 address, u32 size);
void write(u32 address, u64 value, u32 size);
void map();
void init(f355::Registers* ctx);
void reset(bool hard);
void invalidateInstructions();
void invalidateOperands();
void save(Serializer& out);
void load(Deserializer& in);
} // namespace f355::arrays
