// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_types.h"
struct RuntimeBlockInfo;
namespace f355coverage {
bool enabled();
u32 compile(RuntimeBlockInfo *block);
void enter(u32 id) noexcept;
void discard(RuntimeBlockInfo *block);
void cacheReset();
void checkFail(u32 pc);
void frame();
void discRead(u32 fad, u32 requested, u32 size, u32 returned);
void exception(u32 pc, u32 event, bool interrupt);
void finish();
}
