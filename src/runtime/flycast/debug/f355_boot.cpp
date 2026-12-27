// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone replacement for the host's reios entry points. Register values
// follow the console handoff in the pinned Flycast core/reios/reios.cpp.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/registers.h"
#include "../../machine/holly.h"
#include "../../av/graphics.h"
#endif
#include "f355_device.h"
#include "../../boot/boot.h"
#include "../../app/storage.h"
#include "f355_device_bus.h"
#include "f355_audio_registers.h"
#include "f355_boot.h"
#ifndef F355_MACHINE
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_mmr.h"
#include "hw/sh4/modules/mmu.h"
#include "hw/holly/sb.h"
#include "hw/pvr/pvr_regs.h"
#endif
#ifdef F355_MACHINE
#include "../../machine/records.h"
#else
#include "serialize.h"
#endif
#include <nowide/cstdlib.hpp>
#include <xxhash.h>

void f355GdService();
#ifdef F355_NATIVE_DEVICES
#include "f355_firmware.h"
#else
ip_meta_t ip_meta{};
#endif

namespace {
using namespace f355::boot;
#ifdef F355_NATIVE_DEVICES
u8* flashData() {
    auto& image = f355::firmware::image;
    return image.resetWord() == trap ? image.flash.data() : nullptr;
}
#else
static_assert(trap == REIOS_OPCODE);
DCFlashChip* chip = nullptr;
u8* flashData() { return chip && chip->size == flashBytes ? chip->data : nullptr; }
#endif
std::string ip, program;
struct {
    u64 boots, init, id, info, reads, writes, misc, ramHash;
} counts{};

void handoff(f355::Registers& ctx, const u8* flash) {
#ifdef F355_NATIVE_DEVICES
    const auto* userSettings = f355::firmware::image.settings();
#else
    flash_syscfg_block config{};
    const bool found = chip->ReadBlock(FLASH_PT_USER, FLASH_USER_SYSCFG, &config) != 0;
    const auto* userSettings = found ? reinterpret_cast<const u8*>(&config.time_lo) : nullptr;
#endif
    install(f355::device::ram(), RAM_SIZE, flash, userSettings, ip, program);
    counts.ramHash = XXH64(f355::device::ram(), RAM_SIZE, 0);
    // Park the sound CPU until the game installs its driver.
    f355::bus::write(0x80800000, 0xeafffffe, 4);
    f355::audio::initializeInterrupts();
    DMAC_DMAOR.full = 0x8201;
    BSC_PCTRA.full = 0x000a03f0;
    ctx.r[15] = ctx.sgr = 0x8d000000;
    ctx.gbr = ctx.vbr = 0x8c000000;
    ctx.ssr = 0x40000001;
    ctx.spc = 0x8c000776;
    ctx.dbr = 0x8c000010;
    ctx.pr = 0xac00043c;
    ctx.fpul = 0;
    ctx.sr.status = ctx.old_sr.status = 0x400000f0;
    ctx.sr.T = 1;
    ctx.fpscr.full = ctx.old_fpscr.full = 0x00040001;
    ctx.pc = entry;
    ++counts.boots;
}

// The previous standalone snapshot stored an unused GD HLE queue followed
// by a dormant scheduler slot. Keep its wire format. Real transfers and
// deadlines are saved separately by f355SaveDrive.
constexpr std::array<u32, 19> idleQueue{0xffffffff, 2};
constexpr std::array<int, 3> idleTimer{0, -1, -1};
} // namespace

void reios_init() { counts = {}; }
void reios_term() {
#ifndef F355_NATIVE_DEVICES
    chip = nullptr;
#endif
    ip.clear();
    program.clear();
}
#ifndef F355_NATIVE_DEVICES
void reios_serialize(Serializer& ser) {
    ser << idleQueue << false << u64(0) << idleTimer;
}
#endif
void reios_deserialize(Deserializer& deser) {
    decltype(idleQueue)::value_type queue[19];
    bool dma;
    u64 end;
    int timer[3];
    deser >> queue >> dma >> end >> timer;
    if (!std::equal(idleQueue.begin(), idleQueue.end(), queue) || dma || end ||
        !std::equal(idleTimer.begin(), idleTimer.end(), timer))
        throw f355::Error("Unexpected legacy GD state in F355 snapshot");
}

