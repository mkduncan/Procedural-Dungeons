#pragma once

#include "infinite_world.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/math/fixed_point.hpp"
#include "islwe/math/noise.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/rock_mechanics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace islwe::runtime::detail {

inline constexpr float kChunkM = 32.768f;
inline constexpr float kPiF = 3.14159265358979323846f;

// Cross-compiler bit-identical Q16.16 trig & exact IEEE-754 sqrt helpers (zero libm sin/cos/atan2/hypot drift)
inline float det_sin_f(float rad) noexcept {
    const auto q = static_cast<std::int64_t>(std::floor(static_cast<double>(rad) * 65536.0 + 0.5));
    return static_cast<float>(math::sin_q16(q)) * (1.0f / 65536.0f);
}
inline float det_cos_f(float rad) noexcept {
    const auto q = static_cast<std::int64_t>(std::floor(static_cast<double>(rad) * 65536.0 + 0.5));
    return static_cast<float>(math::cos_q16(q)) * (1.0f / 65536.0f);
}
inline float det_atan2_f(float y, float x) noexcept {
    const auto yq = static_cast<std::int64_t>(std::floor(static_cast<double>(y) * 65536.0 + 0.5));
    const auto xq = static_cast<std::int64_t>(std::floor(static_cast<double>(x) * 65536.0 + 0.5));
    return static_cast<float>(math::atan2_q16(yq, xq)) * (1.0f / 65536.0f);
}
inline float det_hypot_f(float a, float b) noexcept {
    return std::sqrt(a * a + b * b);
}
inline double det_hypot_d(double a, double b) noexcept {
    return std::sqrt(a * a + b * b);
}

inline float smin_f(float a, float b, float k) noexcept {
    if (k <= 1e-5f) return std::min(a, b);
    const float h = std::max(k - std::fabs(a - b), 0.0f) / k;
    return std::min(a, b) - h * h * k * 0.25f;
}

inline float wrap_angle_pi(float a) noexcept {
    constexpr float kTwoPi = 2.0f * kPiF;
    while (a > kPiF)
        a -= kTwoPi;
    while (a < -kPiF)
        a += kTwoPi;
    return a;
}

// WorldKey-keyed Philox4x32-10 deterministic 24-bit integer sample in [0, 16777215] (zero float threshold drift)
inline std::uint32_t keyed_u24(const WorldKey& wk, MacroCoord macro, std::int64_t cx, std::int64_t cy, std::int64_t cz,
                               std::uint32_t salt) noexcept {
    const std::int64_t gx = cx + macro.x * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const std::int64_t gy = cy + macro.y * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const std::int64_t gz = cz + macro.z * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const PhiloxKey pk{decode_u32_le(wk.data() + 0) ^ salt ^ 0x9E3779B9u,
                       decode_u32_le(wk.data() + 4) ^ (salt * 0x85EBCA6Bu)};
    const auto ux = static_cast<std::uint64_t>(gx);
    const auto uy = static_cast<std::uint64_t>(gy);
    const auto uz = static_cast<std::uint64_t>(gz);
    const PhiloxCounter ctr{
        static_cast<std::uint32_t>(ux), static_cast<std::uint32_t>(uy), static_cast<std::uint32_t>(uz),
        static_cast<std::uint32_t>((ux >> 32) ^ ((uy >> 32) * 0x27D4EB2Du) ^ ((uz >> 32) * 0x165667B1u))};
    const auto out = philox4x32_10(ctr, pk);
    return out[0] & 0x00FFFFFFu;
}

// WorldKey-keyed Philox4x32-10 deterministic unit random in [0, 1] (zero seedless hashes, AP1-B4)
inline float keyed_unit(const WorldKey& wk, MacroCoord macro, std::int64_t cx, std::int64_t cy, std::int64_t cz,
                        std::uint32_t salt) noexcept {
    return static_cast<float>(keyed_u24(wk, macro, cx, cy, cz, salt)) * (1.0f / 16777215.0f);
}

// Convert exact global mm coordinate relative to a specific chunk's origin into chunk-local float meters
inline std::array<float, 3> mm_to_chunk_local_f(Vec3Mm global_mm, ChunkCoord3D c) noexcept {
    return {static_cast<float>(global_mm.x - c.x * kChunkExtentMm) * 0.001f,
            static_cast<float>(global_mm.y - c.y * kChunkExtentMm) * 0.001f,
            static_cast<float>(global_mm.z - c.z * kChunkExtentMm) * 0.001f};
}

inline Vec3Mm chunk_local_f_to_mm(ChunkCoord3D c, float lx, float ly, float lz) noexcept {
    return Vec3Mm{c.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lx) * 1000.0)),
                  c.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(ly) * 1000.0)),
                  c.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lz) * 1000.0))};
}

