// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../app/desktop.h"

namespace f355::display {
void open(const app::Desktop&, const app::SessionPaths&, bool checking);
void* nativeWindow();
int superwideHeight(int selected);
void begin();
bool pump();
void present();
void counter(bool enabled);
void end();
void close();
} // namespace f355::display
