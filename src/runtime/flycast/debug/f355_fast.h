// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_types.h"
#include <cstdio>
class Sh4Cycles;
struct Sh4Context;
namespace f355fast {
// Default to full diagnostics for the research host and independent tests.
extern bool auditExecution;
void init();
u32 execute(Sh4Context&,Sh4Cycles&,u32 budget,u64 remaining);
void report(FILE*);
}
