#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/math/fixed_point.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace islwe::geometry {

inline constexpr std::int64_t kSdfBackgroundSolidMm = -16'384LL; // -16.384 m host rock (solid-negative, §7.1)

enum class PassageProfile : std::uint8_t {
    PhreaticTube = 0,
    Keyhole = 1,
    Canyon = 2,
    LavaTube = 3,
    AngularFracture = 4,
    AshlarVault = 5,
    MegaChamber = 6,
    PitchShaft = 7,
};

enum class SdfNodeKind : std::uint8_t {
    Plane = 0,
    Sphere = 1,
    Box = 2,
    Ellipsoid = 3,
    Capsule = 4,
    Torus = 5,
    HexPrism = 6,
    Sweep = 7,
    Union = 8,
    Intersect = 9,
    Subtract = 10,
    SmoothMin = 11,
    ChamferMin = 12,
    Warp = 13,
    SmoothMax = 14,
};

// Precomputed parallel-transport segment frame (§7.1) — zero heap alloc / recomputation in evaluate()
struct SweepSegFrame {
    Vec3Mm p0{};
    Vec3Mm p1{};
    // Unit tangent, normal, binormal in Q16.16 (65536 == 1.0)
    Vec3Mm tan_q16{};
    Vec3Mm nrm_q16{};
    Vec3Mm bin_q16{};
    std::int64_t seg_len_mm{};
    std::int32_t r0_mm{};
    std::int32_t r1_mm{};
    std::int64_t floor0_mm{};
    std::int64_t floor1_mm{};
    AabbMm seg_bounds{};
};

struct SdfNode {
    SdfNodeKind kind{SdfNodeKind::Sphere};
    AabbMm bounds{};
    bool has_bounds{true};

    // Primitive parameters
    Vec3Mm a{};           // center / p0 / normal_q16
    Vec3Mm b{};           // half_extents / radii / p1
    std::int64_t p0_mm{}; // radius / major_r / plane_offset / k_mm / amp_mm
    std::int64_t p1_mm{}; // r1 / minor_r / half_height / wavelength_mm
    std::int64_t floor_a_mm{};
    std::int64_t floor_b_mm{};
    bool has_local_floor{false};
    PassageProfile profile{PassageProfile::PhreaticTube};
    std::uint32_t salt{};

    // Children / sweep slice
    std::uint32_t child_a{0xFFFFFFFFu};
    std::uint32_t child_b{0xFFFFFFFFu};
    std::uint32_t sweep_offset{0};
    std::uint32_t sweep_count{0};

    // Precomputed O(1) conservative lower-bound parameters for AABB pruning
    std::int32_t lb_scale_q16{65536};
    std::int64_t lb_bias_mm{0};
    std::int32_t warp_step_q16{65536};
};

// Authoritative SdfGraph DAG with conservative AABB lower-bound pruning (§7.1)
class SdfGraph {
public:
    using NodeId = std::uint32_t;
    static constexpr NodeId kInvalidNode = 0xFFFFFFFFu;

    // Plane signed distance: dot(normal_q16, p)/65536 - offset_mm
    // For local floor cut (p_y - y_local_floor): normal_q16 = (0, +65536, 0), offset_mm = y_local_floor
    NodeId add_plane(Vec3Mm normal_q16, std::int64_t offset_mm);
    NodeId add_sphere(Vec3Mm center_mm, std::int64_t radius_mm);
    NodeId add_box(Vec3Mm center_mm, Vec3Mm half_extents_mm);
    NodeId add_ellipsoid(Vec3Mm center_mm, Vec3Mm radii_mm);
    NodeId add_capsule(Vec3Mm a_mm, Vec3Mm b_mm, std::int64_t ra_mm, std::int64_t rb_mm, bool has_local_floor = false,
                       std::int64_t floor_a_mm = 0, std::int64_t floor_b_mm = 0);
    NodeId add_torus(Vec3Mm center_mm, std::int64_t major_r_mm, std::int64_t minor_r_mm);
    NodeId add_hex_prism(Vec3Mm center_mm, std::int64_t apothem_mm, std::int64_t half_height_mm);

