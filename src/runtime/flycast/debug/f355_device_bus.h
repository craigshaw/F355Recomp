// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_types.h"

namespace f355::bus {
// Guarded CPU accesses after RAM and store queues. Keep device selection
// out of the generated units so a new device can change independently.
u64 read(u32 address, u32 size);
void write(u32 address, u64 value, u32 size);
} // namespace f355::bus
