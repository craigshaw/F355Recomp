// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/cpu/scheduler.h"
#include <array>
#include <stdexcept>
#include <vector>

namespace {
using f355::cpu::Scheduler;
using Event = std::array<int, 3>;

void check(bool pass) {
    if (!pass) throw std::runtime_error("Scheduler test failed");
}

struct Machine {
    Scheduler queue{200000000};
    int next = 0;
    int cancel = -1;
    int repeat = 0;
    std::vector<Event> events;

    static int fire(int tag, int period, int late, void* user) {
        auto& m = *static_cast<Machine*>(user);
        m.events.push_back({tag, period, late});
        if (m.cancel >= 0) m.queue.request(m.cancel, -1, m.next);
        return m.repeat;
    }

    int timer(int tag) { return queue.attach(tag, fire, this); }
    void schedule(int id, int cycles) { queue.request(id, cycles, next); }
    void slice() {
        next -= 448;
        queue.tick(448, next);
    }
};

void orderAndBoundaries() {
    Machine m;
    const int a = m.timer(1), b = m.timer(2), c = m.timer(3);
    m.schedule(b, 100);
    m.schedule(a, 400);
    m.schedule(c, 448);
    m.slice();
    // Order is by slot even when the first deadline belongs to slot 2.
    check(m.events == std::vector<Event>{{1,400,48}, {2,100,348}, {3,448,0}});
    check(m.queue.now(m.next) == 448 && m.next == 200000000);
    m.schedule(b, 100);
    m.schedule(b, 448);
    m.slice();
    check(m.events.size() == 3 && m.next == 0);
    m.slice();
    check(m.events.back() == Event{2,448,448});
    check(m.queue.events().callbacks == 4 && m.queue.events().maxLate == 448);
}

void repeatAndCancel() {
    Machine m;
    const int a = m.timer(7), b = m.timer(8);
    m.schedule(a, 300);
    m.schedule(b, 300);
    m.repeat = 600;
    m.cancel = b;
    m.slice();
    check(m.events.size() == 1 && !m.queue.scheduled(b));
    check(m.next == 452 && m.queue.now(m.next) == 448);
    m.slice();
    m.repeat = 1;
    m.slice();
    check(m.events.back() == Event{7,452,444} && m.next == 0);
    m.repeat = 0;
    m.slice();
    check(m.events.back() == Event{7,0,448});
    m.schedule(a, 1);
    m.queue.detach(a, m.next);
    check(m.timer(9) == a && !m.queue.scheduled(a));
    m.schedule(b, 5);
    m.queue.reset(m.next);
    check(m.queue.now(m.next) == 0 && !m.queue.scheduled(b));
    check(m.queue.events().callbacks == 0);
    bool failed = false;
    try { m.schedule(a, -2); }
    catch (const std::out_of_range&) { failed = true; }
    check(failed && m.next == 0);
}

void restoreAcrossRollover() {
    Machine m;
    const int a = m.timer(3), b = m.timer(6);
    m.queue.restoreDeadline(0xffffff00ull);
    m.schedule(a, 255); // End marker 0xffffffff is reserved.
    m.schedule(b, 501);
    check(m.queue.timer(a).end == 0 && m.next == 256);
    m.slice();
    check(m.events.back() == Event{3,256,192});
    check(m.queue.now(m.next) == 0x1000000c0ull && m.next == 53);

    Machine loaded;
    const int restored = loaded.timer(42);
    loaded.next = m.next;
    loaded.queue.restoreDeadline(m.queue.deadline());
    loaded.queue.restore(restored, m.queue.timer(b));
    loaded.queue.refresh(loaded.next);
    check(loaded.next == m.next && loaded.queue.now(loaded.next) == m.queue.now(m.next));
    m.slice();
    loaded.slice();
    check(loaded.events.size() == 1 && loaded.events.back() == Event{6,501,395});
    check(m.events.back() == loaded.events.back());
    check(!loaded.queue.scheduled(restored));
}

void reservedIds() {
    Machine m;
    check(m.timer(1) == 0);
    const int reserved = m.queue.reserve();
    const int next = m.timer(2);
    check(reserved == 1 && next == 2);
    m.queue.reset(m.next);
    try {
        m.schedule(reserved, 0);
        check(false);
    } catch (const std::out_of_range&) {}
    try {
        m.queue.restore(reserved, {1, 0, 1});
        check(false);
    } catch (const std::out_of_range&) {}
    m.schedule(next, 10);
    m.slice();
    check(m.events == std::vector<Event>{{2,10,438}});
    m.queue.release(reserved);
    check(m.timer(3) == reserved);
}

void replaceDuringCallback() {
    Machine m;
    int id = m.queue.attach(1, [](int, int, int, void* data) {
        auto& m = *static_cast<Machine*>(data);
        m.queue.detach(0, m.next);
        check(m.timer(9) == 0);
        for (int i = 0; i < 64; ++i) m.timer(i);
        return 100;
    }, &m);
    m.schedule(id, 1);
    m.slice();
    check(!m.queue.scheduled(id) && m.queue.events().callbacks == 1);
    m.schedule(id, 50);
    m.slice();
    check(m.events.back() == Event{9,50,398});
}
} // namespace

int main() {
    orderAndBoundaries();
    repeatAndCancel();
    restoreAcrossRollover();
    reservedIds();
    replaceDuringCallback();
}
