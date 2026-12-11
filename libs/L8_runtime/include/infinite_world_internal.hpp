#pragma once

#include "infinite_world.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/math/fixed_point.hpp"
#include "islwe/math/noise.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/rock_mechanics.hpp"

#include <algorithm>
#include <array>
#include <bit>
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

inline double smin_d(double a, double b, double k) noexcept {
    if (k <= 1e-9) return std::min(a, b);
    const double h = std::max(k - std::fabs(a - b), 0.0) / k;
    return std::min(a, b) - h * h * k * 0.25;
}

inline double smax_d(double a, double b, double k) noexcept {
    return -smin_d(-a, -b, k);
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

// Convert exact global mm coordinate relative to a specific chunk's origin into chunk-local binary64/float meters
inline std::array<double, 3> mm_to_chunk_local_d(Vec3Mm global_mm, ChunkCoord3D c) noexcept {
    return {static_cast<double>(global_mm.x - c.x * kChunkExtentMm) * 0.001,
            static_cast<double>(global_mm.y - c.y * kChunkExtentMm) * 0.001,
            static_cast<double>(global_mm.z - c.z * kChunkExtentMm) * 0.001};
}

inline std::array<float, 3> mm_to_chunk_local_f(Vec3Mm global_mm, ChunkCoord3D c) noexcept {
    return {static_cast<float>(global_mm.x - c.x * kChunkExtentMm) * 0.001f,
            static_cast<float>(global_mm.y - c.y * kChunkExtentMm) * 0.001f,
            static_cast<float>(global_mm.z - c.z * kChunkExtentMm) * 0.001f};
}

inline bool aabb3f_contains_d(const Aabb3f& b, double x, double y, double z) noexcept {
    return x >= static_cast<double>(b.min_x) && x <= static_cast<double>(b.max_x) &&
           y >= static_cast<double>(b.min_y) && y <= static_cast<double>(b.max_y) &&
           z >= static_cast<double>(b.min_z) && z <= static_cast<double>(b.max_z);
}

inline Vec3Mm chunk_local_f_to_mm(ChunkCoord3D c, float lx, float ly, float lz) noexcept {
    return Vec3Mm{c.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lx) * 1000.0)),
                  c.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(ly) * 1000.0)),
                  c.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lz) * 1000.0))};
}

inline double eval_capsule_d(const SdfCapsule3f& c, double wx, double wy, double wz, double& h_out) noexcept {
    const double ax = static_cast<double>(c.ax), ay = static_cast<double>(c.ay), az = static_cast<double>(c.az);
    const double bx = static_cast<double>(c.bx), by = static_cast<double>(c.by), bz = static_cast<double>(c.bz);
    const double pax = wx - ax, pay = wy - ay, paz = wz - az;
    const double bax = bx - ax, bay = by - ay, baz = bz - az;
    const double baba = bax * bax + bay * bay + baz * baz;
    const double h = (baba > 1e-12) ? std::clamp((pax * bax + pay * bay + paz * baz) / baba, 0.0, 1.0) : 0.0;
    h_out = h;
    const double dx = pax - bax * h;
    const double dy = pay - bay * h;
    const double dz = paz - baz * h;
    const double ra = static_cast<double>(c.ra), rb = static_cast<double>(c.rb);
    const double r = ra + (rb - ra) * h;
    if (c.is_arch_vault) {
        const double horiz = std::sqrt(dx * dx + dz * dz);
        const double arch_y = (dy > 0.0) ? (dy * 0.84) : (dy * 1.10);
        return std::sqrt(horiz * horiz + arch_y * arch_y) - r;
    }
    return std::sqrt(dx * dx + dy * dy + dz * dz) - r;
}

inline double eval_ellipsoid_d(double wx, double wy, double wz, double cx, double cy, double cz, double rx, double ry,
                               double rz) noexcept {
    const double irx = 1.0 / std::max(rx, 1.0);
    const double iry = 1.0 / std::max(ry, 1.0);
    const double irz = 1.0 / std::max(rz, 1.0);
    const double dx = (wx - cx) * irx;
    const double dy = (wy - cy) * iry;
    const double dz = (wz - cz) * irz;
    const double k0 = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (k0 < 1e-9) return -std::min({rx, ry, rz});
    const double gx = dx * irx, gy = dy * iry, gz = dz * irz;
    const double k1 = std::max(std::sqrt(gx * gx + gy * gy + gz * gz), 1e-9);
    return k0 * (k0 - 1.0) / k1;
}

inline double eval_box_d(double wx, double wy, double wz, double cx, double cy, double cz, double hx, double hy,
                         double hz) noexcept {
    const double qx = std::fabs(wx - cx) - hx;
    const double qy = std::fabs(wy - cy) - hy;
    const double qz = std::fabs(wz - cz) - hz;
    const double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0), oz = std::max(qz, 0.0);
    return std::sqrt(ox * ox + oy * oy + oz * oz) + std::min(std::max({qx, qy, qz}), 0.0);
}

// Exact integer-millimetre + binary64 solid prop collider evaluation (§2.1, AP1-B6)
inline double eval_collider_mm_d(const SolidColliderMm& c, Vec3Mm rel_mm) noexcept {
    const double dx = static_cast<double>(rel_mm.x - c.local_mm.x);
    const double dy = static_cast<double>(rel_mm.y - c.local_mm.y);
    const double dz = static_cast<double>(rel_mm.z - c.local_mm.z);
    const double hx = static_cast<double>(c.half_extents_mm.x);
    const double hy = static_cast<double>(c.half_extents_mm.y);
    const double hz = static_cast<double>(c.half_extents_mm.z);
    if (c.shape == ColliderShape::CylinderY) {
        const double qh = std::sqrt(dx * dx + dz * dz) - hx;
        const double qv = std::fabs(dy) - hy;
        const double oh = std::max(qh, 0.0), ov = std::max(qv, 0.0);
        return std::sqrt(oh * oh + ov * ov) + std::min(std::max(qh, qv), 0.0);
    }
    if (c.shape == ColliderShape::Sphere) {
        return std::sqrt(dx * dx + dy * dy + dz * dz) - hx;
    }
    return eval_box_d(dx, dy, dz, 0.0, 0.0, 0.0, hx, hy, hz);
}

