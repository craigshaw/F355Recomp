// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
namespace f355::snapshot { class Writer; class Reader; }

namespace f355::accessories {
// Fixed USA launch configuration on port A. The cards are owned by the
// profile and survive restoration of the in-flight Maple reply queue.
void open();
std::uint32_t controller(const std::uint32_t*, std::uint32_t bytes, std::uint32_t*);
std::uint32_t card(unsigned slot, const std::uint32_t*, std::uint32_t bytes, std::uint32_t*);
void save(snapshot::Writer&);
void load(snapshot::Reader&);
} // namespace f355::accessories
