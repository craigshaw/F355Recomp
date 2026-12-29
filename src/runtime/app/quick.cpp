// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef F355_MACHINE
#include "../machine/clock.h"
#include "../av/graphics.h"
#endif
#include "../flycast/debug/f355_device.h"
#include "quick.h"
#ifdef F355_NATIVE_CPU
#include "debug/f355_snapshot.h"
#include "debug/f355_static.h"
#else
#ifdef F355_MACHINE
#include "../machine/records.h"
#else
#include "serialize.h"
#endif
#ifndef F355_MACHINE
#include "hw/sh4/sh4_cycles.h"
#include "hw/sh4/sh4_if.h"
#endif
void f355SaveDrive(Serializer&);
void f355LoadDrive(Deserializer&);
namespace f355static { extern Sh4Cycles* activeCycles; }
#endif
#include "debug/f355_session.h"
#ifdef F355_MACHINE
#include <zstd.h>
#else
#include "deps/libchdr/deps/zstd-1.5.6/lib/zstd.h"
#endif
#ifndef F355_MACHINE
#include "hw/sh4/sh4_sched.h"
#include "oslib/oslib.h"
#endif
#include "debug/f355_menu.h"
#include "../input/replay.h"
#include "recording.h"
#include "debug/f355_trace.h"
#include <dpapi.h>
#include <chrono>

void f355SnapshotCards(f355::app::Pair&);