#ifdef F355_NATIVE_DEVICES
std::string f355LoadGameId() {
#else
void reios_disk_id() {
#endif
    try {
        const char* index = nowide::getenv("F355_FILE_INDEX");
        if (!index || !*index) throw std::runtime_error("Missing F355 boot directory");
        const auto root = std::filesystem::u8path(index).parent_path();
        ip = f355::app::read(root / "IP.BIN", ipBytes);
        program = f355::app::read(root / "1ST_READ.BIN", programBytes);
        checkImages(ip, program);
        if (f355::app::digest(ip) != "2ae71b61f4bff15afcef7861fa8c6b2b3342f72f49339fd8f236901992c4e101" ||
            f355::app::digest(program) != "bf4d89d5ad20db276bd58c24e9f7c6b874d53b18ae000aaed75845fe3ace6a20")
            throw std::runtime_error("Wrong F355 USA boot file digest");
#ifdef F355_NATIVE_DEVICES
        return ip.substr(0x40, 10); // IP.BIN product number
#else
        std::memcpy(&ip_meta, ip.data(), sizeof(ip_meta));
#endif
    } catch (const std::exception& e) {
        throw f355::Error(e.what());
    }
}

#ifndef F355_NATIVE_DEVICES
void reios_set_flash(MemChip* flash) {
    chip = static_cast<DCFlashChip*>(flash);
}
void reios_reset(u8* rom) {
    std::memset(rom, 0, BIOS_SIZE);
    std::memcpy(rom, &trap, sizeof(trap));
    std::memset(f355::device::ram(), 0, RAM_SIZE);
}
#endif

void DYNACALL reios_trap(f355::Registers* ctx, u32 op) {
    auto* flash = flashData();
    if (!flash || RAM_SIZE != ramBytes || op != trap || f355::device::translated())
        throw f355::Error("Unsupported F355 BIOS context");
    const u32 site = ctx->pc - 2;
    const auto cmd = ctx->r[7];
    auto& result = ctx->r[0];
    try {
        if (site == 0xa0000000) return handoff(*ctx, flash);
        switch (site & 0x1fffffff) {
        case driveVector:
            f355GdService();
            break;
        case systemVector:
            if (cmd == 0) {
                systemInfo(f355::device::ram(), flash);
                result = 0;
                ++counts.init;
            } else if (cmd == 3) {
                result = systemId;
                ++counts.id;
            } else throw std::runtime_error("Unsupported system service");
            break;
        case flashVector:
            result = flashCall(flash, f355::device::ram(), cmd, ctx->r[4], ctx->r[5], ctx->r[6]);
            if (cmd == 0) ++counts.info;
            else if (cmd == 1) ++counts.reads;
            else ++counts.writes;
            break;
        case miscVector:
            if (ctx->r[4]) throw std::runtime_error("Unsupported misc service");
            SB_GDSTARD = dmaEnd;
            SB_IML2NRM = 0;
#ifdef F355_MACHINE
            f355::graphics::border(result = 0x00c0bebc);
#else
            result = VO_BORDER_COL.full = 0x00c0bebc;
#endif
            ++counts.misc;
            break;
        default:
            throw std::runtime_error("Unsupported BIOS vector");
        }
        ctx->pc = ctx->pr;
    } catch (const std::exception& e) {
        char context[80];
        std::snprintf(context, sizeof(context), " (F355 BIOS pc=%08x r4=%08x r7=%08x)", site, ctx->r[4], cmd);
        throw f355::Error(std::string(e.what()) + context);
    }
}

int f355BootReport(FILE* out) {
    return fprintf(out,
        "\"native_boot\":{\"boots\":%llu,\"ram_xxh64\":\"%016llx\",\"system_init\":%llu,"
        "\"system_id\":%llu,\"flash_info\":%llu,\"flash_read\":%llu,\"flash_write\":%llu,\"misc\":%llu},",
        counts.boots, counts.ramHash, counts.init, counts.id, counts.info, counts.reads, counts.writes, counts.misc);
}
