// SPDX-License-Identifier: GPL-2.0-or-later
#include "fast_fp.h"
#include "dream/runtime/sh4/ops.h"

namespace f355::cpu::fast {
void sinCos(std::uint32_t angle, float* pair) {
    const auto& entry = dream::sh4::detail::fsca_table()[angle & 65535u];
    pair[0] = entry.s;
    pair[1] = entry.c;
}
} // namespace f355::cpu::fast
