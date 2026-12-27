// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <deque>

namespace f355::cpu {
// Console SCIF with no link partner. Preserve transmit timing, FIFO pressure,
// interrupt levels and the two scheduler slots even with the cable unplugged.
template<class Bus>
struct Serial {
    using Word = std::uint32_t;
    using Byte = std::uint8_t;
    Word (&r)[10];
    Bus& bus;
    unsigned frequency;
    std::uint16_t observed = 0;
    std::deque<Byte> tx, rx;
    bool sending = false;

    int period() const {
        const auto mode = r[0];
        const auto bits = 10 - ((mode >> 6) & 1) + ((mode >> 5) & 1) + ((mode >> 3) & 1);
        const auto baud = frequency / 4 / ((r[1] & 255) + 1) / 32 / (1 << (2 * (mode & 3)));
        return int(bits * (frequency / baud));
    }
    void reset() {
        for (auto& word : r) word = 0;
        r[1] = 255;
        r[4] = 0x60;
        observed = 0;
        tx.clear();
        rx.clear();
        sending = false;
        // Always record the cancellation at the reset cycle, even if the
        // event was inactive. The start word is part of the saved timer.
        bus.cancelBreak();
        bus.schedule(period());
    }
    bool low() const { return tx.size() <= (1u << (3 - ((r[6] >> 4) & 3))); }
    void raise(Word bits) {
        r[4] |= bits;
        observed &= ~bits;
    }
    int tick() {
        if (!sending || (r[6] & 4)) return 0;
        if (tx.empty()) {
            sending = false;
            raise(0x40);
            return 0;
        }
        tx.pop_front();
        if (low()) {
            raise(0x20);
            bus.interrupts(r[4], r[2]);
        }
        return period();
    }
    Word read(Word addr, unsigned width) {
        if (!valid(addr, width)) return 0;
        const unsigned i = (addr & 255) / 4;
        switch (i) {
        case 3: return 0;
        case 4: observed = std::uint16_t(r[4]); break;
        case 5: {
            if (rx.empty()) return 0;
            const auto byte = rx.front();
            rx.pop_front();
            return byte;
        }
        case 7: return Word(rx.size() | (tx.size() << 8));
        case 8: return r[i] & ~0x10u;
        }
        return r[i];
    }
    void write(Word addr, unsigned width, Word value) {
        if (!valid(addr, width)) return;
        switch ((addr & 255) / 4) {
        case 0: r[0] = value & 0x7b; bus.schedule(period()); break;
        case 1: r[1] = value & 255; bus.schedule(period()); break;
        case 2:
            r[2] = value & 0xfa;
            if (!(r[2] & 0x20)) raise(0x40);
            updateBreak();
            bus.interrupts(r[4], r[2]);
            break;
        case 3:
            if (r[6] & 4) return;
            if (tx.empty() && !sending && (r[2] & 0x20)) {
                sending = true;
                bus.schedule(period());
                raise(0x20);
                bus.interrupts(r[4], r[2]);
            } else if (tx.size() < 16) {
                tx.push_back(Byte(value & ((r[0] & 0x40) ? 127 : 255)));
            }
            break;
        case 4: {
            // Acknowledge only flags seen by the last status read.
            constexpr unsigned trigger[] = {1, 4, 8, 14};
            auto keep = value | ~0xf3u | ~Word(observed);
            if (low()) keep |= 0x20;
            if (rx.size() >= trigger[(r[6] >> 6) & 3]) keep |= 2;
            if (!rx.empty()) keep |= 1;
            r[4] &= keep;
            observed &= keep;
            bus.interrupts(r[4], r[2]);
            break;
        }
        case 6:
            if ((r[6] & 4) && !(value & 4)) {
                raise(0x60);
                bus.interrupts(r[4], r[2]);
            }
            r[6] = value & 255;
            if (r[6] & 4) {
                tx.clear();
                sending = false;
                bus.schedule(-1);
            }
            if (r[6] & 2) rx.clear();
            break;
        case 8: r[8] = value & 0xf3; updateBreak(); break;
        case 9: r[9] = value & 1; break;
        }
    }

private:
    void updateBreak() { bus.line(!(r[2] & 0x20) && (r[8] & 3) == 2, period()); }
    static bool valid(Word addr, unsigned width) {
        constexpr unsigned widths[] = {2, 1, 2, 1, 2, 1, 2, 2, 2, 2};
        const auto offset = addr & 255;
        return !(offset & 3) && offset < 40 && widths[offset / 4] == width;
    }
};
} // namespace f355::cpu
