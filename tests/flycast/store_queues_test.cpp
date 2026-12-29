// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/store_queues.h"
#include "../../src/runtime/cpu/fast_region.h"
#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>

namespace {
using namespace f355::cpu::storeQueue;
using Line = std::array<std::uint8_t, 32>;

void check(bool ok) {
    if (!ok) throw std::runtime_error("F355 store queue test failed");
}

// A prefix makes an accidental assumption that the queues start at byte
// zero visible. The word adjacent to queue one is part of the contract.
struct Context {
    std::uint32_t prefix;
    Line sq_buffer[2];
    float xf[2];
};

void fastTransfers() {
    namespace cpu = f355::cpu;
    std::vector<std::uint8_t> ram(cpu::mainRamSize);
    std::uint8_t queues[64]{};
    float fr[16]{}, xf[16]{};
    std::uint32_t r[16]{}, scratch{};
    int cycles = 0;
    cpu::region::Pipeline pipeline{};
    cpu::onChip::Storage local{};
    cpu::fast::Context machine{
        {r, scratch, scratch, scratch, cycles, pipeline, ram.data()},
        {{scratch, scratch}, r, scratch, scratch, scratch, scratch, scratch, scratch,
         scratch, scratch, scratch, scratch, fr, xf},
        {local}, queues
    };
    cpu::fast::Memory mem(machine, 0x0c000010, 0x0c000016);
    constexpr std::uint64_t bits = 0xffc1234587654321ull;
    for (unsigned size : {4u, 8u}) {
        for (unsigned base : {0x0c000000u, 0x8c000000u, 0xac000000u, 0x0cffffe0u,
                              0xe0000000u, 0xe3ffffc0u}) {
            for (unsigned offset = 0; offset < 64; ++offset) {
                const auto address = base + offset;
                const bool queue = contains(address);
                const bool allowed = queue ? !(address & 3) :
                    mem.Ram::allowed(address, 4) && (size == 4 || mem.Ram::allowed(address+4, 4));
                check(mem.allowedTransfer(address, size) == allowed);
                if (!allowed) continue;
                mem.writeTransfer(address, bits, size);
                const auto expected = size == 4 ? std::uint32_t(bits) : bits;
                check(mem.readTransfer(address, size) == expected);
                check(mem.read(address, 4) == std::uint32_t(bits));
                if (size == 8) {
                    const auto high = queue && offset == 60
                        ? std::uint32_t(cpu::fast::FloatBits<std::uint32_t>{xf})
                        : mem.read(address+4, 4);
                    check(high == bits >> 32);
                }
            }
        }
    }
}

void fillMirrors() {
    for (unsigned page = 0; page < 256; ++page) {
        const bool queue = page >= 0xe0 && page <= 0xe3;
        check(contains(page << 24) == queue);
        check(contains((page << 24) | 0xffffff) == queue);
    }
    for (unsigned base : {0xe0000000u, 0xe1000040u, 0xe2345600u, 0xe3ffffc0u}) {
        for (unsigned offset = 0; offset < 64; offset += 4) {
            Context ctx{};
            std::memset(&ctx, 0xa5, sizeof(ctx));
            const auto address = base + offset;
            const auto alias = 0xe0000000u + offset;
            constexpr std::uint64_t pair = 0xffc1234587654321ull;
            store(ctx, address, pair);
            check(load<std::uint64_t>(ctx, alias) == pair);
            check(load<std::uint32_t>(ctx, alias) == 0x87654321u);
            // Check every byte, including the transition into queue one at
            // offset 28 and the spill into xf[0] at 60. No wrap at byte 64.
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(&ctx);
            const auto start = offsetof(Context, sq_buffer) + offset;
            for (std::size_t i = 0; i < sizeof(ctx); ++i) {
                const auto expected = i >= start && i < start + 8
                    ? std::uint8_t(pair >> ((i - start) * 8)) : 0xa5;
                check(bytes[i] == expected);
            }
            store(ctx, alias, std::uint32_t(0x1234abcd));
            check(load<std::uint64_t>(ctx, address) == 0xffc123451234abcdull);
        }
    }
}

void fillThenFlush() {
    Context ctx{};
    std::array<std::uint8_t, 128> ram{};
    for (unsigned offset = 0; offset < 64; offset += 4)
        store(ctx, 0xe0000000u + offset, std::uint32_t(offset + 1));
    store(ctx, 0xe100001cu, std::uint64_t(0x2222222211111111ull));
    check(std::all_of(ram.begin(), ram.end(), [](auto b) { return b == 0; }));
    writeRam(0xe300007fu, ctx.sq_buffer, ram.data(), 127);
    check(ram[96] == 0x22 && ram[124] == 61 && ram[92] == 0);
    writeRam(0xe2000040u, ctx.sq_buffer, ram.data(), 127);
    check(ram[64] == 1 && ram[92] == 0x11 && ram[96] == 0x22);
    check(load<std::uint64_t>(ctx, 0xe000001c) == 0x2222222211111111ull);
}

void selectDestination() {
    for (unsigned area = 0; area < 8; ++area) {
        check(route(true, area) == Route::translated);
        check(route(false, area) == (area == 3 ? Route::ram : area == 4 ? Route::graphics : Route::bus));
        const auto base = area * 0x04000000u;
        check(busAddress(0xe000001fu, area) == base);
        check(busAddress(0xe000003fu, area) == base + 32);
        check(busAddress(0xe320005bu, area) == base + 0x03200040u);
        check(busAddress(0xe3ffffffu, area) == base + 0x03ffffe0u);
    }
}

void flushMirrors() {
    constexpr unsigned size = 16 * 1024 * 1024;
    std::vector<std::uint8_t> ram(size, 0xff);
    Line queues[2];
    for (unsigned i = 0; i < 32; ++i) {
        queues[0][i] = std::uint8_t(i);
        queues[1][i] = std::uint8_t(i + 32);
    }
    for (unsigned mirror = 0; mirror < 4; ++mirror) {
        const auto base = 0xe0000000u + mirror * size;
        for (unsigned offset : {0u, 32u, 0x234560u, size - 64, size - 32}) {
            const auto line = ram.begin() + offset;
            const auto& expected = queues[(offset / 32) % 2];
            for (unsigned low = 0; low < 32; ++low) {
                writeRam(base + offset + low, queues, ram.data(), size - 1);
                check(std::equal(expected.begin(), expected.end(), line));
                std::fill_n(line, 32, 0xff);
            }
        }
    }
    check(std::all_of(ram.begin(), ram.end(), [](auto b) { return b == 0xff; }));
}
} // namespace

int main() {
    fastTransfers();
    fillMirrors();
    fillThenFlush();
    selectDestination();
    flushMirrors();
}
