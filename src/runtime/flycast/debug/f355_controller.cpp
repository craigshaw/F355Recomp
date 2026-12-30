// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#endif
#include "f355_controller.h"
#include "f355_accessories.h"
#include "../../input/controller.h"
#include "../../input/replay.h"
#ifndef F355_MACHINE
#include "hw/maple/maple_if.h"
#include "hw/sh4/sh4_sched.h"
#endif
#ifdef F355_STANDALONE
#include "../../maple/transport.h"
#include "../../input/wheel_command.h"
int f355MapleReport(FILE*);
#else
#ifndef F355_MACHINE
#include "network/ggpo.h"
#endif
#endif
#include <nowide/cstdio.hpp>
#include <nowide/cstdlib.hpp>
#include <cstring>
#include <string>

namespace {
using namespace f355::input;
std::string env(const char* key) {
    const char* value = nowide::getenv(key);
    return value ? value : "";
}

struct Session {
    const std::string mode = env("F355_INPUT_MODE");
    const std::string directory = env("F355_RUN_DIR");
    const bool shadow = mode == "shadow";
    Source source;
    State sample;
    FILE* audit = nullptr;
    FILE* vibrationLog = nullptr;
#ifdef F355_STANDALONE
    f355::maple::VibrationProbe pack;
#endif
    u64 polls = 0, replies = 0, metadata = 0, livePolls = 0, hostPolls = 0;
    u64 firstLive = 0;

    Session() {
        if (directory.empty() || (!shadow && mode != "native"))
            throw f355::Error("Expected native or shadow F355 input");
        if (env("F355_INPUT_AUDIT") == "1") {
            audit = nowide::fopen((directory + "/input-events.csv").c_str(), "wbx");
            if (!audit) throw f355::Error("Cannot open input audit");
        }
    }
    ~Session() {
        if (audit) fclose(audit);
        if (vibrationLog) fclose(vibrationLog);
    }
};
std::unique_ptr<Session> session;

// The standalone device handles identification and controls. Research
// builds wrap a host controller to support side-by-side comparisons.
#ifdef F355_NATIVE_DEVICES
} // namespace
u32 f355::accessories::controller(const u32* request, u32 bytes, u32* reply) {
#else
struct Controller final : maple_device {
#ifdef F355_STANDALONE
    Controller() { config = nullptr; }
#else
    std::shared_ptr<maple_device> original;
    explicit Controller(std::shared_ptr<maple_device> dev) : original(std::move(dev)) { config = nullptr; }
#endif
    MapleDeviceType get_device_type() override { return MDT_SegaController; }

    u32 RawDma(const u32* request, u32 bytes, u32* reply) override {
#endif
        if (!session) throw f355::Error("Missing F355 input sample");
        auto& s = *session;
        if (bytes < 4) throw f355::Error("Truncated F355 controller request");
#ifdef F355_STANDALONE
        const auto port = f355::maple::wheelProbe();
#endif
        const u32 command = request[0] & 255;
        if (command != MDCF_GetCondition) {
            if (command < MDC_DeviceRequest || command > MDC_DeviceKill)
                throw f355::Error("Unexpected F355 controller command");
            ++s.metadata;
#ifdef F355_STANDALONE
            return f355::maple::identify(request[0], bytes, reply, port);
#else
            return original->RawDma(request, bytes, reply);
#endif
        }
        if (bytes != 8) throw f355::Error("Unexpected F355 controller request size");
        Packet expected;
        try {
#ifdef F355_STANDALONE
            expected = condition(s.sample, request[0], request[1], f355::maple::attachments(port),
                                 f355::maple::racing(port));
#else
            expected = condition(s.sample, request[0], request[1], maple_GetAttachedDevices(0));
#endif
        } catch (const std::exception& e) {
            throw f355::Error(e.what());
        }
#ifndef F355_STANDALONE
        if (s.shadow) {
            const u32 length = original->RawDma(request, bytes, reply);
            if (length != sizeof(expected) || std::memcmp(reply, expected.data(), length))
                throw f355::Error("F355 controller mismatch at poll " + std::to_string(s.polls));
        } else
#endif
            std::memcpy(reply, expected.data(), sizeof(expected));
#ifdef F355_MACHINE
        if (f355::wheel::mode == f355::wheel::Mode::precision)
            f355::wheel::steering.queue(s.sample.steering);
#endif
        ++s.replies;
        if (s.audit)
            fprintf(s.audit, "C,%llu,%llu,%u,%u,%u,%u,%u,%u\n", s.polls, sh4_sched_now64(),
                    request[0], request[1], reply[0], reply[1], reply[2], reply[3]);
        return sizeof(expected);
    }
#ifndef F355_NATIVE_DEVICES
};
#ifndef F355_STANDALONE
std::weak_ptr<Controller> installed;
#endif
} // namespace

#ifdef F355_STANDALONE
std::shared_ptr<maple_device> f355CreateController() {
    return std::make_shared<Controller>();
}
#else
// Only the Maple bus translation unit redirects the local input acquisition
// call. The native route has no netplay session or Flycast gamepad sampling.
namespace ggpo {
void f355GetInput(MapleInputState states[4]) {
    if (!session) session = std::make_unique<Session>();
    if (session->shadow) {
        getInput(states);
        ++session->hostPolls;
    }
}
}

#endif
#endif

