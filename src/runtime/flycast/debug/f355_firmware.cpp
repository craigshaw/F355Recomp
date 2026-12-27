// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_types.h"
#include "f355_firmware.h"
#include "f355_trace.h"
#include "../../app/installation.h"
#include "../../app/snapshot_stream.h"
#include <nowide/cstdlib.hpp>

namespace f355::firmware {
boot::Firmware image;

// The launcher creates a fresh working copy per launch. This file never
// replaces the packaged seed or either card in the player profile.
static app::fs::path workingFile() {
    const char* dir = nowide::getenv("F355_RUNTIME_DIR");
    if (!dir || !*dir) throw f355::Error("Missing F355 firmware directory");
    return app::fs::u8path(dir) / "data/dc_nvmem.bin";
}

void start() {
    try {
        u32 seconds;
        if (!f355trace::rtcSeed(seconds)) throw std::runtime_error("Missing F355 clock seed");
        const auto bytes = app::read(workingFile(), boot::flashBytes);
        app::seedVersion(bytes);
        image.start(bytes, seconds);
    } catch (const std::exception& e) {
        throw f355::Error(e.what());
    }
}

void flush() {
    try {
        app::replace(workingFile(), std::string(reinterpret_cast<const char*>(image.flash.data()), image.flash.size()));
    } catch (const std::exception& e) {
        throw f355::Error(e.what());
    }
}

// Both snapshot formats store a 32-bit phase and all flash bytes. ROM
// is reconstructed on cold boot and never forms part of the record.
void save(snapshot::Writer& out) {
    out << image.command() << image.flash;
}
void load(snapshot::Reader& in) {
    u32 phase;
    in >> phase;
    if (!image.restoreCommand(phase)) throw f355::Error("Invalid F355 flash command state");
    in >> image.flash;
}
} // namespace f355::firmware
