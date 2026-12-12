#pragma once

#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>

#if defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || defined(_M_AMD64) || defined(_M_IX86))
#include <emmintrin.h>
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#define ISLWE_FORCEINLINE __forceinline
#elif defined(__GNUC__) || defined(__clang__)
#define ISLWE_FORCEINLINE __attribute__((always_inline)) inline
#else
#define ISLWE_FORCEINLINE inline
#endif

namespace islwe::math {

inline constexpr std::int64_t kOneQ16 = 65536LL;
inline constexpr std::int64_t kHalfQ16 = 32768LL;
inline constexpr std::int64_t kPiQ16 = 205887LL;
inline constexpr std::int64_t kTwoPiQ16 = 411775LL;
inline constexpr std::int64_t kHalfPiQ16 = 102944LL;

struct FixedRatioQ16_16 {
    std::int64_t raw{}; // 65536 == 1.0
    [[nodiscard]] static constexpr FixedRatioQ16_16 from_int(std::int64_t v) noexcept {
        return FixedRatioQ16_16{v * kOneQ16};
    }
    [[nodiscard]] constexpr double to_double() const noexcept { return static_cast<double>(raw) / 65536.0; }
    friend constexpr bool operator==(FixedRatioQ16_16, FixedRatioQ16_16) noexcept = default;
    friend constexpr auto operator<=>(FixedRatioQ16_16, FixedRatioQ16_16) noexcept = default;
};

using islwe::UnitRatioU16;

// Overflow-free rounded Q16.16 multiplication, bit-identical to floor_div(a * b + 32768LL, 65536LL)
[[nodiscard]] ISLWE_FORCEINLINE constexpr std::int64_t mul_q16_bounded(std::int64_t a, std::int64_t b) noexcept {
    return (a * b + 32768LL) >> 16;
}

[[nodiscard]] constexpr std::int64_t mul_q16(std::int64_t a, std::int64_t b) noexcept {
    constexpr std::uint64_t kFastBias = 1ull << 30;
    if ((((static_cast<std::uint64_t>(a) + kFastBias) | (static_cast<std::uint64_t>(b) + kFastBias)) >> 31) == 0ull) {
        return (a * b + 32768LL) >> 16;
    }
    const WideInt128 p = wide_add(wide_mul_i64(a, b), wide_from_i64(32768LL));
    const std::uint64_t shifted = (p.lo >> 16) | (p.hi << 48);
    return static_cast<std::int64_t>(shifted);
}

[[nodiscard]] constexpr std::int64_t div_q16(std::int64_t a, std::int64_t b) noexcept {
    if (b == 0) return (a >= 0) ? 0x7FFFFFFFLL : -0x7FFFFFFFLL;
    const bool neg = (a < 0) != (b < 0);
    const std::uint64_t ua = (a < 0) ? (0ull - static_cast<std::uint64_t>(a)) : static_cast<std::uint64_t>(a);
    const std::uint64_t ub = (b < 0) ? (0ull - static_cast<std::uint64_t>(b)) : static_cast<std::uint64_t>(b);
    const WideInt128 num = wide_shl(wide_from_u64(ua), 16u);
    const WideInt128 den = wide_from_u64(ub);
    const WideDivResult dm = wide_divmod_u(num, den);
    WideInt128 q = dm.quotient;
    const WideInt128 rem2 = wide_shl(dm.remainder, 1u);
    const int cmp = wide_cmp_u(rem2, den);
    if (cmp > 0 || (cmp == 0 && (q.lo & 1ull) != 0ull)) {
        q = wide_add(q, WideInt128{1ull, 0ull});
    }
    const WideInt128 signed_q = neg ? wide_neg(q) : q;
    return static_cast<std::int64_t>(signed_q.lo);
}

[[nodiscard]] constexpr std::int64_t sqrt_q16(std::int64_t x_q16) noexcept {
    if (x_q16 <= 0) return 0;
    const WideInt128 scaled = wide_shl(wide_from_u64(static_cast<std::uint64_t>(x_q16)), 16);
    return static_cast<std::int64_t>(isqrt128(scaled));
}

[[nodiscard]] constexpr std::int64_t lerp_q16(std::int64_t a, std::int64_t b, std::int64_t t_q16) noexcept {
    return a + mul_q16(b - a, t_q16);
}

// Overflow-free Minimax Horner sin_q16 & cos_q16 (§3.3)
[[nodiscard]] ISLWE_FORCEINLINE constexpr std::int64_t sin_q16(std::int64_t angle_q16) noexcept {
    std::int64_t a = angle_q16;
    if (a < -205887LL || a > 205887LL) {
        a = floor_mod(angle_q16 + 205887LL, 411775LL) - 205887LL;
    }
    if (a > 102944LL)
        a = 205887LL - a;
    else if (a < -102944LL)
        a = -205887LL - a;
    const std::int64_t x2 = mul_q16_bounded(a, a);
    std::int64_t p = 542LL - mul_q16_bounded(x2, 11LL);
    p = 10922LL - mul_q16_bounded(x2, p);
    p = 65536LL - mul_q16_bounded(x2, p);
    return std::clamp<std::int64_t>(mul_q16_bounded(a, p), -65536LL, 65536LL);
}

[[nodiscard]] ISLWE_FORCEINLINE constexpr std::int64_t cos_q16(std::int64_t angle_q16) noexcept {
    return sin_q16(angle_q16 + 102944LL);
}

// Single Canonical 16-Iteration Integer CORDIC atan2_q16 (INT64_MIN-safe) (§3.3)
inline constexpr std::int64_t kCordicAtanQ16[16] = {51472, 30386, 16055, 8150, 4091, 2047, 1024, 512,
                                                    256,   128,   64,    32,   16,   8,    4,    2};

[[nodiscard]] constexpr std::int64_t atan2_q16(std::int64_t y, std::int64_t x) noexcept {
    if (x == 0 && y == 0) return 0;
    const std::uint64_t ax = (x < 0) ? (0ull - static_cast<std::uint64_t>(x)) : static_cast<std::uint64_t>(x);
    const std::uint64_t ay = (y < 0) ? (0ull - static_cast<std::uint64_t>(y)) : static_cast<std::uint64_t>(y);
    const int bw = std::bit_width(std::max(ax, ay));
    const int shift = (bw > 30) ? (bw - 30) : 0;
    std::int64_t u = static_cast<std::int64_t>(ax >> shift) << 16;
    std::int64_t v = static_cast<std::int64_t>(ay >> shift) << 16;
    std::int64_t z = 0;
    for (int i = 0; i < 16 && v != 0; ++i) {
        const std::int64_t du = (v < 0) ? -((-v) >> i) : (v >> i);
        const std::int64_t dv = u >> i;
        if (v > 0) {
            u += du;
            v -= dv;
            z += kCordicAtanQ16[i];
        } else {
            u -= du;
            v += dv;
            z -= kCordicAtanQ16[i];
        }
    }
    if (x < 0) z = 205887LL - z;
    return (y < 0) ? -z : z;
}

// Octave-Continuous exp2_q16 & exp_q16 (§3.3)
[[nodiscard]] constexpr std::int64_t exp2_q16(std::int64_t x_q16) noexcept {
    if (x_q16 <= -1048576LL) return 0;
    if (x_q16 >= 983040LL) return 0x7FFFFFFFLL;
    const std::int64_t n = floor_div(x_q16, 65536LL);
    const std::int64_t f = floor_mod(x_q16, 65536LL);
    std::int64_t p = 11LL;
    p = 87LL + mul_q16(f, p);
    p = 630LL + mul_q16(f, p);
    p = 3638LL + mul_q16(f, p);
    p = 15744LL + mul_q16(f, p);
    p = 45426LL + mul_q16(f, p);
    const std::int64_t val = 65536LL + mul_q16(f, p);
    return (n >= 0) ? (val << n) : (val >> (-n));
}

[[nodiscard]] constexpr std::int64_t exp_q16(std::int64_t x_q16) noexcept {
    return exp2_q16(mul_q16(x_q16, 94548LL)); // log2(e) * 65536 = 94548
}

// Octave-continuous sigmoid in [0, 65535] (§3.3)
[[nodiscard]] constexpr std::uint16_t sigmoid_u16(std::int64_t z_q16) noexcept {
    const std::int64_t e_neg = exp_q16(-std::clamp<std::int64_t>(z_q16, -524288LL, 524288LL));
    return static_cast<std::uint16_t>(std::clamp<std::int64_t>((65535LL * 65536LL) / (65536LL + e_neg), 0LL, 65535LL));
}

// Single-formula canonical Bernoulli (§3.4.3)
using islwe::bernoulli;

// Exact 0-ULP IEEE-754 hardware inline math helpers avoiding MSVC /fp:strict CRT calls
[[nodiscard]] ISLWE_FORCEINLINE double fast_sqrt_d(double x) noexcept {
#if defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || defined(_M_AMD64) || defined(_M_IX86))
    return _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(x)));
