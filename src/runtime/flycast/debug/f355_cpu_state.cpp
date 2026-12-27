// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_cpu_state.h"
#include "f355_onchip.h"
#include "../../cpu/ram.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/modules/ccn.h"
#include "hw/sh4/sh4_mmr.h"

namespace f355aot {
// External FP kernels use this adapter even in strict compiled code.
// Research builds keep the mapped reader and writer as their reference.
#ifdef F355_STANDALONE
constexpr bool directRam = true;
#else
constexpr bool directRam = false;
#endif

bool Memory::allowed(u32 addr, u32 size) {
    checkedAddress=addr;
    // Keep the external kernel's natural alignment contract. Guarded
    // FMOV pairs use the separate four-byte-aligned transfer path.
    if (addr&(size-1)) return false;
    if (f355::onChip::contains(addr)) return CCN_CCR.ORA==1;
    return f355::cpu::ramAccess(addr,size);
}
u32 Memory::read(u32 addr, u32 size) const {
    // Shadow reads can observe RAM without invoking host handlers.
    if ((directRam || shadow) && f355::cpu::inMainRam(addr)) {
        if (size==1) return f355::cpu::loadRam<u8>(&mem_b[0],addr);
        if (size==2) return f355::cpu::loadRam<u16>(&mem_b[0],addr);
        return f355::cpu::loadRam<u32>(&mem_b[0],addr);
    }
    if (directRam && f355::onChip::contains(addr)) return f355::onChip::read(addr,size);
    if (size==1) return ReadMem8(addr);
    if (size==2) return ReadMem16(addr);
    return ReadMem32(addr);
}
void Memory::write(u32 addr, u32 data, u32 size) {
    written=true; address=addr; value=data; width=size;
    if (shadow) return;
    if (directRam && f355::cpu::inMainRam(addr)) {
        if (size==1) return f355::cpu::storeRam(&mem_b[0],addr,u8(data));
        if (size==2) return f355::cpu::storeRam(&mem_b[0],addr,u16(data));
        return f355::cpu::storeRam(&mem_b[0],addr,data);
    }
    if (directRam && f355::onChip::contains(addr)) return f355::onChip::write(addr,data,size);
    if (size==1) WriteMem8(addr,static_cast<u8>(data));
    else if (size==2) WriteMem16(addr,static_cast<u16>(data));
    else WriteMem32(addr,data);
}
u64 Memory::readWide(u32 addr) const {
    if ((directRam || shadow) && f355::cpu::inMainRam(addr))
        return f355::cpu::loadRam<u64>(&mem_b[0],addr);
    if (directRam && f355::onChip::contains(addr)) return f355::onChip::readWide(addr);
    return ReadMem64(addr);
}
void Memory::writeWide(u32 addr,u64 data) {
    written=true; address=addr; width=8; value=static_cast<u32>(data); valueHigh=static_cast<u32>(data>>32);
    if (shadow) return;
    if (directRam && f355::cpu::inMainRam(addr))
        return f355::cpu::storeRam(&mem_b[0],addr,data);
    if (directRam && f355::onChip::contains(addr)) return f355::onChip::writeWide(addr,data);
    WriteMem64(addr,data);
}
} // namespace f355aot
