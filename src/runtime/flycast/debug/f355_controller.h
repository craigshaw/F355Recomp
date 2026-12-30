// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_menu_plan.h"

#include "f355_pad.h"
namespace f355pad {
void poll(f355::PadSample* states, uint64_t frame, const f355menu::Action* script);
unsigned lookButtons();
void finish();
}
