// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "types.h"

// Only the fields the local pad hands to the recorder are needed.
namespace f355 {
struct PadSample {
    u32 kcode = ~0u;
    u16 halfAxes[2]{};
    s16 fullAxes[1]{};
};
} // namespace f355
constexpr unsigned MDC_DeviceRequest=1, MDC_DeviceKill=4, MDCF_GetCondition=9;
constexpr u8 MDT_SegaController=0, MDT_SegaVMU=1, MDT_None=10;
void maple_Init();
void maple_Reset(bool hard);
void maple_Term();
