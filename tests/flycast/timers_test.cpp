// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/timers.h"
#include "../../src/runtime/cpu/scheduler.h"
#include <algorithm>
#include <stdexcept>

namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Machine {
    static constexpr int rate = 200000000;
    using Timers = f355::cpu::TimerUnit<Machine>;
    Timers::Registers regs{};
    f355::cpu::Scheduler queue{rate};
    Timers timers{regs, *this, rate};
    int next = 0, elapsed = 0, delay[3]{}, requests[3]{};
    bool asserted[3]{}, unmasked[3]{};

    Machine() {
        for (int i = 0; i < 3; ++i) queue.attach(i, fire, this);
        timers.reset();
    }
    static int fire(int ch, int, int, void* data) {
        static_cast<Machine*>(data)->timers.tick(ch);
        return 0;
    }
    std::uint64_t now() const { return queue.now(next) + elapsed; }
    void pending(unsigned ch, bool value) { asserted[ch] = value; }
    void enabled(unsigned ch, bool value) { unmasked[ch] = value; }
    void request(unsigned ch, int cycles) {
        ++requests[ch];
        delay[ch] = cycles;
        queue.request(ch, cycles, next);
    }
    void advance(int cycles) {
        elapsed = 0;
        next -= cycles;
        queue.tick(cycles, next);
    }
};

void channelsAndClocks() {
    for (unsigned ch = 0; ch < 3; ++ch) {
        Machine m;
        auto& t = m.timers;
        check(t.readCounter(ch) == 0xffffffffu && m.regs[2 + 3*ch] == 0xffffffffu, "reset count");
        check(!m.queue.scheduled(ch) && !m.asserted[ch] && !m.unmasked[ch], "reset lines");
        t.writeStart(1u << ch);
        check(m.delay[ch] == Machine::rate, "one second limit");
        t.writeCounter(ch, 100);
        unsigned value = 100;
        for (unsigned mode = 0; mode < 5; ++mode) {
            const int divisor = 16 << (mode * 2);
            t.writeControl(ch, mode);
            check(t.readCounter(ch) == value, "preserve count across divisor changes");
            m.advance(divisor);
            check(t.readCounter(ch) == --value, "clock divisor");
        }
        t.writeStart(0);
        m.advance(16384);
        check(!m.queue.scheduled(ch) && t.readCounter(ch) == value, "stopped counter");
        t.writeStart(0xff);
        check(m.regs[1] == 7 && m.delay[ch] == int(value * 4096), "restart");
        t.writeControl(ch, 0xffff);
        check(m.regs[4+3*ch] == (ch == 2 ? 0x3ffu : 0x13fu), "channel control mask");
        check(m.asserted[ch] && m.unmasked[ch] && t.state.shift[ch] == 14, "unsupported source");
        const int n = m.requests[ch];
        t.writeControl(ch, 7);
        check(m.requests[ch] == n && !m.asserted[ch] && !m.unmasked[ch], "same mode IRQ update");
        t.reset();
        check(!m.queue.scheduled(ch) && !m.regs[1] && !m.regs[4+3*ch], "reset active counter");
    }
}

void readBeforeCallback() {
    Machine m;
    auto& t = m.timers;
    m.regs[2] = 12;
    t.writeCounter(0, 3);
    t.writeStart(1);
    m.elapsed = 48;
    check(t.readCounter(0) == 0 && !m.asserted[0], "read at zero");
    m.elapsed = 81;
    check(t.readCounter(0) == 10 && m.delay[0] == 160, "read reload with two ticks late");
    check(m.asserted[0] && !m.unmasked[0] && m.regs[4] == 0x100, "masked underflow");
    t.writeControl(0, 0x120);
    check(m.asserted[0] && m.unmasked[0], "unmask pending interrupt");
    t.writeControl(0, 0x20);
    check(!m.asserted[0] && m.unmasked[0], "clear pending interrupt");
    m.advance(96);
    check(!m.asserted[0] && t.readCounter(0) == 9, "superseded callback");
}

void longCounter() {
    Machine m;
    m.timers.writeStart(1);
    // The scheduler stores low 32-bit deadlines. The counter keeps its
    // original phase when those deadlines wrap and when it wakes early.
    for (int i = 0; i < 22; ++i) {
        m.advance(Machine::rate + 1);
        check(m.delay[0] == Machine::rate && !m.asserted[0], "long timer wake-up");
        check(m.timers.readCounter(0) == 0xffffffffu - (m.now() >> 4), "counter phase");
    }
    check(m.now() > 0xffffffffu, "clock rollover");
    m.timers.writeCounter(0, 1);
    m.regs[2] = 7;
    m.elapsed = 48;
    m.timers.writeStart(0);
    check(!m.asserted[0] && !m.queue.scheduled(0), "stop while overdue");
    check(m.timers.readCounter(0) == 5 && m.asserted[0], "read stopped overdue counter");
    check(!m.queue.scheduled(0), "stopped reload stays disabled");
}

void deadlinesAndRestore() {
    Machine m;
    auto& t = m.timers;
    t.writeCounter(1, 1);
    t.writeCounter(2, 1);
    m.regs[5] = 6;
    m.regs[8] = 1;
    t.writeStart(6);
    m.advance(17);
    check(m.delay[1] == 0 && !m.asserted[1] && !m.asserted[2], "callback within zero tick");
    Machine restored;
    for (int ch = 0; ch < 3; ++ch) restored.queue.restore(ch, m.queue.timer(ch));
    restored.queue.restoreDeadline(m.queue.deadline());
    restored.next = m.next;
    restored.timers.state = t.state;
    std::copy_n(m.regs, 12, restored.regs);
    restored.queue.refresh(restored.next);
    for (auto* machine : {&m, &restored}) {
        machine->advance(31);
        check(machine->asserted[1] && machine->asserted[2], "simultaneous underflows");
        check(machine->timers.readCounter(1) == 4 && machine->delay[1] == 64, "late callback");
        check(machine->timers.readCounter(2) == 0 && machine->delay[2] == 0, "late beyond reload");
        machine->timers.writeStart(0);
        machine->advance(448);
        check(!machine->queue.scheduled(1) && !machine->queue.scheduled(2), "cancel both");
    }
}
} // namespace

int main() {
    channelsAndClocks();
    readBeforeCallback();
    longCounter();
    deadlinesAndRestore();
}