namespace f355pad {
unsigned lookButtons() {
    using namespace f355::input;
    return session ? session->sample.buttons & (LookBehind | LookLeft | LookRight) : 0;
}

void poll(f355::PadSample* states, uint64_t frame, const f355menu::Action* script) {
#ifdef F355_STANDALONE
    if (!session) session = std::make_unique<Session>();
    if (session->shadow) throw f355::Error("Standalone Maple requires native controls");
#else
    if (!session) throw f355::Error("Missing F355 input source");
    auto& device = MapleDevices[0][5];
    if (!device || device->get_device_type() != MDT_SegaController)
        throw f355::Error("F355 input requires a standard controller on port A");
    if (device != installed.lock()) {
        auto pad = std::make_shared<Controller>(device);
        pad->Setup(0, 5);
        installed = pad;
    }
#endif
    auto& s = *session;
    State scripted;
    if (script) {
        scripted = {script->buttons, script->steering, script->throttle, script->brake};
    } else {
        if (s.shadow) throw f355::Error("Input shadow requires a scripted replay");
        if (!s.livePolls++) s.firstLive = frame;
    }
    s.sample = s.source.poll(frame, script ? &scripted : nullptr, readWindows);
    liveReplay.sample(frame, s.sample, sh4_sched_now64());
    const State& value = s.sample;
    if (s.shadow) {
        script->apply(states);
    } else {
        // Mirror the selected sample for the existing recorder and markers.
        // The controller packet above is built from the native sample.
        f355menu::Action{0, value.buttons, 0, value.steering, value.throttle, value.brake}.apply(states);
    }
    ++s.polls;
    if (s.audit)
        fprintf(s.audit, "P,%llu,%llu,%llu,%u,%d,%u,%u\n", s.polls, frame, sh4_sched_now64(),
                value.buttons, value.steering, value.throttle, value.brake);
}

void finish() {
    if (!session) return;
    auto& s = *session;
    if (s.vibrationLog) {
        const bool bad = ferror(s.vibrationLog) != 0;
        const int status = fclose(s.vibrationLog);
        s.vibrationLog = nullptr;
        if (bad || status) throw f355::Error("Incomplete vibration audit");
    }
    if (s.audit) {
        const bool bad = ferror(s.audit) != 0;
        const int status = fclose(s.audit);
        s.audit = nullptr;
        if (bad || status) throw f355::Error("Incomplete F355 input audit");
    }
    FILE* out = nowide::fopen((s.directory + "/input-report.json").c_str(), "wbx");
    if (!out) throw f355::Error("Cannot open input report");
    bool ok = fputc('{', out) != EOF;
#ifdef F355_STANDALONE
    ok = ok && f355MapleReport(out) >= 0;
    const auto port = f355::maple::wheelProbe();
    if (port != f355::maple::PortA::standard)
        ok = ok && fprintf(out, "\"wheel_probe\":\"%s\",",
                          port == f355::maple::PortA::padVib ? "pad-vib" :
                          port == f355::maple::PortA::wheelA1 ? "wheel-a1" :
                          f355::wheel::mode == f355::wheel::Mode::precision ? "wheel-fine" : "wheel") >= 0;
#endif
    const int n = fprintf(out,
        "\"mode\":\"%s\",\"polls\":%llu,\"live_polls\":%llu,\"first_live_frame\":%llu,"
        "\"host_polls\":%llu,\"native_replies\":%llu,\"compared_replies\":%llu,\"metadata\":%llu}\n",
        s.mode.c_str(), s.polls, s.livePolls, s.firstLive, s.hostPolls,
        s.shadow ? 0ull : s.replies, s.shadow ? s.replies : 0ull, s.metadata);
    if (fclose(out) || !ok || n < 0) throw f355::Error("Incomplete F355 input report");
}
} // namespace f355pad

#ifdef F355_STANDALONE
f355::maple::PortA f355::maple::wheelProbe() {
    // Keep the guest identity fixed from discovery through the final poll.
    static const PortA port = [] {
#ifdef F355_MACHINE
        if (wheel::live) return PortA::wheel;
        if (env("F355_INPUT_AUDIT") == "1") {
            const auto name = env("F355_WHEEL_PROBE");
            if (name == "wheel" || name == "wheel-fine") return PortA::wheel;
            if (name == "wheel-a1") return PortA::wheelA1;
            if (name == "pad-vib") return PortA::padVib;
            if (!name.empty() && name != "pad") throw f355::Error("Unknown F355_WHEEL_PROBE");
        }
#endif
        return PortA::standard;
    }();
    return port;
}

f355::maple::Word f355::maple::vibration(const Word* request, Word bytes, Word* reply) {
    if (!session || !session->audit || wheelProbe() != PortA::padVib)
        throw f355::Error("Vibration probe requires a check");
    auto& s = *session;
    if (!s.vibrationLog) {
        s.vibrationLog = nowide::fopen((s.directory + "/vibration-events.csv").c_str(), "wbx");
        if (!s.vibrationLog) throw f355::Error("Cannot open vibration audit");
        fputs("poll,cycles,request,reply\n", s.vibrationLog);
    }
    auto words = [&](const Word* data, Word size) {
        for (Word i = 0; i < size / 4; ++i)
            fprintf(s.vibrationLog, "%c%08x", i ? ' ' : ',', data[i]);
    };
    fprintf(s.vibrationLog, "%llu,%llu", s.polls, sh4_sched_now64());
    words(request, bytes);
    const auto result = s.pack.transfer(request, bytes, reply);
    words(reply, result);
    fputc('\n', s.vibrationLog);
    return result;
}
#endif
