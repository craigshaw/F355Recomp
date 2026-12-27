// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_fast_memory.h"
#ifdef F355_STANDALONE
#include "f355_device_bus.h"
#endif

namespace f355fast {
// Only sampled integer copy regions use this mapping. Keep the same width
// and alignment guard while sharing the standalone bus with guarded code.
struct VramMemory : DrivingMemory {
    using DrivingMemory::DrivingMemory;
    static bool vram32(u32 address) {
        const u32 region=address>>29;
        return (region==0 || region==4 || region==5) && (address&0x1f000000u)==0x05000000u;
    }
    bool allowed(u32 address,u32 size) const {
        if(vram32(address)) return (size==2 || size==4) && !(address&(size-1));
        return DrivingMemory::allowed(address,size);
    }
    u32 read(u32 address,u32 size) const {
        if(!vram32(address)) return DrivingMemory::read(address,size);
#ifdef F355_STANDALONE
        return u32(f355::bus::read(address,size));
#else
        return size==2?ReadMem16(address):ReadMem32(address);
#endif
    }
    void write(u32 address,u32 value,u32 size) {
        if(!vram32(address)) return DrivingMemory::write(address,value,size);
#ifdef F355_STANDALONE
        f355::bus::write(address,value,size);
#else
        if(size==2) WriteMem16(address,u16(value));
        else WriteMem32(address,value);
#endif
    }
};
}
