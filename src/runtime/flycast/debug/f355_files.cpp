// SPDX-License-Identifier: GPL-2.0-or-later
// The standalone app mounts a directory. The comparison build also supports
// the legacy boot track and the host's GD service in shadow mode.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../machine/memory.h"
#endif
#include "f355_device.h"
#include "../../files/native_files.h"
#include "../../files/drive.h"
#ifdef F355_NATIVE_DEVICES
#include "f355_media.h"
#else
#include "imgread/common.h"
#endif
#ifndef F355_MACHINE
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_sched.h"
#include "hw/sh4/modules/mmu.h"
#endif
#ifndef F355_STANDALONE
#include "reios/gdrom_hle.h"
#endif
#ifdef F355_MACHINE
#include "../../machine/records.h"
#else
#include "serialize.h"
#endif
#include <type_traits>
#include <nowide/cstdlib.hpp>
#include <nowide/cstdio.hpp>
#include <xxhash.h>
#include <memory>

#ifdef F355_STANDALONE
int f355BootReport(FILE*);
#ifndef F355_NATIVE_DEVICES
#include "hw/gdrom/gdrom_if.h"
u32 flycastGetDiscType();
#endif
#else
Disc* chd_parse(const char*, std::vector<u8>*);
#endif

namespace {
std::string envValue(const char* name) {
    const char* value = nowide::getenv(name);
    return value ? value : "";
}

struct FileService {
    f355::files::Reader reader;
#ifndef F355_STANDALONE
    std::unique_ptr<Disc> reference;
    std::vector<u8> comparison;
    bool shadow() const { return reference != nullptr; }
#else
    bool shadow() const { return false; }
#endif
    std::string output;
    FILE* events = nullptr;
    u64 sectors = 0, requests = 0, trackSectors = 0, services = 0, compared = 0;
    f355::files::Drive drive;
    int timer = -1;
    u32 auditCommand = 0, auditAddress = 0;
    u64 nativeCalls = 0, hostCalls = 0, dmaRequests = 0;

    FileService(const std::string& index, const std::string& directory)
        : reader(std::filesystem::u8path(index)), output(directory) {
        if (envValue("F355_FILE_AUDIT") == "1") {
            events = nowide::fopen((output + "/file-events.csv").c_str(), "wbx");
            if (!events) throw f355::Error("Cannot create F355 file audit");
        }
    }
    ~FileService() { if (events) fclose(events); }

    // Shadow delivers the original CHD result. Native has no image object.
    void read(u8* dst, u32 fad, u32 count, bool track) {
        try {
#ifndef F355_STANDALONE
            if (reference) {
                if (reference->ReadSectors(fad, count, dst, 2048, true) != count)
                    throw f355::Error("Short F355 reference read");
                comparison.resize(size_t(count) * 2048);
                reader.read(fad, count, comparison.data());
                if (std::memcmp(dst, comparison.data(), comparison.size()) != 0)
                    throw f355::Error("F355 shadow mismatch at FAD " + std::to_string(fad));
                compared += count;
            } else
#endif
                reader.read(fad, count, dst);
        } catch (const std::exception& error) {
            throw f355::Error(error.what());
        }
        if (track) trackSectors += count;
        else { ++requests; sectors += count; }
        if (events) {
            const auto offset = reinterpret_cast<uintptr_t>(dst) - reinterpret_cast<uintptr_t>(f355::device::ram());
            fprintf(events, "%c,%llu,%u,%u,%d,%016llx\n", track ? 'T' : 'R',
                    track ? 0ull : sh4_sched_now64(), fad, count,
                    !track && offset < RAM_SIZE ? int(offset) : -1,
                    static_cast<unsigned long long>(XXH64(dst, size_t(count) * 2048, 0)));
        }
    }
};
std::unique_ptr<FileService> files;

#ifndef F355_STANDALONE
// REIOS uses the image interface during boot, including direct ISO reads.
// The single data track exposes only the explicitly imported USA extents.
struct FileTrack final : TrackFile {
    bool Read(u32 fad, u8* dst, SectorFormat* fmt, u8*, SubcodeFormat* sub) override {
        files->read(dst, fad, 1, true);
        *fmt = SECFMT_2048_MODE1;
        *sub = SUBFMT_NONE;
        return true;
    }
};

#endif

int deliver(int, int, int, void*) {
    return files->drive.advance([](u32 offset, u32 fad, u32 count) {
        files->read(&f355::device::ram()[offset], fad, count, false);
    });
}

// Capture the arguments and reply memory of both implementations. Read
// directly from RAM to avoid extra transactions on the emulated bus.
void auditCall(u32 operation, u32 arg, u32 param) {
    using f355::files::Drive;
    ++files->services;
    u32 data[4]{};
    if (operation == Drive::submit && f355::device::arguments()[0]) {
        const auto size = Drive::argumentBytes(arg);
        if (size) std::memcpy(data, &f355::device::ram()[Drive::offset(param, size, RAM_SIZE)], size);
        if (arg == Drive::getMode || arg == Drive::version) {
            files->auditCommand = arg;
            files->auditAddress = data[0];
        }
    } else if (operation == Drive::pump && files->auditCommand) {
        const u32 size = files->auditCommand == Drive::getMode ? 16 : Drive::versionSize;
        const u32 dest = Drive::offset(files->auditAddress, size, RAM_SIZE);
        fprintf(files->events, "M,%llu,%u,%u,%u,%016llx\n", sh4_sched_now64(),
                files->auditCommand, size, dest,
                static_cast<unsigned long long>(XXH64(&f355::device::ram()[dest], size, 0)));
        files->auditCommand = 0;
    } else if (operation == Drive::status) {
        std::memcpy(data, &f355::device::ram()[Drive::offset(param, 16, RAM_SIZE)], 16);
    } else if (operation == Drive::presence) {
        std::memcpy(data, &f355::device::ram()[Drive::offset(arg, 8, RAM_SIZE)], 8);
    }
    fprintf(files->events, "G,%llu,%u,%u,%u,%u,%u,%u,%u,%u\n", sh4_sched_now64(),
            operation, arg, param, f355::device::arguments()[0], data[0], data[1], data[2], data[3]);
}
} // namespace

