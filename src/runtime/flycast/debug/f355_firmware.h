// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../boot/flash.h"
namespace f355::snapshot { class Writer; class Reader; }

namespace f355::firmware {
extern boot::Firmware image;
void start();
void flush();
void save(snapshot::Writer& out);
void load(snapshot::Reader& in);
} // namespace f355::firmware