inline float eval_capsule_f(const SdfCapsule3f& c, float wx, float wy, float wz, float& h_out) noexcept {
    const float pax = wx - c.ax, pay = wy - c.ay, paz = wz - c.az;
    const float bax = c.bx - c.ax, bay = c.by - c.ay, baz = c.bz - c.az;
    const float baba = bax * bax + bay * bay + baz * baz;
    const float h = (baba > 1e-6f) ? std::clamp((pax * bax + pay * bay + paz * baz) / baba, 0.0f, 1.0f) : 0.0f;
    h_out = h;
    const float dx = pax - bax * h;
    const float dy = pay - bay * h;
    const float dz = paz - baz * h;
    const float r = c.ra + (c.rb - c.ra) * h;
    if (c.is_arch_vault) {
        const float horiz = std::sqrt(dx * dx + dz * dz);
        const float arch_y = (dy > 0.0f) ? (dy * 0.84f) : (dy * 1.10f);
        return std::sqrt(horiz * horiz + arch_y * arch_y) - r;
    }
    return std::sqrt(dx * dx + dy * dy + dz * dz) - r;
}

inline float eval_ellipsoid_f(float wx, float wy, float wz, float cx, float cy, float cz, float rx, float ry,
                              float rz) noexcept {
    const float irx = 1.0f / std::max(rx, 1.0f);
    const float iry = 1.0f / std::max(ry, 1.0f);
    const float irz = 1.0f / std::max(rz, 1.0f);
    const float dx = (wx - cx) * irx;
    const float dy = (wy - cy) * iry;
    const float dz = (wz - cz) * irz;
    const float k0 = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (k0 < 1e-5f) return -std::min({rx, ry, rz});
    const float gx = dx * irx, gy = dy * iry, gz = dz * irz;
    const float k1 = std::max(std::sqrt(gx * gx + gy * gy + gz * gz), 1e-5f);
    return k0 * (k0 - 1.0f) / k1;
}

inline float eval_box_f(float wx, float wy, float wz, float cx, float cy, float cz, float hx, float hy,
                        float hz) noexcept {
    const float qx = std::fabs(wx - cx) - hx;
    const float qy = std::fabs(wy - cy) - hy;
    const float qz = std::fabs(wz - cz) - hz;
    const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f), oz = std::max(qz, 0.0f);
    return std::sqrt(ox * ox + oy * oy + oz * oz) + std::min(std::max({qx, qy, qz}), 0.0f);
}

inline float eval_collider_f(const SolidCollider3f& c, float lx, float ly, float lz) noexcept {
    if (c.shape == ColliderShape::CylinderY) {
        const float dx = lx - c.lx, dz = lz - c.lz;
        const float qh = std::sqrt(dx * dx + dz * dz) - c.hx;
        const float qv = std::fabs(ly - c.ly) - c.hy;
        const float oh = std::max(qh, 0.0f), ov = std::max(qv, 0.0f);
        return std::sqrt(oh * oh + ov * ov) + std::min(std::max(qh, qv), 0.0f);
    }
    if (c.shape == ColliderShape::Sphere) {
        const float dx = lx - c.lx, dy = ly - c.ly, dz = lz - c.lz;
        return std::sqrt(dx * dx + dy * dy + dz * dz) - c.hx;
    }
    return eval_box_f(lx, ly, lz, c.lx, c.ly, c.lz, c.hx, c.hy, c.hz);
}

// All ChunkPlan geometric evaluators operate strictly in chunk-local meters relative to p.coord!
inline float eval_chamber_shell_local(const ChunkPlan& p, float lx, float ly, float lz) noexcept {
    float d = 0.0f;
    if (p.archetype == ChunkArchetype::AncientDungeon) {
        const float bx =
            eval_box_f(lx, ly, lz, p.hub_lx, p.floor_ly + 2.6f, p.hub_lz, p.hub_rx * 0.78f, 3.0f, p.hub_rz * 0.78f);
        const float dome = eval_ellipsoid_f(lx, ly, lz, p.hub_lx, p.floor_ly + 4.4f, p.hub_lz, p.hub_rx * 0.86f, 5.2f,
                                            p.hub_rz * 0.86f);
        d = smin_f(bx, dome, 0.85f);
    } else if (p.archetype == ChunkArchetype::DelverMine) {
        const float box =
            eval_box_f(lx, ly, lz, p.hub_lx, p.floor_ly + 2.4f, p.hub_lz, p.hub_rx * 0.82f, 2.8f, p.hub_rz * 0.72f);
        const float arch = eval_ellipsoid_f(lx, ly, lz, p.hub_lx, p.floor_ly + 4.0f, p.hub_lz, p.hub_rx * 0.88f, 4.6f,
                                            p.hub_rz * 0.80f);
        d = smin_f(box, arch, 1.1f);
    } else if (p.archetype == ChunkArchetype::SubterraneanSettlement) {
        const float plaza = eval_box_f(lx, ly, lz, p.hub_lx, p.floor_ly + 3.6f, p.hub_lz, 12.4f, 4.0f, 12.4f);
        const float dome = eval_ellipsoid_f(lx, ly, lz, p.hub_lx, p.floor_ly + 5.8f, p.hub_lz, 13.8f, 7.0f, 13.8f);
        d = smin_f(plaza, dome, 1.25f);
    } else {
        d = eval_ellipsoid_f(lx, ly, lz, p.hub_lx, p.hub_ly, p.hub_lz, p.hub_rx, p.hub_ry, p.hub_rz);
        for (const auto& lobe : p.secondary_lobes) {
            if (!lobe.bounds.contains(lx, ly, lz)) continue;
            const float dl = eval_ellipsoid_f(lx, ly, lz, lobe.cx, lobe.cy, lobe.cz, lobe.rx, lobe.ry, lobe.rz);
            d = smin_f(d, dl, 2.2f);
        }
    }
    if (p.has_secret_vault) {
        const float d_sv = eval_box_f(lx, ly, lz, p.secret_vault_lx, p.secret_vault_ly, p.secret_vault_lz,
                                      p.secret_vault_r, 1.95f, p.secret_vault_r);
        d = std::min(d, d_sv);
    }
    return d;
}