    // Precomputes parallel-transport SweepSegFrames at construction time (§7.1)
    NodeId add_sweep(std::span<const Vec3Mm> control_points, std::span<const std::int32_t> radii_mm,
                     PassageProfile profile, bool has_local_floor = false, std::int64_t floor_offset_mm = 0);

    // Combinators
    NodeId add_union(NodeId a, NodeId b);
    NodeId add_intersect(NodeId a, NodeId b);
    NodeId add_subtract(NodeId a, NodeId b);
    NodeId add_smooth_min(NodeId a, NodeId b, std::int64_t k_mm);
    NodeId add_smooth_max(NodeId a, NodeId b, std::int64_t k_mm);
    NodeId add_chamfer_min(NodeId a, NodeId b, std::int64_t k_mm);
    NodeId add_warp(NodeId child, std::int64_t amp_mm, std::int64_t wavelength_mm, std::uint32_t salt);

    // Lipschitz step factor <= 1 / (1 + ||grad w||_inf) in Q16.16 for bounded WarpOp (§7.1)
    [[nodiscard]] static std::int64_t warp_lipschitz_step_factor_q16(std::int64_t amp_mm,
                                                                     std::int64_t wavelength_mm) noexcept;
    [[nodiscard]] std::int64_t lipschitz_bound_q16(NodeId root) const noexcept;

    // Scoped Local Floor helper (§7.3): min(d_shell(p), p.y - floor_y_mm)
    NodeId add_scoped_floor(NodeId shell, std::int64_t floor_y_mm);

    // Zero-allocation authoritative evaluation in millimetres (<0 solid rock, 0 surface, >0 open void)
    [[nodiscard]] std::int64_t evaluate_mm(NodeId root, Vec3Mm p, const WorldKey* warp_key = nullptr,
                                           std::uint64_t* pruned_count = nullptr,
                                           std::int64_t initial_lower_bound_mm = kSdfBackgroundSolidMm) const noexcept;
    [[nodiscard]] std::int64_t lower_bound_mm(NodeId id, Vec3Mm p) const noexcept;

    [[nodiscard]] std::size_t node_count() const noexcept { return nodes_.size(); }
    [[nodiscard]] std::size_t sweep_frame_count() const noexcept { return sweep_frames_.size(); }
    [[nodiscard]] const SdfNode& node(NodeId id) const noexcept { return nodes_[id]; }

private:
    [[nodiscard]] std::int64_t node_lower_bound_mm(NodeId id, Vec3Mm p) const noexcept;
    [[nodiscard]] std::int64_t eval_node(NodeId id, Vec3Mm p, std::int64_t upper_bound_mm, const WorldKey* warp_key,
                                         std::uint64_t* pruned_count) const noexcept;
    [[nodiscard]] std::int64_t eval_sweep(const SdfNode& n, Vec3Mm p, std::int64_t upper_bound_mm,
                                          std::uint64_t* pruned_count) const noexcept;

    std::vector<SdfNode> nodes_;
    std::vector<SweepSegFrame> sweep_frames_;
};

// Pure deterministic smooth minimum in millimetres
[[nodiscard]] constexpr std::int64_t smooth_min_mm(std::int64_t a, std::int64_t b, std::int64_t k_mm) noexcept {
    if (k_mm <= 0) return std::min(a, b);
    const std::int64_t diff = (a > b) ? (a - b) : (b - a);
    if (diff >= k_mm) return std::min(a, b);
    const std::int64_t h = k_mm - diff;
    const WideInt128 h2 = wide_mul_u64(static_cast<std::uint64_t>(h), static_cast<std::uint64_t>(h));
    const std::int64_t blend =
        static_cast<std::int64_t>(wide_div_u(h2, wide_from_u64(static_cast<std::uint64_t>(4 * k_mm))).lo);
    return std::min(a, b) - blend;
}

// Pure deterministic smooth maximum in millimetres (void union in solid-negative SDF, §7.3)
[[nodiscard]] constexpr std::int64_t smooth_max_mm(std::int64_t a, std::int64_t b, std::int64_t k_mm) noexcept {
    return -smooth_min_mm(-a, -b, k_mm);
}

} // namespace islwe::geometry
