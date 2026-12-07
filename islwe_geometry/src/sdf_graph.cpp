#include "islwe/geometry/sdf_graph.hpp"
#include "islwe/math/noise.hpp"

#include <algorithm>
#include <cstdlib>

namespace islwe::geometry {

namespace {

inline std::int64_t iabs64(std::int64_t v) noexcept {
    return (v < 0) ? -v : v;
}

inline std::int64_t vec_len_mm(Vec3Mm v) noexcept {
    const WideInt128 sq = wide_add(wide_add(wide_mul_i64(v.x, v.x), wide_mul_i64(v.y, v.y)), wide_mul_i64(v.z, v.z));
    return static_cast<std::int64_t>(isqrt128(sq));
}

inline Vec3Mm normalize_q16(Vec3Mm v) noexcept {
    const std::int64_t len = vec_len_mm(v);
    if (len <= 0) return Vec3Mm{0, math::kOneQ16, 0};
    return Vec3Mm{static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(v.x), 16), wide_from_i64(len)).lo),
                  static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(v.y), 16), wide_from_i64(len)).lo),
                  static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(v.z), 16), wide_from_i64(len)).lo)};
}

inline Vec3Mm cross_q16(Vec3Mm a, Vec3Mm b) noexcept {
    return Vec3Mm{math::mul_q16(a.y, b.z) - math::mul_q16(a.z, b.y), math::mul_q16(a.z, b.x) - math::mul_q16(a.x, b.z),
                  math::mul_q16(a.x, b.y) - math::mul_q16(a.y, b.x)};
}

inline std::int64_t dot_mm_q16(Vec3Mm mm, Vec3Mm q16) noexcept {
    const WideInt128 s =
        wide_add(wide_add(wide_mul_i64(mm.x, q16.x), wide_mul_i64(mm.y, q16.y)), wide_mul_i64(mm.z, q16.z));
    return static_cast<std::int64_t>((s.lo >> 16) | (s.hi << 48));
}

// Clamped uniform cubic B-spline evaluation in exact integer arithmetic
inline Vec3Mm eval_bspline_pt(std::span<const Vec3Mm> pts, std::size_t seg, std::int64_t t_q16) noexcept {
    const std::size_t n = pts.size();
    auto get = [&](std::int64_t idx) -> Vec3Mm {
        if (idx < 0) return pts.front();
        if (static_cast<std::size_t>(idx) >= n) return pts.back();
        return pts[static_cast<std::size_t>(idx)];
    };
    const Vec3Mm p0 = get(static_cast<std::int64_t>(seg) - 1);
    const Vec3Mm p1 = get(static_cast<std::int64_t>(seg));
    const Vec3Mm p2 = get(static_cast<std::int64_t>(seg) + 1);
    const Vec3Mm p3 = get(static_cast<std::int64_t>(seg) + 2);

    const std::int64_t t = t_q16;
    const std::int64_t t2 = math::mul_q16(t, t);
    const std::int64_t t3 = math::mul_q16(t2, t);
    const std::int64_t omt = math::kOneQ16 - t;
    const std::int64_t omt3 = math::mul_q16(math::mul_q16(omt, omt), omt);

    const std::int64_t b0 = floor_div(omt3, 6LL);
    const std::int64_t b1 = floor_div(3LL * t3 - 6LL * t2 + 4LL * math::kOneQ16, 6LL);
    const std::int64_t b2 = floor_div(-3LL * t3 + 3LL * t2 + 3LL * t + math::kOneQ16, 6LL);
    const std::int64_t b3 = floor_div(t3, 6LL);

    auto blend = [&](std::int64_t v0, std::int64_t v1, std::int64_t v2, std::int64_t v3) -> std::int64_t {
        return math::mul_q16(v0, b0) + math::mul_q16(v1, b1) + math::mul_q16(v2, b2) + math::mul_q16(v3, b3);
    };
    return Vec3Mm{blend(p0.x, p1.x, p2.x, p3.x), blend(p0.y, p1.y, p2.y, p3.y), blend(p0.z, p1.z, p2.z, p3.z)};
}

} // namespace

