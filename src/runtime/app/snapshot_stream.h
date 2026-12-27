// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../cpu/ram.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace f355::snapshot {
// Both slot layouts contain a complete little-endian Windows device image.
// Keep the V59 record tag and RAM capacity independent of the outer slot ID.
inline constexpr std::int32_t recordVersion = 854;

class Cursor {
    std::size_t used = 0;
    const std::size_t limit;
protected:
    explicit Cursor(std::size_t bytes) : limit(bytes) {}
    std::size_t take(std::size_t count, std::size_t width = 1) {
        if (count > (limit - used) / width)
            throw std::runtime_error("F355 snapshot record exceeds buffer");
        const auto offset = used;
        used += count * width;
        return offset;
    }
public:
    std::size_t size() const { return used; }
    void skip(std::size_t bytes) { take(bytes); }
};

class Writer : public Cursor {
    std::uint8_t* data;
public:
    Writer() : Writer(nullptr, (std::numeric_limits<std::size_t>::max)()) {}
    Writer(void* buffer, std::size_t bytes)
        : Cursor(bytes), data(static_cast<std::uint8_t*>(buffer)) {
        serialize(recordVersion);
        serialize(cpu::mainRamSize);
    }
    bool dryrun() const { return !data; }

    template<class T>
    void serialize(const T* values, std::size_t count) {
        static_assert(std::is_trivially_copyable_v<T> && !std::is_pointer_v<T>);
        const auto offset = take(count, sizeof(T));
        if (data && count) std::memcpy(data + offset, values, sizeof(T) * count);
    }
    template<class T>
    void serialize(const T& value) { serialize(&value, 1); }
    template<class T>
    Writer& operator<<(const T& value) { serialize(value); return *this; }
};

class Reader : public Cursor {
    const std::uint8_t* data;
public:
    Reader(const void* buffer, std::size_t bytes)
        : Cursor(bytes), data(static_cast<const std::uint8_t*>(buffer)) {
        if (!data) throw std::runtime_error("Missing F355 machine image");
        std::int32_t version;
        std::uint32_t capacity;
        deserialize(version);
        deserialize(capacity);
        if (version != recordVersion || capacity != cpu::mainRamSize)
            throw std::runtime_error("Unsupported F355 device records");
    }

    template<class T>
    void deserialize(T* values, std::size_t count) {
        static_assert(std::is_trivially_copyable_v<T> && !std::is_pointer_v<T>);
        const auto offset = take(count, sizeof(T));
        if constexpr (std::is_same_v<T, bool>) {
            static_assert(sizeof(bool) == 1);
            for (std::size_t i = 0; i < count; ++i)
                if (data[offset + i] > 1) throw std::runtime_error("Invalid F355 snapshot flag");
        }
        if (count) std::memcpy(values, data + offset, sizeof(T) * count);
    }
    template<class T>
    void deserialize(T& value) { deserialize(&value, 1); }
    template<class T>
    Reader& operator>>(T& value) { deserialize(value); return *this; }
};
} // namespace f355::snapshot
