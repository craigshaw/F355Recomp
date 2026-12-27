// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <string>

namespace f355::snapshot {
// The caller joins the worker before exchanging a complete machine image.
std::string capture(std::size_t limit);
void restore(const char* data, std::size_t length, bool legacy = false);
}
