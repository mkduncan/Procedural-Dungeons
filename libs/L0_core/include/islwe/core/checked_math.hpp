#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <type_traits>

namespace islwe {

// Two's-complement 128-bit integer (negative iff (hi >> 63) != 0)
struct WideInt128 {
    std::uint64_t lo{};
    std::uint64_t hi{};

    friend constexpr bool operator==(WideInt128, WideInt128) noexcept = default;
};

[[nodiscard]] constexpr WideInt128 wide_from_u64(std::uint64_t v) noexcept {
    return WideInt128{v, 0ull};
}

[[nodiscard]] constexpr WideInt128 wide_from_i64(std::int64_t v) noexcept {
    const std::uint64_t lo = static_cast<std::uint64_t>(v);
    const std::uint64_t hi = (v < 0) ? ~0ull : 0ull;
    return WideInt128{lo, hi};
}

[[nodiscard]] constexpr bool wide_is_neg(WideInt128 x) noexcept {
    return (x.hi >> 63) != 0;
}

[[nodiscard]] constexpr bool wide_is_zero(WideInt128 x) noexcept {
    return x.lo == 0 && x.hi == 0;
}

[[nodiscard]] constexpr WideInt128 wide_add(WideInt128 a, WideInt128 b) noexcept {
    const std::uint64_t lo = a.lo + b.lo;
    const std::uint64_t carry = (lo < a.lo) ? 1ull : 0ull;
    return WideInt128{lo, a.hi + b.hi + carry};
}

[[nodiscard]] constexpr WideInt128 wide_neg(WideInt128 a) noexcept {
    return wide_add(WideInt128{~a.lo, ~a.hi}, WideInt128{1ull, 0ull});
}

[[nodiscard]] constexpr WideInt128 wide_sub(WideInt128 a, WideInt128 b) noexcept {
    const std::uint64_t lo = a.lo - b.lo;
    const std::uint64_t borrow = (a.lo < b.lo) ? 1ull : 0ull;
    return WideInt128{lo, a.hi - b.hi - borrow};
}

[[nodiscard]] constexpr int wide_cmp_u(WideInt128 a, WideInt128 b) noexcept {
    if (a.hi != b.hi) return (a.hi < b.hi) ? -1 : 1;
    if (a.lo != b.lo) return (a.lo < b.lo) ? -1 : 1;
    return 0;
}

[[nodiscard]] constexpr int wide_cmp_s(WideInt128 a, WideInt128 b) noexcept {
    const bool na = wide_is_neg(a);
    const bool nb = wide_is_neg(b);
    if (na != nb) return na ? -1 : 1;
    return wide_cmp_u(a, b);
}

[[nodiscard]] constexpr WideInt128 wide_shl(WideInt128 a, unsigned shift) noexcept {
    if (shift == 0) return a;
    if (shift >= 128) return WideInt128{0, 0};
    if (shift >= 64) return WideInt128{0, a.lo << (shift - 64)};
    return WideInt128{a.lo << shift, (a.hi << shift) | (a.lo >> (64 - shift))};
}

[[nodiscard]] constexpr WideInt128 wide_shr_u(WideInt128 a, unsigned shift) noexcept {
    if (shift == 0) return a;
    if (shift >= 128) return WideInt128{0, 0};
    if (shift >= 64) return WideInt128{a.hi >> (shift - 64), 0};
    return WideInt128{(a.lo >> shift) | (a.hi << (64 - shift)), a.hi >> shift};
}

// Exact unsigned 64x64 -> 128 multiplication via four 32x32 partial products (portable constexpr)
[[nodiscard]] constexpr WideInt128 wide_mul_u64(std::uint64_t a, std::uint64_t b) noexcept {
    const std::uint64_t a0 = a & 0xFFFFFFFFull;
    const std::uint64_t a1 = a >> 32;
    const std::uint64_t b0 = b & 0xFFFFFFFFull;
    const std::uint64_t b1 = b >> 32;

    const std::uint64_t p00 = a0 * b0;
    const std::uint64_t p01 = a0 * b1;
    const std::uint64_t p10 = a1 * b0;
    const std::uint64_t p11 = a1 * b1;

    const std::uint64_t mid = (p00 >> 32) + (p01 & 0xFFFFFFFFull) + (p10 & 0xFFFFFFFFull);
    const std::uint64_t lo = (p00 & 0xFFFFFFFFull) | (mid << 32);
    const std::uint64_t hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
    return WideInt128{lo, hi};
}

// Exact signed 64x64 -> 128 multiplication
[[nodiscard]] constexpr WideInt128 wide_mul_i64(std::int64_t a, std::int64_t b) noexcept {
    const bool neg = (a < 0) != (b < 0);
    const std::uint64_t ua = (a < 0) ? (0ull - static_cast<std::uint64_t>(a)) : static_cast<std::uint64_t>(a);
    const std::uint64_t ub = (b < 0) ? (0ull - static_cast<std::uint64_t>(b)) : static_cast<std::uint64_t>(b);
    const WideInt128 prod = wide_mul_u64(ua, ub);
    return neg ? wide_neg(prod) : prod;
}

struct WideInt256 {
    std::array<std::uint64_t, 4> limb{};

