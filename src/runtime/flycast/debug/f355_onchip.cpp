// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_onchip.h"
#ifdef F355_MACHINE
#include "../../machine/registers.h"
#include "../../machine/memory.h"
#else
#include "hw/mem/addrspace.h"
#include "hw/sh4/sh4_mmr.h"
#endif

namespace f355::onChip {
cpu::onChip::Storage bytes{};

u32 read(u32 address, u32 size) {
    return cpu::onChip::read(bytes, address, size, CCN_CCR.ORA, CCN_CCR.OIX);
}
void write(u32 address, u32 value, u32 size) {
    cpu::onChip::write(bytes, address, value, size, CCN_CCR.ORA, CCN_CCR.OIX);
}
} // namespace f355::onChip

namespace {
template<class T> T DYNACALL mappedRead(u32 address) {
    return T(f355::onChip::read(address, sizeof(T)));
}
template<class T> void DYNACALL mappedWrite(u32 address, T value) {
    f355::onChip::write(address, value, sizeof(T));
}
} // namespace

// Non-CPU clients of the host map must see the same two banks.
void map_area7() {
    const auto handler = addrspaceRegisterHandlerTemplate(mappedRead, mappedWrite);
    addrspace::mapHandler(handler, 0x7c, 0x7f);
}
