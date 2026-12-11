#pragma once

#include "islwe/core/checked_math.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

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

// Exact integer insphere predicate (§3.6): returns +1 if e lies strictly inside the circumsphere
// of positively-oriented (a, b, c, d) [orient3d_mm(a,b,c,d) > 0], 0 if cospherical, -1 if outside.
[[nodiscard]] int insphere_mm(Vec3Mm a, Vec3Mm b, Vec3Mm c, Vec3Mm d, Vec3Mm e) noexcept;

// Simulation-of-Simplicity (SoS) symbolic perturbation predicates breaking exact 0 ties
// strictly by ascending StableId order (returns strictly -1 or +1 when StableIds are distinct) (§3.6).
[[nodiscard]] int orient3d_sos_mm(Vec3Mm a, StableId ida, Vec3Mm b, StableId idb, Vec3Mm c, StableId idc, Vec3Mm d,
                                  StableId idd) noexcept;

[[nodiscard]] int insphere_sos_mm(Vec3Mm a, StableId ida, Vec3Mm b, StableId idb, Vec3Mm c, StableId idc, Vec3Mm d,
                                  StableId idd, Vec3Mm e, StableId ide) noexcept;

struct DelaunayVertex3D {
    Vec3Mm pos{};
    StableId id{};
};

struct DelaunayTet3D {
    std::array<std::uint32_t, 4> v{}; // Indices into the input vertices span, orient3d_sos_mm > 0
    friend constexpr bool operator==(const DelaunayTet3D&, const DelaunayTet3D&) noexcept = default;
};

// Exact 3D Bowyer-Watson Delaunay tetrahedralization using orient3d_sos_mm & insphere_sos_mm (§3.6).
// Output tetrahedra are positively oriented and canonicalized so results are invariant to input vertex order.
[[nodiscard]] std::vector<DelaunayTet3D> delaunay_tetrahedralize_3d(std::span<const DelaunayVertex3D> vertices);

} // namespace islwe::math