inline float eval_chamber_floor_ly(const ChunkPlan& nb, float lx, float lz) noexcept {
    float y_fl = nb.floor_ly;
    if (!nb.has_water) return y_fl;

    if (nb.archetype == ChunkArchetype::SubterraneanSettlement) {
        const float abs_dz = std::fabs(lz - nb.hub_lz);
        constexpr float kBankInner = 1.55f;
        constexpr float kBankOuter = 2.35f;
        if (abs_dz < kBankOuter) {
            const float t = 1.0f - std::clamp((abs_dz - kBankInner) / (kBankOuter - kBankInner), 0.0f, 1.0f);
            const float smooth = t * t * (3.0f - 2.0f * t);
            y_fl -= 1.36f * smooth;
        }
        if (nb.portal_down) {
            const float sx = lx - nb.down_shaft_lx, sz = lz - nb.down_shaft_lz;
            const float sd = std::sqrt(sx * sx + sz * sz);
            const float r0 = nb.down_shaft_r + 0.10f;
            const float r1 = nb.down_shaft_r + 2.35f;
            if (sd < r1) {
                const float t = 1.0f - std::clamp((sd - r0) / std::max(r1 - r0, 0.2f), 0.0f, 1.0f);
                const float lip_y = nb.water_ly - 0.16f;
                y_fl = std::max(y_fl,
                                (nb.floor_ly - 0.85f) + (lip_y - (nb.floor_ly - 0.85f)) * (t * t * (3.0f - 2.0f * t)));
            }
        }
        return y_fl;
    }

    const float dx = lx - nb.hub_lx;
    const float dz = lz - nb.hub_lz;
    const float r_norm2 = (dx * dx) / std::max(nb.hub_rx * nb.hub_rx * 0.56f, 4.0f) +
                          (dz * dz) / std::max(nb.hub_rz * nb.hub_rz * 0.56f, 4.0f);
    const float bowl = std::clamp((1.0f - r_norm2) * 1.85f, 0.0f, 1.0f);
    y_fl -= 1.38f * (bowl * bowl * (3.0f - 2.0f * bowl));

    if (nb.portal_up) {
        const float ux = lx - nb.up_shaft_lx, uz = lz - nb.up_shaft_lz;
        const float ud2 = ux * ux + uz * uz;
        const float shoal_r = nb.up_shaft_r + 1.35f;
        if (ud2 < shoal_r * shoal_r) {
            const float st = 1.0f - std::sqrt(ud2) / shoal_r;
            const float shoal_y = nb.floor_ly + 0.22f;
            y_fl = y_fl + (shoal_y - y_fl) * std::clamp(st * 1.9f, 0.0f, 1.0f);
        }
    }

    if (nb.portal_down) {
        const float sx = lx - nb.down_shaft_lx, sz = lz - nb.down_shaft_lz;
        const float sd = std::sqrt(sx * sx + sz * sz);
        const float r0 = nb.down_shaft_r + 0.10f;
        const float r1 = nb.down_shaft_r + 2.45f;
        if (sd < r1) {
            const float t = 1.0f - std::clamp((sd - r0) / std::max(r1 - r0, 0.2f), 0.0f, 1.0f);
            const float lip_y = nb.floor_ly + 0.24f;
            y_fl = std::max(y_fl, nb.floor_ly - 0.45f + (lip_y - (nb.floor_ly - 0.45f)) * (t * t * (3.0f - 2.0f * t)));
        }
    }
    return y_fl;
}

