#pragma once

#include "islwe/core/checked_math.hpp"
#include "islwe/core/spatial.hpp"

#include <array>
#include <cstdint>

namespace islwe::math {

// Exact 4-limb signed two's-complement 256-bit integer (negative iff (limb[3] >> 63) != 0) (§3.7)
struct Int256 {
    std::array<std::uint64_t, 4> limb{};
    friend constexpr bool operator==(const Int256&, const Int256&) noexcept = default;
};

[[nodiscard]] Int256 int256_from_i64(std::int64_t v) noexcept;
[[nodiscard]] Int256 int256_from_wide(WideInt128 v) noexcept;
[[nodiscard]] Int256 int256_add(const Int256& a, const Int256& b) noexcept;
[[nodiscard]] Int256 int256_sub(const Int256& a, const Int256& b) noexcept;
[[nodiscard]] Int256 int256_neg(const Int256& a) noexcept;
[[nodiscard]] Int256 int256_mul(const Int256& a, const Int256& b) noexcept;
[[nodiscard]] int int256_sign(const Int256& a) noexcept; // -1, 0, +1

// Exact integer orientation predicates (§3.7) - zero floating-point roundoff
// Returns sign of det([[bx-ax, by-ay], [cx-ax, cy-ay]]) in {-1, 0, +1}.
[[nodiscard]] int orient2d_mm(std::int64_t ax, std::int64_t ay,
                              std::int64_t bx, std::int64_t by,
                              std::int64_t cx, std::int64_t cy) noexcept;

// Returns sign of det([b-a; c-a; d-a]) in {-1, 0, +1} via exact 256-bit arithmetic.
[[nodiscard]] int orient3d_mm(Vec3Mm a, Vec3Mm b, Vec3Mm c, Vec3Mm d) noexcept;

} // namespace islwe::math
