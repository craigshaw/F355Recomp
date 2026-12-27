// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_types.h"
#include <cstdio>
#include <string>
#include "f355_registers.h"

// Shared scanout and research recorder. Fetches are not retirements.
namespace f355trace {
void fetch(f355::Registers& ctx, u32 pc, u16 op, bool delaySlot);
void frame();
void discRead(u32 fad, u32 requested, u32 size, u32 returned);
void exception(u32 pc, u32 event, bool interrupt);
bool stopRequested();
void requestStop();
void endAfter(u64 count);
bool rtcSeed(u32& value);
void finish();
void saveSnapshot(const std::string& directory, FILE *out, const char *name, f355::Registers& ctx, u32 pc);
}
