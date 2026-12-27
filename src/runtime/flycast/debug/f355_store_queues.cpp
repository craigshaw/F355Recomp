// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../cpu/store_queues.h"
#include "f355_video_memory.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/modules/mmu.h"
#include "hw/pvr/pvr_mem.h"

namespace {
namespace sq = f355::cpu::storeQueue;

void DYNACALL writeRamLine(u32 dest, Sh4Context* ctx) {
    sq::writeRam(dest, ctx->sq_buffer, &mem_b[0], RAM_MASK);
}

void DYNACALL submitGraphics(u32 dest, Sh4Context* ctx) {
    // Keep the polygon hot path to one test. Only the texture apertures
    // actually address video RAM. Bit 5 selects the original queue.
    if ((dest & 0x01000000) &&
        f355::video::writeLine(sq::busAddress(dest, 4), ctx->sq_buffer[sq::index(dest)].data))
        return;
    TAWriteSQ(dest, ctx->sq_buffer);
}

void writePhysicalLine(u32 address, const SQBuffer* line) {
    if (!f355::video::writeLine(address, line->data))
        WriteMemBlock_nommu_sq(address, line);
}

void DYNACALL writeBusLine(u32 dest, Sh4Context* ctx) {
    writePhysicalLine(sq::busAddress(dest, CCN_QACR0.Area), &ctx->sq_buffer[sq::index(dest)]);
}

void DYNACALL writeTranslated(u32 dest, Sh4Context* ctx) {
    u32 address;
    mmu_TranslateSQW(dest, &address);
    if (((address >> 26) & 7) == 4)
        submitGraphics(address, ctx);
    else
        writePhysicalLine(address, &ctx->sq_buffer[sq::index(dest)]);
}
} // namespace

// Called on QACR changes and again after loading the raw CPU context.
// Keep the two queue buffers in that context and rebind the function pointer.
void setSqwHandler() {
    auto& handler = Sh4cntx.doSqWrite;
    switch (sq::route(CCN_MMUCR.AT, CCN_QACR0.Area)) {
    case sq::Route::ram:        handler = writeRamLine; break;
    case sq::Route::graphics:   handler = submitGraphics; break;
    case sq::Route::bus:        handler = writeBusLine; break;
    case sq::Route::translated: handler = writeTranslated; break;
    }
}