#ifdef F355_STANDALONE
// The GD hardware still needs its media-present signal. No Disc, tracks,
// sector driver or ISO filesystem are involved in opening the game.
#ifdef F355_NATIVE_DEVICES
void f355::media::mount(const std::string& path) {
#else
bool gdr::initDrive(const std::string& path) {
#endif
    const auto directory = envValue("F355_RUN_DIR");
    if (::files || path.empty() || path != envValue("F355_FILE_INDEX") ||
        envValue("F355_FILE_MODE") != "native" || directory.empty())
        throw f355::Error("Invalid F355 file session");
    try {
        ::files = std::make_unique<FileService>(path, directory);
    } catch (const std::exception& e) {
        throw f355::Error(e.what());
    }
#ifdef F355_NATIVE_DEVICES
    present();
}
#else
    gd_setdisc();
    return true;
}

u32 libGDR_GetDiscType() {
    return files ? u32(GdRom) : flycastGetDiscType();
}
#endif
#else
// Redirect the CHD driver entry in imgread/common.cpp only.
Disc* f355OpenFiles(const char* path, std::vector<u8>* digest) {
    const auto mode = envValue("F355_FILE_MODE");
    if (mode.empty() || mode == "off") return chd_parse(path, digest);
    const auto index = envValue("F355_FILE_INDEX");
    const auto directory = envValue("F355_RUN_DIR");
    if (files || digest || directory.empty() || index.empty() ||
        (mode != "shadow" && mode != "native") || (mode == "native" && index != path))
        throw f355::Error("Invalid F355 file session");
    try {
        std::unique_ptr<Disc> oracle;
        if (mode == "shadow") {
            oracle.reset(chd_parse(path, nullptr));
            if (!oracle) throw f355::Error("Expected F355 CHD for shadow mode");
        }
        auto disc = std::make_unique<Disc>();
        disc->tracks.resize(3);
        // Mirror the audited USA TOC, excluding the padded gap in track 2.
        disc->tracks[0].StartFAD = 150;
        disc->tracks[0].EndFAD = 449;
        disc->tracks[0].CTRL = 4;
        disc->tracks[1].StartFAD = 450;
        disc->tracks[1].EndFAD = 1125;
        disc->tracks[2].StartFAD = 45150;
        disc->tracks[2].EndFAD = 549299;
        disc->tracks[2].CTRL = 4;
        disc->FillGDSession();
        if (oracle) {
            if (oracle->type != disc->type || oracle->tracks.size() != disc->tracks.size())
                throw f355::Error("Wrong F355 track layout");
            for (size_t i = 0; i < disc->tracks.size(); ++i) {
                const Track& a = oracle->tracks[i];
                const Track& b = disc->tracks[i];
                if (a.StartFAD != b.StartFAD || a.EndFAD != b.EndFAD || a.CTRL != b.CTRL)
                    throw f355::Error("Wrong F355 track boundaries");
            }
        }
        disc->tracks[2].file = new FileTrack();
        files = std::make_unique<FileService>(index, directory);
        files->reference = std::move(oracle);
        return disc.release();
    } catch (const std::exception& error) {
        throw f355::Error(error.what());
    }
}

