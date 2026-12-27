// SPDX-License-Identifier: GPL-2.0-or-later
// The pinned SH-4 timing table stores an opcode handler pointer alongside
// each descriptor. Keep its issue/latency data and table builder unchanged.
// Provide one fail-closed handler for the interpreter declaration list so
// no SH-4 opcode implementation needs to be linked into F355.exe.
#include "hw/sh4/sh4_opcode_list.h"

#if FEAT_SHREC != DYNAREC_NONE
#error The F355 timing table requires the SH-4 dynarec to be disabled
#endif

namespace {
[[noreturn]] void DYNACALL unavailable(Sh4Context*, u32) {
    throw FlycastException("SH-4 opcode interpretation unavailable in F355");
}
} // namespace

#undef sh4op
#define sh4op(name) static constexpr OpCallFP* name = unavailable
#include "hw/sh4/interpr/sh4_opcodes.h"
#undef sh4op

#include "hw/sh4/sh4_opcode_list.cpp"
