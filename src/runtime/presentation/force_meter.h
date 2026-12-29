// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace f355::presentation {
// The host takes a snapshot before rendering. The graphics backend has
// no dependency on DirectInput or the availability of a physical wheel.
struct ForceMeter {
    bool visible = false, armed = false, clipped = false, kerb = false;
    int command = 0, limit = 100, selected = 0;
    int percent[5]{};
    bool feedback = false;
    unsigned brake = 0, throttle = 0; // Calibrated, independent 0..65535 inputs.
};
inline ForceMeter forceMeter;
} // namespace f355::presentation
