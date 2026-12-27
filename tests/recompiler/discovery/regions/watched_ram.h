// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "cases.h"
#include <algorithm>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace cases {
// Observe raw writes from either linked implementation without instrumenting
// the guest's memory operations. Only this single-threaded fixture owns RAM.
class WatchedRam {
    const Ram& original;
    Byte* bytes;
    std::vector<void*> pages;
    bool full;

    void reset() {
        if (ResetWriteWatch(bytes, size()) != 0)
            throw std::runtime_error("ResetWriteWatch failed");
    }
    void comparePage(Word offset, Word length) {
        if (std::memcmp(bytes+offset, original.data()+offset, length) == 0) return;
        for (Word i = offset; i < offset+length; ++i)
            if (bytes[i] != original[i]) std::printf(" %x=%02x", i, unsigned(bytes[i]));
        std::memcpy(bytes+offset, original.data()+offset, length);
    }
public:
    explicit WatchedRam(const Ram& input, bool scan) : original(input), full(scan) {
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pages.resize(size() / info.dwPageSize);
        bytes = static_cast<Byte*>(VirtualAlloc(nullptr, size(),
            MEM_RESERVE | MEM_COMMIT | (full ? 0 : MEM_WRITE_WATCH), PAGE_READWRITE));
        if (!bytes) throw std::runtime_error("Could not allocate test memory");
        std::memcpy(bytes, original.data(), size());
        if (!full) reset();
    }
    ~WatchedRam() { VirtualFree(bytes, 0, MEM_RELEASE); }
    WatchedRam(const WatchedRam&) = delete;
    WatchedRam& operator=(const WatchedRam&) = delete;
    Byte* data() { return bytes; }
    std::size_t size() const { return original.size(); }

    void reportAndRestore() {
        if (full) {
            for (Word p = 0; p < size(); p += 4096) comparePage(p, 4096);
            return;
        }
        ULONG_PTR count = pages.size();
        DWORD granularity = 0;
        if (GetWriteWatch(0, bytes, size(), pages.data(), &count, &granularity) ||
            granularity * pages.size() != size())
            throw std::runtime_error("Incomplete write watch");
        if (!count) return;
        std::sort(pages.begin(), pages.begin()+count);
        for (ULONG_PTR i = 0; i < count; ++i)
            comparePage(Word(static_cast<Byte*>(pages[i])-bytes), granularity);
        // Restoring pages also marks them written. Reset only after restore.
        reset();
    }
};
} // namespace cases
