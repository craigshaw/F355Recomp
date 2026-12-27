// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
#include <stdexcept>

namespace f355::files {

// The F355 drive client submits one DMA request, pumps the server, then
// polls for progress. A completed request remains visible until collected.
class ReadQueue {
    using Word = std::uint32_t;
    enum class State { idle, queued, reading, complete };
    State state = State::idle;
    Word request = 0, start = 0, total = 0, destination = 0, delivered = 0;

    // Guest ticks until the next transfer. Preserve the observed REIOS
    // timing contract including its short final burst. No host wall clock.
    int delay() const {
        const Word left = total - delivered;
        return left > 5 ? 1000000 : int(left * 4096);
    }

public:
    static constexpr Word sectorSize = 2048;
    static constexpr Word idle = 0, busy = 1, complete = 2;

    bool available() const { return state == State::idle; }
    Word transferred() const { return delivered * sectorSize; }

    Word submit(Word id, Word fad, Word count, Word offset, Word ramSize) {
        if (!available()) return 0;
        if (!id || !count || fad < 45150 || fad >= 549300 || count > 549300 - fad
            || offset >= ramSize || count > (ramSize - offset) / sectorSize)
            throw std::runtime_error("Invalid F355 DMA request");
        request = id;
        start = fad;
        total = count;
        destination = offset;
        delivered = 0;
        state = State::queued;
        return request;
    }

    int startTransfer() {
        if (state != State::queued) return 0;
        state = State::reading;
        return delay();
    }

    template<class Transfer>
    int advance(Transfer transfer) {
        if (state != State::reading) throw std::runtime_error("Unexpected F355 DMA callback");
        const auto count = std::min(total - delivered, Word(5));
        transfer(destination + transferred(), start + delivered, count);
        delivered += count;
        if (delivered == total) state = State::complete;
        return delay();
    }

    Word poll(Word id) {
        if (state == State::queued || state == State::reading) return busy;
        if (state != State::complete || request != id) return idle;
        state = State::idle;
        return complete;
    }
};
} // namespace f355::files
