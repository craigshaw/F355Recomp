// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_types.h"
#include <functional>
#include "f355_pad.h"
namespace f355menu {
void frame(u64 number);
#ifdef F355_MACHINE
void mapleDelivery(u64 list);
#endif
u64 frameNumber();
// Read while the game thread is stopped for a quick save.
bool startupComplete();
void awaitSnapshot();
void resumeInput();
void input(f355::PadSample* states);
void finish();
// Host hook: ordered after queued rendering; false reports cancellation.
void onRenderThread(std::function<void(bool)> callback);
}
