// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/ram.h"
#include "../../src/runtime/boot/boot.h"
#include <stdexcept>
#include <vector>

namespace {
using namespace f355::cpu;
static_assert(mainRamSize == f355::boot::ramBytes);

void check(bool ok) {
    if (!ok) throw std::runtime_error("F355 RAM check failed");
}

void aliases() {
    std::vector<std::uint8_t> ram(mainRamSize);
    ram[0] = 0x5b;
    ram[1] = 0x08;
    ram[mainRamSize - 2] = 0xab;
    ram[mainRamSize - 1] = 0xcd;
    for (unsigned page = 0; page < 256; ++page) {
        const auto base = page << 24;
        const auto region = base >> 29;
        const bool allowed = (region == 0 || region == 4 || region == 5)
            && (base & 0x1fffffffu) == 0x0c000000u;
        std::uint16_t op = 0x1234;
        check(inMainRam(base) == allowed);
        check(readOpcode(ram.data(), base, op) == allowed);
        check(op == (allowed ? 0x085b : 0x1234));
        check(readOpcode(ram.data(), base + mainRamSize - 2, op) == allowed);
        check(op == (allowed ? 0xcdab : 0x1234));
        check(!readOpcode(ram.data(), base + 1, op));
        check(!readOpcode(ram.data(), base + mainRamSize - 1, op));
        check(op == (allowed ? 0xcdab : 0x1234));
    }
}

void liveCode() {
    std::vector<std::uint8_t> ram(mainRamSize);
    std::uint16_t op = 0;
    ram[0x8300] = 0x09;
    check(readOpcode(ram.data(), f355::boot::entry, op) && op == 0x0009);
    storeRam(ram.data(), 0x8c008300, std::uint16_t(0x002b));
    check(readOpcode(ram.data(), 0x0c008300, op) && op == 0x002b);
    storeRam(ram.data(), 0xac008301, std::uint8_t(0xa1));
    check(readOpcode(ram.data(), 0x8c008300, op) && op == 0xa12b);
    check(readOpcode(ram.data(), f355::boot::entry, op) && op == 0xa12b);
}

void dataBounds() {
    for (unsigned page = 0; page < 256; ++page) {
        const auto base = page << 24;
        for (const auto bytes : {1u, 2u, 4u, 8u}) {
            const unsigned alignment = bytes == 8 ? 4 : bytes;
            for (unsigned n = 0; n < 16; ++n) {
                check(ramAccess(base + n, bytes) == (inMainRam(base) && n % alignment == 0));
                const auto tail = base + (mainRamSize - 1 - n);
                check(ramAccess(tail, bytes) == (inMainRam(base) && n + 1 >= bytes && tail % alignment == 0));
            }
        }
    }
    for (auto invalid : {0u, 3u, 5u, 16u, 0xffffffffu})
        check(!ramAccess(0x0c000000, invalid));
    check(!ramAccess(0x0cfffffc, 8));
    check(ramAccess(0x8cfffff4, 8));
}

void sharedData() {
    std::vector<std::uint8_t> storage(mainRamSize + 2, 0xa5);
    auto* ram = storage.data() + 1; // Deliberately unaligned host pointer.
    storeRam(ram, 0xac000000, std::uint32_t(0xff008180));
    check(loadRam<std::uint8_t>(ram, 0x0c000000) == 128);
    check(loadRam<std::uint16_t>(ram, 0x8c000000) == 0x8180);
    storeRam(ram, 0x0c000001, std::uint8_t(0x42));
    storeRam(ram, 0x8c000002, std::uint16_t(0x1234));
    check(loadRam<std::uint32_t>(ram, 0xac000000) == 0x12344280);

    // Preserve FP payload bits without converting through a host double.
    constexpr std::uint64_t bits = 0xfff81234deadbeefull;
    for (auto offset : {4u, mainRamSize - 8}) {
        storeRam(ram, 0x8c000000 + offset, bits);
        check(loadRam<std::uint64_t>(ram, 0xac000000 + offset) == bits);
        check(loadRam<std::uint32_t>(ram, 0x0c000000 + offset) == 0xdeadbeef);
        check(loadRam<std::uint32_t>(ram, 0x0c000004 + offset) == 0xfff81234);
    }
    check(storage.front() == 0xa5 && storage.back() == 0xa5);
}
} // namespace

int main() {
    aliases();
    liveCode();
    dataBounds();
    sharedData();
}