// All ChunkPlan geometric evaluators operate strictly in chunk-local binary64 meters relative to p.coord!
inline double eval_chamber_shell_local_d(const ChunkPlan& p, double lx, double ly, double lz) noexcept {
    double d = 0.0;
    const double hub_lx = static_cast<double>(p.hub_lx);
    const double hub_ly = static_cast<double>(p.hub_ly);
    const double hub_lz = static_cast<double>(p.hub_lz);
    const double hub_rx = static_cast<double>(p.hub_rx);
    const double hub_ry = static_cast<double>(p.hub_ry);
    const double hub_rz = static_cast<double>(p.hub_rz);
    const double floor_ly = static_cast<double>(p.floor_ly);
    if (p.archetype == ChunkArchetype::AncientDungeon) {
        const double bx = eval_box_d(lx, ly, lz, hub_lx, floor_ly + 2.6, hub_lz, hub_rx * 0.78, 3.0, hub_rz * 0.78);
        const double dome =
            eval_ellipsoid_d(lx, ly, lz, hub_lx, floor_ly + 4.4, hub_lz, hub_rx * 0.86, 5.2, hub_rz * 0.86);
        d = smin_d(bx, dome, 0.85);
    } else if (p.archetype == ChunkArchetype::DelverMine) {
        const double box = eval_box_d(lx, ly, lz, hub_lx, floor_ly + 2.4, hub_lz, hub_rx * 0.82, 2.8, hub_rz * 0.72);
        const double arch =
            eval_ellipsoid_d(lx, ly, lz, hub_lx, floor_ly + 4.0, hub_lz, hub_rx * 0.88, 4.6, hub_rz * 0.80);
        d = smin_d(box, arch, 1.1);
    } else if (p.archetype == ChunkArchetype::SubterraneanSettlement) {
        const double plaza = eval_box_d(lx, ly, lz, hub_lx, floor_ly + 3.6, hub_lz, 12.4, 4.0, 12.4);
        const double dome = eval_ellipsoid_d(lx, ly, lz, hub_lx, floor_ly + 5.8, hub_lz, 13.8, 7.0, 13.8);
        d = smin_d(plaza, dome, 1.25);
    } else {
        d = eval_ellipsoid_d(lx, ly, lz, hub_lx, hub_ly, hub_lz, hub_rx, hub_ry, hub_rz);
        for (const auto& lobe : p.secondary_lobes) {
            if (!aabb3f_contains_d(lobe.bounds, lx, ly, lz)) continue;
            const double dl = eval_ellipsoid_d(lx, ly, lz, static_cast<double>(lobe.cx), static_cast<double>(lobe.cy),
                                               static_cast<double>(lobe.cz), static_cast<double>(lobe.rx),
                                               static_cast<double>(lobe.ry), static_cast<double>(lobe.rz));
            d = smin_d(d, dl, 2.2);
        }
    }
    if (p.has_secret_vault) {
        const double sv_r = static_cast<double>(p.secret_vault_r);
        const double d_sv =
            eval_box_d(lx, ly, lz, static_cast<double>(p.secret_vault_lx), static_cast<double>(p.secret_vault_ly),
                       static_cast<double>(p.secret_vault_lz), sv_r, 1.95, sv_r);
        d = std::min(d, d_sv);
    }
    return d;
}

inline double eval_chamber_floor_ly_d(const ChunkPlan& nb, double lx, double lz) noexcept {
    double y_fl = static_cast<double>(nb.floor_ly);
    if (!nb.has_water) return y_fl;

    const double hub_lx = static_cast<double>(nb.hub_lx);
    const double hub_lz = static_cast<double>(nb.hub_lz);
    const double hub_rx = static_cast<double>(nb.hub_rx);
    const double hub_rz = static_cast<double>(nb.hub_rz);
    const double floor_ly = static_cast<double>(nb.floor_ly);
    const double water_ly = static_cast<double>(nb.water_ly);

    if (nb.archetype == ChunkArchetype::SubterraneanSettlement) {
        const double abs_dz = std::fabs(lz - hub_lz);
        constexpr double kBankInner = 1.55;
        constexpr double kBankOuter = 2.35;
        if (abs_dz < kBankOuter) {
            const double t = 1.0 - std::clamp((abs_dz - kBankInner) / (kBankOuter - kBankInner), 0.0, 1.0);
            const double smooth = t * t * (3.0 - 2.0 * t);
            y_fl -= 1.36 * smooth;
        }
        if (nb.portal_down) {
            const double sx = lx - static_cast<double>(nb.down_shaft_lx);
            const double sz = lz - static_cast<double>(nb.down_shaft_lz);
            const double sd = std::sqrt(sx * sx + sz * sz);
            const double r0 = static_cast<double>(nb.down_shaft_r) + 0.10;
            const double r1 = static_cast<double>(nb.down_shaft_r) + 2.35;
            if (sd < r1) {
                const double t = 1.0 - std::clamp((sd - r0) / std::max(r1 - r0, 0.2), 0.0, 1.0);
                const double lip_y = water_ly - 0.16;
                y_fl = std::max(y_fl, (floor_ly - 0.85) + (lip_y - (floor_ly - 0.85)) * (t * t * (3.0 - 2.0 * t)));
            }
        }
        return y_fl;
    }

    const double dx = lx - hub_lx;
    const double dz = lz - hub_lz;
    const double r_norm2 =
        (dx * dx) / std::max(hub_rx * hub_rx * 0.56, 4.0) + (dz * dz) / std::max(hub_rz * hub_rz * 0.56, 4.0);
    const double bowl = std::clamp((1.0 - r_norm2) * 1.85, 0.0, 1.0);
    y_fl -= 1.38 * (bowl * bowl * (3.0 - 2.0 * bowl));

    if (nb.portal_up) {
        const double ux = lx - static_cast<double>(nb.up_shaft_lx);
        const double uz = lz - static_cast<double>(nb.up_shaft_lz);
        const double ud2 = ux * ux + uz * uz;
        const double shoal_r = static_cast<double>(nb.up_shaft_r) + 1.35;
        if (ud2 < shoal_r * shoal_r) {
            const double st = 1.0 - std::sqrt(ud2) / shoal_r;
            const double shoal_y = floor_ly + 0.22;
            y_fl = y_fl + (shoal_y - y_fl) * std::clamp(st * 1.9, 0.0, 1.0);
        }
    }

    if (nb.portal_down) {
        const double sx = lx - static_cast<double>(nb.down_shaft_lx);
        const double sz = lz - static_cast<double>(nb.down_shaft_lz);
        const double sd = std::sqrt(sx * sx + sz * sz);
        const double r0 = static_cast<double>(nb.down_shaft_r) + 0.10;
        const double r1 = static_cast<double>(nb.down_shaft_r) + 2.45;
        if (sd < r1) {
            const double t = 1.0 - std::clamp((sd - r0) / std::max(r1 - r0, 0.2), 0.0, 1.0);
            const double lip_y = floor_ly + 0.24;
            y_fl = std::max(y_fl, floor_ly - 0.45 + (lip_y - (floor_ly - 0.45)) * (t * t * (3.0 - 2.0 * t)));
        }
    }
    return y_fl;
}

