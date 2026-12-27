// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_types.h"
#include "f355_registers.h"
namespace f355region {
void fetch(f355::Registers& ctx, u32 pc, u16 op, bool delaySlot);
void event(const char* kind, u32 pc, u32 value);
void finish();
void frame(u64 number);
}
