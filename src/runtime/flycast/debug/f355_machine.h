// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifndef F355_MACHINE
#include "hw/sh4/sh4_if.h"
#endif
#include "../../cpu/machine.h"

namespace f355 {
#ifdef F355_NATIVE_DEVICES
extern cpu::Machine<> machine;
#else
// Comparison harness only. Its original device objects need the pinned ABI.
extern cpu::Machine<Sh4RCB> machine;
#endif
}