SdfGraph::NodeId SdfGraph::add_plane(Vec3Mm normal_q16, std::int64_t offset_mm) {
    SdfNode n{};
    n.kind = SdfNodeKind::Plane;
    n.has_bounds = false;
    n.a = normalize_q16(normal_q16);
    n.p0_mm = offset_mm;
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_sphere(Vec3Mm center_mm, std::int64_t radius_mm) {
    SdfNode n{};
    n.kind = SdfNodeKind::Sphere;
    n.a = center_mm;
    n.p0_mm = std::max<std::int64_t>(1LL, radius_mm);
    n.bounds = AabbMm{Vec3Mm{center_mm.x - n.p0_mm, center_mm.y - n.p0_mm, center_mm.z - n.p0_mm},
                      Vec3Mm{center_mm.x + n.p0_mm, center_mm.y + n.p0_mm, center_mm.z + n.p0_mm}};
    n.has_bounds = true;
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_box(Vec3Mm center_mm, Vec3Mm half_extents_mm) {
    SdfNode n{};
    n.kind = SdfNodeKind::Box;
    n.a = center_mm;
    n.b = Vec3Mm{std::max<std::int64_t>(1LL, half_extents_mm.x), std::max<std::int64_t>(1LL, half_extents_mm.y),
                 std::max<std::int64_t>(1LL, half_extents_mm.z)};
    n.bounds = AabbMm{Vec3Mm{center_mm.x - n.b.x, center_mm.y - n.b.y, center_mm.z - n.b.z},
                      Vec3Mm{center_mm.x + n.b.x, center_mm.y + n.b.y, center_mm.z + n.b.z}};
    n.has_bounds = true;
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_ellipsoid(Vec3Mm center_mm, Vec3Mm radii_mm) {
    SdfNode n{};
    n.kind = SdfNodeKind::Ellipsoid;
    n.a = center_mm;
    n.b = Vec3Mm{std::max<std::int64_t>(1LL, radii_mm.x), std::max<std::int64_t>(1LL, radii_mm.y),
                 std::max<std::int64_t>(1LL, radii_mm.z)};
    n.bounds = AabbMm{Vec3Mm{center_mm.x - n.b.x, center_mm.y - n.b.y, center_mm.z - n.b.z},
                      Vec3Mm{center_mm.x + n.b.x, center_mm.y + n.b.y, center_mm.z + n.b.z}};
    n.has_bounds = true;
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_capsule(Vec3Mm a_mm, Vec3Mm b_mm, std::int64_t ra_mm, std::int64_t rb_mm,
                                       bool has_local_floor, std::int64_t floor_a_mm, std::int64_t floor_b_mm) {
    SdfNode n{};
    n.kind = SdfNodeKind::Capsule;
    n.a = a_mm;
    n.b = b_mm;
    n.p0_mm = std::max<std::int64_t>(1LL, ra_mm);
    n.p1_mm = std::max<std::int64_t>(1LL, rb_mm);
    n.has_local_floor = has_local_floor;
    n.floor_a_mm = floor_a_mm;
    n.floor_b_mm = floor_b_mm;
    const std::int64_t rmax = std::max(n.p0_mm, n.p1_mm);
    n.bounds = AabbMm{
        Vec3Mm{std::min(a_mm.x, b_mm.x) - rmax, std::min(a_mm.y, b_mm.y) - rmax, std::min(a_mm.z, b_mm.z) - rmax},
        Vec3Mm{std::max(a_mm.x, b_mm.x) + rmax, std::max(a_mm.y, b_mm.y) + rmax, std::max(a_mm.z, b_mm.z) + rmax}};
    n.has_bounds = true;
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_torus(Vec3Mm center_mm, std::int64_t major_r_mm, std::int64_t minor_r_mm) {
    SdfNode n{};
    n.kind = SdfNodeKind::Torus;
    n.a = center_mm;
    n.p0_mm = std::max<std::int64_t>(1LL, major_r_mm);
    n.p1_mm = std::max<std::int64_t>(1LL, minor_r_mm);
    const std::int64_t ext = n.p0_mm + n.p1_mm;
    n.bounds = AabbMm{Vec3Mm{center_mm.x - ext, center_mm.y - n.p1_mm, center_mm.z - ext},
                      Vec3Mm{center_mm.x + ext, center_mm.y + n.p1_mm, center_mm.z + ext}};
    n.has_bounds = true;
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_hex_prism(Vec3Mm center_mm, std::int64_t apothem_mm, std::int64_t half_height_mm) {
    SdfNode n{};
    n.kind = SdfNodeKind::HexPrism;
    n.a = center_mm;
    n.p0_mm = std::max<std::int64_t>(1LL, apothem_mm);
    n.p1_mm = std::max<std::int64_t>(1LL, half_height_mm);
    // Flat faces at |x| = apothem and |0.5x + (sqrt(3)/2)z| = apothem; outer Z vertex at 2/sqrt(3) * apothem
    const std::int64_t r_outer = ((n.p0_mm * 75675LL) >> 16) + 1LL;
    n.bounds = AabbMm{Vec3Mm{center_mm.x - n.p0_mm, center_mm.y - n.p1_mm, center_mm.z - r_outer},
                      Vec3Mm{center_mm.x + n.p0_mm, center_mm.y + n.p1_mm, center_mm.z + r_outer}};
    n.has_bounds = true;
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_sweep(std::span<const Vec3Mm> control_points, std::span<const std::int32_t> radii_mm,
                                     PassageProfile profile, bool has_local_floor, std::int64_t floor_offset_mm) {
    SdfNode n{};
    n.kind = SdfNodeKind::Sweep;
    n.profile = profile;
    n.has_local_floor = has_local_floor;
    n.sweep_offset = static_cast<std::uint32_t>(sweep_frames_.size());

    if (control_points.size() < 2) {
        n.sweep_count = 0;
        n.has_bounds = true;
        n.bounds = AabbMm{Vec3Mm{1, 1, 1}, Vec3Mm{-1, -1, -1}};
        const auto id = static_cast<NodeId>(nodes_.size());
        nodes_.push_back(n);
        return id;
    }

    // Subdivide cubic B-spline into sampled segments and precompute parallel-transport frames
    std::vector<Vec3Mm> samples;
    std::vector<std::int32_t> sample_r;
    constexpr int kSubSteps = 4;
    const std::size_t n_segs = control_points.size() - 1;
    samples.reserve(n_segs * kSubSteps + 1);
    sample_r.reserve(n_segs * kSubSteps + 1);

    auto get_r = [&](std::size_t idx) -> std::int32_t {
        if (radii_mm.empty()) return 2000;
        return radii_mm[std::min(idx, radii_mm.size() - 1)];
    };

    for (std::size_t s = 0; s < n_segs; ++s) {
        for (int k = 0; k < kSubSteps; ++k) {
            const std::int64_t t = (static_cast<std::int64_t>(k) * math::kOneQ16) / kSubSteps;
            samples.push_back(eval_bspline_pt(control_points, s, t));
            const std::int32_t r0 = get_r(s);
            const std::int32_t r1 = get_r(s + 1);
            sample_r.push_back(r0 + static_cast<std::int32_t>(math::mul_q16(r1 - r0, t)));
        }
    }
    samples.push_back(control_points.back());
    sample_r.push_back(get_r(control_points.size() - 1));

    // Parallel-transport orthonormal frame sequence (Bishop frame)
    Vec3Mm prev_nrm{0, math::kOneQ16, 0};
    bool first_frame = true;
    AabbMm total_bounds{};
    bool has_any = false;

    for (std::size_t i = 0; i + 1 < samples.size(); ++i) {
        const Vec3Mm p0 = samples[i];
        const Vec3Mm p1 = samples[i + 1];
        const Vec3Mm d{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
        const std::int64_t seg_len = vec_len_mm(d);
        if (seg_len < 10) continue;

        const Vec3Mm tan = normalize_q16(d);
        Vec3Mm nrm{};
        if (first_frame) {
            const Vec3Mm ref = (iabs64(tan.y) < 58982LL) ? Vec3Mm{0, math::kOneQ16, 0} : Vec3Mm{math::kOneQ16, 0, 0};
            const Vec3Mm bin0 = normalize_q16(cross_q16(tan, ref));
            nrm = normalize_q16(cross_q16(bin0, tan));
            first_frame = false;
        } else {
            // Project previous normal orthogonal to new tangent (parallel transport)
            const std::int64_t proj = dot_mm_q16(prev_nrm, tan);
            const Vec3Mm ortho{prev_nrm.x - math::mul_q16(tan.x, proj), prev_nrm.y - math::mul_q16(tan.y, proj),
                               prev_nrm.z - math::mul_q16(tan.z, proj)};
            nrm = (vec_len_mm(ortho) > 655) ? normalize_q16(ortho) : Vec3Mm{0, math::kOneQ16, 0};
        }
        const Vec3Mm bin = normalize_q16(cross_q16(tan, nrm));
        prev_nrm = nrm;

        SweepSegFrame f{};
        f.p0 = p0;
        f.p1 = p1;
        f.tan_q16 = tan;
        f.nrm_q16 = nrm;
        f.bin_q16 = bin;
        f.seg_len_mm = seg_len;
        f.r0_mm = std::max<std::int32_t>(200, sample_r[i]);
        f.r1_mm = std::max<std::int32_t>(200, sample_r[i + 1]);
        f.floor0_mm = p0.y - f.r0_mm + floor_offset_mm;
        f.floor1_mm = p1.y - f.r1_mm + floor_offset_mm;
        const std::int64_t pad = static_cast<std::int64_t>(std::max(f.r0_mm, f.r1_mm)) * 2;
        f.seg_bounds =
            AabbMm{Vec3Mm{std::min(p0.x, p1.x) - pad, std::min(p0.y, p1.y) - pad, std::min(p0.z, p1.z) - pad},
                   Vec3Mm{std::max(p0.x, p1.x) + pad, std::max(p0.y, p1.y) + pad, std::max(p0.z, p1.z) + pad}};
        sweep_frames_.push_back(f);
        total_bounds = has_any ? AabbMm::unite(total_bounds, f.seg_bounds) : f.seg_bounds;
        has_any = true;
    }

    n.sweep_count = static_cast<std::uint32_t>(sweep_frames_.size()) - n.sweep_offset;
    n.has_bounds = has_any;
    n.bounds = total_bounds;
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_union(NodeId a, NodeId b) {
    SdfNode n{};
    n.kind = SdfNodeKind::Union;
    n.child_a = a;
    n.child_b = b;
    n.has_bounds = nodes_[a].has_bounds && nodes_[b].has_bounds;
    if (n.has_bounds) {
        n.bounds = AabbMm::unite(nodes_[a].bounds, nodes_[b].bounds);
    }
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_intersect(NodeId a, NodeId b) {
    SdfNode n{};
    n.kind = SdfNodeKind::Intersect;
    n.child_a = a;
    n.child_b = b;
    if (nodes_[a].has_bounds && nodes_[b].has_bounds) {
        n.has_bounds = true;
        n.bounds = AabbMm{Vec3Mm{std::max(nodes_[a].bounds.min.x, nodes_[b].bounds.min.x),
                                 std::max(nodes_[a].bounds.min.y, nodes_[b].bounds.min.y),
                                 std::max(nodes_[a].bounds.min.z, nodes_[b].bounds.min.z)},
                          Vec3Mm{std::min(nodes_[a].bounds.max.x, nodes_[b].bounds.max.x),
                                 std::min(nodes_[a].bounds.max.y, nodes_[b].bounds.max.y),
                                 std::min(nodes_[a].bounds.max.z, nodes_[b].bounds.max.z)}};
    } else if (nodes_[a].has_bounds) {
        n.has_bounds = true;
        n.bounds = nodes_[a].bounds;
    } else if (nodes_[b].has_bounds) {
        n.has_bounds = true;
        n.bounds = nodes_[b].bounds;
    } else {
        n.has_bounds = false;
    }
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_subtract(NodeId a, NodeId b) {
    SdfNode n{};
    n.kind = SdfNodeKind::Subtract;
    n.child_a = a;
    n.child_b = b;
    n.has_bounds = nodes_[a].has_bounds;
    n.bounds = nodes_[a].bounds;
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_smooth_min(NodeId a, NodeId b, std::int64_t k_mm) {
    SdfNode n{};
    n.kind = SdfNodeKind::SmoothMin;
    n.child_a = a;
    n.child_b = b;
    n.p0_mm = std::max<std::int64_t>(0LL, k_mm);
    n.has_bounds = nodes_[a].has_bounds && nodes_[b].has_bounds;
    if (n.has_bounds) {
        n.bounds = AabbMm::unite(nodes_[a].bounds, nodes_[b].bounds).expand(n.p0_mm);
    }
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_chamfer_min(NodeId a, NodeId b, std::int64_t k_mm) {
    SdfNode n{};
    n.kind = SdfNodeKind::ChamferMin;
    n.child_a = a;
    n.child_b = b;
    n.p0_mm = std::max<std::int64_t>(0LL, k_mm);
    n.has_bounds = nodes_[a].has_bounds && nodes_[b].has_bounds;
    if (n.has_bounds) {
        n.bounds = AabbMm::unite(nodes_[a].bounds, nodes_[b].bounds).expand(n.p0_mm);
    }
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_warp(NodeId child, std::int64_t amp_mm, std::int64_t wavelength_mm, std::uint32_t salt) {
    SdfNode n{};
    n.kind = SdfNodeKind::Warp;
    n.child_a = child;
    n.p0_mm = std::max<std::int64_t>(0LL, amp_mm);
    n.p1_mm = std::max<std::int64_t>(128LL, wavelength_mm);
    n.salt = salt;
    n.has_bounds = nodes_[child].has_bounds;
    if (n.has_bounds) {
        // 3D noise warp can displace up to sqrt(3) * amp_mm in Euclidean norm (113512 / 65536 = 1.732056)
        const std::int64_t max_disp = ((n.p0_mm * 113512LL) >> 16) + 2LL;
        n.bounds = nodes_[child].bounds.expand(max_disp);
    }
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_scoped_floor(NodeId shell, std::int64_t floor_y_mm) {
    // d_plane = dot((0, -1, 0), p) - (-floor_y_mm) = floor_y_mm - p.y
    const NodeId fl = add_plane(Vec3Mm{0, -math::kOneQ16, 0}, -floor_y_mm);
    return add_intersect(shell, fl);
}

std::int64_t SdfGraph::node_lower_bound_mm(NodeId id, Vec3Mm p) const noexcept {
    const SdfNode& n = nodes_[id];
    switch (n.kind) {
    case SdfNodeKind::Plane:
        return dot_mm_q16(p, n.a) - n.p0_mm;
    case SdfNodeKind::Sphere:
    case SdfNodeKind::Box:
    case SdfNodeKind::Capsule:
    case SdfNodeKind::Torus:
    case SdfNodeKind::HexPrism:
        return n.has_bounds ? n.bounds.distance_lower_bound_mm(p) : -kSdfBackgroundSolidMm;
    case SdfNodeKind::Ellipsoid: {
        if (!n.has_bounds) return -kSdfBackgroundSolidMm;
        const std::int64_t d_box = n.bounds.distance_lower_bound_mm(p);
        if (d_box <= 0) return 0LL;
        // Proven conservative lower bound: k0*(k0 - 1)/k1 >= (d_box * r_min) / r_max
        const std::int64_t r_min = std::min({n.b.x, n.b.y, n.b.z});
        const std::int64_t r_max = std::max({n.b.x, n.b.y, n.b.z});
        return static_cast<std::int64_t>(
            wide_div_u(wide_mul_u64(static_cast<std::uint64_t>(d_box), static_cast<std::uint64_t>(r_min)),
                       wide_from_u64(static_cast<std::uint64_t>(r_max)))
                .lo);
    }
    case SdfNodeKind::Sweep: {
        if (!n.has_bounds) return -kSdfBackgroundSolidMm;
        const std::int64_t d_box = n.bounds.distance_lower_bound_mm(p);
        if (d_box <= 0) return 0LL;
        // PhreaticTube is exact Euclidean; non-Euclidean profiles & L_inf axial caps have slope >= 0.447
        return (n.profile == PassageProfile::PhreaticTube) ? d_box : ((d_box * 4LL) / 10LL);
    }
    case SdfNodeKind::Union:
        return std::min(node_lower_bound_mm(n.child_a, p), node_lower_bound_mm(n.child_b, p));
    case SdfNodeKind::Intersect:
        // Exact lower bound for max(d_a, d_b): avoids L2-vs-L_inf overestimation of intersected AABBs
        return std::max(node_lower_bound_mm(n.child_a, p), node_lower_bound_mm(n.child_b, p));
    case SdfNodeKind::Subtract:
        return node_lower_bound_mm(n.child_a, p);
    case SdfNodeKind::SmoothMin:
        return std::min(node_lower_bound_mm(n.child_a, p), node_lower_bound_mm(n.child_b, p)) - (n.p0_mm / 4LL) - 1LL;
    case SdfNodeKind::ChamferMin: {
        const std::int64_t lba = node_lower_bound_mm(n.child_a, p);
        const std::int64_t lbb = node_lower_bound_mm(n.child_b, p);
        const std::int64_t ch = math::mul_q16(lba + lbb - n.p0_mm, 46341LL);
        return std::min({lba, lbb, ch}) - 1LL;
    }
    case SdfNodeKind::Warp: {
        const std::int64_t max_disp = ((n.p0_mm * 113512LL) >> 16) + 2LL;
        return node_lower_bound_mm(n.child_a, p) - max_disp;
    }
    }
    return -kSdfBackgroundSolidMm;
}

std::int64_t SdfGraph::eval_sweep(const SdfNode& n, Vec3Mm p, std::int64_t upper_bound_mm,
                                  std::uint64_t* pruned_count) const noexcept {
    std::int64_t best = upper_bound_mm;
    for (std::uint32_t i = 0; i < n.sweep_count; ++i) {
        const SweepSegFrame& f = sweep_frames_[n.sweep_offset + i];
        const std::int64_t raw_lb = f.seg_bounds.distance_lower_bound_mm(p);
        const std::int64_t seg_lb = (n.profile == PassageProfile::PhreaticTube) ? raw_lb : ((raw_lb * 4LL) / 10LL);
        if (seg_lb >= best) {
            if (pruned_count) ++(*pruned_count);
            continue;
        }
        const Vec3Mm rel{p.x - f.p0.x, p.y - f.p0.y, p.z - f.p0.z};
        const std::int64_t axial = dot_mm_q16(rel, f.tan_q16);
        const std::int64_t clamped_axial = std::clamp<std::int64_t>(axial, 0LL, f.seg_len_mm);
        const std::int64_t h_q16 =
            (f.seg_len_mm > 0) ? static_cast<std::int64_t>(
                                     wide_div_u(wide_shl(wide_from_u64(static_cast<std::uint64_t>(clamped_axial)), 16),
                                                wide_from_u64(static_cast<std::uint64_t>(f.seg_len_mm)))
                                         .lo)
                               : 0LL;

        const Vec3Mm closest{f.p0.x + math::mul_q16(f.tan_q16.x, clamped_axial),
                             f.p0.y + math::mul_q16(f.tan_q16.y, clamped_axial),
                             f.p0.z + math::mul_q16(f.tan_q16.z, clamped_axial)};
        const Vec3Mm off{p.x - closest.x, p.y - closest.y, p.z - closest.z};
        const std::int64_t r = f.r0_mm + math::mul_q16(static_cast<std::int64_t>(f.r1_mm) - f.r0_mm, h_q16);
        const std::int64_t u_loc = dot_mm_q16(off, f.bin_q16);
        const std::int64_t v_loc = dot_mm_q16(off, f.nrm_q16);
        const std::int64_t ax_out = (axial < 0) ? (-axial) : ((axial > f.seg_len_mm) ? (axial - f.seg_len_mm) : 0LL);

        std::int64_t d_prof = 0;
        switch (n.profile) {
        case PassageProfile::PhreaticTube: {
            const std::int64_t rad = static_cast<std::int64_t>(isqrt128(wide_add(
                wide_add(wide_mul_i64(u_loc, u_loc), wide_mul_i64(v_loc, v_loc)), wide_mul_i64(ax_out, ax_out))));
            d_prof = rad - r;
            break;
        }
        case PassageProfile::Keyhole: {
            // Upper phreatic tube + lower narrower vadose canyon slot
            const std::int64_t dv_up = v_loc - (r / 3);
            const std::int64_t d_tube =
                static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(u_loc, u_loc), wide_mul_i64(dv_up, dv_up)))) -
                ((r * 3) / 4);
            const std::int64_t qx = iabs64(u_loc) - (r / 3);
            const std::int64_t qy = iabs64(v_loc + (r / 3)) - ((r * 2) / 3);
            const std::int64_t d_slot = std::max(qx, qy);
            const std::int64_t d2 = smooth_min_mm(d_tube, d_slot, r / 4);
            d_prof = (ax_out > 0) ? std::max(d2, ax_out - r / 2) : d2;
            break;
        }
        case PassageProfile::Canyon: {
            // Tall narrow vadose canyon (half-width 0.55r, half-height 1.55r)
            const std::int64_t qx = iabs64(u_loc) - ((r * 55) / 100);
            const std::int64_t qy = iabs64(v_loc) - ((r * 155) / 100);
            const std::int64_t ox = std::max<std::int64_t>(qx, 0LL);
            const std::int64_t oy = std::max<std::int64_t>(qy, 0LL);
            const std::int64_t d2 =
                static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(ox, ox), wide_mul_i64(oy, oy)))) +
                std::min<std::int64_t>(std::max(qx, qy), 0LL);
            d_prof = std::max(d2, ax_out - r / 2);
            break;
        }
        case PassageProfile::LavaTube: {
            // Flat-floored semicircular arch
            const std::int64_t rad =
                static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(u_loc, u_loc), wide_mul_i64(v_loc, v_loc))));
            d_prof = std::max(rad - r, (-r / 2) - v_loc);
            if (ax_out > 0) d_prof = std::max(d_prof, ax_out - r / 2);
            break;
        }
        case PassageProfile::AngularFracture: {
            // Inclined diamond/rhombus fracture rift
            const std::int64_t shear_u = u_loc + (v_loc / 3);
            const std::int64_t d2 = ((iabs64(shear_u) * 3) / 2 + (iabs64(v_loc) * 2) / 3) - r;
            d_prof = std::max(d2, ax_out - r / 2);
            break;
        }
        case PassageProfile::AshlarVault: {
            // Rectangular walls + vaulted top arch
            const std::int64_t qx = iabs64(u_loc) - r;
            const std::int64_t qy_floor = (-r) - v_loc;
            const std::int64_t d_arch =
                static_cast<std::int64_t>(
                    isqrt128(wide_add(wide_mul_i64(u_loc, u_loc), wide_mul_i64(std::max<std::int64_t>(0LL, v_loc),
                                                                               std::max<std::int64_t>(0LL, v_loc))))) -
                r;
            d_prof = std::max({qx, qy_floor, d_arch, ax_out - r / 2});
            break;
        }
        }

        if (n.has_local_floor) {
            const std::int64_t fl = f.floor0_mm + math::mul_q16(f.floor1_mm - f.floor0_mm, h_q16);
            d_prof = std::max(d_prof, fl - p.y);
        }
        best = std::min(best, d_prof);
    }
    return best;
}

std::int64_t SdfGraph::eval_node(NodeId id, Vec3Mm p, std::int64_t upper_bound_mm, const WorldKey* warp_key,
                                 std::uint64_t* pruned_count) const noexcept {
    const SdfNode& n = nodes_[id];
    switch (n.kind) {
    case SdfNodeKind::Plane:
        return dot_mm_q16(p, n.a) - n.p0_mm;

    case SdfNodeKind::Sphere: {
        const Vec3Mm d{p.x - n.a.x, p.y - n.a.y, p.z - n.a.z};
        return vec_len_mm(d) - n.p0_mm;
    }

    case SdfNodeKind::Box: {
        const std::int64_t qx = iabs64(p.x - n.a.x) - n.b.x;
        const std::int64_t qy = iabs64(p.y - n.a.y) - n.b.y;
        const std::int64_t qz = iabs64(p.z - n.a.z) - n.b.z;
        const Vec3Mm out{std::max<std::int64_t>(qx, 0LL), std::max<std::int64_t>(qy, 0LL),
                         std::max<std::int64_t>(qz, 0LL)};
        const std::int64_t inside = std::min<std::int64_t>(std::max({qx, qy, qz}), 0LL);
        return vec_len_mm(out) + inside;
    }

    case SdfNodeKind::Ellipsoid: {
        const Vec3Mm rel{p.x - n.a.x, p.y - n.a.y, p.z - n.a.z};
        const std::int64_t rx = n.b.x, ry = n.b.y, rz = n.b.z;
        // Scaled Q16.16 distance approximation (exact at surface and axis-aligned radii)
        const std::int64_t nx =
            static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(rel.x), 16), wide_from_i64(rx)).lo);
        const std::int64_t ny =
            static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(rel.y), 16), wide_from_i64(ry)).lo);
        const std::int64_t nz =
            static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(rel.z), 16), wide_from_i64(rz)).lo);
        const std::int64_t k0 = static_cast<std::int64_t>(
            isqrt128(wide_add(wide_add(wide_mul_i64(nx, nx), wide_mul_i64(ny, ny)), wide_mul_i64(nz, nz))));
        if (k0 == 0) return -std::min({rx, ry, rz});
        const std::int64_t gx =
            static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(nx), 16), wide_from_i64(rx)).lo);
        const std::int64_t gy =
            static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(ny), 16), wide_from_i64(ry)).lo);
        const std::int64_t gz =
            static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(nz), 16), wide_from_i64(rz)).lo);
        const std::int64_t k1 = static_cast<std::int64_t>(
            isqrt128(wide_add(wide_add(wide_mul_i64(gx, gx), wide_mul_i64(gy, gy)), wide_mul_i64(gz, gz))));
        if (k1 <= 0) return -std::min({rx, ry, rz});
        // k0*(k0 - 1)/k1 in mm
        const WideInt128 num = wide_mul_i64(k0, k0 - math::kOneQ16);
        return static_cast<std::int64_t>(wide_div_s(num, wide_from_i64(k1)).lo);
    }

    case SdfNodeKind::Capsule: {
        const Vec3Mm pa{p.x - n.a.x, p.y - n.a.y, p.z - n.a.z};
        const Vec3Mm ba{n.b.x - n.a.x, n.b.y - n.a.y, n.b.z - n.a.z};
        const WideInt128 baba =
            wide_add(wide_add(wide_mul_i64(ba.x, ba.x), wide_mul_i64(ba.y, ba.y)), wide_mul_i64(ba.z, ba.z));
        std::int64_t h_q16 = 0;
        if (!wide_is_zero(baba)) {
            const WideInt128 paba =
                wide_add(wide_add(wide_mul_i64(pa.x, ba.x), wide_mul_i64(pa.y, ba.y)), wide_mul_i64(pa.z, ba.z));
            const WideInt128 num = wide_shl(paba, 16);
            h_q16 = std::clamp<std::int64_t>(static_cast<std::int64_t>(wide_div_s(num, baba).lo), 0LL, math::kOneQ16);
        }
        const Vec3Mm closest{n.a.x + math::mul_q16(ba.x, h_q16), n.a.y + math::mul_q16(ba.y, h_q16),
                             n.a.z + math::mul_q16(ba.z, h_q16)};
        const std::int64_t r = n.p0_mm + math::mul_q16(n.p1_mm - n.p0_mm, h_q16);
        std::int64_t d = vec_len_mm(Vec3Mm{p.x - closest.x, p.y - closest.y, p.z - closest.z}) - r;
        if (n.has_local_floor) {
            const std::int64_t fl = n.floor_a_mm + math::mul_q16(n.floor_b_mm - n.floor_a_mm, h_q16);
            d = std::max(d, fl - p.y);
        }
        return d;
    }

    case SdfNodeKind::Torus: {
        const std::int64_t dx = p.x - n.a.x;
        const std::int64_t dy = p.y - n.a.y;
        const std::int64_t dz = p.z - n.a.z;
        const std::int64_t rxz =
            static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dz, dz))));
        const std::int64_t qx = rxz - n.p0_mm;
        const std::int64_t dist =
            static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(qx, qx), wide_mul_i64(dy, dy))));
        return dist - n.p1_mm;
    }

    case SdfNodeKind::HexPrism: {
        // Exact Euclidean 2D regular hexagon SDF (flat faces at |x|=a and |0.5x + sqrt(3)/2 z|=a) extruded in Y.
        // Fold first-quadrant (ax, az) across the 30-degree ray using unit normal u = (-1/2, sqrt(3)/2) in Q16.16.
        const std::int64_t ax = iabs64(p.x - n.a.x);
        const std::int64_t ay = iabs64(p.y - n.a.y);
        const std::int64_t az = iabs64(p.z - n.a.z);
        constexpr std::int64_t kHalfQ16 = 32768LL;
        constexpr std::int64_t kSqrt3HalfQ16 = 56756LL; // round(sqrt(3)/2 * 65536)
        constexpr std::int64_t kInvSqrt3Q16 = 37837LL;  // round(1/sqrt(3) * 65536)
        std::int64_t px = ax;
        std::int64_t pz = az;
        const std::int64_t m = math::mul_q16(az, kSqrt3HalfQ16) - math::mul_q16(ax, kHalfQ16);
        if (m > 0) {
            px = math::mul_q16(ax, kHalfQ16) + math::mul_q16(az, kSqrt3HalfQ16);
            pz = iabs64(math::mul_q16(ax, kSqrt3HalfQ16) - math::mul_q16(az, kHalfQ16));
        }
        const std::int64_t half_edge = math::mul_q16(n.p0_mm, kInvSqrt3Q16);
        const std::int64_t dx_h = px - n.p0_mm;
        std::int64_t d_rad = dx_h;
        if (dx_h > 0) {
            const std::int64_t dz_h = std::max<std::int64_t>(0LL, pz - half_edge);
            d_rad = static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(dx_h, dx_h), wide_mul_i64(dz_h, dz_h))));
        }
        const std::int64_t d_y = ay - n.p1_mm;
        const std::int64_t ox = std::max<std::int64_t>(d_rad, 0LL);
        const std::int64_t oy = std::max<std::int64_t>(d_y, 0LL);
        return static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(ox, ox), wide_mul_i64(oy, oy)))) +
               std::min<std::int64_t>(std::max(d_rad, d_y), 0LL);
    }

    case SdfNodeKind::Sweep:
        return eval_sweep(n, p, upper_bound_mm, pruned_count);

    case SdfNodeKind::Union: {
        // Exact conservative lower-bound pruning (§4.2, AP2-B16): evaluate closer child first, skip farther if LB >= best
        NodeId first = n.child_a;
        NodeId second = n.child_b;
        std::int64_t lb_first = node_lower_bound_mm(first, p);
        std::int64_t lb_second = node_lower_bound_mm(second, p);
        if (lb_second < lb_first) {
            std::swap(first, second);
            std::swap(lb_first, lb_second);
        }
        std::int64_t best = upper_bound_mm;
        if (lb_first < best) {
            best = std::min(best, eval_node(first, p, best, warp_key, pruned_count));
        } else if (pruned_count) {
            ++(*pruned_count);
        }
        if (lb_second < best) {
            best = std::min(best, eval_node(second, p, best, warp_key, pruned_count));
        } else if (pruned_count) {
            ++(*pruned_count);
        }
        return best;
    }

    case SdfNodeKind::Intersect: {
        const std::int64_t da = eval_node(n.child_a, p, kSdfBackgroundSolidMm, warp_key, pruned_count);
        const std::int64_t db = eval_node(n.child_b, p, kSdfBackgroundSolidMm, warp_key, pruned_count);
        return std::max(da, db);
    }

    case SdfNodeKind::Subtract: {
        const std::int64_t da = eval_node(n.child_a, p, upper_bound_mm, warp_key, pruned_count);
        const std::int64_t db = eval_node(n.child_b, p, kSdfBackgroundSolidMm, warp_key, pruned_count);
        return std::max(da, -db);
    }

    case SdfNodeKind::SmoothMin: {
        const std::int64_t da = eval_node(n.child_a, p, kSdfBackgroundSolidMm, warp_key, pruned_count);
        // Conservative pruning for SmoothMin: if lb_b >= da + k, smooth_min(da, db, k) == da identically
        const std::int64_t lb_b = node_lower_bound_mm(n.child_b, p);
        if (lb_b >= da + n.p0_mm) {
            if (pruned_count) ++(*pruned_count);
            return da;
        }
        const std::int64_t db = eval_node(n.child_b, p, kSdfBackgroundSolidMm, warp_key, pruned_count);
        return smooth_min_mm(da, db, n.p0_mm);
    }

    case SdfNodeKind::ChamferMin: {
        const std::int64_t da = eval_node(n.child_a, p, kSdfBackgroundSolidMm, warp_key, pruned_count);
        const std::int64_t db = eval_node(n.child_b, p, kSdfBackgroundSolidMm, warp_key, pruned_count);
        // min(min(a,b), (a + b - k) * sqrt(1/2)) where sqrt(0.5) * 65536 = 46341
        const std::int64_t chamfer = math::mul_q16(da + db - n.p0_mm, 46341LL);
        return std::min({da, db, chamfer});
    }

    case SdfNodeKind::Warp: {
        Vec3Mm wp = p;
        if (warp_key && n.p0_mm > 0) {
            const auto gx = math::grad_noise3_q16(*warp_key, n.salt + 11u, p, n.p1_mm);
            const auto gy = math::grad_noise3_q16(*warp_key, n.salt + 23u, p, n.p1_mm);
            const auto gz = math::grad_noise3_q16(*warp_key, n.salt + 37u, p, n.p1_mm);
            wp.x += math::mul_q16(gx.value_q16, n.p0_mm);
            wp.y += math::mul_q16(gy.value_q16, n.p0_mm);
            wp.z += math::mul_q16(gz.value_q16, n.p0_mm);
        }
        return eval_node(n.child_a, wp, upper_bound_mm, warp_key, pruned_count);
    }
    }
    return kSdfBackgroundSolidMm;
}

std::int64_t SdfGraph::evaluate_mm(NodeId root, Vec3Mm p, const WorldKey* warp_key,
                                   std::uint64_t* pruned_count) const noexcept {
    if (root == kInvalidNode || root >= nodes_.size()) return kSdfBackgroundSolidMm;
    return eval_node(root, p, kSdfBackgroundSolidMm, warp_key, pruned_count);
}

} // namespace islwe::geometry