namespace f355::quick {
namespace {
using namespace app;
enum class Command { none, save, load };
Command pending = Command::none;
fs::path slotBase, directory;
std::string identityBase;
Recording* captureTarget = nullptr;
const Recording* replay = nullptr;
bool loaded = false, test = false, passed = false;
u64 due = 0;
constexpr size_t limit = 64 * 1024 * 1024;

// These are private host states, including raw hardware structures. Refuse
// modified files before passing any bytes to the hardware deserializer.
std::string protect(const std::string& data, bool seal) {
    require(!data.empty() && data.size() <= limit, "Invalid snapshot size");
    DATA_BLOB input{DWORD(data.size()), (BYTE*)data.data()}, out{};
    const auto ok = seal
        ? CryptProtectData(&input, L"F355", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)
        : CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
    std::unique_ptr<void, decltype(&LocalFree)> memory(out.pbData, LocalFree);
    require(ok && out.cbData && out.cbData <= limit,
            seal ? "Cannot protect quick save" : "Damaged quick save or different Windows account");
    return std::string(reinterpret_cast<const char*>(out.pbData), out.cbData);
}

// Bind a digest of the compressed bytes to this Windows user. Protecting
// only the digest avoids sending the entire guest RAM through DPAPI.
std::string pack(const std::string& bytes) {
    std::string compressed(ZSTD_compressBound(bytes.size()), 0);
    const size_t size = ZSTD_compress(compressed.data(), compressed.size(), bytes.data(), bytes.size(), 1);
    require(!ZSTD_isError(size), "Cannot compress quick save");
    compressed.resize(size);
    auto seal = protect("F355QS01" + digest(compressed), true);
    require(seal.size() <= 4096 && sizeof(u32) + seal.size() + size <= limit, "Quick save too large");
    const auto length = static_cast<u32>(seal.size());
    return std::string(reinterpret_cast<const char*>(&length), sizeof(length)) + seal + compressed;
}

std::string unpack(const std::string& blob) {
    u32 length;
    require(blob.size() > sizeof(length), "Incomplete quick save");
    std::memcpy(&length, blob.data(), sizeof(length));
    require(length && length <= 4096 && sizeof(length) + length < blob.size(), "Invalid quick save");
    const auto seal = protect(blob.substr(sizeof(length), length), false);
    const auto compressed = blob.substr(sizeof(length) + length);
    require(seal == "F355QS01" + digest(compressed), "Damaged quick save");
    const auto size = ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    require(size && size <= limit, "Invalid quick save length");
    std::string raw(size_t(size), 0);
    require(ZSTD_decompress(raw.data(), raw.size(), compressed.data(), compressed.size()) == size,
            "Cannot decompress quick save");
    return raw;
}

std::string currentProfile() {
    auto cards = std::make_unique<Pair>();
    f355SnapshotCards(*cards);
    Transactions tx[] = {Transactions(inspect((*cards)[0])), Transactions(inspect((*cards)[1]))};
    readTransactions(directory / "save-events.csv", tx);
    for (const auto& t : tx)
        require(t.next == 0 && t.phases % 5 == 0, "Wait for the card write to finish");
    return encode(*cards);
}

#ifdef F355_NATIVE_CPU
using snapshot::restore;
std::string capture() { return snapshot::capture(limit); }
#else
void serializeMachine(Serializer& ser) {
    dc_serialize(ser);
    f355SaveDrive(ser);
    ser << f355static::activeCycles->aotPipeline();
}

std::string capture() {
    Serializer size;
    serializeMachine(size);
    require(size.size() < limit, "Snapshot too large");
    std::string bytes(size.size(), 0);
    Serializer out(bytes.data(), bytes.size());
    serializeMachine(out);
    // The graphics serializer reserves the maximum TA context on a dry run.
    bytes.resize(out.size());
    return bytes;
}

void restore(const char* data, size_t length, bool legacy = false) {
    Deserializer in(data, length);
    f355::session.loadstate(in);
    f355LoadDrive(in);
    Sh4Cycles::AotPipeline pipeline{};
    in >> pipeline;
    f355static::activeCycles->aotPipeline(pipeline);
    require(in.size() == length, "Wrong snapshot length");
}
#endif

// All calls run on the SDL thread with the emulation thread joined.
// Keep the current machine available until a restore has fully succeeded.
void transfer(bool load, bool& safe) {
    // Resolve both at the point of use. F10 may have changed the view
    // since startup. Preserve the existing filenames and snapshot headers.
    const auto view = presentation::appliedView;
    const bool ultra = view == presentation::View::superwide;
    require(view == presentation::requestedView, "Wait for the camera to change");
    const auto identity = identityBase +
        (ultra ? "|superwide" : view == presentation::View::wide ? "|wide" : "|original");
    auto slot = slotBase;
    slot += ultra ? ".32x9.f355state" : ".f355state";
#ifdef F355_NATIVE_CPU
    require(f355static::ready(), "Wait for the game to start");
    const std::string header = "F355QS02" + digest(identity);
#else
    require(f355static::activeCycles, "Wait for the game to start");
    const std::string header = "F355QS01" + digest(identity);
#endif
    if (!load) {
        const auto cards = digest(currentProfile());
        replace(slot, pack(header + cards + capture()));
        return;
    }
    std::string blob;
    if (!replay) {
        require(fs::is_regular_file(slot), "No quick save for this profile");
        auto size = fs::file_size(slot);
        require(size && size <= limit, "Invalid quick save size");
        blob = read(slot, size_t(size));
    }
    auto bytes = unpack(replay ? replay->snapshot : blob);
    const bool legacy = bytes.compare(0, header.size(), "F355QS01" + digest(identity)) == 0;
    require(legacy || bytes.compare(0, header.size(), header) == 0, "Wrong quick save version, profile or aspect");
    auto profile = currentProfile();
    const auto cards = digest(profile);
    require(bytes.compare(header.size(), cards.size(), cards) == 0,
            "Profile changed since quick save. Current progress kept.");
    const auto offset = header.size() + cards.size();
    require(bytes.size() >= offset + 8, "Incomplete quick save");
    auto backup = capture();
    try {
        restore(bytes.data() + offset, bytes.size() - offset, legacy);
    } catch (...) {
        safe = false;
        restore(backup.data(), backup.size());
        safe = true;
        throw;
    }
    // Commit the new recording origin only after a successful restore.
    // F11 can now replace the slot without invalidating this segment.
    if (captureTarget) {
        captureTarget->snapshot = std::move(blob);
        captureTarget->initial = std::move(profile);
    }
    if (captureTarget) input::liveReplay.start(false, f355menu::frameNumber(), view);
    if (replay) {
        replay->startPlayback(f355menu::frameNumber());
        f355trace::endAfter(replay->frames() + (replay->info.contains("stop") ? 1 : 0));
    }
    f355menu::resumeInput();
    loaded = true;
}
} // namespace

void configure(const fs::path& path, const std::string& key, const fs::path& run, const char* check,
               Recording* capture) {
    captureTarget = capture;
    slotBase = path;
    directory = run;
    identityBase = key;
    if (check) {
        test = true;
        const std::string spec(check);
        require(spec.compare(0, 5, "save@") == 0 || spec.compare(0, 5, "load@") == 0,
                "Expected save@frame or load@frame");
        pending = check[0] == 's' ? Command::save : Command::load;
        const auto frame = spec.substr(5);
        require(!frame.empty() && frame.find_first_not_of("0123456789") == std::string::npos,
                "Invalid quick check frame");
        due = std::stoull(frame);
        require(due && due <= input::maxFrames, "Invalid quick check frame");
    }
}

void playback(const std::string& key, const fs::path& run, const Recording& source) {
    // Boot just far enough to initialize the native executor and devices.
    configure({}, key, run, "load@90", nullptr);
    replay = &source;
    f355menu::awaitSnapshot();
}

bool resumed() { return loaded; }

void request(bool load) {
    if (!slotBase.empty() && pending == Command::none)
        pending = load ? Command::load : Command::save;
}

// A quick key can arrive before the worker has applied a new view.
void waitForScanout() { due = f355menu::frameNumber() + 1; }

void pump() {
    if (pending == Command::none || !f355::session.running()) return;
    // Wait until the strict bootstrap has started, even on a cold launch.
    const auto now = f355menu::frameNumber();
    if (now < due || (!test && now < 90)) return;
    const bool load = pending == Command::load;
    pending = Command::none;
    const auto start = std::chrono::steady_clock::now();
    f355::session.stop();
    bool safe = true;
    std::string message;
    const auto frame = f355menu::frameNumber();
    try {
        require(load || loaded || f355menu::startupComplete(), "Wait for startup to finish before saving");
        transfer(load, safe);
        message = load ? "Quick save resumed" : "Quick save complete";
        passed = true;
    } catch (const std::exception& e) {
        if (!safe) throw;
        message = e.what();
    }
    const auto pc = f355::device::pc();
    const auto cycles = sh4_sched_now64();
    if (replay && !passed) f355trace::requestStop();
    f355::session.start();
    if (test) {
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        std::ofstream out(directory / "quick-result.txt");
        out.imbue(std::locale::classic());
        out << (load ? "load" : "save") << ' ' << frame << ' ' << pc << ' ' << cycles << ' ' << ms
            << '\n' << message << '\n';
    } else {
#ifdef F355_MACHINE
        graphics::notify(message.c_str(), 3000);
#else
        os_notify(message.c_str(), 3000);
#endif
    }
}

void checkResult() {
    if (test && !passed) throw std::runtime_error("Quick check failed. See quick-result.txt.");
}
} // namespace f355::quick
