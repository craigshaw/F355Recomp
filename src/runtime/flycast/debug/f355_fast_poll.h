// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_fast_memory.h"
#ifdef F355_STANDALONE
#include "f355_device_bus.h"
#endif

namespace f355fast {
// Only the compiler's read-only literal/load/test/branch form uses this type.
// Poll the live normal interrupt status every time, including the folded
// external and error bits. This read has no scheduler or CPU side effects.
struct PollMemory : DrivingMemory {
    using DrivingMemory::DrivingMemory;
    static bool status(u32 address,u32 size) {
        const u32 region=address>>29;
        return size==4 && (region==0 || region==4 || region==5) && (address&0x1fffffffu)==0x005f6900u;
    }
    bool allowed(u32 address,u32 size) const {
        return status(address,size) || DrivingMemory::allowed(address,size);
    }
    u32 read(u32 address,u32 size) const {
        if (!status(address,size)) return DrivingMemory::read(address,size);
#ifdef F355_STANDALONE
        return u32(f355::bus::read(address,4));
#else
        return ReadMem32(address);
#endif
    }
};
}
