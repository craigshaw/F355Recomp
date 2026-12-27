// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_types.h"
#ifndef F355_STANDALONE
class Sh4Interpreter;
#endif
class Sh4Cycles;
#include "f355_registers.h"
namespace f355static {
#ifdef F355_NATIVE_CPU
u32 executeBlock(f355::Registers&, u32 budget);
bool ready();
#elif defined(F355_STANDALONE)
u32 executeBlock(f355::Registers&, Sh4Cycles&, u32 budget);
#else
u32 executeBlock(Sh4Interpreter&, f355::Registers&, Sh4Cycles&, u32 budget);
#endif
bool executeSlot(f355::Registers&, u16 opcode, bool delaySlot);
void finish();
}
