// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../app/snapshot_stream.h"
#include <stdexcept>

// The pinned device headers forward-declare these two classes. Only full
// V59 images reach the devices, including when importing an F355QS01 slot.
class Serializer final : public f355::snapshot::Writer {
public:
    using Writer::Writer;
    static constexpr bool rollback() { return false; }
};

class Deserializer final : public f355::snapshot::Reader {
public:
    // Device bounds checks report failures through the same path as Reader.
    using Exception = std::runtime_error;
    using Reader::Reader;
    using Reader::skip;
    static constexpr bool rollback() { return false; }
    static constexpr int version() { return 59; }
    enum { V18 = 18, V19 = 19, V20 = 20, V22 = 22, V24 = 24, V25 = 25, V26 = 26,
           V28 = 28, V29 = 29, V30 = 30, V31 = 31, V33 = 33, V49 = 49,
           V55 = 55, V56 = 56, V58 = 58 };

    template<class T>
    void skip() { Reader::skip(sizeof(T)); }
    void skip(std::size_t bytes, int since) {
        if (version() < since) Reader::skip(bytes);
    }
};
