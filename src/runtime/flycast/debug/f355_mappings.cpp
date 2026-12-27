// SPDX-License-Identifier: GPL-2.0-or-later
// ABI for peripheral clients that still register 16 MiB address windows.
// The generated CPU accesses main RAM directly. No VM mirrors or JIT APIs.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/memory.h"
#else
#include "hw/mem/addrspace.h"
#endif
#include <array>
#include <cstring>

namespace addrspace {
namespace {
struct Device {
    ReadMem8FP* r8;
    ReadMem16FP* r16;
    ReadMem32FP* r32;
    WriteMem8FP* w8;
    WriteMem16FP* w16;
    WriteMem32FP* w32;
};
struct Window {
    u8* base;
    u32 mask;
    handler id;
};
std::array<Device, 32> devices{};
std::array<Window, 256> windows{};
handler next = 1;

void map(u32 start, u32 end, Window window) {
    if (start > end || end >= windows.size()) throw f355::Error("Invalid F355 device window");
    for (u32 i = start; i <= end; ++i) windows[i] = window;
}
}

void init() {
    windows = {};
    devices = {};
    next = 1;
}
void term() { init(); }

handler registerHandler(ReadMem8FP* r8, ReadMem16FP* r16, ReadMem32FP* r32,
                        WriteMem8FP* w8, WriteMem16FP* w16, WriteMem32FP* w32) {
    if (next >= devices.size()) throw f355::Error("Too many F355 device handlers");
    devices[next] = {r8, r16, r32, w8, w16, w32};
    return next++;
}
void mapHandler(handler id, u32 start, u32 end) {
    if (id >= next) throw f355::Error("Unknown F355 device");
    map(start, end, {nullptr, 0, id});
}
void mapBlock(void* base, u32 start, u32 end, u32 mask) {
    if (!base || (mask & (mask + 1))) throw f355::Error("Invalid F355 memory bank");
    map(start, end, {static_cast<u8*>(base), mask, 0});
}
void mirrorMapping(u32 to, u32 start, u32 count) {
    if (start >= windows.size() || count > windows.size() - start)
        throw f355::Error("Invalid F355 mirror");
    for (u32 i = 0; i < count; ++i) windows[(to+i) & 255] = windows[start+i];
}

// Block DMA checks the flag before using the result. MMIO transfers go
// through the normal width-specific callbacks one word at a time.
void* readConst(u32 address, bool& direct, u32 size) {
    const auto& window = windows[address >> 24];
    direct = window.base && size && size - 1 <= window.mask - (address & window.mask)
        && size - 1 <= 0xffffffu - (address & 0xffffffu);
    return direct ? window.base + (address & window.mask) : nullptr;
}
void* writeConst(u32 address, bool& direct, u32 size) {
    return readConst(address, direct, size);
}

template<typename T>
T DYNACALL readt(u32 address) {
    const auto& window = windows[address >> 24];
    if (window.base) {
        T value;
        const auto offset = address & window.mask;
        if (window.mask - offset < sizeof(T)-1) throw f355::Error("Read crosses F355 bank");
        std::memcpy(&value, window.base + offset, sizeof(value));
        return value;
    }
    const auto& d = devices[window.id];
    if constexpr (sizeof(T)==1) return d.r8 ? d.r8(address) : 0;
    if constexpr (sizeof(T)==2) return d.r16 ? d.r16(address) : 0;
    if (!d.r32) return 0;
    const T low = d.r32(address);
    if constexpr (sizeof(T)==8) return low | (u64(d.r32(address+4)) << 32);
    return low;
}

template<typename T>
void DYNACALL writet(u32 address, T value) {
    const auto& window = windows[address >> 24];
    if (window.base) {
        const auto offset = address & window.mask;
        if (window.mask - offset < sizeof(T)-1) throw f355::Error("Write crosses F355 bank");
        std::memcpy(window.base + offset, &value, sizeof(value));
        return;
    }
    const auto& d = devices[window.id];
    if constexpr (sizeof(T)==1) { if (d.w8) d.w8(address, u8(value)); }
    else if constexpr (sizeof(T)==2) { if (d.w16) d.w16(address, u16(value)); }
    else if (d.w32) {
        d.w32(address, u32(value));
        if constexpr (sizeof(T)==8) d.w32(address+4, u32(value >> 32));
    }
}

#define F355_ACCESS(width, T) \
    template T DYNACALL readt<T>(u32); \
    template void DYNACALL writet<T>(u32, T); \
    T DYNACALL read##width(u32 address) { return readt<T>(address); } \
    void DYNACALL write##width(u32 address, T value) { writet(address, value); }

F355_ACCESS(8, u8)
F355_ACCESS(16, u16)
F355_ACCESS(32, u32)
F355_ACCESS(64, u64)
#undef F355_ACCESS
} // namespace addrspace
