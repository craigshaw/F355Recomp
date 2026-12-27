// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <functional>
struct Sh4Context;
namespace f355oracle {
bool run(Sh4Context& ctx, const std::function<unsigned(unsigned)>& step, const std::function<void()>& resetCycles);
}