// In shadow mode the original service supplies both the DMA deadlines and
// bytes. A host data request during native play is a validation failure.
u32 f355ReadFiles(u8* dst, u32 fad, u32 count, u32 size, bool stopOnMiss) {
    if (!files) return libGDR_ReadSector(dst, fad, count, size, stopOnMiss);
    if (!files->reference || size != 2048 || stopOnMiss) throw f355::Error("Unexpected host GD transfer");
    if (count) files->read(dst, fad, count, false);
    return count;
}

#endif
void f355GdService() {
#ifdef F355_STANDALONE
    if (!files) throw f355::Error("Missing native file session");
#else
    if (!files) return gdrom_hle_op();
#endif
    auto& args = f355::device::arguments();
    const u32 operation = args[7], arg = args[4], param = args[5];
    using f355::files::Drive;
    if (args[6] != 0 || f355::device::translated())
        throw f355::Error("Unsupported F355 GD service context");
    try {
#ifndef F355_STANDALONE
        if (files->reference) {
            gdrom_hle_op();
            ++files->hostCalls;
        } else
#endif
        {
            const int delay = files->drive.call(operation, arg, param, args[0], f355::device::ram(), RAM_SIZE);
            if (delay) {
                if (files->timer == -1) files->timer = sh4_sched_register(0, deliver);
                sh4_sched_request(files->timer, delay);
            }
            ++files->nativeCalls;
            if (operation == Drive::submit && arg == Drive::dma && args[0])
                ++files->dmaRequests;
        }
        if (files->events) auditCall(operation, arg, param);
    } catch (const std::exception& error) {
        throw f355::Error(error.what());
    }
}

// The host scheduler does not include our DMA callback. Preserve its
// deadline and the pointer-free queue, never a process-local timer id.
void f355SaveDrive(Serializer& ser) {
    static_assert(std::is_trivially_copyable_v<f355::files::Drive>);
    if (!files || files->shadow()) throw f355::Error("Native drive unavailable");
    ser << files->drive << (files->timer != -1);
    if (files->timer != -1) sh4_sched_serialize(ser, files->timer);
}

void f355LoadDrive(Deserializer& deser) {
    bool hasTimer;
    deser >> files->drive >> hasTimer;
    if (hasTimer) {
        if (files->timer == -1) files->timer = sh4_sched_register(0, deliver);
        sh4_sched_deserialize(deser, files->timer);
    } else if (files->timer != -1) {
        sh4_sched_request(files->timer, -1);
    }
    files->auditCommand = 0;
    sh4_sched_ffts();
}

void f355FinishFiles() {
    if (!files) return;
    if (files->timer != -1) sh4_sched_unregister(files->timer);
    const bool audited = files->events != nullptr;
    if (audited) {
        const bool bad = ferror(files->events) != 0;
        const int status = fclose(files->events);
        files->events = nullptr;
        if (bad || status) throw f355::Error("Incomplete F355 file audit");
    }
    FILE* out = nowide::fopen((files->output + "/file-report.json").c_str(), "wbx");
    if (!out) throw f355::Error("Cannot create F355 file report");
    bool ok = fputc('{', out) != EOF;
#ifdef F355_STANDALONE
    ok = ok && f355BootReport(out) >= 0;
#endif
#ifdef F355_NATIVE_DEVICES
    ok = ok && f355::media::report(out) >= 0;
#endif
    const int written = fprintf(out,
        "\"mode\":\"%s\",\"track_sectors\":%llu,\"gd_requests\":%llu,\"gd_sectors\":%llu,"
        "\"compared_sectors\":%llu,\"audited_services\":%llu,\"native_calls\":%llu,"
        "\"host_calls\":%llu,\"native_dma_requests\":%llu,\"idle\":%s}\n",
        files->shadow() ? "shadow" : "native", files->trackSectors, files->requests,
        files->sectors, files->compared, files->services, files->nativeCalls, files->hostCalls,
        files->dmaRequests, files->drive.idle() ? "true" : "false");
    if (fclose(out) || !ok || written < 0) throw f355::Error("Incomplete F355 file report");
#ifdef F355_NATIVE_DEVICES
    f355::media::unmount();
#endif
    files.reset();
}
