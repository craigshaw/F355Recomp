// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <emmintrin.h>

namespace f355fast {
// Compare the complete admitted region without a general-purpose library call.
// The overlapping final load stays inside the code span, even at the RAM end.
template<std::size_t N> inline bool codeMatches(const void* ram,const std::uint16_t (&code)[N]) {
    if constexpr (sizeof(code)<16) return std::memcmp(ram,code,sizeof(code))==0;
    else {
        const auto* actual=static_cast<const unsigned char*>(ram);
        const auto* expected=reinterpret_cast<const unsigned char*>(code);
        auto difference=_mm_setzero_si128();
        for(std::size_t offset=0;offset+16<=sizeof(code);offset+=16)
            difference=_mm_or_si128(difference,_mm_xor_si128(
                _mm_loadu_si128(reinterpret_cast<const __m128i*>(actual+offset)),
                _mm_loadu_si128(reinterpret_cast<const __m128i*>(expected+offset))));
        if constexpr (sizeof(code)%16)
            difference=_mm_or_si128(difference,_mm_xor_si128(
                _mm_loadu_si128(reinterpret_cast<const __m128i*>(actual+sizeof(code)-16)),
                _mm_loadu_si128(reinterpret_cast<const __m128i*>(expected+sizeof(code)-16))));
        return _mm_movemask_epi8(_mm_cmpeq_epi8(difference,_mm_setzero_si128()))==0xffff;
    }
}
}