inline float eval_chamber_floor_ly(const ChunkPlan& nb, float lx, float lz) noexcept {
    return static_cast<float>(eval_chamber_floor_ly_d(nb, static_cast<double>(lx), static_cast<double>(lz)));
}

// WorldKey-keyed integer-millimetre geological rock relief in binary64 meters (zero float coordinate drift, AP1-B4/B6)
inline double rock_geological_relief_from_samples_m_d(Vec3Mm w_mm, const math::GradNoise3Sample& g1, std::int64_t n2_q,
                                                      std::uint16_t mat_id) noexcept {
    const double n1 = static_cast<double>(g1.value_q16) * (1.0 / 65536.0);
    const double n2 = static_cast<double>(n2_q) * (1.0 / 65536.0);

    if (mat_id == 1) {
        return n1 * 0.10 + n2 * 0.05;
    }
    const double ridge = 1.0 - std::fabs(n2);
    // Exact modulo-wrapped Q16.16 strata phase (precision-invariant for any int64_t mm!)
    const std::int64_t horiz_phase = (floor_mod(w_mm.x, 78'540LL) * 80LL + floor_mod(w_mm.z, 69'813LL) * 90LL) / 1000LL;
    const std::int64_t horiz_q = (horiz_phase * 65536LL) / 1000LL;
    const std::int64_t warp_q = math::mul_q16(math::sin_q16(horiz_q), 78643LL);  // * 1.2
    const std::int64_t y_q = (floor_mod(w_mm.y, 100'000LL) * 108134LL) / 1000LL; // 1.65 rad/m
    const double strata =
        static_cast<double>(math::sin_q16(y_q + math::mul_q16(g1.value_q16, 121242LL) + warp_q)) * (1.0 / 65536.0);
    if (mat_id == 7) {
        return n1 * 0.40 + (ridge - 0.55) * 0.48 + strata * 0.20;
    }
    const std::int64_t shelf_y_q = (floor_mod(w_mm.y, 100'000LL) * 47186LL) / 1000LL; // 0.72 rad/m
    const double shelf =
        static_cast<double>(math::sin_q16(shelf_y_q + math::mul_q16(g1.value_q16, 58982LL))) * (0.22 / 65536.0);
    return n1 * 0.44 + (ridge - 0.50) * 0.42 + strata * 0.24 + shelf;
}

inline double rock_geological_relief_m_d(const WorldKey& wk, MacroCoord macro, Vec3Mm p_mm,
                                         std::uint16_t mat_id) noexcept {
    const Vec3Mm w_mm{p_mm.x + macro.x * kMacroExtentMm, p_mm.y + macro.y * kMacroExtentMm,
                      p_mm.z + macro.z * kMacroExtentMm};
    const auto g1 = math::grad_noise3_q16(wk, 101u, w_mm, 7142LL);
    const Vec3Mm w2_mm{w_mm.x + math::mul_q16(g1.dx_q16, 480LL) + math::mul_q16(g1.value_q16, 2200LL),
                       w_mm.y + math::mul_q16(g1.dy_q16, 360LL),
                       w_mm.z + math::mul_q16(g1.dz_q16, 480LL) - math::mul_q16(g1.value_q16, 1900LL)};
    const std::int64_t n2_q = math::value_noise3_q16(wk, 202u, w2_mm, 3226LL);
    return rock_geological_relief_from_samples_m_d(w_mm, g1, n2_q, mat_id);
}

inline double rock_geological_relief_cached_m_d(const math::CachedGradNoise3& g_cache,
                                                const math::CachedValueNoise3& v_cache, MacroCoord macro, Vec3Mm p_mm,
                                                std::uint16_t mat_id) noexcept {
    const Vec3Mm w_mm{p_mm.x + macro.x * kMacroExtentMm, p_mm.y + macro.y * kMacroExtentMm,
                      p_mm.z + macro.z * kMacroExtentMm};
    const auto g1 = g_cache.sample(w_mm);
    const Vec3Mm w2_mm{w_mm.x + math::mul_q16(g1.dx_q16, 480LL) + math::mul_q16(g1.value_q16, 2200LL),
                       w_mm.y + math::mul_q16(g1.dy_q16, 360LL),
                       w_mm.z + math::mul_q16(g1.dz_q16, 480LL) - math::mul_q16(g1.value_q16, 1900LL)};
    const std::int64_t n2_q = v_cache.sample(w2_mm);
    return rock_geological_relief_from_samples_m_d(w_mm, g1, n2_q, mat_id);
}

// =============================================================================
// ONE Unified World SDF Evaluator (Shared by BOTH Surface Nets Meshing & Collision, AP2-B5/B8)
// Evaluates every neighbor ChunkPlan in exact chunk-local coordinates (rel_mm = p_mm - nb->coord*32768)
// INCLUDING SdfGraph CSG nodes and WorldKey-keyed integer-mm rock relief.
// =============================================================================
struct ChunkEvalAccelerator {
    struct TaggedChamber {
        const ChunkPlan* plan{nullptr};
        Vec3Mm origin_mm{};
        AabbMm global_bounds_mm{};
    };
    struct TaggedCapsule {
        Vec3Mm origin_mm{};
        AabbMm global_bounds_mm{};
        SdfCapsule3f cap{};
        double ax{}, ay{}, az{};
        double bax{}, bay{}, baz{}, baba{};
        double ra{}, rb{}, floor_a{}, floor_b{};
        double seg_len{}, tx{}, tz{};
        std::uint16_t mat_id{0};
    };
    struct TaggedCsg {
        Vec3Mm origin_mm{};
        AabbMm global_bounds_mm{};
        const geometry::SdfGraph* graph{nullptr};
        geometry::SdfGraph::NodeId root{geometry::SdfGraph::kInvalidNode};
        std::uint16_t mat_id{0};
    };

    WorldKey world_key_{};
    MacroCoord macro_shift_{};
    std::vector<TaggedChamber> chambers;
    std::vector<TaggedCapsule> horiz;
    std::vector<TaggedCapsule> sloped_ramps;
    std::vector<TaggedCapsule> all_ramps;
    std::vector<TaggedCapsule> shafts;
    std::vector<TaggedCsg> csgs;
    bool uniform_mat{true};
    std::uint16_t single_mat_id{0};
    math::CachedGradNoise3 relief_grad_{};
    math::CachedValueNoise3 relief_val_{};
    std::array<std::uint32_t, 512> chamber_masks_{};
    std::array<std::uint64_t, 512> horiz_masks_{};
    std::array<std::uint64_t, 512> sloped_ramp_masks_{};
    std::array<std::uint64_t, 512> all_ramp_masks_{};
    std::array<std::uint32_t, 512> shaft_masks_{};
    std::array<std::uint32_t, 512> csg_masks_{};
    AabbMm grid_domain_mm_{};
    unsigned cell_shift_x_{13};
    unsigned cell_shift_y_{13};
    unsigned cell_shift_z_{13};
    bool use_grid_masks_{false};

    static TaggedCapsule make_tagged_capsule(ChunkCoord3D owner, const SdfCapsule3f& c, const AabbMm& g_bounds,
                                             std::uint16_t mat_id) noexcept {
        TaggedCapsule tc{};
        tc.origin_mm = Vec3Mm{owner.x * kChunkExtentMm, owner.y * kChunkExtentMm, owner.z * kChunkExtentMm};
        tc.global_bounds_mm = g_bounds;
        tc.cap = c;
        tc.ax = static_cast<double>(c.ax);
        tc.ay = static_cast<double>(c.ay);
        tc.az = static_cast<double>(c.az);
        tc.bax = static_cast<double>(c.bx) - tc.ax;
        tc.bay = static_cast<double>(c.by) - tc.ay;
        tc.baz = static_cast<double>(c.bz) - tc.az;
        tc.baba = tc.bax * tc.bax + tc.bay * tc.bay + tc.baz * tc.baz;
        tc.ra = static_cast<double>(c.ra);
        tc.rb = static_cast<double>(c.rb);
        tc.floor_a = static_cast<double>(c.floor_a);
        tc.floor_b = static_cast<double>(c.floor_b);
        tc.seg_len = std::sqrt(tc.bax * tc.bax + tc.baz * tc.baz);
        if (tc.seg_len > 1e-3) {
            tc.tx = tc.bax / tc.seg_len;
            tc.tz = tc.baz / tc.seg_len;
        }
        tc.mat_id = mat_id;
        return tc;
    }

    static double eval_tagged_capsule_d(const TaggedCapsule& tc, double wx, double wy, double wz,
                                        double& h_out) noexcept {
        const double pax = wx - tc.ax, pay = wy - tc.ay, paz = wz - tc.az;
        const double h =
            (tc.baba > 1e-12) ? std::clamp((pax * tc.bax + pay * tc.bay + paz * tc.baz) / tc.baba, 0.0, 1.0) : 0.0;
        h_out = h;
        const double dx = pax - tc.bax * h;
        const double dy = pay - tc.bay * h;
        const double dz = paz - tc.baz * h;
        const double r = tc.ra + (tc.rb - tc.ra) * h;
        if (tc.cap.is_arch_vault) {
            const double horiz_d = std::sqrt(dx * dx + dz * dz);
            const double arch_y = (dy > 0.0) ? (dy * 0.84) : (dy * 1.10);
            return std::sqrt(horiz_d * horiz_d + arch_y * arch_y) - r;
        }
        return std::sqrt(dx * dx + dy * dy + dz * dz) - r;
    }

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
        use_grid_masks_ = false;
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
            const Vec3Mm orig_mm{nb->coord.x * kChunkExtentMm, nb->coord.y * kChunkExtentMm,
                                 nb->coord.z * kChunkExtentMm};
            const AabbMm nb_g{Vec3Mm{orig_mm.x + nb->expanded_bounds_mm.min.x, orig_mm.y + nb->expanded_bounds_mm.min.y,
                                     orig_mm.z + nb->expanded_bounds_mm.min.z},
                              Vec3Mm{orig_mm.x + nb->expanded_bounds_mm.max.x, orig_mm.y + nb->expanded_bounds_mm.max.y,
                                     orig_mm.z + nb->expanded_bounds_mm.max.z}};
            if (!nb_g.intersects(domain_mm)) continue;
            if (first_m) {
                single_mat_id = nb->primary_mat_id;
                first_m = false;
            } else if (nb->primary_mat_id != single_mat_id) {
                uniform_mat = false;
            }
            chambers.push_back(TaggedChamber{nb.get(), orig_mm, nb_g});
            for (const auto& c : nb->horiz_capsules) {
                const AabbMm cg = local_aabb_to_global_mm(nb->coord, c.bounds);
                if (cg.intersects(domain_mm)) {
                    horiz.push_back(make_tagged_capsule(nb->coord, c, cg, nb->primary_mat_id));
                }
            }
            for (const auto& r : nb->spiral_ramps) {
                const AabbMm rg = local_aabb_to_global_mm(nb->coord, r.bounds);
                if (rg.intersects(domain_mm)) {
                    const TaggedCapsule tr = make_tagged_capsule(nb->coord, r, rg, nb->primary_mat_id);
                    all_ramps.push_back(tr);
                    if (r.has_floor && std::fabs(r.floor_b - r.floor_a) > 0.05f && tr.seg_len > 1e-3) {
                        sloped_ramps.push_back(tr);
                    }
                }
            }
            for (const auto& s : nb->vertical_shafts) {
                const AabbMm sg = local_aabb_to_global_mm(nb->coord, s.bounds);
                if (sg.intersects(domain_mm)) {
                    shafts.push_back(make_tagged_capsule(nb->coord, s, sg, nb->primary_mat_id));
                }
            }
            if (nb->csg_graph && nb->csg_root != geometry::SdfGraph::kInvalidNode) {
                const AabbMm csg_g{Vec3Mm{orig_mm.x + nb->csg_bounds_mm.min.x, orig_mm.y + nb->csg_bounds_mm.min.y,
                                          orig_mm.z + nb->csg_bounds_mm.min.z},
                                   Vec3Mm{orig_mm.x + nb->csg_bounds_mm.max.x, orig_mm.y + nb->csg_bounds_mm.max.y,
                                          orig_mm.z + nb->csg_bounds_mm.max.z}};
                if (csg_g.intersects(domain_mm)) {
                    csgs.push_back(TaggedCsg{orig_mm, csg_g, nb->csg_graph.get(), nb->csg_root, nb->primary_mat_id});
                }
            }
        }

        const Vec3Mm macro_off_mm{macro.x * kMacroExtentMm, macro.y * kMacroExtentMm, macro.z * kMacroExtentMm};
        const AabbMm domain_w_mm{
            Vec3Mm{domain_mm.min.x + macro_off_mm.x - 512LL, domain_mm.min.y + macro_off_mm.y - 512LL,
                   domain_mm.min.z + macro_off_mm.z - 512LL},
            Vec3Mm{domain_mm.max.x + macro_off_mm.x + 512LL, domain_mm.max.y + macro_off_mm.y + 512LL,
                   domain_mm.max.z + macro_off_mm.z + 512LL}};
        relief_grad_.build(wk, 101u, 7142LL, domain_w_mm);
        relief_val_.build(wk, 202u, 3226LL, domain_w_mm.expand(6000LL));

        if (chambers.size() <= 32u && horiz.size() <= 64u && sloped_ramps.size() <= 64u && all_ramps.size() <= 64u &&
            shafts.size() <= 32u && csgs.size() <= 32u) {
            grid_domain_mm_ = domain_mm.expand(512LL);
            auto pick_shift = [](std::int64_t extent) noexcept -> unsigned {
                const std::uint64_t span = static_cast<std::uint64_t>(std::max<std::int64_t>(8LL, extent));
                unsigned sh = static_cast<unsigned>(std::bit_width(span >> 3));
                if ((span >> sh) >= 8ull) ++sh;
                return std::max(sh, 1u);
            };
            cell_shift_x_ = pick_shift(grid_domain_mm_.max.x - grid_domain_mm_.min.x);
            cell_shift_y_ = pick_shift(grid_domain_mm_.max.y - grid_domain_mm_.min.y);
            cell_shift_z_ = pick_shift(grid_domain_mm_.max.z - grid_domain_mm_.min.z);
            chamber_masks_.fill(0u);
            horiz_masks_.fill(0ull);
            sloped_ramp_masks_.fill(0ull);
            all_ramp_masks_.fill(0ull);
            shaft_masks_.fill(0u);
            csg_masks_.fill(0u);

            auto stamp_box = [&]<typename MaskT>(const AabbMm& b, std::array<MaskT, 512>& grid, int idx) {
                const std::int64_t dx0 = std::max<std::int64_t>(0LL, b.min.x - grid_domain_mm_.min.x);
                const std::int64_t dy0 = std::max<std::int64_t>(0LL, b.min.y - grid_domain_mm_.min.y);
                const std::int64_t dz0 = std::max<std::int64_t>(0LL, b.min.z - grid_domain_mm_.min.z);
                const std::int64_t dx1 = std::max<std::int64_t>(0LL, b.max.x - grid_domain_mm_.min.x);
                const std::int64_t dy1 = std::max<std::int64_t>(0LL, b.max.y - grid_domain_mm_.min.y);
                const std::int64_t dz1 = std::max<std::int64_t>(0LL, b.max.z - grid_domain_mm_.min.z);
                const int x0 = std::clamp(static_cast<int>(dx0 >> cell_shift_x_), 0, 7);
                const int y0 = std::clamp(static_cast<int>(dy0 >> cell_shift_y_), 0, 7);
                const int z0 = std::clamp(static_cast<int>(dz0 >> cell_shift_z_), 0, 7);
                const int x1 = std::clamp(static_cast<int>(dx1 >> cell_shift_x_), 0, 7);
                const int y1 = std::clamp(static_cast<int>(dy1 >> cell_shift_y_), 0, 7);
                const int z1 = std::clamp(static_cast<int>(dz1 >> cell_shift_z_), 0, 7);
                const MaskT bit = static_cast<MaskT>(1) << static_cast<unsigned>(idx);
                for (int gz = z0; gz <= z1; ++gz) {
                    for (int gy = y0; gy <= y1; ++gy) {
                        for (int gx = x0; gx <= x1; ++gx) {
                            grid[static_cast<std::size_t>((gz * 8 + gy) * 8 + gx)] |= bit;
                        }
                    }
                }
            };
            for (int i = 0; i < static_cast<int>(chambers.size()); ++i)
                stamp_box(chambers[static_cast<std::size_t>(i)].global_bounds_mm, chamber_masks_, i);
            for (int i = 0; i < static_cast<int>(horiz.size()); ++i)
                stamp_box(horiz[static_cast<std::size_t>(i)].global_bounds_mm, horiz_masks_, i);
            for (int i = 0; i < static_cast<int>(sloped_ramps.size()); ++i)
                stamp_box(sloped_ramps[static_cast<std::size_t>(i)].global_bounds_mm, sloped_ramp_masks_, i);
            for (int i = 0; i < static_cast<int>(all_ramps.size()); ++i)
                stamp_box(all_ramps[static_cast<std::size_t>(i)].global_bounds_mm, all_ramp_masks_, i);
            for (int i = 0; i < static_cast<int>(shafts.size()); ++i)
                stamp_box(shafts[static_cast<std::size_t>(i)].global_bounds_mm, shaft_masks_, i);
            for (int i = 0; i < static_cast<int>(csgs.size()); ++i)
                stamp_box(csgs[static_cast<std::size_t>(i)].global_bounds_mm, csg_masks_, i);
            use_grid_masks_ = true;
        }
    }

    // Single authoritative chunk-relative binary64 evaluator returning exact millimetres (V3 solid-negative: <0 solid,
    // >0 void, §7.3)
    [[nodiscard]] static double eval_plans_mm_d(const WorldKey& wk, MacroCoord macro, Vec3Mm p_mm,
                                                const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                                std::uint16_t* mat_id_out = nullptr) noexcept {
        double d_world = -16.384;
        std::uint16_t best_mat = 0;
        double near_floor_damp = 1.0;

        for (const auto& nb : neighbors) {
            if (!nb) continue;
            const Vec3Mm rel_mm{p_mm.x - nb->coord.x * kChunkExtentMm, p_mm.y - nb->coord.y * kChunkExtentMm,
                                p_mm.z - nb->coord.z * kChunkExtentMm};
            if (!nb->expanded_bounds_mm.contains(rel_mm)) continue;
            const double lx = static_cast<double>(rel_mm.x) * 0.001;
            const double ly = static_cast<double>(rel_mm.y) * 0.001;
            const double lz = static_cast<double>(rel_mm.z) * 0.001;

            double d_ch = -eval_chamber_shell_local_d(*nb, lx, ly, lz);
            const double y_fl = eval_chamber_floor_ly_d(*nb, lx, lz);
            const double d_fl = ly - y_fl;
            if (d_fl < d_ch + 0.6 && d_ch > -1.2) {
                near_floor_damp = std::min(near_floor_damp, 0.22);
            }
            if (nb->has_secret_vault) {
                const double svdx = lx - static_cast<double>(nb->secret_vault_lx);
                const double svdz = lz - static_cast<double>(nb->secret_vault_lz);
                const double svr = static_cast<double>(nb->secret_vault_r) + 1.5;
                if (svdx * svdx + svdz * svdz < svr * svr) {
                    near_floor_damp = std::min(near_floor_damp, 0.08);
                }
            }
            if (nb->has_water && nb->portal_down) {
                const double fdx = lx - static_cast<double>(nb->down_shaft_lx);
                const double fdz = lz - static_cast<double>(nb->down_shaft_lz);
                const double fr = static_cast<double>(nb->down_shaft_r) + 2.4;
                if (fdx * fdx + fdz * fdz < fr * fr) {
                    near_floor_damp = std::min(near_floor_damp, 0.05);
                }
            }
            if (nb->has_water && nb->portal_up) {
                const double fdx = lx - static_cast<double>(nb->up_shaft_lx);
                const double fdz = lz - static_cast<double>(nb->up_shaft_lz);
                const double fr = static_cast<double>(nb->up_shaft_r) + 1.8;
                if (fdx * fdx + fdz * fdz < fr * fr) {
                    near_floor_damp = std::min(near_floor_damp, 0.05);
                }
            }
            d_ch = std::min(d_ch, d_fl);
            if (d_ch > d_world) best_mat = nb->primary_mat_id;
            d_world = smax_d(d_world, d_ch, 1.15);
        }

        for (const auto& nb : neighbors) {
            if (!nb) continue;
            const Vec3Mm rel_mm{p_mm.x - nb->coord.x * kChunkExtentMm, p_mm.y - nb->coord.y * kChunkExtentMm,
                                p_mm.z - nb->coord.z * kChunkExtentMm};
            if (!nb->expanded_bounds_mm.contains(rel_mm)) continue;
            const double lx = static_cast<double>(rel_mm.x) * 0.001;
            const double ly = static_cast<double>(rel_mm.y) * 0.001;
            const double lz = static_cast<double>(rel_mm.z) * 0.001;
            for (const SdfCapsule3f& cap : nb->horiz_capsules) {
                if (!aabb3f_contains_d(cap.bounds, lx, ly, lz)) continue;
                double h_param = 0.0;
                double dc = -eval_capsule_d(cap, lx, ly, lz, h_param);
                if (cap.has_floor) {
                    const double fa = static_cast<double>(cap.floor_a);
                    const double fb = static_cast<double>(cap.floor_b);
                    const double cap_fl = fa + (fb - fa) * h_param;
                    const double cfl_d = ly - cap_fl;
                    if (cfl_d < dc + 0.6 && dc > -1.2) near_floor_damp = std::min(near_floor_damp, 0.18);
                    dc = std::min(dc, cfl_d);
                }
                if (dc > d_world) best_mat = nb->primary_mat_id;
                d_world = smax_d(d_world, dc, 1.05);
            }
        }

        for (const auto& nb : neighbors) {
            if (!nb) continue;
            const Vec3Mm rel_mm{p_mm.x - nb->coord.x * kChunkExtentMm, p_mm.y - nb->coord.y * kChunkExtentMm,
                                p_mm.z - nb->coord.z * kChunkExtentMm};
            if (!nb->expanded_bounds_mm.contains(rel_mm)) continue;
            const double lx = static_cast<double>(rel_mm.x) * 0.001;
            const double ly = static_cast<double>(rel_mm.y) * 0.001;
            const double lz = static_cast<double>(rel_mm.z) * 0.001;
            for (const SdfCapsule3f& ramp : nb->spiral_ramps) {
                if (!ramp.has_floor || std::fabs(ramp.floor_b - ramp.floor_a) <= 0.05f) continue;
                if (!aabb3f_contains_d(ramp.bounds, lx, ly, lz)) continue;
                const double rax = static_cast<double>(ramp.ax), raz = static_cast<double>(ramp.az);
                const double rbx = static_cast<double>(ramp.bx), rbz = static_cast<double>(ramp.bz);
                const double bax = rbx - rax, baz = rbz - raz;
                const double seg_len = std::sqrt(bax * bax + baz * baz);
                if (seg_len <= 1e-3) continue;
                const double tx = bax / seg_len, tz = baz / seg_len;
                const double pax = lx - rax, paz = lz - raz;
                const double along = pax * tx + paz * tz;
                const double perp = std::fabs(pax * (-tz) + paz * tx);
                const double h2 = std::clamp(along / seg_len, 0.0, 1.0);
                const double fa = static_cast<double>(ramp.floor_a), fb = static_cast<double>(ramp.floor_b);
                const double rfl = fa + (fb - fa) * h2;
                const double ra = static_cast<double>(ramp.ra), rb = static_cast<double>(ramp.rb);
                const double r_use = ra + (rb - ra) * h2;
                const double qa = std::fabs(along - seg_len * 0.5) - (seg_len * 0.5 + 0.45);
                const double qp = perp - (r_use * 0.94);
                const double qv = std::fabs(ly - (rfl - 0.72)) - 0.72;
                const double oa = std::max(qa, 0.0), op = std::max(qp, 0.0), ov = std::max(qv, 0.0);
                const double d_deck = std::sqrt(oa * oa + op * op + ov * ov) + std::min(std::max({qa, qp, qv}), 0.0);
                if (d_deck < d_world) {
                    best_mat = nb->primary_mat_id;
                    d_world = d_deck;
                }
                if (std::fabs(d_deck) < 0.60) near_floor_damp = std::min(near_floor_damp, 0.10);
            }
        }

        for (const auto& nb : neighbors) {
            if (!nb) continue;
            const Vec3Mm rel_mm{p_mm.x - nb->coord.x * kChunkExtentMm, p_mm.y - nb->coord.y * kChunkExtentMm,
                                p_mm.z - nb->coord.z * kChunkExtentMm};
            if (!nb->expanded_bounds_mm.contains(rel_mm)) continue;
            const double lx = static_cast<double>(rel_mm.x) * 0.001;
            const double ly = static_cast<double>(rel_mm.y) * 0.001;
            const double lz = static_cast<double>(rel_mm.z) * 0.001;
            for (const SdfCapsule3f& ramp : nb->spiral_ramps) {
                if (!aabb3f_contains_d(ramp.bounds, lx, ly, lz)) continue;
                double h_param = 0.0;
                double dr = -eval_capsule_d(ramp, lx, ly, lz, h_param);
                if (ramp.has_floor) {
                    const double fa = static_cast<double>(ramp.floor_a), fb = static_cast<double>(ramp.floor_b);
                    const double rfl = fa + (fb - fa) * h_param;
                    const double rfl_d = ly - rfl;
                    if (rfl_d < dr + 0.7 && dr > -1.2) near_floor_damp = std::min(near_floor_damp, 0.10);
                    dr = std::min(dr, rfl_d);
                }
                if (dr > d_world) best_mat = nb->primary_mat_id;
                d_world = smax_d(d_world, dr, 0.50);
            }
        }

        for (const auto& nb : neighbors) {
            if (!nb) continue;
            const Vec3Mm rel_mm{p_mm.x - nb->coord.x * kChunkExtentMm, p_mm.y - nb->coord.y * kChunkExtentMm,
                                p_mm.z - nb->coord.z * kChunkExtentMm};
            if (!nb->expanded_bounds_mm.contains(rel_mm)) continue;
            const double lx = static_cast<double>(rel_mm.x) * 0.001;
            const double ly = static_cast<double>(rel_mm.y) * 0.001;
            const double lz = static_cast<double>(rel_mm.z) * 0.001;
            for (const SdfCapsule3f& shaft : nb->vertical_shafts) {
                if (!aabb3f_contains_d(shaft.bounds, lx, ly, lz)) continue;
                double h_unused = 0.0;
                const double ds = -eval_capsule_d(shaft, lx, ly, lz, h_unused);
                if (ds > d_world) best_mat = nb->primary_mat_id;
                d_world = smax_d(d_world, ds, 0.75);
            }
            if (nb->csg_graph && nb->csg_root != geometry::SdfGraph::kInvalidNode) {
                if (nb->csg_bounds_mm.contains(rel_mm)) {
                    const std::int64_t lb_mm = static_cast<std::int64_t>(std::floor(d_world * 1000.0)) - 2LL;
                    const double d_csg =
                        static_cast<double>(nb->csg_graph->evaluate_mm(nb->csg_root, rel_mm, &wk, nullptr, lb_mm)) *
                        0.001;
                    if (d_csg > d_world) best_mat = nb->primary_mat_id;
                    d_world = std::max(d_world, d_csg);
                }
            }
        }

        if (mat_id_out) *mat_id_out = best_mat;
        if (d_world < -2.8 || d_world > 3.4) return d_world * 1000.0;
        return (d_world - rock_geological_relief_m_d(wk, macro, p_mm, best_mat) * near_floor_damp) * 1000.0;
    }

    [[nodiscard]] static float eval_plans_mm(const WorldKey& wk, MacroCoord macro, Vec3Mm p_mm,
                                             const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                             std::uint16_t* mat_id_out = nullptr) noexcept {
        return static_cast<float>(eval_plans_mm_d(wk, macro, p_mm, neighbors, mat_id_out) * 0.001);
    }

    [[nodiscard]] double eval_mm_d(Vec3Mm p_mm, std::uint16_t* mat_id_out = nullptr) const noexcept {
        double d_world = -16.384;
        std::uint16_t best_mat = 0;
        double near_floor_damp = 1.0;

        auto eval_chamber_item = [&](const TaggedChamber& ch) noexcept {
            if (!ch.global_bounds_mm.contains(p_mm)) return;
            const ChunkPlan* nb = ch.plan;
            const double lx = static_cast<double>(p_mm.x - ch.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - ch.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - ch.origin_mm.z) * 0.001;
            double d_ch = -eval_chamber_shell_local_d(*nb, lx, ly, lz);
            const double y_fl = eval_chamber_floor_ly_d(*nb, lx, lz);
            const double d_fl = ly - y_fl;
            if (d_fl < d_ch + 0.6 && d_ch > -1.2) {
                near_floor_damp = std::min(near_floor_damp, 0.22);
            }
            if (nb->has_secret_vault) {
                const double svdx = lx - static_cast<double>(nb->secret_vault_lx);
                const double svdz = lz - static_cast<double>(nb->secret_vault_lz);
                const double svr = static_cast<double>(nb->secret_vault_r) + 1.5;
                if (svdx * svdx + svdz * svdz < svr * svr) {
                    near_floor_damp = std::min(near_floor_damp, 0.08);
                }
            }
            if (nb->has_water && nb->portal_down) {
                const double fdx = lx - static_cast<double>(nb->down_shaft_lx);
                const double fdz = lz - static_cast<double>(nb->down_shaft_lz);
                const double fr = static_cast<double>(nb->down_shaft_r) + 2.4;
                if (fdx * fdx + fdz * fdz < fr * fr) {
                    near_floor_damp = std::min(near_floor_damp, 0.05);
                }
            }
            if (nb->has_water && nb->portal_up) {
                const double fdx = lx - static_cast<double>(nb->up_shaft_lx);
                const double fdz = lz - static_cast<double>(nb->up_shaft_lz);
                const double fr = static_cast<double>(nb->up_shaft_r) + 1.8;
                if (fdx * fdx + fdz * fdz < fr * fr) {
                    near_floor_damp = std::min(near_floor_damp, 0.05);
                }
            }
            d_ch = std::min(d_ch, d_fl);
            if (d_ch > d_world) best_mat = nb->primary_mat_id;
            d_world = smax_d(d_world, d_ch, 1.15);
        };

        auto eval_horiz_item = [&](const TaggedCapsule& tc) noexcept {
            if (!tc.global_bounds_mm.contains(p_mm)) return;
            const double lx = static_cast<double>(p_mm.x - tc.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - tc.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - tc.origin_mm.z) * 0.001;
            if (!aabb3f_contains_d(tc.cap.bounds, lx, ly, lz)) return;
            double h_param = 0.0;
            double dc = -eval_tagged_capsule_d(tc, lx, ly, lz, h_param);
            if (tc.cap.has_floor) {
                const double cap_fl = tc.floor_a + (tc.floor_b - tc.floor_a) * h_param;
                const double cfl_d = ly - cap_fl;
                if (cfl_d < dc + 0.6 && dc > -1.2) near_floor_damp = std::min(near_floor_damp, 0.18);
                dc = std::min(dc, cfl_d);
            }
            if (dc > d_world) best_mat = tc.mat_id;
            d_world = smax_d(d_world, dc, 1.05);
        };

        auto eval_sloped_ramp_item = [&](const TaggedCapsule& tr) noexcept {
            if (!tr.global_bounds_mm.contains(p_mm)) return;
            const double lx = static_cast<double>(p_mm.x - tr.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - tr.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - tr.origin_mm.z) * 0.001;
            if (!aabb3f_contains_d(tr.cap.bounds, lx, ly, lz)) return;
            const double pax = lx - tr.ax, paz = lz - tr.az;
            const double along = pax * tr.tx + paz * tr.tz;
            const double perp = std::fabs(pax * (-tr.tz) + paz * tr.tx);
            const double h2 = std::clamp(along / tr.seg_len, 0.0, 1.0);
            const double rfl = tr.floor_a + (tr.floor_b - tr.floor_a) * h2;
            const double r_use = tr.ra + (tr.rb - tr.ra) * h2;
            const double qa = std::fabs(along - tr.seg_len * 0.5) - (tr.seg_len * 0.5 + 0.45);
            const double qp = perp - (r_use * 0.94);
            const double qv = std::fabs(ly - (rfl - 0.72)) - 0.72;
            const double oa = std::max(qa, 0.0), op = std::max(qp, 0.0), ov = std::max(qv, 0.0);
            const double d_deck = std::sqrt(oa * oa + op * op + ov * ov) + std::min(std::max({qa, qp, qv}), 0.0);
            if (d_deck < d_world) {
                best_mat = tr.mat_id;
                d_world = d_deck;
            }
            if (std::fabs(d_deck) < 0.60) near_floor_damp = std::min(near_floor_damp, 0.10);
        };

        auto eval_all_ramp_item = [&](const TaggedCapsule& tr) noexcept {
            if (!tr.global_bounds_mm.contains(p_mm)) return;
            const double lx = static_cast<double>(p_mm.x - tr.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - tr.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - tr.origin_mm.z) * 0.001;
            if (!aabb3f_contains_d(tr.cap.bounds, lx, ly, lz)) return;
            double h_param = 0.0;
            double dr = -eval_tagged_capsule_d(tr, lx, ly, lz, h_param);
            if (tr.cap.has_floor) {
                const double rfl = tr.floor_a + (tr.floor_b - tr.floor_a) * h_param;
                const double rfl_d = ly - rfl;
                if (rfl_d < dr + 0.7 && dr > -1.2) near_floor_damp = std::min(near_floor_damp, 0.10);
                dr = std::min(dr, rfl_d);
            }
            if (dr > d_world) best_mat = tr.mat_id;
            d_world = smax_d(d_world, dr, 0.50);
        };

        auto eval_shaft_item = [&](const TaggedCapsule& ts) noexcept {
            if (!ts.global_bounds_mm.contains(p_mm)) return;
            const double lx = static_cast<double>(p_mm.x - ts.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - ts.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - ts.origin_mm.z) * 0.001;
            if (!aabb3f_contains_d(ts.cap.bounds, lx, ly, lz)) return;
            double h_unused = 0.0;
            const double ds = -eval_tagged_capsule_d(ts, lx, ly, lz, h_unused);
            if (ds > d_world) best_mat = ts.mat_id;
            d_world = smax_d(d_world, ds, 0.75);
        };

        auto eval_csg_item = [&](const TaggedCsg& tc) noexcept {
            if (!tc.global_bounds_mm.contains(p_mm)) return;
            const Vec3Mm rel_mm{p_mm.x - tc.origin_mm.x, p_mm.y - tc.origin_mm.y, p_mm.z - tc.origin_mm.z};
            const std::int64_t lb_mm = static_cast<std::int64_t>(std::floor(d_world * 1000.0)) - 2LL;
            const double d_csg =
                static_cast<double>(tc.graph->evaluate_mm(tc.root, rel_mm, &world_key_, nullptr, lb_mm)) * 0.001;
            if (d_csg > d_world) best_mat = tc.mat_id;
            d_world = std::max(d_world, d_csg);
        };

        if (use_grid_masks_ && grid_domain_mm_.contains(p_mm)) {
            const int bx = std::clamp(static_cast<int>((p_mm.x - grid_domain_mm_.min.x) >> cell_shift_x_), 0, 7);
            const int by = std::clamp(static_cast<int>((p_mm.y - grid_domain_mm_.min.y) >> cell_shift_y_), 0, 7);
            const int bz = std::clamp(static_cast<int>((p_mm.z - grid_domain_mm_.min.z) >> cell_shift_z_), 0, 7);
            const auto bi = static_cast<std::size_t>((bz * 8 + by) * 8 + bx);

            for (std::uint32_t m = chamber_masks_[bi]; m != 0u; m &= (m - 1u)) {
                eval_chamber_item(chambers[static_cast<std::size_t>(std::countr_zero(m))]);
            }
            for (std::uint64_t m = horiz_masks_[bi]; m != 0ull; m &= (m - 1ull)) {
                eval_horiz_item(horiz[static_cast<std::size_t>(std::countr_zero(m))]);
            }
            for (std::uint64_t m = sloped_ramp_masks_[bi]; m != 0ull; m &= (m - 1ull)) {
                eval_sloped_ramp_item(sloped_ramps[static_cast<std::size_t>(std::countr_zero(m))]);
            }
            for (std::uint64_t m = all_ramp_masks_[bi]; m != 0ull; m &= (m - 1ull)) {
                eval_all_ramp_item(all_ramps[static_cast<std::size_t>(std::countr_zero(m))]);
            }
            for (std::uint32_t m = shaft_masks_[bi]; m != 0u; m &= (m - 1u)) {
                eval_shaft_item(shafts[static_cast<std::size_t>(std::countr_zero(m))]);
            }
            for (std::uint32_t m = csg_masks_[bi]; m != 0u; m &= (m - 1u)) {
                eval_csg_item(csgs[static_cast<std::size_t>(std::countr_zero(m))]);
            }
        } else {
            for (const auto& ch : chambers)
                eval_chamber_item(ch);
            for (const auto& tc : horiz)
                eval_horiz_item(tc);
            for (const auto& tr : sloped_ramps)
                eval_sloped_ramp_item(tr);
            for (const auto& tr : all_ramps)
                eval_all_ramp_item(tr);
            for (const auto& ts : shafts)
                eval_shaft_item(ts);
            for (const auto& tc : csgs)
                eval_csg_item(tc);
        }

        if (mat_id_out) *mat_id_out = best_mat;
        if (d_world < -2.8 || d_world > 3.4) return d_world * 1000.0;
        return (d_world - rock_geological_relief_cached_m_d(relief_grad_, relief_val_, macro_shift_, p_mm, best_mat) *
                              near_floor_damp) *
               1000.0;
    }

    [[nodiscard]] float eval_mm(Vec3Mm p_mm, std::uint16_t* mat_id_out = nullptr) const noexcept {
        return static_cast<float>(eval_mm_d(p_mm, mat_id_out) * 0.001);
    }
};

} // namespace islwe::runtime::detail
