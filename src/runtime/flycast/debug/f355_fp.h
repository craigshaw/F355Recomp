// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_cpu_state.h"
namespace dream { class Memory; namespace sh4 { struct Ctx; } }
namespace f355fp {
enum class Kind { Binary,LoadIndex,StoreIndex,Load,LoadPost,Store,StorePre,Move,Mac,
    Fsts,Flds,Float,Truncate,Bits,Sqrt,Rsqrt,Constant,ConvertDouble,ConvertSingle,
    SinCos,Inner,Transform,FpulToReg,RegToFpul,FpulStore,FpulLoad };
struct Descriptor { Kind kind; unsigned n,m; };
using Kernel=void(*)(dream::sh4::Ctx&,dream::Memory&);
f355aot::Result execute(f355aot::State& state,f355aot::Memory& memory,Kernel kernel,Descriptor descriptor,bool nativeSpecial=false);
}
