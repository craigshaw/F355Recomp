// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "f355_fast_impl.h"
#include "../../cpu/store_queues.h"

namespace f355fast {
namespace sq = f355::cpu::storeQueue;
// Queue fills share storage with guarded operations. Only PREF delivers a line.
struct DrivingMemory : Memory {
    Sh4Context& ctx;
    DrivingMemory(Sh4Context& c,u32 first,u32 last):Memory{first,last},ctx(c) {}
    bool allowed(u32 address,u32 size) const {
        return Memory::allowed(address,size) || (size==4 && !(address&3) && sq::contains(address));
    }
    bool allowedTransfer(u32 address,u32 size) const {
        if (size!=4 && size!=8) return false;
        return sq::contains(address)?!(address&3):
            Memory::allowed(address,4) && (size==4 || Memory::allowed(address+4u,4));
    }
    u64 readTransfer(u32 address,u32 size) const {
        if(sq::contains(address)) return size==4?sq::load<u32>(ctx,address):sq::load<u64>(ctx,address);
        const u32 low=Memory::read(address,4);
        return size==4?low:u64(low)|(u64(Memory::read(address+4u,4))<<32);
    }
    void writeTransfer(u32 address,u64 value,u32 size) {
        if(sq::contains(address)) {
            if(size==4) sq::store(ctx,address,u32(value));
            else sq::store(ctx,address,value);
        }
        else { Memory::write(address,u32(value),4);if(size==8) Memory::write(address+4u,u32(value>>32),4); }
    }
    u32 read(u32 address,u32 size) const {
        if(!sq::contains(address)) return Memory::read(address,size);
        return sq::load<u32>(ctx,address);
    }
    void write(u32 address,u32 value,u32 size) {
        if(!sq::contains(address)) Memory::write(address,value,size);
        else sq::store(ctx,address,value);
    }
};
}
