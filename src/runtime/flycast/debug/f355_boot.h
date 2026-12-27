// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef F355_NATIVE_DEVICES
#include <string>
class Deserializer;

void reios_init();
void reios_term();
void reios_deserialize(Deserializer& in);
std::string f355LoadGameId();
#else
#include "reios/reios.h"
#endif
