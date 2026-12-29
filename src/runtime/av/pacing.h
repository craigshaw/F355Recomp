// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>

namespace f355::av {
// The game thread can run the silent bootstrap without waiting on sound
// buffers or VSync. The render thread samples this at presentation time.
inline std::atomic<bool> paceOutput{true};
}
