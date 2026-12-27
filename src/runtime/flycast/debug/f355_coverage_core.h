// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <vector>
#include <stdexcept>

namespace f355coverage {
struct BlockHits {
    uint64_t hits = 0, firstSequence = 0;
    uint32_t firstPc = 0;
};
struct Flow {
    uint64_t from = 0, to = 0, hits = 0, firstSequence = 0;
    uint32_t kind = 0; // 0: consecutive entries, 1: interrupt intervened, 2: exception intervened
};
struct Entry { uint32_t id, pc; uint64_t sequence; };

// Fixed-capacity, single-emulation-thread recorder. enter() allocates no memory,
// does no I/O, and cannot throw. Keys include compilation IDs and actual virtual PCs.
class Tracker {
public:
    std::vector<BlockHits> blocks;
    std::vector<Flow> flows;
    std::vector<uint32_t> occupied, firstBlocks;
    std::vector<Entry> prefix;
    uint64_t entries = 0, edgeDrops = 0, untrackedEntries = 0;
    uint32_t pendingKind = 0;

    Tracker(uint32_t blockCap, uint32_t slots, uint32_t edgeCap, uint32_t prefixCap = 4096)
        : blocks(blockCap + 1), flows(slots), edgeCap(edgeCap), prefixCap(prefixCap) {
        if (slots < 2 || (slots & (slots - 1)) || edgeCap > slots / 2)
            throw std::invalid_argument("Invalid coverage table capacity");
        occupied.reserve(edgeCap);
        firstBlocks.reserve(blockCap);
        prefix.reserve(prefixCap);
    }

    void event(bool interrupt) noexcept { pendingKind = interrupt ? 1 : 2; }

    void enter(uint32_t id, uint32_t pc) noexcept {
        ++entries;
        if (id == 0 || id >= blocks.size()) {
            ++untrackedEntries;
            previous = 0; // Never invent a connection across an unrecorded block.
            pendingKind = 0;
            return;
        }
        auto& b = blocks[id];
        if (b.hits++ == 0) {
            b.firstPc = pc;
            b.firstSequence = entries;
            firstBlocks.push_back(id);
        }
        if (prefix.size() < prefixCap) prefix.push_back({id, pc, entries});
        const uint64_t current = (uint64_t(id) << 32) | pc;
        if (previous) {
            size_t index = mix(previous ^ mix(current) ^ (uint64_t(pendingKind) << 61)) & (flows.size() - 1);
            for (;;) {
                auto& f = flows[index];
                if (!f.hits) {
                    if (occupied.size() == edgeCap) { ++edgeDrops; break; }
                    f = {previous, current, 1, entries, pendingKind};
                    occupied.push_back(static_cast<uint32_t>(index));
                    break;
                }
                if (f.from == previous && f.to == current && f.kind == pendingKind) {
                    ++f.hits;
                    break;
                }
                index = (index + 1) & (flows.size() - 1);
            }
        }
        previous = current;
        pendingKind = 0;
    }

private:
    uint64_t previous = 0;
    uint32_t edgeCap, prefixCap;
    static uint64_t mix(uint64_t x) noexcept {
        x ^= x >> 30; x *= UINT64_C(0xbf58476d1ce4e5b9);
        x ^= x >> 27; x *= UINT64_C(0x94d049bb133111eb);
        return x ^ (x >> 31);
    }
};
}
