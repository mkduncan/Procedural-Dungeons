#pragma once

#include "islwe/core/checked_math.hpp"
#include "islwe/core/spatial.hpp"

#include <array>
#include <cstdint>

namespace islwe::math {

// Exact 4-limb signed two's-complement 256-bit integer backed by L0_core::WideInt256 (§3.2, §3.6)
using Int256 = WideInt256;

[[nodiscard]] constexpr Int256 int256_from_i64(std::int64_t v) noexcept {
    return wide256_from_i64(v);
}
[[nodiscard]] constexpr Int256 int256_from_wide(WideInt128 v) noexcept {
    return wide256_from_wide128(v);
}
[[nodiscard]] constexpr Int256 int256_add(const Int256& a, const Int256& b) noexcept {
    return wide256_add(a, b);
}
[[nodiscard]] constexpr Int256 int256_sub(const Int256& a, const Int256& b) noexcept {
    return wide256_sub(a, b);
}
[[nodiscard]] constexpr Int256 int256_neg(const Int256& a) noexcept {
    return wide256_neg(a);
}
[[nodiscard]] constexpr Int256 int256_mul(const Int256& a, const Int256& b) noexcept {
    return wide256_mul(a, b);
}
[[nodiscard]] constexpr int int256_sign(const Int256& a) noexcept {
    return wide256_sign(a);
}

// Exact integer orientation predicates (§3.6) - zero floating-point roundoff
// Returns sign of det([[bx-ax, by-ay], [cx-ax, cy-ay]]) in {-1, 0, +1}.
[[nodiscard]] int orient2d_mm(std::int64_t ax, std::int64_t ay, std::int64_t bx, std::int64_t by, std::int64_t cx,
                              std::int64_t cy) noexcept;

// Returns sign of det([b-a; c-a; d-a]) in {-1, 0, +1} via exact 256-bit arithmetic.
[[nodiscard]] int orient3d_mm(Vec3Mm a, Vec3Mm b, Vec3Mm c, Vec3Mm d) noexcept;

} // namespace islwe::math
