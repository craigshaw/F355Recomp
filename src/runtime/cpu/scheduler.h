// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace f355::cpu {
// A compact record of the delivery stream. No pointers or host timestamps.
// This stays outside the save state so loading a slot cannot rewind the audit.
struct EventAudit {
    std::uint64_t callbacks = 0, lastCycle = 0, fingerprint = 14695981039346656037ull;
    unsigned maxLate = 0;

    void record(std::uint64_t clock, unsigned index, unsigned tag, unsigned period, unsigned late) {
        ++callbacks;
        lastCycle = clock;
        if (late > maxLate) maxLate = late;
        auto mix = [&](std::uint64_t value) { fingerprint = (fingerprint ^ value) * 1099511628211ull; };
        mix(clock);
        mix((std::uint64_t(index) << 32) | tag);
        mix((std::uint64_t(period) << 32) | late);
    }
};

class Scheduler {
public:
    using Callback = int (*)(int tag, int period, int late, void* data);
    static constexpr std::uint32_t inactive = 0xffffffffu;

    // These three words are the device's existing snapshot format.
    struct Timer {
        int tag;
        std::uint32_t start, end;
    };

    explicit Scheduler(int clockRate) : idleCycles(clockRate) {}

    int attach(int tag, Callback callback, void* data) {
        if (!callback) throw std::invalid_argument("Missing timer callback");
        const int id = reserve();
        slots[id] = {{tag, inactive, inactive}, callback, data, generation};
        return id;
    }

    // Reserve a historical event ID without installing a timer. index()
    // continues to reject all attempts to schedule or restore that ID.
    int reserve() {
        int id = 0;
        while (id < int(slots.size()) && slots[id].generation) ++id;
        if (id == int(slots.size())) slots.emplace_back();
        slots[id].generation = ++generation;
        return id;
    }
    void release(int id) {
        if (id < 0 || id >= int(slots.size()) || slots[id].callback || !slots[id].generation)
            throw std::out_of_range("Invalid reserved F355 timer");
        slots[id] = {};
    }

    void detach(int id, int& countdown) {
        if (id == -1) return;
        slots[index(id)] = {};
        refresh(countdown);
    }

    // The CPU decrements countdown directly on every slice. Moving the next
    // wake-up adjusts the anchor by exactly the same amount, preserving now().
    std::uint64_t now(int countdown) const { return anchor - countdown; }

    void request(int id, int delay, int& countdown) {
        if (delay < -1 || delay > idleCycles) throw std::out_of_range("Invalid timer delay");
        auto& timer = slots[index(id)].timer;
        timer.start = std::uint32_t(now(countdown));
        timer.end = inactive;
        if (delay >= 0) {
            timer.end = timer.start + delay;
            // The disabled marker is reserved even across clock rollover.
            if (timer.end == inactive) timer.end = 0;
        }
        refresh(countdown);
    }

    bool scheduled(int id) const { return timer(id).end != inactive; }

    void refresh(int& countdown) {
        const auto clock = now(countdown);
        std::uint32_t closest = inactive;
        for (const auto& slot : slots) {
            if (slot.timer.end == inactive) continue;
            const auto distance = slot.timer.end - std::uint32_t(clock);
            if (distance < closest) closest = distance;
        }
        countdown = closest == inactive ? idleCycles : int(closest);
        anchor = clock + countdown;
    }

    void tick(int cycles, int& countdown) {
        if (countdown >= 0) return;
        const auto clock = now(countdown);
        const auto first = std::uint32_t(clock) - std::uint32_t(cycles);
        // Deliver in slot order, including both endpoints of the elapsed
        // slice. A callback may change a later timer before we reach it.
        const int count = int(slots.size());
        for (int id = 0; id < count; ++id) {
            const auto end = slots[id].timer.end;
            if (end == inactive || end - first > std::uint32_t(cycles)) continue;
            const auto event = slots[id];
            const int period = int(end - event.timer.start);
            const int late = int(std::uint32_t(clock) - end);
            slots[id].timer = {event.timer.tag, std::uint32_t(clock), inactive};
            audit.record(clock, id, event.timer.tag, period, late);
            const int repeat = event.callback(event.timer.tag, period, late, event.data);
            // A callback may grow the vector or replace its own slot.
            if (repeat > 0 && slots[id].generation == event.generation)
                request(id, repeat > late ? repeat - late : 0, countdown);
        }
        refresh(countdown);
    }

    void reset(int& countdown) {
        anchor = 0;
        countdown = 0;
        for (auto& slot : slots) slot.timer.start = slot.timer.end = inactive;
        audit = {};
    }

    Timer timer(int id) const { return slots[index(id)].timer; }
    void restore(int id, Timer timer) { slots[index(id)].timer = timer; }
    std::uint64_t deadline() const { return anchor; }
    // Restore the CPU countdown and every device before calling refresh().
    void restoreDeadline(std::uint64_t deadline) { anchor = deadline; }
    const EventAudit& events() const { return audit; }

private:
    struct Slot {
        Timer timer{0, inactive, inactive};
        Callback callback = nullptr;
        void* data = nullptr;
        std::uint64_t generation = 0;
    };
    int index(int id) const {
        if (id < 0 || id >= int(slots.size()) || !slots[id].callback)
            throw std::out_of_range("Unregistered F355 timer");
        return id;
    }

    const int idleCycles;
    std::vector<Slot> slots;
    std::uint64_t anchor = 0, generation = 0;
    EventAudit audit;
};
} // namespace f355::cpu
