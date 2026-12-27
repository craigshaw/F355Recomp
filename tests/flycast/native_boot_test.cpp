// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/boot/flash.h"
#include <string>
#include <vector>

using namespace f355::boot;

static void check(bool ok) {
    if (!ok) throw std::runtime_error("Native boot test failed");
}
template<class F> static void reject(F fn) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Invalid boot or flash access accepted");
}

static void firmware() {
    Firmware image;
    reject([&] { image.format(""); });
    std::string ip(ipBytes, 'i');
    image.format(ip);
    check(image.readFlash(0x40, 2) == 0x3fc && image.readFlash(0x42, 1) == 'i');
    check(image.flash[0xff80] == 0x7f && image.flash[0x1ffc0] == 0x7f);
    check(image.settings() == image.flash.data() + 0x1c042);
    check(image.readFlash(0x1c042, 4) == 0x905f0000 && image.flash[0x1c047] == 1);
    check(!std::memcmp(image.flash.data() + 0x1a000, image.flash.data() + 0x1a0a0, 96));
    const auto formatted = std::string(image.flash.begin(), image.flash.end());
    image.start(formatted, 123);
    check(image.settings() && image.readFlash(0x1c042, 4) == 123);
    image.format(ip);
    check(!std::memcmp(image.flash.data(), formatted.data(), formatted.size()));
    image.reset(true);
    std::string seed(flashBytes, 0);
    reject([&] { image.start("", 0); });
    reject([&] { image.start(seed, 0); });
    check(!image.resetWord());
    // Two allocated copies of user block 5, followed by a free block.
    // CRC values are fixed independently of the runtime calculation.
    seed.replace(0x1c000, 17, "KATANA_FLASH____\x02");
    seed[0x1ffc0] = 0x3f;
    for (auto pos : {0x1c040, 0x1c080, 0x1c0c0}) {
        seed[pos] = 5;
        seed[pos + 62] = char(0xa9);
        seed[pos + 63] = char(0xb2);
    }
    image.start(seed, 0x12345678);
    check(image.settings() == image.flash.data() + 0x1c082);
    check(image.readFlash(0x1c082, 4) == 0x12345678);
    check(image.readFlash(0x1c0be, 2) == 0xd801);
    check(image.readFlash(0x1c042, 4) == 0 && image.readFlash(0x1c0c2, 4) == 0);
    check(image.readRom(0, 2) == trap && image.readRom(1, 1) == trap >> 8);
    check(image.readRom(0x1fffff, 4) == Word(trap) << 8);
    image.flash[0x1c0be] ^= 1;
    check(image.settings() == image.flash.data() + 0x1c042);
    image.flash[0x1c07e] ^= 1;
    check(!image.settings());
    image.reset(true);
    check(!image.resetWord() && !image.settings());
}

int main() {
    firmware();
    Byte rom[] = {Byte(trap), Byte(trap >> 8)};
    check(resetOpcode(rom, sizeof(rom)) == trap);
    rom[0] ^= 1;
    check(resetOpcode(rom, sizeof(rom)) != trap);
    check(resetOpcode(rom, 1) != trap && resetOpcode(nullptr, 2) != trap);

    std::vector<Byte> ram(ramBytes, 0), flash(flashBytes, 0xff);
    std::string ip(ipBytes, 'i'), program(programBytes, 'p');
    auto load = [&] {
        install(ram.data(), ramBytes, flash.data(), flash.data() + 12, ip, program);
    };
    reject(load);
    ip.replace(0x60, 16, "1ST_READ.BIN    ");
    reject([&] { checkImages(std::string_view(ip).substr(1), program); });
    program.push_back('x');
    reject(load);
    program.pop_back();
    reject([&] { install(ram.data(), ramBytes - 1, flash.data(), nullptr, ip, program); });
    check(ram[0] == 0 && ram[0x8000] == 0);
    flash[0x1a056] = 42;
    flash[0x1a004] = 43;
    flash[12] = 44;
    load();
    check(ram[0] == 0xff && ram[0x7fff] == 0xff && ram[0x68] == 42 && ram[0x74] == 43);
    check(ram[0x75] == 0 && ram[0x78] == 44);
    systemInfo(ram.data(), flash.data());
    check(ram[0x68] == 42 && ram[0x74] == 43 && ram[0x78] == 0 && ram[0x7f] == 0);
    check(std::memcmp(ram.data() + 0x8000, ip.data(), ip.size()) == 0);
    check(std::memcmp(ram.data() + 0x10000, program.data(), program.size()) == 0);
    check(ram[0x10000 + programBytes] == 0);
    check(ram[0xbc] == 6 && ram[0xbd] == 0x10 && ram[0xbf] == 0x8c);
    check(ram[0x1006] == 0x5b && ram[0x1007] == 8 && ram[0x10f0] == 0x5b);
    check(ram[0x3173] == 0xff && ram[0x3175] == 0x7f && ram[0x318e] == 0x86);
    check(ram[0x3237] == 0 && ram[0x3238] == 0xff);

    auto call = [&](Word cmd, Word arg, Word addr, Word n) {
        return flashCall(flash.data(), ram.data(), cmd, arg, addr, n);
    };
    check(call(0, 2, 0xacfffff8, 0xffffffff) == 0);
    check(ram[ramBytes - 7] == 0xc0 && ram[ramBytes - 6] == 1 && ram[ramBytes - 3] == 0x40);
    check(call(0, 5, 0xacfffff8, 0) == 0xffffffff);
    flash.back() = 0xf3;
    check(call(1, flashBytes - 1, 0x8cffffff, 1) == 0 && ram.back() == 0xf3);
    ram.back() = 0x5f;
    check(call(2, flashBytes - 1, 0x0cffffff, 1) == 1 && flash.back() == 0x53);
    reject([&] { call(3, 0x10000, 0xac000000, 0); });
    reject([&] { call(0, 0, 0x0cfffffc, 0); });
    reject([&] { call(1, 0, 0x8cffffff, 2); });
    reject([&] { call(1, 0, 0xec000000, 1); });
    reject([&] { call(2, flashBytes - 1, 0x0c000000, 2); });
    reject([&] { call(2, 0xffffffff, 0xac000000, 2); });
    reject([&] { call(2, 0, 0xac000000, 0xffffffff); });
    check(flash.back() == 0x53);
}
