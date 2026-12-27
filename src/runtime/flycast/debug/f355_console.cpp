// SPDX-License-Identifier: GPL-2.0-or-later
// Fixed Dreamcast device order and physical windows, following the pinned
// Flycast sh4_mem.cpp and sh4_mmr.cpp. No VM mirrors or translated execution.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/memory.h"
#include "../../machine/holly.h"
#include "../../machine/registers.h"
#include "../../machine/interrupts.h"
#include "../../av/graphics.h"
#endif
#include "f355_console.h"
#include "f355_arrays.h"
#include "f355_control_registers.h"
#include "f355_device.h"
#include "f355_onchip.h"
#include "f355_video_memory.h"
#include "../../cpu/store_queues.h"
#include "f355_serial.h"
#include "../../cpu/ports.h"
#ifndef F355_MACHINE
#include "hw/holly/sb.h"
#endif
#include "f355_firmware.h"
#ifndef F355_MACHINE
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_mmr.h"
#include "hw/pvr/pvr_mem.h"
#include "hw/pvr/elan.h"
#include "hw/sh4/sh4_sched.h"
#include "hw/sh4/sh4_interrupts.h"
#endif
#include <cstring>

// Shared with the remaining register-bank callbacks and device streams.
u32 UBC[9], BSC[19], DMAC[17], CPG[5], RTC[16], INTC[5], TMU[12], SCI[8], SCIF[10];

namespace f355::console {
namespace {
void resetPorts() {
    namespace p = cpu::ports;
    std::fill_n(INTC, 5, 0u);
    std::fill_n(DMAC, 17, 0u);
    p::reset(UBC, p::ubc);
    p::reset(BSC, p::bsc);
    p::reset(CPG, p::cpg);
    p::reset(RTC, p::rtc);
    p::reset(SCI, p::sci);
}
}
void init() {
    sb_Init();
    resetPorts();
    control::reset();
    interrupts_reset();
    serial::init();
    control::Timers::init();
}

void reset(bool hard) {
    if (hard) {
        cable = 3;
        std::memset(device::ram(), 0, cpu::mainRamSize);
    }
    firmware::image.reset(hard);
    sb_Reset(hard);
    onChip::bytes = {};
    resetPorts();
    control::reset();
    interrupts_reset();
    serial::reset();
    control::Timers::reset();
    arrays::translation = {};
    auto& lines = device::registers().sq_buffer;
    std::memset(lines, 0, sizeof(lines));
}

void term() {
    control::Timers::term();
    serial::term();
    firmware::image.reset(true);
    sb_Term();
    addrspace::term();
}

#ifdef F355_MACHINE
template<class T, bool Upper = false, bool Fifo = false>
T readWindow(u32 address) { return T(graphics::readWindow(address, sizeof(T), Upper, Fifo)); }

template<class T, bool Upper = false, bool Fifo = false>
void writeWindow(u32 address, T value) { graphics::writeWindow(address, value, sizeof(T), Upper, Fifo); }

template<bool Upper>
static auto fifoWindow() {
    return addrspace::registerHandler(
        readWindow<u8, Upper, true>, readWindow<u16, Upper, true>, readWindow<u32, Upper, true>,
        writeWindow<u8, Upper, true>, writeWindow<u16, Upper, true>, writeWindow<u32, Upper, true>);
}
#else
template<bool Upper>
static auto graphics() {
    return addrspace::registerHandler(
        pvr_read_area4<u8, Upper>, pvr_read_area4<u16, Upper>, pvr_read_area4<u32, Upper>,
        pvr_write_area4<u8, Upper>, pvr_write_area4<u16, Upper>, pvr_write_area4<u32, Upper>);
}
#endif

void map() {
    addrspace::init();
    mapPeripherals();
#ifdef F355_MACHINE
    const auto video = addrspaceRegisterHandlerTemplate(readWindow, writeWindow);
    const auto lower = fifoWindow<false>(), upper = fifoWindow<true>();
    auto* pixels = graphics::ram();
#else
    const auto video = addrspaceRegisterHandlerTemplate(pvr_read32p, pvr_write32p);
    const auto lower = graphics<false>(), upper = graphics<true>();
    auto* pixels = &vram[0];
#endif
    for (unsigned base = 0; base < 256; base += 32) {
        addrspace::mapBlock(pixels, base + 4, base + 4, VRAM_MASK);
        addrspace::mapHandler(video, base + 5, base + 5);
        addrspace::mirrorMapping(base + 6, base + 4, 2);
        addrspace::mapBlock(device::ram(), base + 12, base + 15, cpu::mainRamSize - 1);
        addrspace::mapHandler(lower, base + 17, base + 17);
        addrspace::mapHandler(upper, base + 19, base + 19);
    }
    map_area7();
    addrspace::mapBlock(device::registers().sq_buffer, 0xe0, 0xe3, 63);
    arrays::map();
    control::mapRegisters();
}
} // namespace f355::console

// PREF reads the live route. No code pointer is stored in the register file.
void f355::device::flushQueue(u32 address, Registers& c) {
    namespace sq = cpu::storeQueue;
    const auto area = CCN_QACR0.Area;
    const auto dest = sq::busAddress(address, area);
    const auto index = sq::index(address);
    const auto* line = c.sq_buffer + index * sq::lineBytes;
    if (area == 3) {
        std::memcpy(ram() + (dest & (cpu::mainRamSize - 1)), line, sq::lineBytes);
    } else if (area == 4) {
        if ((address & 0x01000000) && video::writeLine(dest, line)) return;
#ifdef F355_MACHINE
        graphics::queue(address, line);
#else
        SQBuffer packets[2];
        std::memcpy(packets[index].data, line, sq::lineBytes);
        TAWriteSQ(address, packets);
#endif
    } else if (!video::writeLine(dest, line)) {
        u32 data[8];
        std::memcpy(data, line, sizeof(data));
        WriteMemBlock_nommu_ptr(dest, data, sizeof(data));
    }
}

#ifndef F355_MACHINE
#include <stdexcept>
#include "f355_elan.h"
#endif
