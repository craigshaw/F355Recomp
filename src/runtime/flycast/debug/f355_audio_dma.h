// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace f355::audio {
#ifdef F355_MACHINE
extern int dmaSlot;
#endif
// Return the scheduler slot used by system bus teardown and snapshots.
int installDma();
} // namespace f355::audio
