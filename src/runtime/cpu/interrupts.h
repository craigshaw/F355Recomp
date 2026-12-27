// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace f355::cpu {
using Word = std::uint32_t;

// The hardware asserts lines by source ID. The CPU sees a bitset ordered
// by priority and then by source ID. Keep both representations in sync.
struct InterruptController {
    static constexpr unsigned count = 28;
    struct Source {
        std::uint16_t event;
        unsigned priority;
    };
    using Sources = std::array<Source, count>;

    // Snapshot fields in the order used by the existing standalone build.
    std::uint16_t events[32]{};
    Word sourceBit[32]{};
    Word through[16]{};
    Word asserted = 0, enabled = 0, allowed = 0;

    void reset(const Sources& sources) {
        asserted = allowed = 0;
        enabled = (Word{1} << count) - 1;
        for (unsigned i = 0; i < count; ++i) sourceBit[i] = Word{1} << i;
        rebuild(sources);
    }

    // Stable counting sort. Move pending and enabled bits with their
    // sources even if software changes priorities with a line asserted.
    void rebuild(const Sources& sources) {
        unsigned position[16]{};
        for (const auto& source : sources) ++position[source.priority];
        unsigned total = 0;
        for (unsigned level = 0; level < 16; ++level) {
            const auto start = total;
            total += position[level];
            position[level] = start;
            through[level] = (Word{1} << total) - 1;
        }
        Word newAsserted = 0, newEnabled = 0;
        for (unsigned i = 0; i < count; ++i) {
            const unsigned rank = position[sources[i].priority]++;
            const Word bit = Word{1} << rank;
            if (asserted & sourceBit[i]) newAsserted |= bit;
            if (enabled & sourceBit[i]) newEnabled |= bit;
            events[rank] = sources[i].event;
            sourceBit[i] = bit;
        }
        asserted = newAsserted;
        enabled = newEnabled;
    }

    Word pending() const { return asserted & enabled & allowed; }
    Word status(bool blocked, unsigned mask) {
        allowed = blocked ? 0 : ~through[mask];
        return pending();
    }
    Word signal(unsigned source, bool high) {
        if (high) asserted |= sourceBit[source];
        else asserted &= ~sourceBit[source];
        return pending();
    }
    Word enable(unsigned source, bool active) {
        if (active) enabled |= sourceBit[source];
        else enabled &= ~sourceBit[source];
        return pending();
    }
    std::uint16_t highest(Word ready) const {
        if (!ready) return 0;
#ifdef _MSC_VER
        unsigned long rank;
        _BitScanReverse(&rank, ready);
#else
        const unsigned rank = 31 - __builtin_clz(ready);
#endif
        return events[rank];
    }
};

// Read and write the existing system bus registers in place. External
// status is cleared by the device, normal and error bits by writing ones.
struct HollyLines {
    Word& normal;
    Word& external;
    Word& error;
    Word& secondary;

    Word status() const {
        return (normal & 0x3fffffffu) | (external ? 0x40000000u : 0)
            | (error ? 0x80000000u : 0);
    }
    bool active(Word normalMask, Word externalMask, Word errorMask) const {
        return (((normal | secondary) & normalMask) | (external & externalMask)
                | (error & errorMask)) != 0;
    }
    void signal(unsigned id, bool high, bool both = false) {
        const Word bit = Word{1} << (id & 31);
        auto set = [&](Word& bits) {
            if (high) bits |= bit;
            else bits &= ~bit;
        };
        switch (id >> 8) {
        case 0:
            set(normal);
            if (both) set(secondary);
            break;
        case 1: set(external); break;
        case 2: set(error); break;
        }
    }
    void acknowledge(Word mask) { normal &= ~mask; }
    void clearErrors(Word mask) { error &= ~mask; }
};

// Save the interrupted bank and status before switching to privileged
// bank 1. The handler is entered only after the CPU has applied the bank.
template<class Context, class ApplyStatus>
void enterVector(Context& ctx, Word pc, Word offset, ApplyStatus apply) {
    ctx.ssr = ctx.sr.getFull();
    ctx.spc = pc;
    ctx.sgr = ctx.r[15];
    ctx.sr.status |= 0x70000000u; // BL, RB, MD
    apply();
    ctx.pc = ctx.vbr + offset;
}
} // namespace f355::cpu
