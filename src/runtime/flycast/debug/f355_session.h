// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef F355_NATIVE_DEVICES
#include "../../app/session.h"
#else
#include "emulator.h"
namespace f355 { inline auto& session = emu; }
#endif
