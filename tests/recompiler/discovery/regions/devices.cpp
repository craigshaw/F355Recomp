// SPDX-License-Identifier: GPL-2.0-or-later
// Run the same register trace against the retained release and the real
// game link. Uses an isolated flash seed, no renderer or game instructions.
#include "debug/f355_control_registers.h"
#include "debug/f355_device.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_mmr.h"
#include "hw/sh4/sh4_sched.h"
#include "serialize.h"
#include "hw/holly/sb.h"
#include <array>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <fstream>
#include <vector>
#include "../../../../src/runtime/boot/boot.h"
#include "debug/f355_boot.h"
#include "../../../../src/runtime/app/settings.h"
#include "cfg/option.h"
#ifdef F355_NATIVE_DEVICES
namespace f355::desktop { void configure(const app::Desktop&, const app::SessionPaths&); }
#include "debug/f355_console.h"
#include "debug/f355_accessories.h"
#include "debug/f355_machine.h"
#include "debug/f355_serial.h"
#include "debug/f355_media.h"
#include "debug/f355_firmware.h"
#else
#include "imgread/common.h"
#include "hw/flashrom/nvmem.h"
#include "hw/gdrom/gdrom_if.h"
#endif

namespace {
using namespace f355;
void require(bool test) {
    if (!test) throw std::runtime_error("F355 device ownership check failed");
}
#ifdef F355_NATIVE_DEVICES
void pendingReply() {
    // A V59 snapshot can be taken between submission and delivery.
    // Round-trip a two-word reply so that dropping the tail is detectable.
    std::array<u8, 128> expected{}, actual{};
    Serializer source(expected.data(), expected.size());
    source << true << false << u32(1) << u32(0x0c000020) << u32(2)
           << u32(0x01200008) << u32(0x13579bdf);
    constexpr u8 sockets[]{
        1, 0, 1, 0, 10, 10, 10, 0, 0,
        10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10
    };
    source << sockets;
    Deserializer input(expected.data(), source.size());
    accessories::load(input);
    require(input.size() == source.size());
    // A fourth attachment must fail before replacing the pending reply.
    expected[source.size() - 1] = 1;
    bool rejected = false;
    try {
        Deserializer broken(expected.data(), source.size());
        accessories::load(broken);
    } catch (const FlycastException&) { rejected = true; }
    require(rejected);
    expected[source.size() - 1] = 10;
    Serializer result(actual.data(), actual.size());
    accessories::save(result);
    require(result.size() == source.size() && actual == expected);
}

void memory() {
    console::map();
    auto& c = machine.registers();
    c.pc = 0x8c001000;
    static_assert(sizeof(cpu::RegisterFile) < 512);
    require(&device::registers() == &c && device::ram() == machine.ram());
    require(GetMemPtr(0xacffffff, 1) == machine.ram() + 0xffffff);
    require(!GetMemPtr(0x8cffffff, 2) && !GetMemPtr(0x0c000002, ~0u));
    require(!GetMemPtr(0xec000000, 4));
    addrspace::write32(0x8c000000, 0xaabbccdd);
    require(addrspace::read32(0xac000000) == 0xaabbccdd);
    // Cross a physical mirror in each direction. A bulk copy would overrun.
    const u32 words[] = {0x12345678, 0x76543210};
    WriteMemBlock_nommu_ptr(0x0cfffffc, words, sizeof(words));
    WriteMemBlock_nommu_dma(0x0c000020, 0x0cfffffc, sizeof(words));
    require(!std::memcmp(device::ram() + 32, words, sizeof(words)));
    addrspace::write32(0xe0000020, words[0]);
    const auto image = machine.capture();
    c = {};
    machine.restore(image);
    require(addrspace::read32(0xe3000020) == words[0]);
    control::write(0xff000038, 12, 4);
    device::flushQueue(0xe0000060, c);
    require(addrspace::read32(0x0c000060) == words[0]);
}
#endif

void sample(u32 address, unsigned width, u32 value) {
    control::write(address, value, width);
    std::printf("PORT %08x %u %08x\n", address, width, u32(control::read(address, width)));
}

void ports() {
    for (u32 base : {0xff200000u, 0xff800000u, 0xffc00000u, 0xffc80000u, 0xffe00000u,
                     0xffa00000u, 0xffd00000u, 0xffd80000u}) {
        for (unsigned i = 0; i < 20; ++i) {
            // Leave manual DMA and timer starts disabled during mask tests.
            const u32 address = base + 4 * i;
            const u32 value = address == 0xffd80004 ? 0 : 0xfffffffe;
            for (unsigned width : {1, 2, 4}) {
                std::printf("PORT %08x %u %08x\n", address, width, u32(control::read(address, width)));
                sample(address, width, value);
            }
        }
    }
    for (unsigned mode : {8, 11, 12}) {
        sample(0xff80002c, 4, mode);
        for (unsigned pins : {0, 2}) sample(0xff800030, 2, pins);
    }

    constexpr u32 serialBase = 0xffe80000;
    sample(serialBase, 2, 0x20);
    sample(serialBase + 4, 1, 12);
    sample(serialBase + 8, 2, 0xa0);
    for (unsigned i = 0; i < 19; ++i) sample(serialBase + 12, 1, i);
    sample(serialBase + 16, 2, 0);
    std::array<u8, 512> record{};
    Serializer output(record.data(), record.size());
#ifdef F355_NATIVE_DEVICES
    serial::save(output);
#else
    SCIFSerialPort::Instance().serialize(output);
#endif
    for (size_t i = 0; i < output.size(); ++i) std::printf("FIFO %02x\n", record[i]);
    sample(serialBase + 24, 2, 4);
    Deserializer input(record.data(), output.size());
    SCIF[6] = 0;
#ifdef F355_NATIVE_DEVICES
    serial::load(input);
#else
    SCIFSerialPort::Instance().deserialize(input);
#endif
    require(input.size() == output.size());
    for (unsigned i = 0; i < 17; ++i) {
        auto& next = device::countdown();
        const int elapsed = next + 1;
        next -= elapsed;
        sh4_sched_tick(elapsed);
        std::printf("FIFO %u %04x %04x %d\n", i, u32(control::read(serialBase + 28, 2)),
                    u32(control::read(serialBase + 16, 2)), next);
    }
    require(!control::read(serialBase + 28, 2));
}

// Compare every mapped byte and each V59 phase with the retained release.
// Exercise the real BIOS entry and resume interrupted commands in both builds.
void firmwarePorts() {
    constexpr u32 base = 0x00200000;
#ifdef F355_NATIVE_DEVICES
    firmware::start();
    auto read = [](u32 offset) { return addrspace::read8(0xa0200000 + offset); };
    auto write = [](u32 offset, u8 byte) { addrspace::write8(0x80200000 + offset, byte); };
    auto readWord = [](u32 address) { return addrspace::read32(address); };
    auto reset = [] { firmware::image.reset(false); };
    auto save = firmware::save;
    auto load = firmware::load;
    require(!addrspace::read32(0x02000000) && !addrspace::read32(0x02200000));
    addrspace::write32(0xa0000000, 0x12345678);
#else
    mem_b.alloc(RAM_SIZE);
    set_user_data_dir("data");
    config::Region = 1;
    config::Language = 1;
    config::Broadcast = 0;
    nvmem::init();
    require(nvmem::loadHle());
    auto read = [](u32 offset) { return nvmem::readFlash(offset, 1); };
    auto write = [](u32 offset, u8 byte) { nvmem::writeFlash(offset, byte, 1); };
    auto readWord = [=](u32 address) {
        return address < base ? nvmem::readBios(address, 4) : nvmem::readFlash(address, 4);
    };
    auto reset = nvmem::reset;
    auto save = nvmem::serialize;
    auto load = nvmem::deserialize;
#endif
    std::ofstream trace("firmware.bin", std::ios::binary);
    for (u32 a = 0; a < base + boot::flashBytes; a += 4) {
        const u32 word = readWord(a);
        trace.write(reinterpret_cast<const char*>(&word), 4);
    }
    require(readWord(0) == boot::trap);
    auto command = [&](u32 op, u32 arg, u32 length) {
        auto& cpu = device::registers();
        cpu.pc = boot::flashVector + 2;
        cpu.r[4] = arg;
        cpu.r[5] = 0xac000100;
        cpu.r[6] = length;
        cpu.r[7] = op;
        reios_trap(&cpu, boot::trap);
        return cpu.r[0];
    };
    auto* scratch = device::ram() + 0x100;
    for (u32 id = 0; id < 5; ++id) {
        require(command(0, id, 0) == 0);
        require(!std::memcmp(scratch, boot::partitions[id], 8));
    }
    require(command(1, 0x1db42, 4) == 0 && !std::memcmp(scratch, "\x00\x00\x5f\x90", 4));
    scratch[0] = 0x57;
    require(command(2, 0x18011, 1) == 1 && read(0x18011) == 0x57);

    auto roundTrip = [&](u32 phase) {
        std::vector<u8> bytes(8 + 4 + boot::flashBytes);
        Serializer out(bytes.data(), bytes.size());
        save(out);
        require(out.size() == bytes.size() && bytes[8] == phase);
        trace.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        reset();
#ifdef F355_NATIVE_DEVICES
        if (phase == 0) {
            bytes[8] = 8;
            bool rejected = false;
            try {
                Deserializer bad(bytes.data(), bytes.size());
                load(bad);
            } catch (const FlycastException&) { rejected = true; }
            require(rejected);
            bytes[8] = 0;
        }
#endif
        Deserializer in(bytes.data(), bytes.size());
        load(in);
        require(in.size() == bytes.size());
    };
    auto unlock = [&] { write(0x5555, 0xaa); write(0x2aaa, 0x55); };
    roundTrip(0);
    write(0x555, 0xaa);
    roundTrip(1);
    write(0x2aa, 0x55);
    roundTrip(2);
    write(0x555, 0xa0);
    roundTrip(3);
#ifdef F355_NATIVE_DEVICES
    addrspace::write16(base + 0x18010, 0);
    addrspace::write8(0x02218011, 0);
#else
    nvmem::writeFlash(0x18010, 0, 2);
#endif
    write(0x18011, 0xf3);
    require(read(0x18011) == 0x53);
    unlock(); write(0x5555, 0x80);
    roundTrip(4);
    write(0xaaa, 0xaa);
    roundTrip(5);
    write(0x555, 0x55);
    roundTrip(6);
    write(0x18000, 0x30);
    require(read(0x18011) == 0xff);
    for (u32 offset : {0u, 1u, 0x1a002u, 0x18002u}) {
        unlock(); write(0x5555, 0x90);
        roundTrip(7);
        const u32 id = offset == 0 ? 4 : offset == 1 ? 0xb0 : offset == 0x1a002 ? 1 : 0;
        require(read(offset) == id);
    }
    unlock(); write(0x5555, 0xa0); write(0x1a005, 0);
    require(read(0x1a005) == 'D');
    unlock(); write(0x5555, 0x80); unlock(); write(0x5555, 0x10);
    require(read(0x1a005) == 'D' && read(0x1c000) == 0xff && read(0x10000) == 0xff);
    unlock(); write(0x5555, 0xa0);
    reset();
    write(0x18011, 0);
    require(read(0x18011) == 0xff && readWord(0) == boot::trap);
    trace.close();
    require(bool(trace));
#ifdef F355_NATIVE_DEVICES
    firmware::flush();
    firmware::image.reset(true);
    require(!readWord(0) && !readWord(base + 0x1a000));
#else
    nvmem::saveFiles();
    nvmem::term();
    mem_b.free();
#endif
}

// Compare the launcher-to-backend conversion with the release's INI path.
// Exercise non-default preferences without starting a renderer or mixer.
void presentationSettings() {
    app::Settings preferences;
    preferences.view = presentation::View::original;
    preferences.vsync = false;
    preferences.fullscreen = true;
    preferences.scale = 3;
    preferences.volume = 65;
#ifdef F355_NATIVE_DEVICES
    const auto profile = preferences.desktop(false);
    desktop::configure(profile, {"test.files", "data", "."});
    const int width = profile.width, height = profile.height;
    const bool fullscreen = profile.fullscreen;
#else
    std::ofstream("data/emu.cfg") << "[config]\npvr.rend = 2\n" << preferences.hostOptions();
    set_user_config_dir("data");
    config::Settings::instance().reset();
    require(config::open());
    config::Settings::instance().load(false);
    const int width = config::loadInt("window", "width", 640);
    const int height = config::loadInt("window", "height", 480);
    const bool fullscreen = config::loadBool("window", "fullscreen", false);
#endif
    std::printf("DESKTOP %d %d %d %d %d %d %d %a\n", width, height, fullscreen,
                int(RenderType(config::RendererType)), int(config::RenderResolution), bool(config::VSync),
                int(config::AudioBufferSize), double(config::AudioVolume.dbPower()));
    // The volume curve has a separate fade below 10%.
    for (int level = 0; level <= 100; ++level) {
        config::AudioVolume.set(level);
#ifndef F355_NATIVE_DEVICES
        config::AudioVolume.calcDbPower();
#endif
        std::printf("GAIN %d %a\n", level, double(config::AudioVolume.dbPower()));
    }
}

void drivePorts() {
#ifdef F355_NATIVE_DEVICES
    media::reset(true);
    auto read = [](u32 address) { return addrspace::read8(address); };
    auto write = [](u32 address, u8 value) { addrspace::write8(address, value); };
#else
    libGDR_init();
    sb_Init();
    gdrom_reg_Reset(true);
    auto read = [](u32 address) { return ReadMem_gdrom(address, 1); };
    auto write = [](u32 address, u8 value) { WriteMem_gdrom(address, value, 1); };
#endif
    auto sample = [&](unsigned stage) {
        for (u32 address = 0x5f7000; address < 0x5f7100; address += 4) {
            const auto result = read(address);
            std::printf("MEDIA %u %08x %02x %08x\n", stage, address, unsigned(result), SB_ISTEXT);
        }
    };
    sample(0);
#ifdef F355_NATIVE_DEVICES
    media::mount("test.files");
#else
    require(gdr::initDrive("test.files"));
#endif
    require(read(0x5f708c) == 0x82);
    sample(1);
    sb_WriteMem(SB_GDST_addr, 1);
    require(SB_GDST == 1);
    sb_WriteMem(SB_GDEN_addr, 0);
    require(!SB_GDST);
    sb_WriteMem(SB_GDEN_addr, 3);
    require(SB_GDEN == 1);
    sb_WriteMem(SB_GDEN_addr, 0);

    auto snapshot = [&](unsigned stage) {
        std::array<u8, 256> bytes{};
        Serializer out(bytes.data(), bytes.size());
#ifdef F355_NATIVE_DEVICES
        media::save(out);
#else
        gdrom::serialize(out);
#endif
        require(out.size() == 8 + 155);
        std::printf("MEDIA %u record ", stage);
        for (size_t i = 8; i < out.size(); ++i) std::printf("%02x", bytes[i]);
        std::puts("");
        write(0x5f7094, 0x55);
        Deserializer in(bytes.data(), out.size());
#ifdef F355_NATIVE_DEVICES
        media::load(in);
#else
        gdrom::deserialize(in);
#endif
        require(in.size() == out.size());
    };
    snapshot(1);
    write(0x5f7084, 3);
    write(0x5f7088, 5);
    write(0x5f7090, 0x12);
    write(0x5f7094, 0x34);
    write(0x5f7098, 0x1f);
    write(0x5f709c, 0xef); // absent slave ignores commands
    sample(2);
    write(0x5f7098, 0);
    unsigned stage = 3;
    for (u8 command : {0xef, 0x00, 0x90, 0xec, 0x08}) {
        write(0x5f709c, command);
        snapshot(stage);
        sample(stage++);
    }
#ifdef F355_NATIVE_DEVICES
    media::reset(false);
#else
    gdrom_reg_Reset(false);
#endif
    sample(8);
    snapshot(8);
#ifndef F355_NATIVE_DEVICES
    sb_Term();
    libGDR_term();
#endif
}
} // namespace

int main() try {
    auto& p = settings.platform;
    p.system = DC_PLATFORM_DREAMCAST;
    p.ram_size = 16_MB;
    p.vram_size = 8_MB;
    p.aram_size = p.bios_size = 2_MB;
    p.flash_size = 128_KB;
    p.ram_mask = p.ram_size - 1;
    p.vram_mask = p.vram_size - 1;
    p.aram_mask = p.aram_size - 1;
#ifdef F355_NATIVE_DEVICES
    addrspace::initMappings();
    offline::reserve(offline::lid);
    console::init();
    memory();
    pendingReply();
#else
    std::unique_ptr<Sh4RCB> host(new Sh4RCB);
    p_sh4rcb = host.get();
    Sh4cntx = {};
    sh4_mmr_init();
#endif
    presentationSettings();
    firmwarePorts();
    ports();
    drivePorts();
#ifdef F355_NATIVE_DEVICES
    console::term();
    offline::release(offline::lid);
    addrspace::release();
    require(!machine.active());
#else
    sh4_mmr_term();
    p_sh4rcb = nullptr;
#endif
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
