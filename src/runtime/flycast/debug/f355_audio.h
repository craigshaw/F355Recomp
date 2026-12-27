// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace f355audio {
// Set once, before either audio thread starts. Called only at buffer boundaries.
extern bool enabled;
void init();
void backend(const char* name, unsigned bufferFrames);
std::int64_t beginPush();
void endPush(std::int64_t begin, unsigned frames, const void* samples);
void consume(unsigned requested, unsigned delivered, int queued = -1);
void frame(std::uint64_t number, std::int64_t timestamp);
// Caller has stopped the emulator and joined the audio callback thread.
void finish();
}
