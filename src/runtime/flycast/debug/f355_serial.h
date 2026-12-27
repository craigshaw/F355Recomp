// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_types.h"
namespace f355::serial {
void init();
void reset();
void term();
void save(Serializer&);
void load(Deserializer&, bool restorePeriod = true);
u32 read(u32 addr, unsigned width);
void write(u32 addr, unsigned width, u32 value);
}
