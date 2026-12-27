// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/types.h"
#endif
#include "f355_audio.h"
#include <nowide/cstdio.hpp>
#include <nowide/cstdlib.hpp>
#include <atomic>
#include <chrono>
#include <cstring>
#include <string>
#include <vector>

namespace f355audio {
bool enabled = false;
namespace {
struct Event { std::int64_t time, end; std::uint64_t frame; unsigned requested, delivered; int queued; std::uint64_t hash; };
// Separate single-writer buffers: no allocation, locking or file I/O in callbacks.
constexpr size_t capacity = 65536;
std::vector<Event> produced, consumed;
size_t produceCount = 0, consumeCount = 0;
std::uint64_t produceDrops = 0, consumeDrops = 0;
std::atomic<std::uint64_t> currentFrame{0};
std::int64_t origin = 0;
std::string directory, selected;
unsigned bufferFrames = 0;
bool initialized = false, closed = false;
std::int64_t now() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
}
void init() {
    if (initialized) return;
    initialized = true;
    const char* requested = nowide::getenv("F355_AUDIO_DIAGNOSTICS");
    if (!requested || std::string(requested) != "1") return;
    const char* path = nowide::getenv("F355_RUN_DIR");
    if (!path || !*path) throw f355::Error("Audio diagnostics require a run directory");
    directory = path;
    produced.resize(capacity); consumed.resize(capacity);
    enabled = true;
}
void backend(const char* name, unsigned frames) { selected = name; bufferFrames = frames; }
std::int64_t beginPush() { return now(); }
void endPush(std::int64_t begin, unsigned frames, const void* samples) {
    if (produceCount == capacity) { ++produceDrops; return; }
    const auto end=now();
    // Diagnostic-only content fingerprint, one word per stereo frame. This
    // distinguishes source-audio differences from delivery starvation without
    // retaining PCM recordings. It is not a cryptographic correctness proof.
    std::uint64_t hash=14695981039346656037ull;
    const auto* bytes=static_cast<const unsigned char*>(samples);
    for (unsigned i=0;i<frames;++i) {
        std::uint32_t word;std::memcpy(&word,bytes+i*4,4);
        hash=(hash^word)*1099511628211ull;
    }
    produced[produceCount++] = {begin, end, currentFrame.load(std::memory_order_relaxed), frames, frames, -1, hash};
}
void consume(unsigned requested, unsigned delivered, int queued) {
    if (consumeCount == capacity) { ++consumeDrops; return; }
    consumed[consumeCount++] = {now(), 0, currentFrame.load(std::memory_order_relaxed), requested, delivered, queued, 0};
}
void frame(std::uint64_t number, std::int64_t timestamp) {
    currentFrame.store(number, std::memory_order_relaxed);
    if (number == 1) origin = timestamp;
}
void finish() {
    if (!enabled || closed) return;
    closed = true;
    FILE* out = nowide::fopen((directory + "/audio-timing.jsonl").c_str(), "wbx");
    if (!out) throw f355::Error("Cannot create audio diagnostics");
    fprintf(out, "{\"type\":\"header\",\"schema\":1,\"backend\":\"%s\",\"sample_rate\":44100,\"buffer_frames\":%u,\"origin\":\"first_video_scanout\",\"pcm_fingerprint\":\"fnv1a64_stereo_u32\",\"synchronized\":%s}\n",
        selected.c_str(), bufferFrames, origin ? "true" : "false");
    for (size_t i=0; i<produceCount; ++i) {
        const auto& e = produced[i];
        fprintf(out, "{\"type\":\"push\",\"wall_seconds\":%.9f,\"wait_seconds\":%.9f,\"frame\":%llu,\"samples\":%u,\"pcm_hash\":\"%016llx\"}\n",
            (e.time-origin)*1e-9, (e.end-e.time)*1e-9, static_cast<unsigned long long>(e.frame), e.requested, static_cast<unsigned long long>(e.hash));
    }
    for (size_t i=0; i<consumeCount; ++i) {
        const auto& e = consumed[i];
        fprintf(out, "{\"type\":\"consume\",\"wall_seconds\":%.9f,\"frame\":%llu,\"requested\":%u,\"delivered\":%u,\"queued\":%d}\n",
            (e.time-origin)*1e-9, static_cast<unsigned long long>(e.frame), e.requested, e.delivered, e.queued);
    }
    fprintf(out, "{\"type\":\"end\",\"pushes\":%zu,\"callbacks\":%zu,\"push_drops\":%llu,\"callback_drops\":%llu}\n",
        produceCount, consumeCount, static_cast<unsigned long long>(produceDrops), static_cast<unsigned long long>(consumeDrops));
    const bool bad = ferror(out) != 0;
    if (fclose(out) != 0 || bad) throw f355::Error("Cannot finish audio diagnostics");
}
}
