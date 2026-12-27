// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// The shared PVR unconditionally calls its Naomi 2 extension. The console
// has no extension RAM or records. Reserve the historical inactive slot so
// subsequent device IDs and the scheduler fingerprint stay stable.
namespace elan {
namespace {
int slot = -1;
void checkConsole() {
    if (!settings.platform.isConsole()) throw std::runtime_error("Unexpected F355 graphics profile");
}
}
void init() {
    checkConsole();
    slot = sh4_sched_register(0, [](int, int, int, void*) -> int {
        throw std::runtime_error("Unexpected Naomi 2 event");
    });
}
void reset(bool) { checkConsole(); }
void term() { sh4_sched_unregister(slot); slot = -1; }
void serialize(Serializer&) { checkConsole(); }
void deserialize(Deserializer&) { checkConsole(); }
} // namespace elan
