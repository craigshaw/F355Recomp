// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "types.h"

// F355 maps physical banks directly and dispatches MMIO by transfer width.
namespace addrspace {
using ReadMem8FP = u8(u32);
using ReadMem16FP = u16(u32);
using ReadMem32FP = u32(u32);
using WriteMem8FP = void(u32, u8);
using WriteMem16FP = void(u32, u16);
using WriteMem32FP = void(u32, u32);
using handler = u32;
handler registerHandler(ReadMem8FP*, ReadMem16FP*, ReadMem32FP*,
                        WriteMem8FP*, WriteMem16FP*, WriteMem32FP*);
void mapHandler(handler, u32 first, u32 last);
void mapBlock(void*, u32 first, u32 last, u32 mask);
void mirrorMapping(u32 to, u32 from, u32 pages);
void init();
void term();
void initMappings();
void release();
void* readConst(u32 address, bool& direct, u32 bytes);
void* writeConst(u32 address, bool& direct, u32 bytes);
template<class T> T readt(u32);
template<class T> void writet(u32, T);
u8 read8(u32);
u16 read16(u32);
u32 read32(u32);
u64 read64(u32);
void write8(u32, u8);
void write16(u32, u16);
void write32(u32, u32);
void write64(u32, u64);
}
#define addrspaceRegisterHandlerTemplate(read, write) \
    addrspace::registerHandler(read<u8>, read<u16>, read<u32>, write<u8>, write<u16>, write<u32>)

inline bool IsOnRam(u32 address) { return ((address >> 26) & 7u) == 3 && (address >> 29) != 7; }
void map_area7();
u8* GetMemPtr(u32 address, u32 size);
void WriteMemBlock_nommu_ptr(u32 address, const u32* words, u32 bytes);
void WriteMemBlock_nommu_dma(u32 to, u32 from, u32 bytes);
template<class T> T ReadMemArr(const u8* memory, u32 offset) {
    T value;
    std::memcpy(&value, memory + offset, sizeof(T));
    return value;
}
template<class T> void WriteMemArr(u8* memory, u32 offset, T value) {
    std::memcpy(memory + offset, &value, sizeof(T));
}
