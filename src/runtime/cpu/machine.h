// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "executor.h"
#include "timing.h"
#include <algorithm>
#include <memory>
#include <stdexcept>

namespace f355::cpu {
using region::u32;
using region::Pipeline;

// Shared by the independent CPU and the game. The condition bit is held
// separately so the generated code can update it without masking status.
struct RegisterFile {
    struct { u32 l, h; } mac;
    std::uint8_t sq_buffer[64];
    float xf[16], fr[16];
    u32 r[16], r_bank[8];
    u32 gbr, ssr, spc, sgr, dbr, vbr, pr, fpul, pc, jdyn;
    struct {
        u32 status, T;
        u32 getFull() const { return (status & 0x700083f2u) | T; }
    } sr;
    struct { u32 full; } fpscr, old_fpscr;
    struct { u32 status; } old_sr;
    u32 CpuRunning, interrupt_pend, temp_reg;
    int cycle_counter, sh4_sched_next;
};
struct ControlBlock { RegisterFile cntx; };
struct alignas(4096) MainMemory { std::uint8_t bytes[mainRamSize]; };

// Persist only register bits and counters, never code pointers or host
// padding. Keep integer and floating banks in physical order.
struct CpuImage {
    u32 magic, version;
    u32 r[16], bank[8], fr[16], xf[16], queues[16];
    u32 lo, hi, gbr, ssr, spc, sgr, dbr, vbr, pr, fpul, pc, target;
    u32 status, condition, oldStatus, fp, oldFp;
    u32 running, pending, temp;
    int cycles, deadline, unit, memoryOps;

    void validate() const {
        if (magic != 0x35504346 || version != 1 || unsigned(unit) > timing::CO ||
            condition > 1 || running > 1 || !inMainRam(pc) || (pc & 1))
            throw std::runtime_error("Invalid F355 CPU image");
    }
};
static_assert(sizeof(CpuImage) == 98 * sizeof(u32));

template<class Storage = ControlBlock>
class Machine {
    std::unique_ptr<Storage> bank;
    std::unique_ptr<MainMemory> memory;
public:
    Pipeline pipeline{timing::CO, 0};
    bool active() const { return bank != nullptr; }
    auto& registers() { return bank->cntx; }
    Storage* control() { return bank.get(); }
    std::uint8_t* ram() { return memory->bytes; }

    void start() {
        if (!active()) {
            auto next = std::unique_ptr<Storage>(new Storage);
            memory.reset(new MainMemory);
            bank = std::move(next);
            registers() = {};
        }
        std::memset(ram(), 0, mainRamSize);
        pipeline = {timing::CO, 0};
    }
    void stop() {
        bank.reset();
        memory.reset();
        pipeline = {timing::CO, 0};
    }
    void reset(bool hard, int slice) {
        auto& c = registers();
        if (c.CpuRunning) throw std::logic_error("Cannot reset a running F355 CPU");
        if (hard) {
            const int next = c.sh4_sched_next;
            c = {};
            c.sh4_sched_next = next;
        }
        c.pc = resetVector;
        std::fill_n(c.r, 16, 0u);
        std::fill_n(c.r_bank, 8, 0u);
        c.gbr = c.ssr = c.spc = c.sgr = c.dbr = c.vbr = 0;
        c.mac.l = c.mac.h = c.pr = c.fpul = 0;
        c.sr.status = c.old_sr.status = 0x700000f0u;
        c.sr.T = 0;
        c.fpscr.full = c.old_fpscr.full = 0x00040001;
        c.cycle_counter = slice;
        pipeline = {timing::CO, 0};
    }
    CpuImage capture() const { return capture(bank->cntx, pipeline); }

    // The legacy reader extracts values from its wire layout once. Never
    // install a deserialized callback or alias the live bank to that layout.
    template<class Registers>
    static CpuImage capture(const Registers& c, Pipeline pipeline) {
        CpuImage image{0x35504346, 1, {}, {}, {}, {}, {},
            c.mac.l, c.mac.h, c.gbr, c.ssr, c.spc, c.sgr, c.dbr, c.vbr, c.pr, c.fpul, c.pc, c.jdyn,
            c.sr.status, c.sr.T, c.old_sr.status, c.fpscr.full, c.old_fpscr.full,
            c.CpuRunning, c.interrupt_pend, c.temp_reg, c.cycle_counter, c.sh4_sched_next,
            pipeline.unit, pipeline.memoryOps};
        static_assert(sizeof(c.sq_buffer) == sizeof(image.queues));
        std::memcpy(image.r, c.r, sizeof(image.r));
        std::memcpy(image.bank, c.r_bank, sizeof(image.bank));
        std::memcpy(image.fr, c.fr, sizeof(image.fr));
        std::memcpy(image.xf, c.xf, sizeof(image.xf));
        std::memcpy(image.queues, c.sq_buffer, sizeof(image.queues));
        image.validate();
        return image;
    }
    void restore(const CpuImage& image) {
        image.validate();
        auto& c = registers();
        std::memcpy(c.r, image.r, sizeof(image.r));
        std::memcpy(c.r_bank, image.bank, sizeof(image.bank));
        std::memcpy(c.fr, image.fr, sizeof(image.fr));
        std::memcpy(c.xf, image.xf, sizeof(image.xf));
        std::memcpy(c.sq_buffer, image.queues, sizeof(image.queues));
        c.mac.l = image.lo; c.mac.h = image.hi;
        c.gbr = image.gbr; c.ssr = image.ssr; c.spc = image.spc;
        c.sgr = image.sgr; c.dbr = image.dbr; c.vbr = image.vbr;
        c.pr = image.pr; c.fpul = image.fpul; c.pc = image.pc; c.jdyn = image.target;
        c.sr.status = image.status; c.sr.T = image.condition;
        c.old_sr.status = image.oldStatus;
        c.fpscr.full = image.fp; c.old_fpscr.full = image.oldFp;
        c.CpuRunning = image.running; c.interrupt_pend = image.pending; c.temp_reg = image.temp;
        c.cycle_counter = image.cycles; c.sh4_sched_next = image.deadline;
        pipeline = {image.unit, image.memoryOps};
    }
};

// Supply the same physical bank transitions to all CPU clients.
template<class Bank>
void selectBank(Bank& c) {
    constexpr u32 mode = 1u << 30, bank = 1u << 29;
    const bool selected = (c.sr.status & (mode | bank)) == (mode | bank);
    if (selected != bool(c.old_sr.status & bank))
        std::swap_ranges(c.r, c.r+8, c.r_bank);
    c.old_sr.status = selected ? c.sr.status : c.sr.status & ~bank;
}
} // namespace f355::cpu
