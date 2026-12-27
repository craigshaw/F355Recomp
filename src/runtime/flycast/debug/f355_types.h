// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef F355_MACHINE
#include "../../machine/types.h"
#else
#include "types.h"
namespace f355 { using Error = FlycastException; }
#endif
