// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/video/dma.h"
#include "../../src/runtime/cpu/dma.h"
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace f355::video;
using namespace f355::cpu;
constexpr auto linear = Layout::linear;
constexpr auto banked = Layout::banked;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void addresses() {
    for (Word segment : {0u, 0x80000000u, 0xa0000000u}) {
        for (Word page : {0x04000000u, 0x06000000u}) {
            check(layout(segment + page, 1, 1) == linear, "linear alias");
            check(layout(segment + page + 0x01000000, 0, 0) == banked, "banked alias");
        }
        check(layout(segment + 0x11000000, 1, 0) == banked, "lower selector");
        check(layout(segment + 0x13000000, 1, 0) == linear, "upper selector");
        check(layout(segment + 0x13000000, 0, 1) == banked, "selector change");
    }
    for (Word a : {0x03ffffffu, 0x08000000u, 0x10000000u, 0x10800000u, 0x12000000u,
                   0x14000000u, 0x24000000u, 0xc5000000u, 0xe4000000u})
        check(layout(a, 0, 0) == Layout::other, "other device");
    check(aligned(4, 8) && !aligned(2, 8) && !aligned(1, 2) && !aligned(0, 3), "width");
    for (Word physical = 0; physical < ramSize; ++physical) {
        const Word logical = ((physical & 4) ? ramSize / 2 : 0) + (physical / 8) * 4 + physical % 4;
        check(offset(logical + 0xa5800000, banked) == physical, "interleave");
        check(offset(physical + 0x04800000, linear) == physical, "linear mirror");
    }
    check(textureAddress(0x11000020, 1, 0) == 0xa5000020 &&
          textureAddress(0x13000020, 1, 0) == 0xa4000020, "DMA destination");
}

void cpuAccess() {
    std::vector<Byte> bytes(ramSize);
    bool dirty = false;
    Memory m{bytes.data(), 0x400000, 0x400004, dirty};
    constexpr Wide bits = 0x1234567889abcdefull;
    m.write(banked, 0x053ffffc, bits, 8);
    check(dirty && m.read(linear, 4, 4) == 0x12345678 &&
          m.read(linear, ramSize - 8, 4) == 0x89abcdef, "bank pair and watch");
    dirty = false;
    m.write(banked, 0x400004, 0x44, 2);
    m.write(banked, 0x400000, 0, 1);
    check(m.read(banked, 0x400000, 1) == 0x78 && !dirty, "ignored byte and exclusive end");
    m.write(linear, 0x400000, 0x1ff, 1);
    check(m.read(linear, 0x400000, 2) == 255 && !dirty, "linear byte");
    for (Layout view : {linear, banked}) {
        m.write(view, ramSize - 4, bits, 8);
        check(m.read(view, ramSize * 2 - 4, 8) == bits && m.read(linear, 0, 4) == 0x12345678,
              "pair wraps at mirror");
    }
    Byte line[32];
    for (Word i = 0; i < 32; ++i) line[i] = Byte(i + 1);
    m.line(banked, 0x1140001f, line);
    check(dirty && m.read(linear, 4, 4) == 0x04030201 && m.read(linear, 60, 4) == 0x201f1e1d,
          "banked queue line");
    m.line(linear, 0x117fffff, line);
    check(!std::memcmp(bytes.data() + ramSize - 32, line, 32), "last queue line");
}

void transfers() {
    std::vector<Byte> main(mainRamSize), bytes(ramSize);
    bool dirty = false;
    Memory m{bytes.data(), 0, 4, dirty};
    for (Layout view : {linear, banked}) {
        dirty = false;
        const Word src = mainRamSize - 64, dst = ramSize - 32;
        for (Word i = 0; i < 128; ++i) main[(src + i) % mainRamSize] = Byte(255 - i);
        m.transfer(view, dst, main.data(), src, 128, false);
        check(dirty == (view == banked), "watch across texture wrap");
        for (Word i = 0; i < 128; ++i)
            check(m.read(view, dst + i, 1) == 255 - i, "texture upload");
        dirty = false;
        m.transfer(view, dst, main.data(), src - 32, 128, true);
        for (Word i = 0; i < 128; ++i)
            check(main[(src - 32 + i) % mainRamSize] == 255 - i, "texture download");
        check(!dirty, "download is read only");
    }
    using Runs = std::vector<std::pair<Word, Word>>;
    Runs runs;
    auto submit = [&](const Byte* data, Word count) { runs.emplace_back(Word(data - main.data()), count); };
    packets(main.data(), 0x0dffffc0, 5, submit);
    check(runs == Runs{{mainRamSize - 64, 2}, {0, 3}}, "FIFO split");
    for (bool wide : {false, true}) for (bool scaled : {false, true}) {
        runs.clear();
        const Word table = 512, first = scaled ? 3 : 101, second = scaled ? 4 : 128;
        storeRam(main.data(), table, first);
        if (wide) storeRam(main.data(), table + 4, 2u);
        else storeRam(main.data(), table + 2, std::uint16_t(2));
        storeRam(main.data(), 96 + 24, 1u);
        storeRam(main.data(), 96 + 28, second);
        storeRam(main.data(), 128 + 24, 2u);
        storeRam(main.data(), 128 + 28, 1u);
        Word index = 0;
        check(sortedPackets(main.data(), table, 0, wide, scaled, index, submit) &&
              index == 2 && runs == Runs{{96, 1}, {128, 2}}, "sort links");
        storeRam(main.data(), 96 + 24, ~0u);
        check(!sortedPackets(main.data(), table, 0, wide, scaled, index, submit), "reject bad list");
    }
}

void manual() {
    for (Word code : {0, 1, 2, 3, 4, 5}) {
        const Word width = code == 0 ? 8 : code == 1 ? 1 : code == 2 ? 2 : 4;
        const Word expected = code == 4 ? 16 : 2;
        Word source = 32, dest = 128, calls = 0;
        dma::manual(source, dest, 2, code, 1, 2, [&](Word a, Word b, Word n) {
            check(a == 32 + calls * width && b == 128 - calls * width && n == width, "DMA order");
            ++calls;
        });
        check(source == 32 + expected * width && dest == 128 - expected * width &&
              calls == expected && dma::stride(0, width) == 0, "DMA steps");
    }
}
} // namespace

int main() {
    addresses();
    cpuAccess();
    transfers();
    manual();
}
