// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/audio/registers.h"
#include "../../src/runtime/cpu/scheduler.h"
#include <stdexcept>
#include <tuple>
#include <vector>

namespace {
using namespace f355::audio;
using f355::cpu::Scheduler;
using Word = Registers::Word;
constexpr Word sound = 0xa0700000, rtc = 0xa0710000;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void windows() {
    for (Word segment : {0u, 0x80000000u, 0xa0000000u}) {
        for (Word mirror : {0u, 0x02000000u}) {
            const Word chip = segment | mirror | soundRegisters;
            const Word time = segment | mirror | clockRegisters;
            for (Word size : {1, 2, 4, 8}) {
                check(registerAccess(chip, size) && registerAccess(time, size), "alias");
                check(registerAccess(chip + 0x8000 - size, size), "last sound port");
                check(registerAccess(time + 12 - size, size), "last clock port");
            }
            check(!registerAccess(chip - 4, 8) && !registerAccess(chip + 0x7ffc, 8)
                  && !registerAccess(time - 4, 8) && !registerAccess(time + 8, 8), "split device");
            check(!registerAccess(chip + 0x8000, 1) && !registerAccess(time + 12, 1), "past end");
        }
    }
    for (Word a : {0x20700000u, 0x40710000u, 0x60700000u, 0xc0710000u, 0xe0700000u,
                   0x04710000u, 0x01700000u, 0xa070ffffu, 0xa0710100u})
        check(!registerAccess(a, 1), "unrelated address");
    check(!registerAccess(rtc + 1, 2) && !registerAccess(sound + 2, 4)
          && !registerAccess(sound + 2, 8) && !registerAccess(rtc, 0)
          && !registerAccess(sound, 3) && !registerAccess(sound, 16), "width or alignment");
}

struct Chip {
    using Calls = std::vector<std::tuple<Word, Word, bool>>;
    Calls reads, writes;
    std::vector<bool> enables;
    Word read(Word offset, bool byte) {
        reads.emplace_back(offset, 0, byte);
        return offset & 4 ? 0xffee : 0x9988;
    }
    void write(Word offset, Word value, bool byte) { writes.emplace_back(offset, value, byte); }
    void enableArm(bool enabled) { enables.push_back(enabled); }
};

void controls() {
    Registers ports;
    Chip chip;
    constexpr Word arm = sound + 0x2c00;
    ports.write(arm, 0xfffe91ff, 4, chip);
    check(ports.read(arm, 2, chip) == 0x9101 && ports.read(arm, 1, chip) == 1
          && ports.read(arm + 1, 1, chip) == 0x91, "combined write");
    ports.write(arm + 1, 0x1234, 1, chip);
    ports.write(arm, 0xfe, 1, chip);
    check(ports.read(arm, 4, chip) == 0x3400, "independent byte lanes");
    ports.write(arm, 0xaaff, 2, chip);
    check(chip.enables == std::vector<bool>{false, true, false}, "ARM enable side effects");
    ports.reset();
    check(!ports.read(arm, 4, chip) && chip.reads.empty() && chip.writes.empty()
          && chip.enables.size() == 3, "reset without touching the backend");
    ports.write(sound + 3, 0x1234, 1, chip);
    ports.write(sound + 6, 0x123456, 2, chip);
    ports.write(sound + 8, 0x1122334455667788ull, 8, chip);
    check(chip.writes == Chip::Calls{{3, 0x34, true}, {6, 0x3456, false},
                                   {8, 0x7788, false}, {12, 0x3344, false}}, "chip writes");
    check(ports.read(sound + 3, 1, chip) == 0x88 && ports.read(sound + 6, 2, chip) == 0xffee
          && ports.read(sound + 8, 8, chip) == 0xffee00009988ull, "chip reads");
    check(chip.reads == Chip::Calls{{3, 0, true}, {6, 0, false},
                                  {8, 0, false}, {12, 0, false}}, "read side effects");
}

void clockPorts() {
    Registers ports;
    Chip chip;
    ports.rtc.seconds = 0x89abcdef;
    ports.write(rtc, 0, 8, chip);
    check(ports.read(rtc, 8, chip) == 0xcdef000089abull, "locked pair");
    check(ports.read(rtc, 1, chip) == 0xab && ports.read(rtc + 4, 1, chip) == 0xef, "byte reads");
    ports.write(rtc + 8, 3, 1, chip);
    ports.write(rtc + 4, 0xffff4321, 4, chip);
    ports.write(rtc + 4, 0x1234, 1, chip);
    ports.write(rtc + 2, 0, 2, chip);
    check(ports.rtc.seconds == 0x89ab0034 && ports.read(rtc + 2, 2, chip) == 0
          && ports.read(rtc + 8, 4, chip) == 0, "latch and unused lanes");
    ports.reset();
    ports.write(rtc, 0x5555ffff98761234ull, 8, chip);
    check(ports.rtc.seconds == 0x12340034 && !ports.rtc.writeEnabled, "high word relocks before low");
    ports.write(rtc + 4, 0x0000000100000000ull, 8, chip);
    check(ports.rtc.seconds == 0x12340034 && ports.rtc.writeEnabled, "enable after low");
    ports.write(rtc + 8, 2, 2, chip);
    ports.write(rtc, 0, 2, chip);
    check(ports.rtc.seconds == 0x12340034 && !ports.rtc.writeEnabled, "disable");
    check(chip.reads.empty() && chip.writes.empty() && chip.enables.empty(), "clock bypasses sound");
}

void resumeTick() {
    static constexpr int second = 200000000;
    auto tick = [](int, int, int, void* arg) {
        static_cast<f355::cpu::RealTimeClock*>(arg)->tick();
        return second;
    };
    for (Word before : {0x4321ffffu, 0xffffffffu}) {
        f355::cpu::RealTimeClock clock{1, before};
        Scheduler first(second);
        int next = 0;
        const int slot = first.attach(0, tick, &clock);
        first.request(slot, second, next);
        next = 17;
        auto restored = clock;
        Scheduler secondProcess(second);
        const int restoredSlot = secondProcess.attach(0, tick, &restored);
        secondProcess.restoreDeadline(first.deadline());
        secondProcess.restore(restoredSlot, first.timer(slot));
        secondProcess.refresh(next);
        check(next == 17, "fractional second preserved");
        next -= 448;
        secondProcess.tick(448, next);
        check(restored.seconds == before + 1 && clock.seconds == before
              && next == second - 431, "rollover and jitter compensation");
        restored.write(0, 0x9191);
        check(restored.seconds == 0x91910000 && !restored.writeEnabled, "open latch survived tick");
    }
}
}

int main() {
    windows();
    controls();
    clockPorts();
    resumeTick();
}