#else
    return std::sqrt(x);
#endif
}

[[nodiscard]] ISLWE_FORCEINLINE float fast_sqrt_f(float x) noexcept {
#if defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || defined(_M_AMD64) || defined(_M_IX86))
    return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x)));
#else
    return std::sqrt(x);
#endif
}

[[nodiscard]] ISLWE_FORCEINLINE double fast_fabs_d(double x) noexcept {
#if defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || defined(_M_AMD64) || defined(_M_IX86))
    return _mm_cvtsd_f64(_mm_andnot_pd(_mm_set_sd(-0.0), _mm_set_sd(x)));
#else
    return std::fabs(x);
#endif
}

[[nodiscard]] ISLWE_FORCEINLINE float fast_fabs_f(float x) noexcept {
#if defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || defined(_M_AMD64) || defined(_M_IX86))
    return _mm_cvtss_f32(_mm_andnot_ps(_mm_set_ss(-0.0f), _mm_set_ss(x)));
#else
    return std::fabs(x);
#endif
}

[[nodiscard]] ISLWE_FORCEINLINE std::int64_t fast_floor_i64(double x) noexcept {
    const auto t = static_cast<std::int64_t>(x);
    return (static_cast<double>(t) > x) ? (t - 1LL) : t;
}

[[nodiscard]] ISLWE_FORCEINLINE std::int64_t fast_ceil_i64(double x) noexcept {
    const auto t = static_cast<std::int64_t>(x);
    return (static_cast<double>(t) < x) ? (t + 1LL) : t;
}

[[nodiscard]] ISLWE_FORCEINLINE std::int64_t fast_llround_i64(double x) noexcept {
    const auto t = static_cast<std::int64_t>(x);
    const double frac = x - static_cast<double>(t);
    return (frac >= 0.5) ? (t + 1LL) : ((frac <= -0.5) ? (t - 1LL) : t);
}

} // namespace islwe::math
