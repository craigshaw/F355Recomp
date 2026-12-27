// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef F355_MACHINE
#include "../../machine/input.h"
#else
struct MapleInputState;
namespace f355 { using PadSample = MapleInputState; }
#endif
