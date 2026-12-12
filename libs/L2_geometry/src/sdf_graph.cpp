#include "islwe/geometry/sdf_graph.hpp"
#include "islwe/math/noise.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>

namespace islwe::geometry {

namespace {

[[nodiscard]] ISLWE_FORCEINLINE std::int64_t iabs64(std::int64_t v) noexcept {
    return (v < 0) ? -v : v;
}

[[nodiscard]] ISLWE_FORCEINLINE std::uint32_t fast_isqrt64(std::uint64_t x) noexcept {
    if (x == 0ull) return 0u;
    if (x < (1ull << 52)) {
        auto r = static_cast<std::uint64_t>(math::fast_sqrt_d(static_cast<double>(x)));
        if (r * r > x) {
            --r;
        } else if ((r + 1ull) * (r + 1ull) <= x) {
            ++r;
        }
        return static_cast<std::uint32_t>(r);
    }
    std::uint64_t rem = x;
    std::uint64_t res = 0ull;
    const unsigned shift = static_cast<unsigned>(std::bit_width(x) - 1) & ~1u;
    std::uint64_t bit = 1ull << shift;
    while (bit != 0ull) {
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

[[nodiscard]] ISLWE_FORCEINLINE std::int64_t hypot2_mm(std::int64_t a, std::int64_t b) noexcept {
    const std::uint64_t ua = static_cast<std::uint64_t>(iabs64(a));
    const std::uint64_t ub = static_cast<std::uint64_t>(iabs64(b));
    if ((ua | ub) <= 2'000'000'000ull) {
        return static_cast<std::int64_t>(fast_isqrt64(ua * ua + ub * ub));
    }
    return static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(a, a), wide_mul_i64(b, b))));
}

[[nodiscard]] ISLWE_FORCEINLINE std::int64_t vec_len_mm(Vec3Mm v) noexcept {
    const std::uint64_t ax = static_cast<std::uint64_t>(iabs64(v.x));
    const std::uint64_t ay = static_cast<std::uint64_t>(iabs64(v.y));
    const std::uint64_t az = static_cast<std::uint64_t>(iabs64(v.z));
    if ((ax | ay | az) <= 2'000'000'000ull) {
        return static_cast<std::int64_t>(fast_isqrt64(ax * ax + ay * ay + az * az));
    }
    const WideInt128 sq = wide_add(wide_add(wide_mul_i64(v.x, v.x), wide_mul_i64(v.y, v.y)), wide_mul_i64(v.z, v.z));
    return static_cast<std::int64_t>(isqrt128(sq));
}

[[nodiscard]] ISLWE_FORCEINLINE std::int64_t fast_aabb_dist_mm(const AabbMm& b, Vec3Mm p) noexcept {
    const std::int64_t dx = (p.x < b.min.x) ? (b.min.x - p.x) : ((p.x > b.max.x) ? (p.x - b.max.x) : 0LL);
    const std::int64_t dy = (p.y < b.min.y) ? (b.min.y - p.y) : ((p.y > b.max.y) ? (p.y - b.max.y) : 0LL);
    const std::int64_t dz = (p.z < b.min.z) ? (b.min.z - p.z) : ((p.z > b.max.z) ? (p.z - b.max.z) : 0LL);
    if ((dx | dy | dz) == 0LL) return 0LL;
    if ((dx | dy) == 0LL) return dz;
    if ((dx | dz) == 0LL) return dy;
    if ((dy | dz) == 0LL) return dx;
    const std::uint64_t ux = static_cast<std::uint64_t>(dx);
    const std::uint64_t uy = static_cast<std::uint64_t>(dy);
    const std::uint64_t uz = static_cast<std::uint64_t>(dz);
    if ((ux | uy | uz) <= 2'000'000'000ull) {
        return static_cast<std::int64_t>(fast_isqrt64(ux * ux + uy * uy + uz * uz));
    }
    return b.distance_lower_bound_mm(p);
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

[[nodiscard]] ISLWE_FORCEINLINE std::int64_t dot_mm_q16(Vec3Mm mm, Vec3Mm q16) noexcept {
    const std::uint64_t m_max = static_cast<std::uint64_t>(iabs64(mm.x)) | static_cast<std::uint64_t>(iabs64(mm.y)) |
                                static_cast<std::uint64_t>(iabs64(mm.z));
    if (m_max <= 10'000'000'000ull) {
        return (mm.x * q16.x + mm.y * q16.y + mm.z * q16.z) >> 16;
    }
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
    const Vec3Mm nq = normalize_q16(normal_q16);
    n.a = Vec3Mm{-nq.x, -nq.y, -nq.z};
    n.p0_mm = -offset_mm;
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
    const std::int64_t r_min = std::min({n.b.x, n.b.y, n.b.z});
    const std::int64_t r_max = std::max({n.b.x, n.b.y, n.b.z});
    n.lb_scale_q16 =
        static_cast<std::int32_t>(wide_div_u(wide_shl(wide_from_u64(static_cast<std::uint64_t>(r_min)), 16),
                                             wide_from_u64(static_cast<std::uint64_t>(r_max)))
                                      .lo);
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
    const std::int64_t r_min = std::min({n.b.x, n.b.y, n.b.z});
    const std::int64_t r_max = std::max({n.b.x, n.b.y, n.b.z});
    n.lb_scale_q16 =
        static_cast<std::int32_t>(wide_div_u(wide_shl(wide_from_u64(static_cast<std::uint64_t>(r_min)), 16),
                                             wide_from_u64(static_cast<std::uint64_t>(r_max)))
                                      .lo);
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
    n.lb_scale_q16 = (profile == PassageProfile::PhreaticTube) ? 65536 : 26214; // 0.39999 <= 0.4 conservative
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
        n.lb_scale_q16 = std::min(nodes_[a].lb_scale_q16, nodes_[b].lb_scale_q16);
        n.lb_bias_mm = std::min(nodes_[a].lb_bias_mm, nodes_[b].lb_bias_mm);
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
        n.lb_scale_q16 =
            static_cast<std::int32_t>(math::mul_q16(std::min(nodes_[a].lb_scale_q16, nodes_[b].lb_scale_q16), 37837LL));
        n.lb_bias_mm = std::min(nodes_[a].lb_bias_mm, nodes_[b].lb_bias_mm);
    } else if (nodes_[a].has_bounds) {
        n.has_bounds = true;
        n.bounds = nodes_[a].bounds;
        n.lb_scale_q16 = nodes_[a].lb_scale_q16;
        n.lb_bias_mm = nodes_[a].lb_bias_mm;
    } else if (nodes_[b].has_bounds) {
        n.has_bounds = true;
        n.bounds = nodes_[b].bounds;
        n.lb_scale_q16 = nodes_[b].lb_scale_q16;
        n.lb_bias_mm = nodes_[b].lb_bias_mm;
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
    n.lb_scale_q16 = nodes_[a].lb_scale_q16;
    n.lb_bias_mm = nodes_[a].lb_bias_mm;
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
        n.lb_scale_q16 = std::min(nodes_[a].lb_scale_q16, nodes_[b].lb_scale_q16);
        n.lb_bias_mm = std::min(nodes_[a].lb_bias_mm, nodes_[b].lb_bias_mm) - (n.p0_mm / 4LL) - 1LL;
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
        n.lb_scale_q16 = std::min(nodes_[a].lb_scale_q16, nodes_[b].lb_scale_q16);
        n.lb_bias_mm = std::min(nodes_[a].lb_bias_mm, nodes_[b].lb_bias_mm) - n.p0_mm - 2LL;
    }
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_smooth_max(NodeId a, NodeId b, std::int64_t k_mm) {
    SdfNode n{};
    n.kind = SdfNodeKind::SmoothMax;
    n.child_a = a;
    n.child_b = b;
    n.p0_mm = std::max<std::int64_t>(0LL, k_mm);
    if (nodes_[a].has_bounds && nodes_[b].has_bounds) {
        n.has_bounds = true;
        n.bounds = AabbMm::unite(nodes_[a].bounds, nodes_[b].bounds);
        n.lb_scale_q16 = std::min(nodes_[a].lb_scale_q16, nodes_[b].lb_scale_q16);
        n.lb_bias_mm = std::max(nodes_[a].lb_bias_mm, nodes_[b].lb_bias_mm);
    } else if (nodes_[a].has_bounds) {
        n.has_bounds = true;
        n.bounds = nodes_[a].bounds;
        n.lb_scale_q16 = nodes_[a].lb_scale_q16;
        n.lb_bias_mm = nodes_[a].lb_bias_mm;
    } else if (nodes_[b].has_bounds) {
        n.has_bounds = true;
        n.bounds = nodes_[b].bounds;
        n.lb_scale_q16 = nodes_[b].lb_scale_q16;
        n.lb_bias_mm = nodes_[b].lb_bias_mm;
    } else {
        n.has_bounds = false;
    }
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

std::int64_t SdfGraph::warp_lipschitz_step_factor_q16(std::int64_t amp_mm, std::int64_t wavelength_mm) noexcept {
    const std::int64_t a_mm = std::max<std::int64_t>(0LL, amp_mm);
    const std::int64_t w_mm = std::max<std::int64_t>(128LL, wavelength_mm);
    if (a_mm == 0LL) return math::kOneQ16;
    // grad_noise3_q16 3-axis Jacobian infinity-norm bound: <= 12 * amp / wavelength
    const WideInt128 num_grad = wide_shl(wide_mul_i64(12LL, a_mm), 16);
    const std::uint64_t grad_inf_q16 = wide_div_u(num_grad, wide_from_u64(static_cast<std::uint64_t>(w_mm))).lo;
    const std::uint64_t denom_q16 = static_cast<std::uint64_t>(math::kOneQ16) + grad_inf_q16;
    const WideInt128 one_q32 = wide_shl(wide_from_u64(static_cast<std::uint64_t>(math::kOneQ16)), 16);
    return std::max<std::int64_t>(1LL, static_cast<std::int64_t>(wide_div_u(one_q32, wide_from_u64(denom_q16)).lo));
}

SdfGraph::NodeId SdfGraph::add_warp(NodeId child, std::int64_t amp_mm, std::int64_t wavelength_mm, std::uint32_t salt) {
    SdfNode n{};
    n.kind = SdfNodeKind::Warp;
    n.child_a = child;
    n.p0_mm = std::max<std::int64_t>(0LL, amp_mm);
    n.p1_mm = std::max<std::int64_t>(128LL, wavelength_mm);
    n.salt = salt;
    n.warp_step_q16 = static_cast<std::int32_t>(warp_lipschitz_step_factor_q16(n.p0_mm, n.p1_mm));
    n.has_bounds = nodes_[child].has_bounds;
    if (n.has_bounds) {
        // 3D noise warp can displace up to sqrt(3) * amp_mm in Euclidean norm (113512 / 65536 = 1.732056)
        const std::int64_t max_disp = ((n.p0_mm * 113512LL) >> 16) + 2LL;
        n.bounds = nodes_[child].bounds.expand(max_disp);
        n.lb_scale_q16 = static_cast<std::int32_t>(math::mul_q16(nodes_[child].lb_scale_q16, n.warp_step_q16));
        n.lb_bias_mm = math::mul_q16(nodes_[child].lb_bias_mm - max_disp, n.warp_step_q16) - 2LL;
    }
    const auto id = static_cast<NodeId>(nodes_.size());
    nodes_.push_back(n);
    return id;
}

SdfGraph::NodeId SdfGraph::add_scoped_floor(NodeId shell, std::int64_t floor_y_mm) {
    // Void-positive floor plane: d_plane = p.y - floor_y_mm (>0 above floor, <0 solid below floor)
    const NodeId fl = add_plane(Vec3Mm{0, math::kOneQ16, 0}, floor_y_mm);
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
    case SdfNodeKind::HexPrism: {
        if (!n.has_bounds) return -1'000'000'000'000LL;
        const std::int64_t ext = fast_aabb_dist_mm(n.bounds, p);
        if (ext > 0LL) return ext;
        const std::int64_t min_face = std::min({p.x - n.bounds.min.x, n.bounds.max.x - p.x, p.y - n.bounds.min.y,
                                                n.bounds.max.y - p.y, p.z - n.bounds.min.z, n.bounds.max.z - p.z});
        return -min_face;
    }
    case SdfNodeKind::Ellipsoid:
    case SdfNodeKind::Sweep:
    case SdfNodeKind::Union:
    case SdfNodeKind::SmoothMin:
    case SdfNodeKind::Warp: {
        if (!n.has_bounds) {
            if (n.kind == SdfNodeKind::Union) {
                return std::min(node_lower_bound_mm(n.child_a, p), node_lower_bound_mm(n.child_b, p));
            }
            return -1'000'000'000'000LL;
        }
        const std::int64_t d_box = fast_aabb_dist_mm(n.bounds, p);
        if (d_box == 0LL) {
            if (n.kind == SdfNodeKind::Union) {
                return std::min(node_lower_bound_mm(n.child_a, p), node_lower_bound_mm(n.child_b, p));
            }
            const std::int64_t min_face = std::min({p.x - n.bounds.min.x, n.bounds.max.x - p.x, p.y - n.bounds.min.y,
                                                    n.bounds.max.y - p.y, p.z - n.bounds.min.z, n.bounds.max.z - p.z});
            return -(min_face * 4LL) + n.lb_bias_mm;
        }
        const std::int64_t scaled = (n.lb_scale_q16 == 65536) ? d_box : math::mul_q16(d_box, n.lb_scale_q16);
        return scaled + n.lb_bias_mm;
    }
    case SdfNodeKind::Subtract:
        return node_lower_bound_mm(n.child_a, p);
    case SdfNodeKind::Intersect:
    case SdfNodeKind::SmoothMax: {
        // Exact O(1) lower bound for scoped-floor Intersect(shell, Plane)
        if (n.kind == SdfNodeKind::Intersect && nodes_[n.child_b].kind == SdfNodeKind::Plane) {
            const std::int64_t lb_p = dot_mm_q16(p, nodes_[n.child_b].a) - nodes_[n.child_b].p0_mm;
            return std::max(node_lower_bound_mm(n.child_a, p), lb_p);
        }
        return std::max(node_lower_bound_mm(n.child_a, p), node_lower_bound_mm(n.child_b, p));
    }
    case SdfNodeKind::ChamferMin: {
        const std::int64_t lba = node_lower_bound_mm(n.child_a, p);
        const std::int64_t lbb = node_lower_bound_mm(n.child_b, p);
        if (lba <= -100'000'000'000LL || lbb <= -100'000'000'000LL) return -1'000'000'000'000LL;
        const std::int64_t ch = math::mul_q16(lba + lbb - n.p0_mm, 46341LL);
        return std::min({lba, lbb, ch}) - 1LL;
    }
    }
    return -1'000'000'000'000LL;
}

std::int64_t SdfGraph::eval_sweep(const SdfNode& n, Vec3Mm p, std::int64_t upper_bound_mm,
                                  std::uint64_t* pruned_count) const noexcept {
    std::int64_t best = upper_bound_mm;
    for (std::uint32_t i = 0; i < n.sweep_count; ++i) {
        const SweepSegFrame& f = sweep_frames_[n.sweep_offset + i];
        // Fast conservative Chebyshev AABB check before 128-bit Euclidean distance
        const std::int64_t cdx = (p.x < f.seg_bounds.min.x)
                                     ? (f.seg_bounds.min.x - p.x)
                                     : ((p.x > f.seg_bounds.max.x) ? (p.x - f.seg_bounds.max.x) : 0LL);
        const std::int64_t cdy = (p.y < f.seg_bounds.min.y)
                                     ? (f.seg_bounds.min.y - p.y)
                                     : ((p.y > f.seg_bounds.max.y) ? (p.y - f.seg_bounds.max.y) : 0LL);
        const std::int64_t cdz = (p.z < f.seg_bounds.min.z)
                                     ? (f.seg_bounds.min.z - p.z)
                                     : ((p.z > f.seg_bounds.max.z) ? (p.z - f.seg_bounds.max.z) : 0LL);
        const std::int64_t cheb = std::max({cdx, cdy, cdz});
        const std::int64_t cheb_lb = (n.profile == PassageProfile::PhreaticTube) ? cheb : ((cheb * 4LL) / 10LL);
        if (cheb_lb >= best) {
            if (pruned_count) ++(*pruned_count);
            continue;
        }
        const std::int64_t raw_lb = fast_aabb_dist_mm(f.seg_bounds, p);
        const std::int64_t seg_lb = (n.profile == PassageProfile::PhreaticTube) ? raw_lb : ((raw_lb * 4LL) / 10LL);
        if (seg_lb >= best) {
            if (pruned_count) ++(*pruned_count);
            continue;
        }
        const Vec3Mm rel{p.x - f.p0.x, p.y - f.p0.y, p.z - f.p0.z};
        const std::int64_t axial = dot_mm_q16(rel, f.tan_q16);
        const std::int64_t clamped_axial = std::clamp<std::int64_t>(axial, 0LL, f.seg_len_mm);
        const std::int64_t h_q16 =
            (f.seg_len_mm > 0)
                ? ((clamped_axial <= 100'000'000'000LL)
                       ? ((clamped_axial << 16) / f.seg_len_mm)
                       : static_cast<std::int64_t>(
                             wide_div_u(wide_shl(wide_from_u64(static_cast<std::uint64_t>(clamped_axial)), 16),
                                        wide_from_u64(static_cast<std::uint64_t>(f.seg_len_mm)))
                                 .lo))
                : 0LL;

        const Vec3Mm closest = (clamped_axial <= 1'000'000'000LL)
                                   ? Vec3Mm{f.p0.x + math::mul_q16_bounded(f.tan_q16.x, clamped_axial),
                                            f.p0.y + math::mul_q16_bounded(f.tan_q16.y, clamped_axial),
                                            f.p0.z + math::mul_q16_bounded(f.tan_q16.z, clamped_axial)}
                                   : Vec3Mm{f.p0.x + math::mul_q16(f.tan_q16.x, clamped_axial),
                                            f.p0.y + math::mul_q16(f.tan_q16.y, clamped_axial),
                                            f.p0.z + math::mul_q16(f.tan_q16.z, clamped_axial)};
        const Vec3Mm off{p.x - closest.x, p.y - closest.y, p.z - closest.z};
        const std::int64_t r = f.r0_mm + math::mul_q16_bounded(static_cast<std::int64_t>(f.r1_mm) - f.r0_mm, h_q16);
        const std::int64_t u_loc = dot_mm_q16(off, f.bin_q16);
        const std::int64_t v_loc = dot_mm_q16(off, f.nrm_q16);
        const std::int64_t ax_out = (axial < 0) ? (-axial) : ((axial > f.seg_len_mm) ? (axial - f.seg_len_mm) : 0LL);

        std::int64_t d_prof = 0;
        switch (n.profile) {
        case PassageProfile::PhreaticTube: {
            const std::int64_t rad = vec_len_mm(Vec3Mm{u_loc, v_loc, ax_out});
            d_prof = rad - r;
            break;
        }
        case PassageProfile::Keyhole: {
            // Upper phreatic tube + lower narrower vadose canyon slot
            const std::int64_t dv_up = v_loc - (r / 3);
            const std::int64_t d_tube = hypot2_mm(u_loc, dv_up) - ((r * 3) / 4);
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
            const std::int64_t d2 = hypot2_mm(ox, oy) + std::min<std::int64_t>(std::max(qx, qy), 0LL);
            d_prof = std::max(d2, ax_out - r / 2);
            break;
        }
        case PassageProfile::LavaTube: {
            // Flat-floored semicircular arch
            const std::int64_t rad = hypot2_mm(u_loc, v_loc);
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
            const std::int64_t d_arch = hypot2_mm(u_loc, std::max<std::int64_t>(0LL, v_loc)) - r;
            d_prof = std::max({qx, qy_floor, d_arch, ax_out - r / 2});
            break;
        }
        case PassageProfile::MegaChamber: {
            // Colossal hypogene cupola dome (wide 1.35r span, domed roof 1.15r, flat-dished floor at -0.55r) (§6.1)
            const std::int64_t su = (u_loc * 100LL) / 135LL;
            const std::int64_t sv = (v_loc > 0) ? ((v_loc * 100LL) / 115LL) : v_loc;
            const std::int64_t rad = hypot2_mm(su, sv);
            const std::int64_t d_dome = rad - r;
            const std::int64_t d_floor = (-(r * 55LL) / 100LL) - v_loc;
            d_prof = std::max(d_dome, d_floor);
            if (ax_out > 0) d_prof = std::max(d_prof, ax_out - r / 2);
            break;
        }
        case PassageProfile::PitchShaft: {
            // Vertical/sub-vertical vadose dissolution shaft with fluted cylindrical cross-section (§6.1)
            const std::int64_t rad = vec_len_mm(Vec3Mm{u_loc, v_loc, ax_out});
            const std::int64_t shaft_r = (r * 85LL) / 100LL;
            d_prof = rad - shaft_r;
            break;
        }
        }

        if (n.has_local_floor) {
            const std::int64_t df = f.floor1_mm - f.floor0_mm;
            const std::int64_t fl = f.floor0_mm + ((iabs64(df) <= 10'000'000'000LL) ? math::mul_q16_bounded(df, h_q16)
                                                                                    : math::mul_q16(df, h_q16));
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
        if (qx <= 0LL && qy <= 0LL && qz <= 0LL) {
            return std::max({qx, qy, qz});
        }
        const Vec3Mm out{std::max<std::int64_t>(qx, 0LL), std::max<std::int64_t>(qy, 0LL),
                         std::max<std::int64_t>(qz, 0LL)};
        return vec_len_mm(out);
    }

    case SdfNodeKind::Ellipsoid: {
        const Vec3Mm rel{p.x - n.a.x, p.y - n.a.y, p.z - n.a.z};
        const std::int64_t rx = n.b.x, ry = n.b.y, rz = n.b.z;
        // Scaled Q16.16 distance approximation (exact at surface and axis-aligned radii)
        const bool small_in = (static_cast<std::uint64_t>(iabs64(rel.x)) | static_cast<std::uint64_t>(iabs64(rel.y)) |
                               static_cast<std::uint64_t>(iabs64(rel.z)) | static_cast<std::uint64_t>(rx) |
                               static_cast<std::uint64_t>(ry) | static_cast<std::uint64_t>(rz)) <= 10'000'000ull;
        const std::int64_t nx =
            small_in ? ((rel.x * math::kOneQ16) / rx)
                     : static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(rel.x), 16), wide_from_i64(rx)).lo);
        const std::int64_t ny =
            small_in ? ((rel.y * math::kOneQ16) / ry)
                     : static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(rel.y), 16), wide_from_i64(ry)).lo);
        const std::int64_t nz =
            small_in ? ((rel.z * math::kOneQ16) / rz)
                     : static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(rel.z), 16), wide_from_i64(rz)).lo);
        const std::uint64_t unx = static_cast<std::uint64_t>(iabs64(nx));
        const std::uint64_t uny = static_cast<std::uint64_t>(iabs64(ny));
        const std::uint64_t unz = static_cast<std::uint64_t>(iabs64(nz));
        const bool small_n = (unx | uny | unz) <= 20'000'000ull;
        const std::int64_t k0 =
            small_n ? static_cast<std::int64_t>(fast_isqrt64(unx * unx + uny * uny + unz * unz))
                    : static_cast<std::int64_t>(isqrt128(
                          wide_add(wide_add(wide_mul_i64(nx, nx), wide_mul_i64(ny, ny)), wide_mul_i64(nz, nz))));
        if (k0 == 0) return -std::min({rx, ry, rz});
        const std::int64_t gx =
            small_n ? ((nx * math::kOneQ16) / rx)
                    : static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(nx), 16), wide_from_i64(rx)).lo);
        const std::int64_t gy =
            small_n ? ((ny * math::kOneQ16) / ry)
                    : static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(ny), 16), wide_from_i64(ry)).lo);
        const std::int64_t gz =
            small_n ? ((nz * math::kOneQ16) / rz)
                    : static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(nz), 16), wide_from_i64(rz)).lo);
        const std::uint64_t ugx = static_cast<std::uint64_t>(iabs64(gx));
        const std::uint64_t ugy = static_cast<std::uint64_t>(iabs64(gy));
        const std::uint64_t ugz = static_cast<std::uint64_t>(iabs64(gz));
        const std::int64_t k1 =
            ((ugx | ugy | ugz) <= 20'000'000ull)
                ? static_cast<std::int64_t>(fast_isqrt64(ugx * ugx + ugy * ugy + ugz * ugz))
                : static_cast<std::int64_t>(
                      isqrt128(wide_add(wide_add(wide_mul_i64(gx, gx), wide_mul_i64(gy, gy)), wide_mul_i64(gz, gz))));
        if (k1 <= 0) return -std::min({rx, ry, rz});
        // k0*(k0 - 1)/k1 in mm
        if (k0 <= 100'000'000LL) {
            return (k0 * (k0 - math::kOneQ16)) / k1;
        }
        const WideInt128 num = wide_mul_i64(k0, k0 - math::kOneQ16);
        return static_cast<std::int64_t>(wide_div_s(num, wide_from_i64(k1)).lo);
    }

    case SdfNodeKind::Capsule: {
        const Vec3Mm pa{p.x - n.a.x, p.y - n.a.y, p.z - n.a.z};
        const Vec3Mm ba{n.b.x - n.a.x, n.b.y - n.a.y, n.b.z - n.a.z};
        const std::uint64_t m_cap =
            static_cast<std::uint64_t>(iabs64(pa.x)) | static_cast<std::uint64_t>(iabs64(pa.y)) |
            static_cast<std::uint64_t>(iabs64(pa.z)) | static_cast<std::uint64_t>(iabs64(ba.x)) |
            static_cast<std::uint64_t>(iabs64(ba.y)) | static_cast<std::uint64_t>(iabs64(ba.z));
        std::int64_t h_q16 = 0;
        if (m_cap <= 1'000'000ull) {
            const std::int64_t baba64 = ba.x * ba.x + ba.y * ba.y + ba.z * ba.z;
            if (baba64 > 0) {
                const std::int64_t paba64 = pa.x * ba.x + pa.y * ba.y + pa.z * ba.z;
                if (paba64 <= 0) {
                    h_q16 = 0LL;
                } else if (paba64 >= baba64) {
                    h_q16 = math::kOneQ16;
                } else {
                    h_q16 = (paba64 << 16) / baba64;
                }
            }
            const Vec3Mm closest{n.a.x + math::mul_q16_bounded(ba.x, h_q16), n.a.y + math::mul_q16_bounded(ba.y, h_q16),
                                 n.a.z + math::mul_q16_bounded(ba.z, h_q16)};
            const std::int64_t dr = n.p1_mm - n.p0_mm;
            const std::int64_t r =
                n.p0_mm + ((iabs64(dr) <= 100'000'000LL) ? math::mul_q16_bounded(dr, h_q16) : math::mul_q16(dr, h_q16));
            std::int64_t d = vec_len_mm(Vec3Mm{p.x - closest.x, p.y - closest.y, p.z - closest.z}) - r;
            if (n.has_local_floor) {
                const std::int64_t d_fl = n.floor_b_mm - n.floor_a_mm;
                const std::int64_t fl =
                    n.floor_a_mm +
                    ((iabs64(d_fl) <= 100'000'000LL) ? math::mul_q16_bounded(d_fl, h_q16) : math::mul_q16(d_fl, h_q16));
                d = std::max(d, fl - p.y);
            }
            return d;
        } else {
            const WideInt128 baba =
                wide_add(wide_add(wide_mul_i64(ba.x, ba.x), wide_mul_i64(ba.y, ba.y)), wide_mul_i64(ba.z, ba.z));
            if (!wide_is_zero(baba)) {
                const WideInt128 paba =
                    wide_add(wide_add(wide_mul_i64(pa.x, ba.x), wide_mul_i64(pa.y, ba.y)), wide_mul_i64(pa.z, ba.z));
                const WideInt128 num = wide_shl(paba, 16);
                h_q16 =
                    std::clamp<std::int64_t>(static_cast<std::int64_t>(wide_div_s(num, baba).lo), 0LL, math::kOneQ16);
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
    }

    case SdfNodeKind::Torus: {
        const std::int64_t dx = p.x - n.a.x;
        const std::int64_t dy = p.y - n.a.y;
        const std::int64_t dz = p.z - n.a.z;
        const std::int64_t rxz = hypot2_mm(dx, dz);
        const std::int64_t qx = rxz - n.p0_mm;
        const std::int64_t dist = hypot2_mm(qx, dy);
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
            d_rad = hypot2_mm(dx_h, dz_h);
        }
        const std::int64_t d_y = ay - n.p1_mm;
        const std::int64_t ox = std::max<std::int64_t>(d_rad, 0LL);
        const std::int64_t oy = std::max<std::int64_t>(d_y, 0LL);
        return hypot2_mm(ox, oy) + std::min<std::int64_t>(std::max(d_rad, d_y), 0LL);
    }

    case SdfNodeKind::Sweep:
        return eval_sweep(n, p, upper_bound_mm, pruned_count);

    case SdfNodeKind::Union: {
        // Exact conservative lower-bound pruning (§7.1, AP2-B16): evaluate closer child first, skip farther if LB >=
        // best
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
        // Short-circuit cheap Plane (scoped floor) child first; if db >= upper_bound_mm, max(da, db) >= upper_bound_mm!
        if (nodes_[n.child_b].kind == SdfNodeKind::Plane) {
            const std::int64_t db = eval_node(n.child_b, p, upper_bound_mm, warp_key, pruned_count);
            if (db >= upper_bound_mm) {
                if (pruned_count) ++(*pruned_count);
                return db;
            }
            const std::int64_t da = eval_node(n.child_a, p, upper_bound_mm, warp_key, pruned_count);
            return std::max(da, db);
        }
        const std::int64_t da = eval_node(n.child_a, p, upper_bound_mm, warp_key, pruned_count);
        if (da >= upper_bound_mm) {
            if (pruned_count) ++(*pruned_count);
            return da;
        }
        const std::int64_t db = eval_node(n.child_b, p, upper_bound_mm, warp_key, pruned_count);
        return std::max(da, db);
    }

    case SdfNodeKind::Subtract: {
        const std::int64_t lb_a = node_lower_bound_mm(n.child_a, p);
        if (lb_a >= upper_bound_mm) {
            if (pruned_count) ++(*pruned_count);
            return lb_a;
        }
        const std::int64_t da = eval_node(n.child_a, p, upper_bound_mm, warp_key, pruned_count);
        if (da >= upper_bound_mm) {
            if (pruned_count) ++(*pruned_count);
            return da;
        }
        const std::int64_t lb_b = node_lower_bound_mm(n.child_b, p);
        const std::int64_t neg_da = (da <= -1'000'000'000'000LL) ? 1'000'000'000'000LL : -da;
        if (lb_b >= neg_da) {
            if (pruned_count) ++(*pruned_count);
            return da;
        }
        const std::int64_t db = eval_node(n.child_b, p, neg_da, warp_key, pruned_count);
        return std::max(da, -db);
    }

    case SdfNodeKind::SmoothMin: {
        const std::int64_t lb_node = node_lower_bound_mm(id, p);
        if (lb_node >= upper_bound_mm) {
            if (pruned_count) ++(*pruned_count);
            return lb_node;
        }
        NodeId first = n.child_a;
        NodeId second = n.child_b;
        std::int64_t lb_first = node_lower_bound_mm(first, p);
        std::int64_t lb_second = node_lower_bound_mm(second, p);
        if (lb_second < lb_first) {
            std::swap(first, second);
            std::swap(lb_first, lb_second);
        }
        const std::int64_t da = eval_node(first, p, 1'000'000'000'000LL, warp_key, pruned_count);
        // Conservative pruning for SmoothMin: if lb_second >= da + k, smooth_min(da, db, k) == da identically
        if (lb_second >= da + n.p0_mm) {
            if (pruned_count) ++(*pruned_count);
            return da;
        }
        const std::int64_t second_ub =
            (da >= 900'000'000'000LL) ? 1'000'000'000'000LL : std::min<std::int64_t>(1'000'000'000'000LL, da + n.p0_mm);
        const std::int64_t db = eval_node(second, p, second_ub, warp_key, pruned_count);
        return smooth_min_mm(da, db, n.p0_mm);
    }

    case SdfNodeKind::SmoothMax: {
        std::int64_t lb_a = node_lower_bound_mm(n.child_a, p);
        std::int64_t lb_b = node_lower_bound_mm(n.child_b, p);
        if (lb_a >= upper_bound_mm || lb_b >= upper_bound_mm) {
            if (pruned_count) ++(*pruned_count);
            return std::max(lb_a, lb_b);
        }
        NodeId first = n.child_a;
        NodeId second = n.child_b;
        if (lb_b > lb_a) {
            std::swap(first, second);
        }
        const std::int64_t da = eval_node(first, p, upper_bound_mm, warp_key, pruned_count);
        if (da >= upper_bound_mm) {
            if (pruned_count) ++(*pruned_count);
            return da;
        }
        const std::int64_t db = eval_node(second, p, upper_bound_mm, warp_key, pruned_count);
        return smooth_max_mm(da, db, n.p0_mm);
    }

    case SdfNodeKind::ChamferMin: {
        std::int64_t lb_a = node_lower_bound_mm(n.child_a, p);
        std::int64_t lb_b = node_lower_bound_mm(n.child_b, p);
        const std::int64_t lb_ch = (lb_a <= -100'000'000'000LL || lb_b <= -100'000'000'000LL)
                                       ? -1'000'000'000'000LL
                                       : (math::mul_q16(lb_a + lb_b - n.p0_mm, 46341LL) - 1LL);
        const std::int64_t lb_node = std::min({lb_a, lb_b, lb_ch});
        if (lb_node >= upper_bound_mm) {
            if (pruned_count) ++(*pruned_count);
            return lb_node;
        }
        NodeId first = n.child_a;
        NodeId second = n.child_b;
        std::int64_t lb_first = lb_a;
        std::int64_t lb_second = lb_b;
        if (lb_second < lb_first) {
            std::swap(first, second);
            std::swap(lb_first, lb_second);
        }
        const std::int64_t da = eval_node(first, p, 1'000'000'000'000LL, warp_key, pruned_count);
        if (da > -100'000'000'000LL && lb_second > -100'000'000'000LL) {
            const std::int64_t ch_lb = math::mul_q16(da + lb_second - n.p0_mm, 46341LL);
            if (lb_second >= da && ch_lb >= da) {
                if (pruned_count) ++(*pruned_count);
                return da;
            }
            if (da >= upper_bound_mm && lb_second >= upper_bound_mm && ch_lb >= upper_bound_mm) {
                if (pruned_count) ++(*pruned_count);
                return std::min({da, lb_second, ch_lb});
            }
        }
        const std::int64_t db = eval_node(second, p, 1'000'000'000'000LL, warp_key, pruned_count);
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
        if (n.warp_step_q16 == math::kOneQ16) {
            return eval_node(n.child_a, wp, upper_bound_mm, warp_key, pruned_count);
        }
        const std::int64_t child_ub =
            (upper_bound_mm >= 100'000'000'000LL)
                ? upper_bound_mm
                : (static_cast<std::int64_t>(
                       wide_div_s(wide_shl(wide_from_i64(upper_bound_mm), 16), wide_from_i64(n.warp_step_q16)).lo) +
                   1LL);
        const std::int64_t d_child = eval_node(n.child_a, wp, child_ub, warp_key, pruned_count);
        return math::mul_q16(d_child, n.warp_step_q16);
    }
    }
    return -kSdfBackgroundSolidMm;
}

std::int64_t SdfGraph::lipschitz_bound_q16(NodeId root) const noexcept {
    if (root == kInvalidNode || root >= nodes_.size()) return math::kOneQ16;
    const SdfNode& n = nodes_[root];
    switch (n.kind) {
    case SdfNodeKind::Plane:
    case SdfNodeKind::Sphere:
    case SdfNodeKind::Box:
    case SdfNodeKind::Capsule:
    case SdfNodeKind::Torus:
    case SdfNodeKind::HexPrism:
        return math::kOneQ16;
    case SdfNodeKind::Ellipsoid: {
        const std::int64_t r_min = std::max<std::int64_t>(1LL, std::min({n.b.x, n.b.y, n.b.z}));
        const std::int64_t r_max = std::max({n.b.x, n.b.y, n.b.z});
        const std::int64_t ratio = (r_max << 16) / r_min;
        return std::clamp<std::int64_t>(ratio, math::kOneQ16, 4LL * math::kOneQ16);
    }
    case SdfNodeKind::Sweep:
        return (n.profile == PassageProfile::PhreaticTube || n.profile == PassageProfile::PitchShaft)
                   ? math::kOneQ16
                   : (2LL * math::kOneQ16);
    case SdfNodeKind::Union:
    case SdfNodeKind::Intersect:
    case SdfNodeKind::Subtract:
    case SdfNodeKind::SmoothMin:
    case SdfNodeKind::SmoothMax:
    case SdfNodeKind::ChamferMin:
        return std::max(lipschitz_bound_q16(n.child_a), lipschitz_bound_q16(n.child_b));
    case SdfNodeKind::Warp:
        return lipschitz_bound_q16(n.child_a);
    }
    return math::kOneQ16;
}

std::int64_t SdfGraph::lower_bound_mm(NodeId id, Vec3Mm p) const noexcept {
    if (id == kInvalidNode || id >= nodes_.size()) return -1'000'000'000'000LL;
    return node_lower_bound_mm(id, p);
}

std::int64_t SdfGraph::evaluate_mm(NodeId root, Vec3Mm p, const WorldKey* warp_key, std::uint64_t* pruned_count,
                                   std::int64_t initial_lower_bound_mm) const noexcept {
    if (root == kInvalidNode || root >= nodes_.size()) return kSdfBackgroundSolidMm;
    const std::int64_t internal_ub_mm =
        (initial_lower_bound_mm <= -1'000'000'000'000LL) ? 1'000'000'000'000LL : -initial_lower_bound_mm;
    if (pruned_count == nullptr && node_lower_bound_mm(root, p) >= internal_ub_mm) return -internal_ub_mm;
    return -eval_node(root, p, internal_ub_mm, warp_key, pruned_count);
}

} // namespace islwe::geometry
