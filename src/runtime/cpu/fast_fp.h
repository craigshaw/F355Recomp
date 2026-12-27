// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <emmintrin.h>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace f355::cpu::fast {
// Match the pinned MSVC/x64 interpreter's scalar SSE operand order, including
// NaN payload/sign propagation. Commutative C++ expressions may be reversed
// after inlining, even though ordinary numeric results are identical.
inline float fpAdd(float n,float m) { return _mm_cvtss_f32(_mm_add_ss(_mm_set_ss(m),_mm_set_ss(n))); }
inline float fpSub(float n,float m) { return _mm_cvtss_f32(_mm_sub_ss(_mm_set_ss(n),_mm_set_ss(m))); }
inline float fpMul(float n,float m) { return _mm_cvtss_f32(_mm_mul_ss(_mm_set_ss(m),_mm_set_ss(n))); }
inline float fpDiv(float n,float m) { return _mm_cvtss_f32(_mm_div_ss(_mm_set_ss(n),_mm_set_ss(m))); }

inline __m128d fpPair(const float* p) {
    return _mm_cvtps_pd(_mm_castsi128_ps(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(p))));
}
inline float fpInner(const float* n,const float* m) {
    const auto lo=_mm_mul_pd(fpPair(m),fpPair(n));
    const auto hi=_mm_mul_pd(fpPair(m+2),fpPair(n+2));
    // The interpreter forms p1+p0, then adds p2 and p3, in double precision.
    auto sum=_mm_add_sd(_mm_unpackhi_pd(lo,lo),lo);
    sum=_mm_add_sd(sum,hi);
    sum=_mm_add_sd(sum,_mm_unpackhi_pd(hi,hi));
    return _mm_cvtss_f32(_mm_cvtsd_ss(_mm_setzero_ps(),sum));
}
inline __m128d fpAddPair(__m128d a,__m128d b) {
    // Packed ADDPD may be commuted by MSVC even under /fp:strict. Scalar ADDSD
    // retains operand order; combine the two independently ordered results.
    const auto low=_mm_add_sd(a,b);
    const auto high=_mm_add_sd(_mm_unpackhi_pd(a,a),_mm_unpackhi_pd(b,b));
    return _mm_unpacklo_pd(low,high);
}
inline void fpTransform(float* n,const float* matrix) {
    // Two independent rows per SIMD operation; preserve each row's exact
    // scalar arithmetic order. Cache the four inputs before publishing outputs.
    const auto lo=fpPair(n),hi=fpPair(n+2);
    const auto x=_mm_unpacklo_pd(lo,lo),y=_mm_unpackhi_pd(lo,lo);
    const auto z=_mm_unpacklo_pd(hi,hi),w=_mm_unpackhi_pd(hi,hi);
    for(unsigned j=0;j<4;j+=2) {
        auto sum=fpAddPair(_mm_mul_pd(fpPair(matrix+j+4),y),_mm_mul_pd(fpPair(matrix+j),x));
        sum=fpAddPair(sum,_mm_mul_pd(fpPair(matrix+j+8),z));
        sum=fpAddPair(sum,_mm_mul_pd(fpPair(matrix+j+12),w));
        _mm_storel_epi64(reinterpret_cast<__m128i*>(n+j),_mm_castps_si128(_mm_cvtpd_ps(sum)));
    }
}
// Same conversion boundaries as the pinned SH-4 kernels. Clamp before
// converting so NaN and out-of-range inputs never reach a C++ integer cast.
inline std::uint32_t truncateFloat(float value) {
    if (std::isnan(value) || value <= -2147483648.0f) return 0x80000000u;
    if (value >= 2147483648.0f) return 0x7fffffffu;
    return std::uint32_t(std::int32_t(value));
}

// Supplied by the pinned hardware coefficient table, outside generated units.
void sinCos(std::uint32_t angle, float* pair);

// Bit-preserving register access, including unaligned pairs and NaN payloads.
template<class T>
struct FloatBits {
    float* reg;
    operator T() const {
        T value;
        std::memcpy(&value, reg, sizeof(T));
        return value;
    }
    void operator=(T value) { std::memcpy(reg, &value, sizeof(T)); }
    void operator=(const FloatBits& other) { *this = T(other); }
    void operator^=(T value) { *this = T(*this) ^ value; }
    void operator&=(T value) { *this = T(*this) & value; }
};
} // namespace f355::cpu::fast
