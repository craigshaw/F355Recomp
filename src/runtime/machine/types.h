// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using s8 = std::int8_t;
using s16 = std::int16_t;
using s32 = std::int32_t;
using s64 = std::int64_t;
using f32 = float;
using f64 = double;
class Serializer;
class Deserializer;
namespace f355 {
using Error = std::runtime_error;
struct Stop {};
}
inline constexpr u32 RAM_SIZE = 16u << 20, VRAM_SIZE = 8u << 20, ARAM_SIZE = 2u << 20;
inline constexpr u32 RAM_MASK = RAM_SIZE - 1, VRAM_MASK = VRAM_SIZE - 1, ARAM_MASK = ARAM_SIZE - 1;
inline constexpr int SH4_MAIN_CLOCK = 200'000'000, SH4_TIMESLICE = 448;
inline constexpr int G2_BUS_CLOCK = 25'000'000;
#define DYNACALL
