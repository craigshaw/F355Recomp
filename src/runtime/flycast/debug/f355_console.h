// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
namespace f355::console {
// The USA console uses the composite cable. Old quick slots also carry this field.
inline int cable = 3;
void init();
void map();
void mapPeripherals();
void reset(bool hard);
void term();
}
