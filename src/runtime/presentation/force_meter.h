// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace f355::presentation {
// The host takes a snapshot before rendering. The graphics backend has
// no dependency on DirectInput or the availability of a physical wheel.
struct ForceMeter {
    bool visible = false, active = false, clipped = false, kerb = false;
    int command = 0, limit = 100; // Display direction, positive right.
    int percent[5]{};
    bool feedback = false;
    unsigned brake = 0, throttle = 0; // Calibrated, independent 0..65535 inputs.
    int steering = 0; // Mapped wheel input, -32768 left to +32767 right.

    float steeringFraction() const {
        return steering / (steering < 0 ? 32768.f : 32767.f);
    }
    int steeringPercent() const {
        return steering * 100 / (steering < 0 ? 32768 : 32767);
    }
};
inline ForceMeter forceMeter;
} // namespace f355::presentation
