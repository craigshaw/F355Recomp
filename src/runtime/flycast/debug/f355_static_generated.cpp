// SPDX-License-Identifier: GPL-2.0-or-later
// Compatibility wrapper for retained, monolithic generated kernels.
#include "f355_static_impl.h"
#define F355_STATIC_DECLARATIONS
#include F355_STATIC_GENERATED
#undef F355_STATIC_DECLARATIONS
namespace f355static::detail {
#include F355_STATIC_GENERATED
u32 generatedDispatch(Execution& b,bool direct) { return direct?generated<true>(b):generated<false>(b); }
bool generatedSlot(Sh4Context& c,u16 op,bool direct) { return direct?slot<true>(c,op):slot<false>(c,op); }
}
