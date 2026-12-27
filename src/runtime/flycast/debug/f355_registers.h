// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef F355_NATIVE_DEVICES
namespace f355::cpu { struct RegisterFile; }
namespace f355 { using Registers = cpu::RegisterFile; }
#else
struct Sh4Context;
namespace f355 { using Registers = Sh4Context; }
#endif