    friend constexpr bool operator==(const WideInt256&, const WideInt256&) noexcept = default;
};

[[nodiscard]] constexpr bool wide256_is_neg(const WideInt256& a) noexcept {
    return (a.limb[3] >> 63) != 0;
}

[[nodiscard]] constexpr WideInt256 wide256_from_i64(std::int64_t v) noexcept {
    const std::uint64_t fill = (v < 0) ? ~0ull : 0ull;
    return WideInt256{{static_cast<std::uint64_t>(v), fill, fill, fill}};
}

[[nodiscard]] constexpr WideInt256 wide256_from_wide128(WideInt128 v) noexcept {
    const std::uint64_t fill = wide_is_neg(v) ? ~0ull : 0ull;
    return WideInt256{{v.lo, v.hi, fill, fill}};
}

[[nodiscard]] constexpr WideInt256 wide256_add(const WideInt256& a, const WideInt256& b) noexcept {
    WideInt256 r{};
    std::uint64_t carry = 0;
    for (std::size_t i = 0; i < 4u; ++i) {
        const std::uint64_t s1 = a.limb[i] + b.limb[i];
        const std::uint64_t c1 = (s1 < a.limb[i]) ? 1ull : 0ull;
        const std::uint64_t s2 = s1 + carry;
        const std::uint64_t c2 = (s2 < s1) ? 1ull : 0ull;
        r.limb[i] = s2;
        carry = c1 + c2;
    }
    return r;
}

[[nodiscard]] constexpr WideInt256 wide256_neg(const WideInt256& a) noexcept {
    const WideInt256 inv{{~a.limb[0], ~a.limb[1], ~a.limb[2], ~a.limb[3]}};
    return wide256_add(inv, WideInt256{{1ull, 0ull, 0ull, 0ull}});
}

[[nodiscard]] constexpr WideInt256 wide256_sub(const WideInt256& a, const WideInt256& b) noexcept {
    WideInt256 r{};
    std::uint64_t borrow = 0;
    for (std::size_t i = 0; i < 4u; ++i) {
        const std::uint64_t d1 = a.limb[i] - b.limb[i];
        const std::uint64_t br1 = (a.limb[i] < b.limb[i]) ? 1ull : 0ull;
        const std::uint64_t d2 = d1 - borrow;
        const std::uint64_t br2 = (d1 < borrow) ? 1ull : 0ull;
        r.limb[i] = d2;
        borrow = br1 + br2;
    }
    return r;
}

[[nodiscard]] constexpr WideInt256 wide256_mul_u(const WideInt256& a, const WideInt256& b) noexcept {
    WideInt256 r{};
    for (std::size_t i = 0; i < 4u; ++i) {
        std::uint64_t carry = 0;
        for (std::size_t j = 0; i + j < 4u; ++j) {
            const WideInt128 p = wide_mul_u64(a.limb[i], b.limb[j]);
            const std::uint64_t s1 = r.limb[i + j] + p.lo;
            const std::uint64_t c1 = (s1 < r.limb[i + j]) ? 1ull : 0ull;
            const std::uint64_t s2 = s1 + carry;
            const std::uint64_t c2 = (s2 < s1) ? 1ull : 0ull;
            r.limb[i + j] = s2;
            carry = p.hi + c1 + c2;
        }
    }
    return r;
}

[[nodiscard]] constexpr WideInt256 wide256_mul(const WideInt256& a, const WideInt256& b) noexcept {
    const bool neg = wide256_is_neg(a) != wide256_is_neg(b);
    const WideInt256 ua = wide256_is_neg(a) ? wide256_neg(a) : a;
    const WideInt256 ub = wide256_is_neg(b) ? wide256_neg(b) : b;
    const WideInt256 prod = wide256_mul_u(ua, ub);
    return neg ? wide256_neg(prod) : prod;
}

[[nodiscard]] constexpr int wide256_sign(const WideInt256& a) noexcept {
    if ((a.limb[0] | a.limb[1] | a.limb[2] | a.limb[3]) == 0ull) return 0;
    return wide256_is_neg(a) ? -1 : 1;
}

// Wrapping 128x128 -> 128 multiplication
[[nodiscard]] constexpr WideInt128 wide_mul(WideInt128 a, WideInt128 b) noexcept {
    WideInt128 r = wide_mul_u64(a.lo, b.lo);
    r.hi += a.hi * b.lo + a.lo * b.hi;
    return r;
}

struct WideDivResult {
    WideInt128 quotient{};
    WideInt128 remainder{};
};

// The quotient and the remainder of a number of 128 bits by one of 64, for a high half below the divisor: two digits of
// 32 bits, as by hand (Knuth, algorithm D)
[[nodiscard]] constexpr WideDivResult wide_divmod_by_u64(WideInt128 num, std::uint64_t den) noexcept {
    constexpr std::uint64_t kDigit = 0xFFFFFFFFull;
    const int shift = std::countl_zero(den);
    den <<= shift;
    num = wide_shl(num, static_cast<unsigned>(shift));
    std::uint64_t q = 0, rest = num.hi;
    for (const std::uint64_t digit : {num.lo >> 32, num.lo & kDigit}) {
        std::uint64_t guess = rest / (den >> 32), left = rest % (den >> 32);
        while (guess > kDigit || guess * (den & kDigit) > ((left << 32) | digit)) {
            --guess;
            left += den >> 32;
            if (left > kDigit) break;
        }
        rest = ((rest << 32) | digit) - guess * den;
        q = (q << 32) | guess;
    }
    return WideDivResult{WideInt128{q, 0ull}, WideInt128{rest >> shift, 0ull}};
}

// Exact unsigned division: by digits when the divisor has 64 bits, else a binary shift-subtract restoring one
[[nodiscard]] constexpr WideDivResult wide_divmod_u(WideInt128 num, WideInt128 den) noexcept {
    if (wide_is_zero(den)) return {};
    if (wide_is_zero(num)) return {};
    if (num.hi == 0ull && den.hi == 0ull) {
        return WideDivResult{WideInt128{num.lo / den.lo, 0ull}, WideInt128{num.lo % den.lo, 0ull}};
    }
    if (den.hi == 0ull) {
        WideDivResult r = wide_divmod_by_u64(WideInt128{num.lo, num.hi % den.lo}, den.lo);
        r.quotient.hi = num.hi / den.lo;
        return r;
    }
    WideInt128 q{0, 0};
    WideInt128 r{0, 0};
    const int start_bit = (num.hi != 0ull) ? (63 + static_cast<int>(std::bit_width(num.hi)))
                                           : (static_cast<int>(std::bit_width(num.lo)) - 1);
    for (int i = start_bit; i >= 0; --i) {
        r = wide_shl(r, 1);
        const std::uint64_t bit = (i >= 64) ? ((num.hi >> (i - 64)) & 1ull) : ((num.lo >> i) & 1ull);
        r.lo |= bit;
        if (wide_cmp_u(r, den) >= 0) {
            r = wide_sub(r, den);
            if (i >= 64) {
                q.hi |= (1ull << (i - 64));
            } else {
                q.lo |= (1ull << i);
            }
        }
    }
    return WideDivResult{q, r};
}

[[nodiscard]] constexpr WideInt128 wide_div_u(WideInt128 num, WideInt128 den) noexcept {
    return wide_divmod_u(num, den).quotient;
}

// Restoring signed division & remainder (div0 -> {0,0}) (§3.2)
[[nodiscard]] constexpr WideDivResult wide_divmod_s(WideInt128 num, WideInt128 den) noexcept {
    if (wide_is_zero(den)) return WideDivResult{WideInt128{0, 0}, WideInt128{0, 0}};
    const bool neg_num = wide_is_neg(num);
    const bool neg_den = wide_is_neg(den);
    const WideInt128 un = neg_num ? wide_neg(num) : num;
    const WideInt128 ud = neg_den ? wide_neg(den) : den;
    const WideDivResult ures = wide_divmod_u(un, ud);
    const WideInt128 q = (neg_num != neg_den) ? wide_neg(ures.quotient) : ures.quotient;
    const WideInt128 r = neg_num ? wide_neg(ures.remainder) : ures.remainder;
    return WideDivResult{q, r};
}

[[nodiscard]] constexpr WideInt128 wide_div_s(WideInt128 num, WideInt128 den) noexcept {
    return wide_divmod_s(num, den).quotient;
}

// Little-endian 16-byte serialization for WideInt128 (§3.2)
constexpr void encode_wide128_le(std::uint8_t* dst, WideInt128 v) noexcept {
    for (int i = 0; i < 8; ++i) {
        dst[i] = static_cast<std::uint8_t>((v.lo >> (i * 8)) & 0xFFull);
        dst[8 + i] = static_cast<std::uint8_t>((v.hi >> (i * 8)) & 0xFFull);
    }
}

[[nodiscard]] constexpr WideInt128 decode_wide128_le(const std::uint8_t* src) noexcept {
    std::uint64_t lo = 0ull;
    std::uint64_t hi = 0ull;
    for (int i = 0; i < 8; ++i) {
        lo |= static_cast<std::uint64_t>(src[i]) << (i * 8);
        hi |= static_cast<std::uint64_t>(src[8 + i]) << (i * 8);
    }
    return WideInt128{lo, hi};
}

[[nodiscard]] constexpr std::array<std::uint8_t, 16> wide128_to_le_bytes(WideInt128 v) noexcept {
    std::array<std::uint8_t, 16> out{};
    encode_wide128_le(out.data(), v);
    return out;
}

[[nodiscard]] constexpr WideInt128 wide128_from_le_bytes(const std::array<std::uint8_t, 16>& bytes) noexcept {
    return decode_wide128_le(bytes.data());
}

// Checked 64-bit signed arithmetic (§3.2) - never triggers signed UB
[[nodiscard]] constexpr bool checked_add(std::int64_t a, std::int64_t b, std::int64_t* out) noexcept {
    const std::uint64_t ua = static_cast<std::uint64_t>(a);
    const std::uint64_t ub = static_cast<std::uint64_t>(b);
    const std::uint64_t ur = ua + ub;
    const std::int64_t r = static_cast<std::int64_t>(ur);
    if ((b > 0 && r < a) || (b < 0 && r > a)) return false;
    if (out) *out = r;
    return true;
}

[[nodiscard]] constexpr bool checked_sub(std::int64_t a, std::int64_t b, std::int64_t* out) noexcept {
    const std::uint64_t ua = static_cast<std::uint64_t>(a);
    const std::uint64_t ub = static_cast<std::uint64_t>(b);
    const std::uint64_t ur = ua - ub;
    const std::int64_t r = static_cast<std::int64_t>(ur);
    if ((b > 0 && r > a) || (b < 0 && r < a)) return false;
    if (out) *out = r;
    return true;
}

[[nodiscard]] constexpr bool checked_neg(std::int64_t a, std::int64_t* out) noexcept {
    if (a == std::numeric_limits<std::int64_t>::min()) return false;
    if (out) *out = -a;
    return true;
}

[[nodiscard]] constexpr bool checked_mul(std::int64_t a, std::int64_t b, std::int64_t* out) noexcept {
    const WideInt128 p = wide_mul_i64(a, b);
    const std::int64_t lo_s = static_cast<std::int64_t>(p.lo);
    const std::uint64_t expected_hi = (lo_s < 0) ? ~0ull : 0ull;
    if (p.hi != expected_hi) return false;
    if (out) *out = lo_s;
    return true;
}

[[nodiscard]] constexpr bool checked_add_i64(std::int64_t a, std::int64_t b, std::int64_t* out) noexcept {
    return checked_add(a, b, out);
}

[[nodiscard]] constexpr bool checked_sub_i64(std::int64_t a, std::int64_t b, std::int64_t* out) noexcept {
    return checked_sub(a, b, out);
}

[[nodiscard]] constexpr bool checked_neg_i64(std::int64_t a, std::int64_t* out) noexcept {
    return checked_neg(a, out);
}

[[nodiscard]] constexpr bool checked_mul_i64(std::int64_t a, std::int64_t b, std::int64_t* out) noexcept {
    return checked_mul(a, b, out);
}

// Exact integer square roots (§3.2)
[[nodiscard]] constexpr std::uint32_t isqrt64(std::uint64_t x) noexcept {
    if (!std::is_constant_evaluated()) {
        // The root of the processor is at most one off, also where a double rounds x. Whole numbers decide.
        constexpr std::uint64_t kMost = std::numeric_limits<std::uint32_t>::max();
        std::uint64_t r = std::min(static_cast<std::uint64_t>(std::sqrt(static_cast<double>(x))), kMost);
        if (r * r > x)
            --r;
        else if (r < kMost && (r + 1ull) * (r + 1ull) <= x)
            ++r;
        return static_cast<std::uint32_t>(r);
    }
    if (x == 0ull) return 0u;
    std::uint64_t rem = x;
    std::uint64_t res = 0;
    const unsigned shift = static_cast<unsigned>(std::bit_width(x) - 1) & ~1u;
    std::uint64_t bit = 1ull << shift;
    while (bit != 0) {
        if (rem >= res + bit) {
            rem -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return static_cast<std::uint32_t>(res);
}

[[nodiscard]] constexpr std::uint64_t isqrt128(WideInt128 x) noexcept {
    if (x.hi == 0ull) return isqrt64(x.lo);
    WideInt128 rem = x;
    WideInt128 res{0, 0};
    WideInt128 bit{0, 1ull << 62}; // 1 << 126
    while (wide_cmp_u(bit, rem) > 0) {
        bit = wide_shr_u(bit, 2);
    }
    while (!wide_is_zero(bit)) {
        const WideInt128 sum = wide_add(res, bit);
        if (wide_cmp_u(rem, sum) >= 0) {
            rem = wide_sub(rem, sum);
            res = wide_add(wide_shr_u(res, 1), bit);
        } else {
            res = wide_shr_u(res, 1);
        }
        bit = wide_shr_u(bit, 2);
    }
    return res.lo;
}

// Canonical floor division & modulus (m > 0) (§3.2)
// Uses unsigned magnitude arithmetic for negative dividends so there is zero signed-division
// UB (including INT64_MIN) and zero dependence on signed-remainder power-of-2 peephole folding
// (which MSVC 19.51 /O2 miscompiles on exact negative multiples of powers of two).
[[nodiscard]] constexpr std::int64_t floor_div(std::int64_t a, std::int64_t m) noexcept {
    const std::uint64_t um = static_cast<std::uint64_t>(m);
    if (a >= 0) {
        return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) / um);
    }
    const std::uint64_t ua = 0ull - static_cast<std::uint64_t>(a);
    const std::uint64_t q_mag = (ua - 1ull) / um + 1ull;
    return static_cast<std::int64_t>(0ull - q_mag);
}

[[nodiscard]] constexpr std::int64_t floor_mod(std::int64_t a, std::int64_t m) noexcept {
    const std::uint64_t um = static_cast<std::uint64_t>(m);
    if (a >= 0) {
        return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) % um);
    }
    const std::uint64_t rem = (0ull - static_cast<std::uint64_t>(a)) % um;
    return (rem == 0ull) ? 0LL : static_cast<std::int64_t>(um - rem);
}

} // namespace islwe
