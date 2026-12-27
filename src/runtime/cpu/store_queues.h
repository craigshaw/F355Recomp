// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace f355::cpu::storeQueue {
constexpr unsigned lineBytes = 32;
constexpr unsigned index(std::uint32_t dest) { return (dest >> 5) & 1; }

constexpr bool contains(std::uint32_t address) {
    return (address & 0xfc000000u) == 0xe0000000u;
}

// The pinned mapping masks only the starting address. An aligned pair
// at 28 crosses into queue one, and a pair at 60 reaches xf[0]. Address
// the enclosing CPU context so both copies stay within the same object.
template<class Context>
constexpr std::size_t dataOffset(std::uint32_t address) {
    static_assert(sizeof(Context::sq_buffer) == 2 * lineBytes);
    static_assert(offsetof(Context, xf) == offsetof(Context, sq_buffer) + 2 * lineBytes);
    static_assert(sizeof(Context::xf[0]) == 4);
    return offsetof(Context, sq_buffer) + (address & (2 * lineBytes - 1));
}

// Callers admit only word-aligned 32- and 64-bit accesses. PREF is a
// separate operation and need not have a word-aligned address.
template<class T, class Context>
inline T load(const Context& ctx, std::uint32_t address) {
    static_assert(sizeof(T) == 4 || sizeof(T) == 8);
    T value;
    std::memcpy(&value, reinterpret_cast<const std::uint8_t*>(&ctx) + dataOffset<Context>(address), sizeof(T));
    return value;
}

template<class Context, class T>
inline void store(Context& ctx, std::uint32_t address, T value) {
    static_assert(sizeof(T) == 4 || sizeof(T) == 8);
    std::memcpy(reinterpret_cast<std::uint8_t*>(&ctx) + dataOffset<Context>(address), &value, sizeof(T));
}

enum class Route { ram, graphics, bus, translated };

// The pinned machine uses QACR0 for both queues. Bit 5 selects only the data.
constexpr Route route(bool translated, unsigned area) {
    if (translated) return Route::translated;
    if (area == 3) return Route::ram;
    if (area == 4) return Route::graphics;
    return Route::bus;
}

constexpr std::uint32_t busAddress(std::uint32_t dest, unsigned area) {
    return (area << 26) | (dest & 0x03ffffe0u);
}

// PREF can name any byte within a line. Mirror the aligned line through
// the live RAM mask, independently of the host's virtual memory layout.
template<class Line>
inline void writeRam(std::uint32_t dest, const Line (&queues)[2],
                     std::uint8_t* ram, std::uint32_t mask) {
    static_assert(sizeof(Line) == lineBytes);
    const auto offset = dest & mask & ~(lineBytes - 1u);
    std::memcpy(ram + offset, &queues[index(dest)], lineBytes);
}
} // namespace f355::cpu::storeQueue
