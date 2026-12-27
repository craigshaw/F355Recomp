// SPDX-License-Identifier: GPL-2.0-or-later
// F355 uses the installed files via files::Drive. Only console status,
// configuration latches and the idle V59 record sit on the hardware bus.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/holly.h"
#endif
#include "f355_media.h"
#include "f355_system_bus.h"
#ifndef F355_MACHINE
#include "hw/holly/sb.h"
#include "hw/holly/holly_intc.h"
#endif
#include "../../app/snapshot_stream.h"
#include <array>
#include <cstring>

namespace f355::media {
namespace {
struct Ports {
    u8 command = 0;
    u32 disc = 0, select = 0xa0, error = 0, reason = 0, features = 0, count = 0;
    u32 sector = 1, status = 0;
    u16 bytes = 0;
};
Ports ports;
unsigned reads, writes, starts;
bool installed;

void enable(u32, u32 value) {
    SB_GDEN = value & 1;
    if (!SB_GDEN) SB_GDST = 0;
}
void start(u32, u32 value) {
    if ((SB_GDST | value) & 1) {
        ++starts;
        if (SB_GDEN) throw f355::Error("Unexpected raw GD DMA in F355");
        SB_GDST = 1;
    }
}

// The data-only profile has no raw packet, audio track, PIO or DMA payload.
// Keep the pinned V59 stream field widths, including the single-byte command.
constexpr u8 identity[32] = {
    0, 0, 0, 0, 0, 0xb4, 0x19, 0, 0, 8, 'S', 'E', ' ', ' ', ' ', ' ', ' ', ' ',
    'R','e','v',' ','6','.','4','3','9','9','0','4','0','8'
};
constexpr std::array<u32, 15> idleTransfer{}; // sense, packet, mode, read, DMA and PIO
constexpr std::array<u32, 6> idleAudio{};    // CDDA and command state
}

void reset(bool hard) {
    if (hard) {
        reads = writes = starts = 0;
        bus::registers.bind<SB_GDEN_addr>(nullptr, enable);
        bus::registers.bind<SB_GDST_addr>(nullptr, start);
    }
    SB_GDEN = SB_GDST = 0;
    ports = {};
    if (installed) {
        // Reset starts from BUSY and reports PAUSE. Insertion into an
        // already idle controller instead reports STANDBY.
        ports.disc = 0x80;
        ports.sector = 0x81;
    }
}
void present() {
    installed = true;
    ports.disc = 0x80;
    ports.sector = 0x82; // GD format, spindle on standby
}

void unmount() { installed = false; }

u32 read(u32 address) {
    ++reads;
    switch (address) {
    case 0x5f7018: return ports.status;
    case 0x5f7084: return ports.error;
    case 0x5f7088: return ports.reason;
    case 0x5f708c: return ports.sector;
    case 0x5f7090: return ports.bytes & 255;
    case 0x5f7094: return ports.bytes >> 8;
    case 0x5f7098: return ports.select;
    case 0x5f709c:
        asic_CancelInterrupt(holly_GDROM_CMD);
        return (ports.select & 16) ? 0 : ports.status;
    default: return 0;
    }
}
void write(u32 address, u32 value, unsigned width) {
    ++writes;
    switch (address) {
    case 0x5f7084: ports.features = u8(value); break;
    case 0x5f7088: ports.count = u8(value); break;
    case 0x5f7090: ports.bytes = (ports.bytes & 0xff00) | u8(value); break;
    case 0x5f7094: ports.bytes = (ports.bytes & 255) | (u8(value) << 8); break;
    case 0x5f7098: ports.select = 0xa0 | (value & 31); break;
    case 0x5f709c:
        if (width != 1 || (ports.select & 16)) break;
        switch (u8(value)) {
        case 0x08: // soft reset signature
            ports.error = ports.reason = 1;
            ports.status = 0;
            ports.sector = ports.disc | 1;
            ports.bytes = 0xeb14;
            break;
        case 0xec: // IDENTIFY on a packet device returns the ATA signature and aborts
            ports.select = 0xa0;
            ports.sector = ports.count = 1;
            ports.bytes = 0xeb14;
            ports.error = 4;
            ports.status = 0x41;
            asic_RaiseInterrupt(holly_GDROM_CMD);
            break;
        case 0x00: // NOP abort
        case 0x90: // diagnostic
        case 0xef: // set features
            ports.error &= ~4u;
            if (!value) ports.error |= 4;
            if (value == 0x90) ports.error = 1;
            ports.status = value == 0xef ? 0x40 : 0x41;
            asic_RaiseInterrupt(holly_GDROM_CMD);
            break;
        default: throw f355::Error("Unsupported raw ATA command in F355");
        }
        ports.command = u8(value);
        break;
    }
}

void save(snapshot::Writer& out) {
    const auto& p = ports;
    out << identity << idleTransfer << p.command << idleAudio << p.disc << u32(0)
        << p.select << p.error << p.reason << p.features << p.count << p.sector << p.status << p.bytes;
}
void load(snapshot::Reader& in) {
    u8 id[sizeof(identity)];
    std::array<u32, 15> transfer;
    std::array<u32, 6> audio;
    u32 mode;
    Ports p;
    in >> id >> transfer;
    if (std::memcmp(identity, id, sizeof(id)) || transfer != idleTransfer)
        throw f355::Error("Unsupported F355 hardware drive transfer");
    in >> p.command >> audio >> p.disc >> mode >> p.select >> p.error >> p.reason
       >> p.features >> p.count >> p.sector >> p.status >> p.bytes;
    if (audio != idleAudio || mode || p.disc != 0x80
        || (p.sector != 1 && p.sector != 0x81 && p.sector != 0x82)
        || (p.select & ~31u) != 0xa0 || (p.status & 0x88))
        throw f355::Error("Invalid F355 hardware drive state");
    ports = p;
}
int report(FILE* out) {
    return std::fprintf(out, "\"raw_drive\":{\"reads\":%u,\"writes\":%u,\"starts\":%u},", reads, writes, starts);
}
} // namespace f355::media

// AICA requests one external CD audio sector per 588 stereo samples.
// Installed F355 data uses the game's own sound driver for all playback.
void libCore_CDDA_Sector(s16* sector) { std::memset(sector, 0, 2352); }
