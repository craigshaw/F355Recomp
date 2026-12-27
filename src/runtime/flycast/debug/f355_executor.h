// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
namespace f355::execution {
void init();
void reset();
void start();
void run();
// May be requested by the window or synchronously at the target scanout.
void stop();
}