// WorldKey-keyed integer-millimetre geological rock relief (zero float coordinate drift at cx=30,000, AP1-B4, AP2-B8)
inline float rock_geological_relief_mm(const WorldKey& wk, MacroCoord macro, Vec3Mm p_mm,
                                       std::uint16_t mat_id) noexcept {
    const Vec3Mm w_mm{p_mm.x + macro.x * kMacroExtentMm, p_mm.y + macro.y * kMacroExtentMm,
                      p_mm.z + macro.z * kMacroExtentMm};
    const auto g1 = math::grad_noise3_q16(wk, 101u, w_mm, 7142LL);
    const float n1 = static_cast<float>(g1.value_q16) * (1.0f / 65536.0f);
    // Domain-warp octave 2 using analytical gradient derivatives from octave 1 (AP1-D2)
    const Vec3Mm w2_mm{w_mm.x + math::mul_q16(g1.dx_q16, 480LL) + math::mul_q16(g1.value_q16, 2200LL),
                       w_mm.y + math::mul_q16(g1.dy_q16, 360LL),
                       w_mm.z + math::mul_q16(g1.dz_q16, 480LL) - math::mul_q16(g1.value_q16, 1900LL)};
    const std::int64_t n2_q = math::value_noise3_q16(wk, 202u, w2_mm, 3226LL);
    const float n2 = static_cast<float>(n2_q) * (1.0f / 65536.0f);

    if (mat_id == 1) {
        return n1 * 0.10f + n2 * 0.05f;
    }
    const float ridge = 1.0f - std::fabs(n2);
    // Exact modulo-wrapped Q16.16 strata phase (precision-invariant for any int64_t mm!)
    const std::int64_t horiz_phase = (floor_mod(w_mm.x, 78'540LL) * 80LL + floor_mod(w_mm.z, 69'813LL) * 90LL) / 1000LL;
    const std::int64_t horiz_q = (horiz_phase * 65536LL) / 1000LL;
    const std::int64_t warp_q = math::mul_q16(math::sin_q16(horiz_q), 78643LL);  // * 1.2
    const std::int64_t y_q = (floor_mod(w_mm.y, 100'000LL) * 108134LL) / 1000LL; // 1.65 rad/m
    const float strata =
        static_cast<float>(math::sin_q16(y_q + math::mul_q16(g1.value_q16, 121242LL) + warp_q)) * (1.0f / 65536.0f);
    if (mat_id == 7) {
        return n1 * 0.40f + (ridge - 0.55f) * 0.48f + strata * 0.20f;
    }
    const std::int64_t shelf_y_q = (floor_mod(w_mm.y, 100'000LL) * 47186LL) / 1000LL; // 0.72 rad/m
    const float shelf =
        static_cast<float>(math::sin_q16(shelf_y_q + math::mul_q16(g1.value_q16, 58982LL))) * (0.22f / 65536.0f);
    return n1 * 0.44f + (ridge - 0.50f) * 0.42f + strata * 0.24f + shelf;
}

// =============================================================================
// ONE Unified World SDF Evaluator (Shared by BOTH Surface Nets Meshing & Collision, AP2-B5/B8)
// Evaluates every neighbor ChunkPlan in exact chunk-local coordinates (rel_mm = p_mm - nb->coord*32768)
// INCLUDING SdfGraph CSG nodes and WorldKey-keyed integer-mm rock relief.
// =============================================================================
struct ChunkEvalAccelerator {
    struct TaggedCapsule {
        ChunkCoord3D owner{};
        SdfCapsule3f cap;
        std::uint16_t mat_id{0};
    };
    struct TaggedCsg {
        ChunkCoord3D owner{};
        const geometry::SdfGraph* graph{nullptr};
        geometry::SdfGraph::NodeId root{geometry::SdfGraph::kInvalidNode};
        AabbMm bounds_mm{};
        std::uint16_t mat_id{0};
    };

    WorldKey world_key_{};
    MacroCoord macro_shift_{};
    std::vector<const ChunkPlan*> chambers;
    std::vector<TaggedCapsule> horiz;
    std::vector<TaggedCapsule> sloped_ramps;
    std::vector<TaggedCapsule> all_ramps;
    std::vector<TaggedCapsule> shafts;
    std::vector<TaggedCsg> csgs;
    bool uniform_mat{true};
    std::uint16_t single_mat_id{0};

    static AabbMm local_aabb_to_global_mm(ChunkCoord3D c, const Aabb3f& b) noexcept {
        return AabbMm{
            Vec3Mm{c.x * kChunkExtentMm + static_cast<std::int64_t>(std::floor(static_cast<double>(b.min_x) * 1000.0)),
                   c.y * kChunkExtentMm + static_cast<std::int64_t>(std::floor(static_cast<double>(b.min_y) * 1000.0)),
                   c.z * kChunkExtentMm + static_cast<std::int64_t>(std::floor(static_cast<double>(b.min_z) * 1000.0))},
            Vec3Mm{c.x * kChunkExtentMm + static_cast<std::int64_t>(std::ceil(static_cast<double>(b.max_x) * 1000.0)),
                   c.y * kChunkExtentMm + static_cast<std::int64_t>(std::ceil(static_cast<double>(b.max_y) * 1000.0)),
                   c.z * kChunkExtentMm + static_cast<std::int64_t>(std::ceil(static_cast<double>(b.max_z) * 1000.0))}};
    }

    void build(const WorldKey& wk, MacroCoord macro, const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
               const AabbMm& domain_mm) {
        world_key_ = wk;
        macro_shift_ = macro;
        chambers.clear();
        horiz.clear();
        sloped_ramps.clear();
        all_ramps.clear();
        shafts.clear();
        csgs.clear();
        chambers.reserve(8);
        horiz.reserve(16);
        sloped_ramps.reserve(24);
        all_ramps.reserve(28);
        shafts.reserve(8);
        csgs.reserve(4);
        bool first_m = true;
        uniform_mat = true;
        for (const auto& nb : neighbors) {
            if (!nb) continue;
            if (!local_aabb_to_global_mm(nb->coord, nb->expanded_bounds_3d).intersects(domain_mm)) continue;
            if (first_m) {
                single_mat_id = nb->primary_mat_id;
                first_m = false;
            } else if (nb->primary_mat_id != single_mat_id) {
                uniform_mat = false;
            }
            chambers.push_back(nb.get());
            for (const auto& c : nb->horiz_capsules) {
                if (local_aabb_to_global_mm(nb->coord, c.bounds).intersects(domain_mm)) {
                    horiz.push_back({nb->coord, c, nb->primary_mat_id});
                }
            }
            for (const auto& r : nb->spiral_ramps) {
                if (local_aabb_to_global_mm(nb->coord, r.bounds).intersects(domain_mm)) {
                    all_ramps.push_back({nb->coord, r, nb->primary_mat_id});
                    if (r.has_floor && std::fabs(r.floor_b - r.floor_a) > 0.05f) {
                        sloped_ramps.push_back({nb->coord, r, nb->primary_mat_id});
                    }
                }
            }
            for (const auto& s : nb->vertical_shafts) {
                if (local_aabb_to_global_mm(nb->coord, s.bounds).intersects(domain_mm)) {
                    shafts.push_back({nb->coord, s, nb->primary_mat_id});
                }
            }
            if (nb->csg_graph && nb->csg_root != geometry::SdfGraph::kInvalidNode) {
                const AabbMm csg_g{Vec3Mm{nb->coord.x * kChunkExtentMm + nb->csg_bounds_mm.min.x,
                                          nb->coord.y * kChunkExtentMm + nb->csg_bounds_mm.min.y,
                                          nb->coord.z * kChunkExtentMm + nb->csg_bounds_mm.min.z},
                                   Vec3Mm{nb->coord.x * kChunkExtentMm + nb->csg_bounds_mm.max.x,
                                          nb->coord.y * kChunkExtentMm + nb->csg_bounds_mm.max.y,
                                          nb->coord.z * kChunkExtentMm + nb->csg_bounds_mm.max.z}};
                if (csg_g.intersects(domain_mm)) {
                    csgs.push_back(
                        {nb->coord, nb->csg_graph.get(), nb->csg_root, nb->csg_bounds_mm, nb->primary_mat_id});
                }
            }
        }
    }

    // Single authoritative chunk-relative evaluator (used identically for meshing and collision)
    [[nodiscard]] static float eval_plans_mm(const WorldKey& wk, MacroCoord macro, Vec3Mm p_mm,
                                             const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                             std::uint16_t* mat_id_out = nullptr) noexcept {
        float d_void = +16.384f;
        std::uint16_t best_mat = 0;
        float near_floor_damp = 1.0f;

        for (const auto& nb : neighbors) {
            if (!nb) continue;
            const auto lp = mm_to_chunk_local_f(p_mm, nb->coord);
            const float lx = lp[0], ly = lp[1], lz = lp[2];
            if (!nb->expanded_bounds_3d.contains(lx, ly, lz)) continue;

            float d_ch = eval_chamber_shell_local(*nb, lx, ly, lz);
            const float y_fl = eval_chamber_floor_ly(*nb, lx, lz);
            const float d_fl = y_fl - ly;
            if (d_fl > d_ch - 0.6f && d_ch < 1.2f) {
                near_floor_damp = std::min(near_floor_damp, 0.22f);
            }
            if (nb->has_secret_vault) {
                const float svdx = lx - nb->secret_vault_lx, svdz = lz - nb->secret_vault_lz;
                if (svdx * svdx + svdz * svdz < (nb->secret_vault_r + 1.5f) * (nb->secret_vault_r + 1.5f)) {
                    near_floor_damp = std::min(near_floor_damp, 0.08f);
                }
            }
            if (nb->has_water && nb->portal_down) {
                const float fdx = lx - nb->down_shaft_lx, fdz = lz - nb->down_shaft_lz;
                if (fdx * fdx + fdz * fdz < (nb->down_shaft_r + 2.4f) * (nb->down_shaft_r + 2.4f)) {
                    near_floor_damp = std::min(near_floor_damp, 0.05f);
                }
            }
            if (nb->has_water && nb->portal_up) {
                const float fdx = lx - nb->up_shaft_lx, fdz = lz - nb->up_shaft_lz;
                if (fdx * fdx + fdz * fdz < (nb->up_shaft_r + 1.8f) * (nb->up_shaft_r + 1.8f)) {
                    near_floor_damp = std::min(near_floor_damp, 0.05f);
                }
            }
            d_ch = std::max(d_ch, d_fl);
            if (d_ch < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, d_ch, 1.15f);
        }

        for (const auto& nb : neighbors) {
            if (!nb) continue;
            const auto lp = mm_to_chunk_local_f(p_mm, nb->coord);
            const float lx = lp[0], ly = lp[1], lz = lp[2];
            if (!nb->expanded_bounds_3d.contains(lx, ly, lz)) continue;
            for (const SdfCapsule3f& cap : nb->horiz_capsules) {
                if (!cap.bounds.contains(lx, ly, lz)) continue;
                float h_param = 0.0f;
                float dc = eval_capsule_f(cap, lx, ly, lz, h_param);
                if (cap.has_floor) {
                    const float cap_fl = cap.floor_a + (cap.floor_b - cap.floor_a) * h_param;
                    const float cfl_d = cap_fl - ly;
                    if (cfl_d > dc - 0.6f && dc < 1.2f) near_floor_damp = std::min(near_floor_damp, 0.18f);
                    dc = std::max(dc, cfl_d);
                }
                if (dc < d_void) best_mat = nb->primary_mat_id;
                d_void = smin_f(d_void, dc, 1.05f);
            }
        }

        for (const auto& nb : neighbors) {
            if (!nb) continue;
            const auto lp = mm_to_chunk_local_f(p_mm, nb->coord);
            const float lx = lp[0], ly = lp[1], lz = lp[2];
            if (!nb->expanded_bounds_3d.contains(lx, ly, lz)) continue;
            for (const SdfCapsule3f& ramp : nb->spiral_ramps) {
                if (!ramp.has_floor || std::fabs(ramp.floor_b - ramp.floor_a) <= 0.05f) continue;
                if (!ramp.bounds.contains(lx, ly, lz)) continue;
                const float bax = ramp.bx - ramp.ax, baz = ramp.bz - ramp.az;
                const float seg_len = std::sqrt(bax * bax + baz * baz);
                if (seg_len <= 1e-3f) continue;
                const float tx = bax / seg_len, tz = baz / seg_len;
                const float pax = lx - ramp.ax, paz = lz - ramp.az;
                const float along = pax * tx + paz * tz;
                const float perp = std::fabs(pax * (-tz) + paz * tx);
                const float h2 = std::clamp(along / seg_len, 0.0f, 1.0f);
                const float rfl = ramp.floor_a + (ramp.floor_b - ramp.floor_a) * h2;
                const float r_use = ramp.ra + (ramp.rb - ramp.ra) * h2;
                const float qa = std::fabs(along - seg_len * 0.5f) - (seg_len * 0.5f + 0.45f);
                const float qp = perp - (r_use * 0.94f);
                const float qv = std::fabs(ly - (rfl - 0.72f)) - 0.72f;
                const float oa = std::max(qa, 0.0f), op = std::max(qp, 0.0f), ov = std::max(qv, 0.0f);
                const float d_deck = std::sqrt(oa * oa + op * op + ov * ov) + std::min(std::max({qa, qp, qv}), 0.0f);
                if (-d_deck > d_void) {
                    best_mat = nb->primary_mat_id;
                    d_void = -d_deck;
                }
                if (std::fabs(d_deck) < 0.60f) near_floor_damp = std::min(near_floor_damp, 0.10f);
            }
        }

        for (const auto& nb : neighbors) {
            if (!nb) continue;
            const auto lp = mm_to_chunk_local_f(p_mm, nb->coord);
            const float lx = lp[0], ly = lp[1], lz = lp[2];
            if (!nb->expanded_bounds_3d.contains(lx, ly, lz)) continue;
            for (const SdfCapsule3f& ramp : nb->spiral_ramps) {
                if (!ramp.bounds.contains(lx, ly, lz)) continue;
                float h_param = 0.0f;
                float dr = eval_capsule_f(ramp, lx, ly, lz, h_param);
                if (ramp.has_floor) {
                    const float rfl = ramp.floor_a + (ramp.floor_b - ramp.floor_a) * h_param;
                    const float rfl_d = rfl - ly;
                    if (rfl_d > dr - 0.7f && dr < 1.2f) near_floor_damp = std::min(near_floor_damp, 0.10f);
                    dr = std::max(dr, rfl_d);
                }
                if (dr < d_void) best_mat = nb->primary_mat_id;
                d_void = smin_f(d_void, dr, 0.50f);
            }
        }

        for (const auto& nb : neighbors) {
            if (!nb) continue;
            const auto lp = mm_to_chunk_local_f(p_mm, nb->coord);
            const float lx = lp[0], ly = lp[1], lz = lp[2];
            if (!nb->expanded_bounds_3d.contains(lx, ly, lz)) continue;
            for (const SdfCapsule3f& shaft : nb->vertical_shafts) {
                if (!shaft.bounds.contains(lx, ly, lz)) continue;
                float h_unused = 0.0f;
                const float ds = eval_capsule_f(shaft, lx, ly, lz, h_unused);
                if (ds < d_void) best_mat = nb->primary_mat_id;
                d_void = smin_f(d_void, ds, 0.75f);
            }
            if (nb->csg_graph && nb->csg_root != geometry::SdfGraph::kInvalidNode) {
                const Vec3Mm rel_mm{p_mm.x - nb->coord.x * kChunkExtentMm, p_mm.y - nb->coord.y * kChunkExtentMm,
                                    p_mm.z - nb->coord.z * kChunkExtentMm};
                if (nb->csg_bounds_mm.contains(rel_mm)) {
                    const std::int64_t ub_mm =
                        static_cast<std::int64_t>(std::ceil(static_cast<double>(d_void) * 1000.0)) + 2LL;
                    const float d_csg =
                        static_cast<float>(nb->csg_graph->evaluate_mm(nb->csg_root, rel_mm, &wk, nullptr, ub_mm)) *
                        0.001f;
                    if (d_csg < d_void) best_mat = nb->primary_mat_id;
                    d_void = std::min(d_void, d_csg);
                }
            }
        }

        if (mat_id_out) *mat_id_out = best_mat;
        if (d_void > 2.8f || d_void < -3.4f) return d_void;
        return d_void + rock_geological_relief_mm(wk, macro, p_mm, best_mat) * near_floor_damp;
    }

    [[nodiscard]] float eval_mm(Vec3Mm p_mm, std::uint16_t* mat_id_out = nullptr) const noexcept {
        float d_void = +16.384f;
        std::uint16_t best_mat = 0;
        float near_floor_damp = 1.0f;

        for (const ChunkPlan* nb : chambers) {
            const auto lp = mm_to_chunk_local_f(p_mm, nb->coord);
            const float lx = lp[0], ly = lp[1], lz = lp[2];
            if (!nb->expanded_bounds_3d.contains(lx, ly, lz)) continue;
            float d_ch = eval_chamber_shell_local(*nb, lx, ly, lz);
            const float y_fl = eval_chamber_floor_ly(*nb, lx, lz);
            const float d_fl = y_fl - ly;
            if (d_fl > d_ch - 0.6f && d_ch < 1.2f) {
                near_floor_damp = std::min(near_floor_damp, 0.22f);
            }
            if (nb->has_secret_vault) {
                const float svdx = lx - nb->secret_vault_lx, svdz = lz - nb->secret_vault_lz;
                if (svdx * svdx + svdz * svdz < (nb->secret_vault_r + 1.5f) * (nb->secret_vault_r + 1.5f)) {
                    near_floor_damp = std::min(near_floor_damp, 0.08f);
                }
            }
            if (nb->has_water && nb->portal_down) {
                const float fdx = lx - nb->down_shaft_lx, fdz = lz - nb->down_shaft_lz;
                if (fdx * fdx + fdz * fdz < (nb->down_shaft_r + 2.4f) * (nb->down_shaft_r + 2.4f)) {
                    near_floor_damp = std::min(near_floor_damp, 0.05f);
                }
            }
            if (nb->has_water && nb->portal_up) {
                const float fdx = lx - nb->up_shaft_lx, fdz = lz - nb->up_shaft_lz;
                if (fdx * fdx + fdz * fdz < (nb->up_shaft_r + 1.8f) * (nb->up_shaft_r + 1.8f)) {
                    near_floor_damp = std::min(near_floor_damp, 0.05f);
                }
            }
            d_ch = std::max(d_ch, d_fl);
            if (d_ch < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, d_ch, 1.15f);
        }

        for (const auto& tc : horiz) {
            const auto lp = mm_to_chunk_local_f(p_mm, tc.owner);
            const float lx = lp[0], ly = lp[1], lz = lp[2];
            if (!tc.cap.bounds.contains(lx, ly, lz)) continue;
            float h_param = 0.0f;
            float dc = eval_capsule_f(tc.cap, lx, ly, lz, h_param);
            if (tc.cap.has_floor) {
                const float cap_fl = tc.cap.floor_a + (tc.cap.floor_b - tc.cap.floor_a) * h_param;
                const float cfl_d = cap_fl - ly;
                if (cfl_d > dc - 0.6f && dc < 1.2f) near_floor_damp = std::min(near_floor_damp, 0.18f);
                dc = std::max(dc, cfl_d);
            }
            if (dc < d_void) best_mat = tc.mat_id;
            d_void = smin_f(d_void, dc, 1.05f);
        }

        for (const auto& tr : sloped_ramps) {
            const auto lp = mm_to_chunk_local_f(p_mm, tr.owner);
            const float lx = lp[0], ly = lp[1], lz = lp[2];
            const auto& ramp = tr.cap;
            if (!ramp.bounds.contains(lx, ly, lz)) continue;
            const float bax = ramp.bx - ramp.ax, baz = ramp.bz - ramp.az;
            const float seg_len = std::sqrt(bax * bax + baz * baz);
            if (seg_len <= 1e-3f) continue;
            const float tx = bax / seg_len, tz = baz / seg_len;
            const float pax = lx - ramp.ax, paz = lz - ramp.az;
            const float along = pax * tx + paz * tz;
            const float perp = std::fabs(pax * (-tz) + paz * tx);
            const float h2 = std::clamp(along / seg_len, 0.0f, 1.0f);
            const float rfl = ramp.floor_a + (ramp.floor_b - ramp.floor_a) * h2;
            const float r_use = ramp.ra + (ramp.rb - ramp.ra) * h2;
            const float qa = std::fabs(along - seg_len * 0.5f) - (seg_len * 0.5f + 0.45f);
            const float qp = perp - (r_use * 0.94f);
            const float qv = std::fabs(ly - (rfl - 0.72f)) - 0.72f;
            const float oa = std::max(qa, 0.0f), op = std::max(qp, 0.0f), ov = std::max(qv, 0.0f);
            const float d_deck = std::sqrt(oa * oa + op * op + ov * ov) + std::min(std::max({qa, qp, qv}), 0.0f);
            if (-d_deck > d_void) {
                best_mat = tr.mat_id;
                d_void = -d_deck;
            }
            if (std::fabs(d_deck) < 0.60f) near_floor_damp = std::min(near_floor_damp, 0.10f);
        }

        for (const auto& tr : all_ramps) {
            const auto lp = mm_to_chunk_local_f(p_mm, tr.owner);
            const float lx = lp[0], ly = lp[1], lz = lp[2];
            const auto& ramp = tr.cap;
            if (!ramp.bounds.contains(lx, ly, lz)) continue;
            float h_param = 0.0f;
            float dr = eval_capsule_f(ramp, lx, ly, lz, h_param);
            if (ramp.has_floor) {
                const float rfl = ramp.floor_a + (ramp.floor_b - ramp.floor_a) * h_param;
                const float rfl_d = rfl - ly;
                if (rfl_d > dr - 0.7f && dr < 1.2f) near_floor_damp = std::min(near_floor_damp, 0.10f);
                dr = std::max(dr, rfl_d);
            }
            if (dr < d_void) best_mat = tr.mat_id;
            d_void = smin_f(d_void, dr, 0.50f);
        }

        for (const auto& ts : shafts) {
            const auto lp = mm_to_chunk_local_f(p_mm, ts.owner);
            const float lx = lp[0], ly = lp[1], lz = lp[2];
            if (!ts.cap.bounds.contains(lx, ly, lz)) continue;
            float h_unused = 0.0f;
            const float ds = eval_capsule_f(ts.cap, lx, ly, lz, h_unused);
            if (ds < d_void) best_mat = ts.mat_id;
            d_void = smin_f(d_void, ds, 0.75f);
        }

        for (const auto& tc : csgs) {
            const Vec3Mm rel_mm{p_mm.x - tc.owner.x * kChunkExtentMm, p_mm.y - tc.owner.y * kChunkExtentMm,
                                p_mm.z - tc.owner.z * kChunkExtentMm};
            if (!tc.bounds_mm.contains(rel_mm)) continue;
            const std::int64_t ub_mm = static_cast<std::int64_t>(std::ceil(static_cast<double>(d_void) * 1000.0)) + 2LL;
            const float d_csg =
                static_cast<float>(tc.graph->evaluate_mm(tc.root, rel_mm, &world_key_, nullptr, ub_mm)) * 0.001f;
            if (d_csg < d_void) best_mat = tc.mat_id;
            d_void = std::min(d_void, d_csg);
        }

        if (mat_id_out) *mat_id_out = best_mat;
        if (d_void > 2.8f || d_void < -3.4f) return d_void;
        return d_void + rock_geological_relief_mm(world_key_, macro_shift_, p_mm, best_mat) * near_floor_damp;
    }
};

} // namespace islwe::runtime::detail
