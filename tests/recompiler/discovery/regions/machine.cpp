// SPDX-License-Identifier: GPL-2.0-or-later
// Run the real generated dispatchers, including their entire link closure.
// These captured Motegi spans only touch RAM. Fail on any device request.
#include "cases.h"
#include "engine.h"
#include "machine.h"

namespace f355::cpu::guarded {
static u64 values[12];
const Counters counts{values[0], values[1], values[2], values[3], values[4], values[5],
                      values[6], values[7], values[8], values[9], values[10], values[11]};
}

namespace {
using namespace f355::cpu;
using namespace cases;
using region::u16;
using region::u64;

[[noreturn]] void unexpected() { throw std::runtime_error("Unexpected device access"); }
struct Stale {};
struct Session final : guarded::Services {
    onChip::Storage local{};
    fast::Context cpu;
    Word slots = 0;
    explicit Session(Machine<>& m, RegisterFile& c) :
        cpu{{c.r, c.pc, c.pr, c.sr.T, c.cycle_counter, m.pipeline, m.ram()},
            {{c.mac.l, c.mac.h}, c.r_bank, c.gbr, c.ssr, c.spc, c.sgr, c.dbr, c.vbr,
             c.sr.status, c.fpul, c.fpscr.full, c.old_fpscr.full, c.fr, c.xf},
            {local, false, false, [](u32,u32)->u64 { unexpected(); }, [](u32,u64,u32){ unexpected(); }},
            c.sq_buffer, 0, 1, timing::issue, nullptr, [](void*,u32,Pipeline&){ unexpected(); }} {
        std::fill_n(guarded::values, 12, 0);
        guarded::counts.limit = ~u64{};
    }
    void fetched(u32,u16,bool) override {}
    bool eligible() override { return true; }
    void record(u32,bool) override {}
    void statusChanged() override { unexpected(); }
    void fpChanged() override { unexpected(); }
    void bios() override { unexpected(); }
    void trap(u32) override { unexpected(); }
    void loadTlb() override { unexpected(); }
    void fault(u32,bool,bool) override { unexpected(); }
    void slot(bool) override { ++slots; }
    void batch(const fast::Totals&,u32) override { unexpected(); }
    void stop(const char* reason,u32,u16,bool) override {
        if (!std::strcmp(reason, "changed_opcode")) throw Stale{};
        throw std::runtime_error(reason);
    }
    void guardedRun(Word budget, Word& done) {
        guarded::Device{cpu, *this, true, false}.run(budget, true, done);
    }
};

void snapshot(Machine<>& machine, const char* path) {
    const auto image = machine.capture();
    std::ofstream file(path, std::ios::binary);
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.write(reinterpret_cast<const char*>(&image), sizeof(image));
    file.write(reinterpret_cast<const char*>(machine.ram()), mainRamSize);
    file.close();
}

void lifecycle() {
    Machine<> machine;
    machine.start();
    auto& c = machine.registers();
    c.sh4_sched_next = -12;
    c.r[0] = 5;
    c.r_bank[0] = 17;
    c.sr.status = 0x60000000;
    selectBank(c);
    selectBank(c);
    if (c.r[0] != 17 || c.r_bank[0] != 5) throw std::runtime_error("Repeated bank switch");
    c.sr.status = 0x20000000;
    selectBank(c);
    if (c.r[0] != 5 || c.r_bank[0] != 17) throw std::runtime_error("User bank switch");
    c.sq_buffer[41] = 7;
    c.fr[1] = 2.f;
    machine.reset(false, 43);
    if (c.sq_buffer[41] != 7 || c.fr[1] != 2.f || c.r_bank[0] || c.r[0])
        throw std::runtime_error("Soft reset lost retained state");
    machine.reset(true, 50);
    if (c.sq_buffer[41] || c.fr[1] || c.pc != resetVector ||
        c.sh4_sched_next != -12 || c.cycle_counter != 50)
        throw std::runtime_error("Hard reset differs");
    machine.ram()[mainRamSize-1] = 9;
    machine.stop();
    machine.start();
    if (machine.ram()[mainRamSize-1] || machine.registers().sh4_sched_next)
        throw std::runtime_error("New session reused machine data");
}

int resume() {
    Machine<> machine;
    machine.start();
    CpuImage image;
    std::ifstream file("start.bin", std::ios::binary);
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.read(reinterpret_cast<char*>(&image), sizeof(image));
    file.read(reinterpret_cast<char*>(machine.ram()), mainRamSize);
    machine.restore(image);
    auto bad = image;
    bad.unit = -1;
    try {
        machine.restore(bad);
        throw std::logic_error("Accepted invalid pipeline");
    } catch (const std::runtime_error&) {}
    const auto roundtrip = machine.capture();
    if (std::memcmp(&image, &roundtrip, sizeof(image))) throw std::runtime_error("Changed CPU image");
    Session session(machine, machine.registers());
    Word done = 0;
    session.guardedRun(7, done);
    if (done != 7) throw std::runtime_error("Short continuation");
    snapshot(machine, "resumed.bin");
    return 0;
}

Output execute(Run test, Input& input) {
    Machine<> machine;
    machine.start();
    machine.reset(true, input.cycles);
    std::memcpy(machine.ram(), input.ram.data(), mainRamSize);
    auto& c = machine.registers();
    Session session(machine, c);
    const auto& w = input.cpu;
    std::memcpy(c.r, w.data(), 64);
    std::memcpy(c.r_bank, w.data()+16, 32);
    std::memcpy(c.fr, w.data()+24, 64);
    std::memcpy(c.xf, w.data()+40, 64);
    c.pc=w[56]; guarded::installStatus(session.cpu, w[57]); c.pr=w[58]; c.gbr=w[59]; c.vbr=w[60];
    c.ssr=w[61]; c.spc=w[62]; c.sgr=w[63]; c.dbr=w[64]; c.fpul=w[65];
    c.fpscr.full=c.old_fpscr.full=w[66]; c.mac.h=w[67]; c.mac.l=w[68];
    Output out{};
    out.reason = "complete";
    if (test.fast) {
        fast::Totals totals;
        out.steps = fast::dispatch(session.cpu, test.budget, test.remaining, totals);
        out.slots = Word(totals.slots);
        if (totals.rejected) unexpected();
        if (!out.steps) out.reason = "code-guard";
        else if (!out.slots) out.reason = c.cycle_counter <= 0 ? "deadline" :
            out.steps == test.budget ? "budget" : "instruction-limit";
        if (test.chain) snapshot(machine, "start.bin");
    }
    if (!test.fast || test.chain) {
        Word done = 0;
        try {
            session.guardedRun(test.chain ? 7 : test.budget, done);
            if (done < 7) out.reason = c.cycle_counter <= 0 ? "deadline" : "budget";
        } catch (Stale) {
            if (guarded::counts.stale != 1) throw;
            out.reason = "changed-opcode";
        }
        out.steps += done;
        out.slots += session.slots;
        if (guarded::counts.declined) unexpected();
        if (test.chain) snapshot(machine, "continued.bin");
    }
    out.retired = session.cpu.retired;
    out.cycles = c.cycle_counter;
    out.unit = machine.pipeline.unit;
    out.memory = machine.pipeline.memoryOps;
    auto& result = out.cpu;
    std::memcpy(result.data(), c.r, 64);
    std::memcpy(result.data()+16, c.r_bank, 32);
    std::memcpy(result.data()+24, c.fr, 64);
    std::memcpy(result.data()+40, c.xf, 64);
    result[56]=c.pc; result[57]=c.sr.status | c.sr.T; result[58]=c.pr; result[59]=c.gbr; result[60]=c.vbr;
    result[61]=c.ssr; result[62]=c.spc; result[63]=c.sgr; result[64]=c.dbr; result[65]=c.fpul;
    result[66]=c.fpscr.full; result[67]=c.mac.h; result[68]=c.mac.l;
    std::memcpy(input.ram.data(), machine.ram(), mainRamSize);
    return out;
}
}
int main(int argc, char** argv) {
    try {
        if (argc == 2 && !std::strcmp(argv[1], "--resume")) return resume();
        lifecycle();
        return cases::check(argc, argv, execute);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
