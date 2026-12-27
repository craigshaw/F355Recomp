// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "ram.h"
#include <array>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace cases {
using Word = std::uint32_t;
using Byte = std::uint8_t;
using Words = std::array<Word, 69>;
using Ram = std::vector<Byte>;

struct Input {
    Words cpu;
    int cycles;
    Ram ram = Ram(f355::cpu::mainRamSize);

    Input(const char* name, const char* image) {
        std::ifstream registers(name, std::ios::binary), memory(image, std::ios::binary);
        if (!registers.read(reinterpret_cast<char*>(cpu.data()), sizeof(cpu)) ||
            !registers.read(reinterpret_cast<char*>(&cycles), sizeof(cycles)) ||
            !memory.read(reinterpret_cast<char*>(ram.data()), ram.size()))
            throw std::runtime_error("Incomplete checkpoint");
    }
};

struct Run {
    const char* name;
    bool fast;
    Word budget;
    Word remaining = 100;
    bool chain = false;
};

struct Output {
    Words cpu{};
    int cycles, unit, memory;
    Word steps, retired, slots;
    const char* reason;
};

enum class Change { None, Sentinel, TakeBranch, ThirdOpcode, ReturnSlot };

template<class Execute>
int check(int argc, char** argv, Execute execute) {
    if (argc != 3) return 2;
    Input fast("fast.bin", argv[1]), guarded("guarded.bin", argv[2]);
    auto run = [&](Run test, Change change = Change::None, int deadline = 0) {
        auto input = test.fast ? fast : guarded;
        if (deadline) input.cycles = deadline;
        auto& r = input.cpu;
        const Word stack = r[15] - 4;
        if (change == Change::ThirdOpcode || change == Change::ReturnSlot)
            input.ram[(r[56] & 0xffffff) + (change == Change::ThirdOpcode ? 4 : 8)] ^= 1;
        if (change == Change::Sentinel) {
            // At capture, R14, R15 and the stack word all happened to match.
            // Distinguish them so a missing push or pop cannot pass unnoticed.
            r[14] = 0x2468ace0;
            f355::cpu::storeRam<Word>(input.ram.data(), stack, 0x13579bdf);
        }
        if (change == Change::TakeBranch)
            f355::cpu::storeRam<Word>(input.ram.data(), r[9]+56, 0xffff);
        auto before = input.ram;
        const Output out = execute(test, input);
        // The only legal write in these two regions is one stack word.
        const Word saved = f355::cpu::loadRam<Word>(input.ram.data(), stack);
        if (test.fast && out.retired)
            f355::cpu::storeRam<Word>(before.data(), stack, r[14]);
        if (before != input.ram) throw std::runtime_error("Unexpected RAM changes");
        std::printf("RESULT %s %s %u %u %u %d %d %d %08x", test.name, out.reason,
            out.steps, out.retired, out.slots, input.cycles-out.cycles, out.unit, out.memory, saved);
        for (Word w : out.cpu) std::printf(" %08x", w);
        std::puts("");
    };
    run({"guarded", false, 7});
    run({"taken", false, 7}, Change::TakeBranch);
    run({"guarded-short", false, 3});
    run({"guarded-deadline", false, 7}, Change::None, 1);
    run({"guarded-stale", false, 7}, Change::ThirdOpcode);
    run({"fast", true, 4});
    run({"stack", true, 4}, Change::Sentinel);
    run({"fast-short", true, 2});
    run({"before-slot", true, 4, 4});
    run({"fast-deadline", true, 4}, Change::None, 1);
    run({"fast-stale", true, 4}, Change::ReturnSlot);
    run({"chain", true, 4, 100, true});
    return 0;
}
} // namespace cases
