// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef F355_MACHINE
#include "../../machine/registers.h"
#else
#include "hw/sh4/modules/mmu.h"
#include "hw/sh4/modules/dmac.h"
#endif
#include "f355_arrays.h"
#include <array>
#include <cstring>

namespace f355hw {
template<class Registers>
inline std::array<u32,16> queues(const Registers& ctx) {
    std::array<u32,16> result{};
    memcpy(result.data(),ctx.sq_buffer,sizeof(ctx.sq_buffer));
    return result;
}
// Side-effect-free state for the startup hardware touched by the strict kernel.
// CCR/MMUCR, PTEH/PTEL/TTB/TEA/PTEA, DMATCR0..2, then UTLB/ITLB triples.
inline std::array<u32,214> snapshot() {
    std::array<u32,214> result{};
    size_t i=0;
    for (u32 value : {CCN_CCR.reg_data,CCN_MMUCR.reg_data,CCN_PTEH.reg_data,
            CCN_PTEL.reg_data,CCN_TTB,CCN_TEA,CCN_PTEA.reg_data,
            DMAC_DMATCR(0),DMAC_DMATCR(1),DMAC_DMATCR(2)}) result[i++]=value;
#ifdef F355_NATIVE_DEVICES
    const auto& t = f355::arrays::translation;
    for (const auto& e : t.unified)
        for (auto value : {e.address, e.data, e.assistance}) result[i++] = value;
    for (const auto& e : t.instruction)
        for (auto value : {e.address, e.data, e.assistance}) result[i++] = value;
#else
    const auto append=[&](const TLB_Entry& e) {
        result[i++]=e.Address.reg_data; result[i++]=e.Data.reg_data;
        result[i++]=e.Assistance.reg_data;
    };
    for (const auto& e:UTLB) append(e);
    for (const auto& e:ITLB) append(e);
#endif
    return result;
}
}
