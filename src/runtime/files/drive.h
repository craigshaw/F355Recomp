// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "read_queue.h"
#include <array>
#include <cstring>

namespace f355::files {

// Dreamcast system-call ABI used by the USA executable. This adapter
// supports one mounted data disc for the lifetime of a single launch.
class Drive {
    using Word = std::uint32_t;
    using Words = std::array<Word, 4>;
public:
    enum Operation : Word { submit, status, pump, initialize, presence };
    enum Command : Word { dma = 17, init = 24, getMode = 30, setMode = 31, version = 40 };

private:
    ReadQueue reads;
    Word nextId = 2;
    Word control = 0, controlId = 0, resultBytes = 0;
    bool ready = false;
    Words args{}, mode{0, 180, 0x19, 8};

    void execute(std::uint8_t* ram, Word size) {
        // The guest supplies the output address at submission time but
        // observes the write only when it runs the command server.
        switch (control) {
        case getMode:
            std::memcpy(ram + offset(args[0], sizeof(mode), size), mode.data(), sizeof(mode));
            resultBytes = 10;
            break;
        case setMode:
            mode = {args[0] & 255, args[1] & 65535, args[2] & 255, args[3] & 255};
            resultBytes = 10;
            break;
        case init:
            break;
        case version:
            // Same ABI response as the reference firmware, including
            // its final revision byte instead of a string terminator.
            constexpr char text[] = "GDC Version 1.10 1999-03-31\x02";
            static_assert(sizeof(text) - 1 == versionSize);
            std::memcpy(ram + offset(args[0], versionSize, size), text, versionSize);
            break;
        }
        ready = true;
    }

public:
    static constexpr Word versionSize = 28;
    bool idle() const { return !control && reads.available(); }

    // Accept only aligned RAM accesses through the three observed aliases.
    static Word offset(Word address, Word length, Word size) {
        const Word region = address >> 29, start = address & 0xffffff;
        if ((region != 0 && region != 4 && region != 5) || (address & 0x1f000000) != 0x0c000000
            || (address & 3) || length > size || start > size - length)
            throw std::runtime_error("Unsupported F355 GD memory address");
        return start;
    }

    static Word argumentBytes(Word command) {
        switch (command) {
        case dma: return 12;
        case getMode: case version: return 4;
        case setMode: return 16;
        case init: return 0;
        default: throw std::runtime_error("Unsupported F355 GD command");
        }
    }

    // A positive return value asks the caller to schedule a transfer in
    // guest ticks. Register r0 is preserved on calls without a return value.
    int call(Word operation, Word arg, Word param, Word& r0, std::uint8_t* ram, Word size) {
        switch (operation) {
        case submit: {
            if (!idle()) { r0 = 0; break; }
            const auto bytes = argumentBytes(arg);
            if (bytes) std::memcpy(args.data(), ram + offset(param, bytes, size), bytes);
            if (arg == dma) {
                reads.submit(nextId, args[0] & 0xffffff, args[1], offset(args[2], 1, size), size);
            } else {
                control = arg;
                controlId = nextId;
                ready = false;
            }
            resultBytes = 0;
            r0 = nextId;
            if (++nextId == 0xffffffffu) nextId = 1;
            break;
        }
        case pump:
            if (!control) return reads.startTransfer();
            if (!ready) execute(ram, size);
            break;
        case status: {
            const Words reply{0, 0, resultBytes, 0};
            std::memcpy(ram + offset(param, sizeof(reply), size), reply.data(), sizeof(reply));
            if (!control) r0 = reads.poll(arg);
            else if (!ready) r0 = ReadQueue::busy;
            else if (arg != controlId) r0 = ReadQueue::idle;
            else { control = 0; r0 = ReadQueue::complete; }
            break;
        }
        case initialize:
            if (!idle()) throw std::runtime_error("F355 GD reset with pending command");
            nextId = 2;
            resultBytes = 0;
            break;
        case presence: {
            // Fixed mounted GD-ROM, paused even while data reads are active.
            const Word reply[2] = {1, 0x80};
            std::memcpy(ram + offset(arg, sizeof(reply), size), reply, sizeof(reply));
            r0 = 0;
            break;
        }
        default: throw std::runtime_error("Unsupported F355 GD operation");
        }
        return 0;
    }

    template<class Transfer>
    int advance(Transfer transfer) {
        const int delay = reads.advance(transfer);
        resultBytes = reads.transferred();
        return delay;
    }
};
} // namespace f355::files
