// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_fast_memory.h"
#include "f355_onchip.h"
#include "hw/sh4/modules/ccn.h"

namespace f355fast {
// Only sampled integer regions use this path. Disabled or unaligned
// accesses leave before their effects.
struct OnChipMemory : DrivingMemory {
    using DrivingMemory::DrivingMemory;
    static bool onChip(u32 address) { return f355::onChip::contains(address); }
    bool allowed(u32 address,u32 size) const {
        if(onChip(address)) return (size==1 || size==2 || size==4) && !(address&(size-1)) && CCN_CCR.ORA;
        return DrivingMemory::allowed(address,size);
    }
    u32 read(u32 address,u32 size) const {
        if(!onChip(address)) return DrivingMemory::read(address,size);
#ifdef F355_STANDALONE
        return f355::onChip::read(address,size);
#else
        if(size==1) return ReadMem8(address);
        if(size==2) return ReadMem16(address);
        return ReadMem32(address);
#endif
    }
    void write(u32 address,u32 value,u32 size) {
        if(!onChip(address)) return DrivingMemory::write(address,value,size);
#ifdef F355_STANDALONE
        f355::onChip::write(address,value,size);
#else
        if(size==1) WriteMem8(address,u8(value));
        else if(size==2) WriteMem16(address,u16(value));
        else WriteMem32(address,value);
#endif
    }
};
}
