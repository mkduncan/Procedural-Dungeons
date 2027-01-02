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
#include <functional>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <span>
#include <vector>

namespace islwe::runtime::detail {

// How each of the 12 rocks looks where it is fresh (§5.2): colour and wetness, by rock_id
[[nodiscard]] inline const std::array<float, 4>& rock_palette(std::uint32_t rock_id) noexcept {
    static constexpr std::array<std::array<float, 4>, 12> kRockPalettes = {{
        {0.56f, 0.54f, 0.56f, 0.16f}, // 1: rock.granite (speckled pale grey)
        {0.62f, 0.58f, 0.50f, 0.34f}, // 2: rock.limestone (warm buff karst)
        {0.34f, 0.36f, 0.40f, 0.30f}, // 3: rock.shale (dark blue-slate)
        {0.68f, 0.54f, 0.38f, 0.24f}, // 4: rock.sandstone (warm iron ochre)
        {0.32f, 0.30f, 0.26f, 0.36f}, // 5: rock.organic_mudstone (charcoal umber)
        {0.44f, 0.52f, 0.40f, 0.28f}, // 6: rock.hydrothermal_skarn (olive-bronze magnetite)
        {0.26f, 0.25f, 0.29f, 0.16f}, // 7: rock.basalt (dark vesicular basalt)
        {0.64f, 0.60f, 0.55f, 0.30f}, // 8: rock.dolostone (creamy tan)
        {0.74f, 0.72f, 0.78f, 0.54f}, // 9: rock.evaporite_gypsum (pearly alabaster)
        {0.18f, 0.18f, 0.20f, 0.14f}, // 10: rock.anthracite_coal (glossy black coal)
        {0.66f, 0.64f, 0.68f, 0.26f}, // 11: rock.marble_schist (banded pale metamorphic)
        {0.28f, 0.38f, 0.30f, 0.38f}, // 12: rock.peridotite_serpentinite (serpentine green)
    }};
    return kRockPalettes[rock_id >= 1u && rock_id <= 12u ? rock_id - 1u : 1u];
}

inline constexpr float kChunkM = 32.768f;
inline constexpr float kPiF = 3.14159265358979323846f;
// From the step in which a walkable tile is begun to the one in which it joins. A new tile takes about half a second,
// and one of which only a few columns have changed a twentieth of it.
inline constexpr std::uint64_t kNewTileSteps = 60;
inline constexpr std::uint64_t kChangedTileSteps = 12;
inline thread_local bool g_in_async_job_dispatch{false};

struct ScopedAsyncJobFlag {
    bool prev;
    ScopedAsyncJobFlag() noexcept : prev(g_in_async_job_dispatch) { g_in_async_job_dispatch = true; }
    ~ScopedAsyncJobFlag() noexcept { g_in_async_job_dispatch = prev; }
};

// The rooms around the player as one net for ALG-PERCEPTION-HEARING-v3, and the points of each room in it
using SoundNet = ::islwe::runtime::SoundNet;

// The portcullis of a room as sound meets it: it closes its passage over the whole height and width, though the passage
// climbs to its mouth, turns aside, and can be wider than the gate. In the chunk.
[[nodiscard]] std::optional<simulation::ShutGate> gate_for_sound(const ChunkPlan& p);
[[nodiscard]] SoundRoom measure_sound_room(const ChunkPlan& p, const simulation::DistanceMmFn& rock_mm,
                                           simulation::PerceptionWork& work);
[[nodiscard]] SoundNet join_sound_rooms(const std::map<ChunkCoord3D, SoundRoom>& rooms,
                                        const std::function<bool(ChunkCoord3D)>& gate_shut);

struct SdfEditEvalHook {
    using Fn = bool (*)(void* ctx, Vec3Mm global_mm, std::int64_t base_mm, std::int64_t* out_mm) noexcept;
    Fn fn{nullptr};
    void* ctx{nullptr};
};

// Cross-compiler bit-identical Q16.16 trig & exact IEEE-754 sqrt helpers (zero libm sin/cos/atan2/hypot drift)
inline float det_sin_f(float rad) noexcept {
    const auto q = math::fast_floor_i64(static_cast<double>(rad) * 65536.0 + 0.5);
    return static_cast<float>(math::sin_q16(q)) * (1.0f / 65536.0f);
}
inline float det_cos_f(float rad) noexcept {
    const auto q = math::fast_floor_i64(static_cast<double>(rad) * 65536.0 + 0.5);
    return static_cast<float>(math::cos_q16(q)) * (1.0f / 65536.0f);
}
inline float det_atan2_f(float y, float x) noexcept {
    const auto yq = math::fast_floor_i64(static_cast<double>(y) * 65536.0 + 0.5);
    const auto xq = math::fast_floor_i64(static_cast<double>(x) * 65536.0 + 0.5);
    return static_cast<float>(math::atan2_q16(yq, xq)) * (1.0f / 65536.0f);
}
inline float det_hypot_f(float a, float b) noexcept {
    return math::fast_sqrt_f(a * a + b * b);
}
inline double det_hypot_d(double a, double b) noexcept {
    return math::fast_sqrt_d(a * a + b * b);
}

ISLWE_FORCEINLINE double smin_d(double a, double b, double k) noexcept {
    const double m = std::min(a, b);
    const double diff = k - math::fast_fabs_d(a - b);
    if (diff <= 0.0 || k <= 1e-9) return m;
    const double h = diff / k;
    return m - h * h * k * 0.25;
}

ISLWE_FORCEINLINE double smin_pos_d(double a, double b, double k) noexcept {
    const double m = std::min(a, b);
    const double diff = k - math::fast_fabs_d(a - b);
    if (diff <= 0.0) return m;
    const double h = diff / k;
    return m - h * h * k * 0.25;
}

ISLWE_FORCEINLINE double smax_d(double a, double b, double k) noexcept {
    return -smin_d(-a, -b, k);
}

ISLWE_FORCEINLINE double smax_pos_d(double a, double b, double k) noexcept {
    const double m = std::min(-a, -b);
    const double diff = k - math::fast_fabs_d(b - a);
    if (diff <= 0.0) return -m;
    const double h = diff / k;
    return -(m - h * h * k * 0.25);
}

ISLWE_FORCEINLINE double smax_050_d(double a, double b) noexcept {
    const double m = std::min(-a, -b);
    const double diff = 0.50 - math::fast_fabs_d(b - a);
    if (diff <= 0.0) return -m;
    const double h = diff * 2.0;
    return -(m - h * h * 0.50 * 0.25);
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

// The layer of a room's air at this height: 0 the sump, 1 the middle, 2 under the roof (§9.1)
[[nodiscard]] inline std::uint8_t gas_zone_at(const ChunkPlan& plan, float ly, bool lying = false) noexcept {
    const float above_floor = ly - plan.floor_ly;
    return (above_floor < 0.85f || lying) ? 0u : ((above_floor > 3.8f) ? 2u : 1u);
}

inline Vec3Mm chunk_local_f_to_mm(ChunkCoord3D c, float lx, float ly, float lz) noexcept {
    return Vec3Mm{c.x * kChunkExtentMm + math::fast_llround_i64(static_cast<double>(lx) * 1000.0),
                  c.y * kChunkExtentMm + math::fast_llround_i64(static_cast<double>(ly) * 1000.0),
                  c.z * kChunkExtentMm + math::fast_llround_i64(static_cast<double>(lz) * 1000.0)};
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
        const double horiz = math::fast_sqrt_d(dx * dx + dz * dz);
        const double arch_y = (dy > 0.0) ? (dy * 0.84) : (dy * 1.10);
        return math::fast_sqrt_d(horiz * horiz + arch_y * arch_y) - r;
    }
    return math::fast_sqrt_d(dx * dx + dy * dy + dz * dz) - r;
}

inline double eval_ellipsoid_d(double wx, double wy, double wz, double cx, double cy, double cz, double rx, double ry,
                               double rz) noexcept {
    const double irx = 1.0 / std::max(rx, 1.0);
    const double iry = 1.0 / std::max(ry, 1.0);
    const double irz = 1.0 / std::max(rz, 1.0);
    const double dx = (wx - cx) * irx;
    const double dy = (wy - cy) * iry;
    const double dz = (wz - cz) * irz;
    const double k0 = math::fast_sqrt_d(dx * dx + dy * dy + dz * dz);
    if (k0 < 1e-9) return -std::min({rx, ry, rz});
    const double gx = dx * irx, gy = dy * iry, gz = dz * irz;
    const double k1 = std::max(math::fast_sqrt_d(gx * gx + gy * gy + gz * gz), 1e-9);
    return k0 * (k0 - 1.0) / k1;
}

ISLWE_FORCEINLINE double eval_ellipsoid_precomp_d(double wx, double wy, double wz, double cx, double cy, double cz,
                                                  double irx, double iry, double irz, double min_r) noexcept {
    const double dx = (wx - cx) * irx;
    const double dy = (wy - cy) * iry;
    const double dz = (wz - cz) * irz;
    const double k0 = math::fast_sqrt_d(dx * dx + dy * dy + dz * dz);
    if (k0 < 1e-9) return -min_r;
    const double gx = dx * irx, gy = dy * iry, gz = dz * irz;
    const double k1 = std::max(math::fast_sqrt_d(gx * gx + gy * gy + gz * gz), 1e-9);
    return k0 * (k0 - 1.0) / k1;
}

ISLWE_FORCEINLINE double eval_box_d(double wx, double wy, double wz, double cx, double cy, double cz, double hx,
                                    double hy, double hz) noexcept {
    const double qx = math::fast_fabs_d(wx - cx) - hx;
    const double qy = math::fast_fabs_d(wy - cy) - hy;
    const double qz = math::fast_fabs_d(wz - cz) - hz;
    const double qmax = std::max({qx, qy, qz});
    if (qmax == 0.0) return 0.0;
    if (qmax < 0.0) return qmax;
    const double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0), oz = std::max(qz, 0.0);
    return math::fast_sqrt_d(ox * ox + oy * oy + oz * oz);
}

ISLWE_FORCEINLINE std::pair<double, double> box_interval_d(double lmin_x, double lmin_y, double lmin_z, double lmax_x,
                                                           double lmax_y, double lmax_z, double cx, double cy,
                                                           double cz, double hx, double hy, double hz) noexcept {
    auto abs_range = [](double a, double b, double c) noexcept -> std::pair<double, double> {
        const double lo = (a <= c && c <= b) ? 0.0 : std::min(math::fast_fabs_d(a - c), math::fast_fabs_d(b - c));
        const double hi = std::max(math::fast_fabs_d(a - c), math::fast_fabs_d(b - c));
        return {lo, hi};
    };
    const auto [ax_lo, ax_hi] = abs_range(lmin_x, lmax_x, cx);
    const auto [ay_lo, ay_hi] = abs_range(lmin_y, lmax_y, cy);
    const auto [az_lo, az_hi] = abs_range(lmin_z, lmax_z, cz);
    const double qlo_x = ax_lo - hx, qlo_y = ay_lo - hy, qlo_z = az_lo - hz;
    const double qhi_x = ax_hi - hx, qhi_y = ay_hi - hy, qhi_z = az_hi - hz;
    const double qlo_max = std::max({qlo_x, qlo_y, qlo_z});
    const double qhi_max = std::max({qhi_x, qhi_y, qhi_z});
    const double bx_lo = (qlo_max <= 0.0) ? qlo_max
                                          : math::fast_sqrt_d(std::max(qlo_x, 0.0) * std::max(qlo_x, 0.0) +
                                                              std::max(qlo_y, 0.0) * std::max(qlo_y, 0.0) +
                                                              std::max(qlo_z, 0.0) * std::max(qlo_z, 0.0));
    const double bx_hi = (qhi_max <= 0.0) ? qhi_max
                                          : math::fast_sqrt_d(std::max(qhi_x, 0.0) * std::max(qhi_x, 0.0) +
                                                              std::max(qhi_y, 0.0) * std::max(qhi_y, 0.0) +
                                                              std::max(qhi_z, 0.0) * std::max(qhi_z, 0.0));
    return {bx_lo - 1e-4, bx_hi + 1e-4};
}

// The nearest place around `base` that has room for an animal, at most 4 m to the side
template <typename HasRoom> std::optional<Vec3Mm> nearest_room_mm(Vec3Mm base, HasRoom&& has_room) {
    static constexpr std::array<std::array<std::int64_t, 2>, 8> kSides = {
        {{500, 0}, {354, 354}, {0, 500}, {-354, 354}, {-500, 0}, {-354, -354}, {0, -500}, {354, -354}}};
    for (std::int64_t ring = 0; ring <= 8; ++ring) {
        for (const auto& [sx, sz] : kSides) {
            for (const std::int64_t rise : {0LL, -150LL, -400LL, 400LL}) {
                const Vec3Mm at{base.x + ring * sx, base.y + rise, base.z + ring * sz};
                if (has_room(at)) return at;
            }
        }
    }
    return std::nullopt;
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
        const double qh = math::fast_sqrt_d(dx * dx + dz * dz) - hx;
        const double qv = math::fast_fabs_d(dy) - hy;
        const double oh = std::max(qh, 0.0), ov = std::max(qv, 0.0);
        return math::fast_sqrt_d(oh * oh + ov * ov) + std::min(std::max(qh, qv), 0.0);
    }
    if (c.shape == ColliderShape::Sphere) {
        return math::fast_sqrt_d(dx * dx + dy * dy + dz * dz) - hx;
    }
    return eval_box_d(dx, dy, dz, 0.0, 0.0, 0.0, hx, hy, hz);
}

// So far a point is from a body along one axis. eval_collider_mm_d() is never less.
inline std::int64_t beside_collider_mm(const SolidColliderMm& c, Vec3Mm rel_mm) noexcept {
    const std::int64_t hx = c.half_extents_mm.x;
    const std::int64_t hy = (c.shape == ColliderShape::Sphere) ? hx : c.half_extents_mm.y;
    const std::int64_t hz = (c.shape == ColliderShape::Box) ? c.half_extents_mm.z : hx;
    return std::max({std::llabs(rel_mm.x - c.local_mm.x) - hx, std::llabs(rel_mm.y - c.local_mm.y) - hy,
                     std::llabs(rel_mm.z - c.local_mm.z) - hz});
}

// The body of a laden cart or of a sluice capstan, as they are drawn in worlds of 3.7.0 and later. `rel_mm` is from
// where it stands.
inline double drawn_thing_mm_d(InteractiveKind kind, Vec3Mm rel_mm) noexcept {
    const auto part = [&](ColliderShape shape, std::int64_t up_mm, Vec3Mm half_mm) {
        return eval_collider_mm_d(SolidColliderMm{shape, Vec3Mm{0LL, up_mm, 0LL}, half_mm}, rel_mm);
    };
    if (kind == InteractiveKind::Minecart) return part(ColliderShape::Box, 610LL, Vec3Mm{530LL, 610LL, 790LL});
    // The pedestal and the hand wheel. A body is asked at its middle and at its crown whether it stands free, and 440
    // mm are what neither can miss when its feet are a little lower than the pedestal.
    return std::min(part(ColliderShape::CylinderY, 500LL, Vec3Mm{200LL, 500LL, 200LL}),
                    part(ColliderShape::CylinderY, 1'120LL, Vec3Mm{500LL, 220LL, 500LL}));
}

constexpr std::int64_t kGateWayUs = 1'500'000; // From shut to fully open

// How far a portcullis hangs above its shut place. A part of it stays in sight at the top when it is open.
inline std::int64_t gate_lift_mm(const SolidColliderMm& shut, std::int64_t way_us) noexcept {
    return std::max<std::int64_t>(3'850LL, 2LL * shut.half_extents_mm.y - 350LL) * way_us / kGateWayUs;
}

// What is left of a moving portcullis in its passage: the shut box with a raised lower edge
inline std::optional<SolidColliderMm> raised_gate(const SolidColliderMm& shut, std::int64_t way_us) noexcept {
    const std::int64_t half_mm = shut.half_extents_mm.y - (gate_lift_mm(shut, way_us) + 1LL) / 2LL;
    if (half_mm <= 0LL || way_us >= kGateWayUs) return std::nullopt;
    SolidColliderMm gate = shut;
    gate.half_extents_mm.y = half_mm;
    gate.local_mm.y = shut.local_mm.y + shut.half_extents_mm.y - half_mm;
    return gate;
}

inline ChunkCoord3D chunk_at(Vec3Mm p) noexcept {
    return ChunkCoord3D{floor_div(p.x, kChunkExtentMm), floor_div(p.y, kChunkExtentMm), floor_div(p.z, kChunkExtentMm)};
}

// Whether a body stands under a portcullis or in it: `reach_mm` wide around its axis, from its feet to its top
inline bool stands_in_gate(const SolidColliderMm& shut, Vec3Mm rel_feet_mm, std::int64_t reach_mm,
                           std::int64_t height_mm) noexcept {
    return std::llabs(rel_feet_mm.x - shut.local_mm.x) < shut.half_extents_mm.x + reach_mm &&
           std::llabs(rel_feet_mm.z - shut.local_mm.z) < shut.half_extents_mm.z + reach_mm &&
           rel_feet_mm.y < shut.local_mm.y + shut.half_extents_mm.y &&
           rel_feet_mm.y + height_mm > shut.local_mm.y - shut.half_extents_mm.y;
}

inline const SolidColliderMm* shut_gate_of(const ChunkPlan& plan) noexcept {
    if (!plan.has_portcullis_gate) return nullptr;
    const auto it = std::find_if(plan.prop_colliders.begin(), plan.prop_colliders.end(),
                                 [](const SolidColliderMm& c) { return c.is_gate; });
    return (it != plan.prop_colliders.end()) ? &*it : nullptr;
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
        const double abs_dz = math::fast_fabs_d(lz - hub_lz);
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
            const double sd = math::fast_sqrt_d(sx * sx + sz * sz);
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
            const double st = 1.0 - math::fast_sqrt_d(ud2) / shoal_r;
            const double shoal_y = floor_ly + 0.22;
            y_fl = y_fl + (shoal_y - y_fl) * std::clamp(st * 1.9, 0.0, 1.0);
        }
    }

    if (nb.portal_down) {
        const double sx = lx - static_cast<double>(nb.down_shaft_lx);
        const double sz = lz - static_cast<double>(nb.down_shaft_lz);
        const double sd = math::fast_sqrt_d(sx * sx + sz * sz);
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

template <std::int64_t Divisor> [[nodiscard]] inline std::int64_t fast_floor_mod_const(std::int64_t x) noexcept {
    return (x >= 0LL) ? (x % Divisor) : floor_mod(x, Divisor);
}

struct ReliefAxisMemo {
    math::GradNoise3AxisMemo grad;
    math::ValueNoise3CellMemo val;
    bool has_xz;
    std::int64_t last_wx;
    std::int64_t last_wz;
    std::int64_t last_warp_q;

    ReliefAxisMemo() noexcept : grad(), val(), has_xz(false) {}
};

// WorldKey-keyed integer-millimetre geological rock relief in binary64 meters (zero float coordinate drift, AP1-B4/B6)
inline double rock_geological_relief_from_samples_m_d(Vec3Mm w_mm, const math::GradNoise3Sample& g1, std::int64_t n2_q,
                                                      std::uint16_t mat_id) noexcept {
    const double n1 = static_cast<double>(g1.value_q16) * (1.0 / 65536.0);
    const double n2 = static_cast<double>(n2_q) * (1.0 / 65536.0);

    if (mat_id == 1) {
        return n1 * 0.10 + n2 * 0.05;
    }
    const double ridge = 1.0 - math::fast_fabs_d(n2);
    // Exact modulo-wrapped Q16.16 strata phase (precision-invariant for any int64_t mm!)
    const std::int64_t horiz_phase =
        (fast_floor_mod_const<78'540LL>(w_mm.x) * 80LL + fast_floor_mod_const<69'813LL>(w_mm.z) * 90LL) / 1000LL;
    const std::int64_t horiz_q = (horiz_phase * 65536LL) / 1000LL;
    const std::int64_t warp_q = math::mul_q16(math::sin_q16(horiz_q), 78643LL); // * 1.2
    const std::int64_t y_mod = fast_floor_mod_const<100'000LL>(w_mm.y);
    const std::int64_t y_q = (y_mod * 108134LL) / 1000LL; // 1.65 rad/m
    const double strata =
        static_cast<double>(math::sin_q16(y_q + math::mul_q16(g1.value_q16, 121242LL) + warp_q)) * (1.0 / 65536.0);
    if (mat_id == 7) {
        return n1 * 0.40 + (ridge - 0.55) * 0.48 + strata * 0.20;
    }
    const std::int64_t shelf_y_q = (y_mod * 47186LL) / 1000LL; // 0.72 rad/m
    const double shelf =
        static_cast<double>(math::sin_q16(shelf_y_q + math::mul_q16(g1.value_q16, 58982LL))) * (0.22 / 65536.0);
    return n1 * 0.44 + (ridge - 0.50) * 0.42 + strata * 0.24 + shelf;
}

ISLWE_FORCEINLINE double rock_geological_relief_from_samples_memo_m_d(Vec3Mm w_mm, const math::GradNoise3Sample& g1,
                                                                      std::int64_t n2_q, std::uint16_t mat_id,
                                                                      ReliefAxisMemo& memo) noexcept {
    const double n1 = static_cast<double>(g1.value_q16) * (1.0 / 65536.0);
    const double n2 = static_cast<double>(n2_q) * (1.0 / 65536.0);

    if (mat_id == 1) {
        return n1 * 0.10 + n2 * 0.05;
    }
    const double ridge = 1.0 - math::fast_fabs_d(n2);
    std::int64_t warp_q = memo.last_warp_q;
    if (!memo.has_xz || w_mm.x != memo.last_wx || w_mm.z != memo.last_wz) {
        const std::int64_t horiz_phase =
            (fast_floor_mod_const<78'540LL>(w_mm.x) * 80LL + fast_floor_mod_const<69'813LL>(w_mm.z) * 90LL) / 1000LL;
        const std::int64_t horiz_q = (horiz_phase * 65536LL) / 1000LL;
        warp_q = math::mul_q16(math::sin_q16(horiz_q), 78643LL);
        memo.has_xz = true;
        memo.last_wx = w_mm.x;
        memo.last_wz = w_mm.z;
        memo.last_warp_q = warp_q;
    }
    const std::int64_t y_mod = fast_floor_mod_const<100'000LL>(w_mm.y);
    const std::int64_t y_q = (y_mod * 108134LL) / 1000LL;
    const double strata =
        static_cast<double>(math::sin_q16(y_q + math::mul_q16(g1.value_q16, 121242LL) + warp_q)) * (1.0 / 65536.0);
    if (mat_id == 7) {
        return n1 * 0.40 + (ridge - 0.55) * 0.48 + strata * 0.20;
    }
    const std::int64_t shelf_y_q = (y_mod * 47186LL) / 1000LL;
    const double shelf =
        static_cast<double>(math::sin_q16(shelf_y_q + math::mul_q16(g1.value_q16, 58982LL))) * (0.22 / 65536.0);
    return n1 * 0.44 + (ridge - 0.50) * 0.42 + strata * 0.24 + shelf;
}

inline double rock_geological_relief_cached_memo_m_d(const math::CachedGradNoise3& g_cache,
                                                     const math::CachedValueNoise3& v_cache, MacroCoord macro,
                                                     Vec3Mm p_mm, std::uint16_t mat_id, ReliefAxisMemo& memo) noexcept {
    const Vec3Mm w_mm{p_mm.x + macro.x * kMacroExtentMm, p_mm.y + macro.y * kMacroExtentMm,
                      p_mm.z + macro.z * kMacroExtentMm};
    const auto g1 = g_cache.sample_memo(w_mm, memo.grad);
    const Vec3Mm w2_mm{w_mm.x + math::mul_q16(g1.dx_q16, 480LL) + math::mul_q16(g1.value_q16, 2200LL),
                       w_mm.y + math::mul_q16(g1.dy_q16, 360LL),
                       w_mm.z + math::mul_q16(g1.dz_q16, 480LL) - math::mul_q16(g1.value_q16, 1900LL)};
    const std::int64_t n2_q = v_cache.sample_memo(w2_mm, memo.val);
    return rock_geological_relief_from_samples_memo_m_d(w_mm, g1, n2_q, mat_id, memo);
}

inline double rock_geological_relief_lazy_memo_m_d(math::CachedGradNoise3& g_cache, math::CachedValueNoise3& v_cache,
                                                   MacroCoord macro, Vec3Mm p_mm, std::uint16_t mat_id,
                                                   ReliefAxisMemo& memo) noexcept {
    const Vec3Mm w_mm{p_mm.x + macro.x * kMacroExtentMm, p_mm.y + macro.y * kMacroExtentMm,
                      p_mm.z + macro.z * kMacroExtentMm};
    const auto g1 = g_cache.sample_lazy_memo(w_mm, memo.grad);
    const Vec3Mm w2_mm{w_mm.x + math::mul_q16(g1.dx_q16, 480LL) + math::mul_q16(g1.value_q16, 2200LL),
                       w_mm.y + math::mul_q16(g1.dy_q16, 360LL),
                       w_mm.z + math::mul_q16(g1.dz_q16, 480LL) - math::mul_q16(g1.value_q16, 1900LL)};
    const std::int64_t n2_q = v_cache.sample_lazy_memo(w2_mm, memo.val);
    return rock_geological_relief_from_samples_memo_m_d(w_mm, g1, n2_q, mat_id, memo);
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
    struct LobePrecomp {
        double cx{}, cy{}, cz{};
        double irx{}, iry{}, irz{}, min_r{};
        double rx{}, ry{}, rz{}, min_r_ax{}, max_r_ax{}, inv_min_r_ax{};
        double bmin_x{}, bmin_y{}, bmin_z{};
        double bmax_x{}, bmax_y{}, bmax_z{};
    };
    struct TaggedChamber {
        const ChunkPlan* plan{nullptr};
        Vec3Mm origin_mm{};
        AabbMm global_bounds_mm{};
        double hub_lx{}, hub_ly{}, hub_lz{};
        double floor_ly{}, water_ly{};
        double shell_min_x{}, shell_min_y{}, shell_min_z{};
        double shell_max_x{}, shell_max_y{}, shell_max_z{};
        double shell_lb_slope{1.0};
        double shell_lb_bias{0.01};
        double box_cy{}, box_hx{}, box_hy{}, box_hz{}, smin_k{};
        double ell_cy{}, ell_irx{}, ell_iry{}, ell_irz{}, ell_min_r{}, ell_rx{1.0}, ell_ry{1.0}, ell_rz{1.0},
            ell_min_r_ax{1.0}, ell_max_r{1.0}, ell_inv_min_r_ax{1.0};
        std::array<LobePrecomp, 2> lobes{};
        std::uint8_t num_lobes{0};
        std::uint8_t shell_kind{0};
        bool has_extra_lobes{false};
        bool has_secret_vault{false};
        double sv_lx{}, sv_ly{}, sv_lz{}, sv_r{}, sv_damp_r2{};
        bool has_water{false};
        bool is_settlement{false};
        bool portal_down{false};
        bool portal_up{false};
        bool has_damp_zones{false};
        double floor_rx_den{4.0}, floor_rz_den{4.0};
        double down_lx{}, down_lz{}, down_r0{}, down_r1{}, down_r1_guard_sq{}, down_r_range{}, down_base_y{},
            down_lip_y{}, down_damp_r2{};
        double up_lx{}, up_lz{}, up_shoal_r{}, up_shoal_r2{}, up_damp_r2{};
        std::uint16_t mat_id{0};
    };
    struct TaggedCapsule {
        Vec3Mm origin_mm{};
        AabbMm global_bounds_mm{};
        double bmin_x{}, bmin_y{}, bmin_z{};
        double bmax_x{}, bmax_y{}, bmax_z{};
        double seg_min_x{}, seg_min_y{}, seg_min_z{};
        double seg_max_x{}, seg_max_y{}, seg_max_z{};
        double ax{}, ay{}, az{};
        double bax{}, bay{}, baz{}, baba{};
        double ra{}, rb{}, r_max{}, floor_a{}, floor_b{}, min_fl{}, max_fl{};
        double seg_len{}, half_seg_len{}, qa_ext{}, tx{}, tz{};
        double r_max_94{};
        double lip{1.0};
        std::uint16_t mat_id{0};
        bool has_floor{false};
        bool is_arch_vault{false};
    };
    struct TaggedCsg {
        Vec3Mm origin_mm{};
        AabbMm global_bounds_mm{};
        const geometry::SdfGraph* graph{nullptr};
        geometry::SdfGraph::NodeId root{geometry::SdfGraph::kInvalidNode};
        std::uint16_t mat_id{0};
    };
    struct TaggedMegaVault {
        MegaCavernVaultSpec spec{};
        std::uint16_t mat_id{0};
    };
    struct PrecompPropGroup { // A few bodies of a plan, which follow each other in it and so stand together
        ChunkCoord3D plan_coord{};
        Vec3Mm origin_mm{};
        AabbMm expanded_bounds_mm{};
        AabbMm tight_bounds_mm{};
        bool has_gate{false};
        std::vector<SolidColliderMm> colliders;
    };
    struct FlatPropCollider {
        ChunkCoord3D plan_coord{};
        Vec3Mm origin_mm{};
        AabbMm expanded_bounds_mm{};
        SolidColliderMm col{};
        std::int64_t hx_mm{0};
        std::int64_t hy_mm{0};
        std::int64_t hz_mm{0};
    };

    // Single-line helpers in infinite_world_internal.hpp: keep force-inlined and hardware-sqrt/fabs
    [[nodiscard]] ISLWE_FORCEINLINE static double eval_mega_cavern_vault_m_d(const MegaCavernVaultSpec& mv,
                                                                             Vec3Mm p_mm) noexcept {
        if (!mv.active) return -16.384;
        const double cx = static_cast<double>(mv.center_mm.x) * 0.001;
        const double cy = static_cast<double>(mv.center_mm.y) * 0.001;
        const double cz = static_cast<double>(mv.center_mm.z) * 0.001;
        const double px = static_cast<double>(p_mm.x) * 0.001;
        const double py = static_cast<double>(p_mm.y) * 0.001;
        const double pz = static_cast<double>(p_mm.z) * 0.001;
        const double rx = std::max(1.0, static_cast<double>(mv.rx_mm) * 0.001);
        const double ry = std::max(1.0, static_cast<double>(mv.ry_mm) * 0.001);
        const double rz = std::max(1.0, static_cast<double>(mv.rz_mm) * 0.001);
        const double min_r = std::min({rx, ry, rz});
        const double ux = (px - cx) / rx, uy = (py - cy) / ry, uz = (pz - cz) / rz;
        const double k0 = math::fast_sqrt_d(ux * ux + uy * uy + uz * uz);
        const double d_vault = -(k0 - 1.0) * min_r;
        const double d_floor = py - static_cast<double>(mv.floor_y_mm) * 0.001;
        const double d_ceil = static_cast<double>(mv.ceiling_y_mm) * 0.001 - py;
        return std::min({d_vault, d_floor, d_ceil});
    }

    WorldKey world_key_{};
    MacroCoord macro_shift_{};
    std::vector<TaggedChamber> chambers;
    std::vector<TaggedCapsule> horiz;
    std::vector<TaggedCapsule> sloped_ramps;
    std::vector<TaggedCapsule> all_ramps;
    std::vector<TaggedCapsule> shafts;
    std::vector<TaggedCsg> csgs;
    std::vector<TaggedMegaVault> mega_vaults;
    std::vector<TaggedCapsule> speleothems;
    std::vector<std::shared_ptr<const ChunkPlan>> held_plans;
    std::vector<PrecompPropGroup> prop_groups;
    std::vector<FlatPropCollider> flat_props;
    std::vector<std::uint32_t> cell_props_;       // For each cell, which of flat_props are within 600 mm of it
    std::vector<std::uint32_t> cell_props_begin_; // Where those of a cell begin; empty without cells
    // eval_mm_d and eval_plans_mm_d give the same bits in the whole domain. Not so where a solid model reaches into it:
    // only the plans count the depth in the rock outside the box of each part of the model.
    bool same_as_plans{true};
    bool uniform_mat{true};
    std::uint16_t single_mat_id{0};
    math::CachedGradNoise3 relief_grad_{};
    math::CachedValueNoise3 relief_val_{};
    struct CellMasks {
        std::uint32_t chambers{};
        std::uint32_t ch_hits_damp{0xFFFFFFFFu};
        std::uint32_t shafts{};
        std::uint32_t csgs{};
        std::uint64_t horiz{};
        std::uint64_t sloped_ramps{};
        std::uint64_t all_ramps{};
        std::uint64_t speleothems{};
        std::int16_t uniform_mat_id{-1};
    };
    // Filled in on first use, by one thread. Several threads may evaluate where prune_cells_in() has been before.
    mutable std::vector<CellMasks> cell_masks_;
    mutable std::array<std::uint8_t, 4096> cell_pruned_{};
    AabbMm grid_domain_mm_{};
    std::int64_t cell_step_x_{2048LL};
    std::int64_t cell_step_y_{2048LL};
    std::int64_t cell_step_z_{2048LL};
    std::uint64_t inv_step_x_q32_{0ull};
    std::uint64_t inv_step_y_q32_{0ull};
    std::uint64_t inv_step_z_q32_{0ull};
    bool use_grid_masks_{false};

    [[nodiscard]] static int grid_cell_16(std::int64_t rel, std::int64_t step, std::uint64_t inv32) noexcept {
        if (rel <= 0LL) return 0;
        const auto urel = static_cast<std::uint64_t>(rel);
        const auto ustep = static_cast<std::uint64_t>(step);
        std::uint64_t q = (urel * inv32) >> 32;
        if ((q + 1ull) * ustep <= urel) ++q;
        return static_cast<int>(std::min<std::uint64_t>(q, 15ull));
    }

    static TaggedChamber make_tagged_chamber(const ChunkPlan* nb, Vec3Mm orig_mm, const AabbMm& nb_g) noexcept {
        TaggedChamber ch{};
        ch.plan = nb;
        ch.origin_mm = orig_mm;
        ch.global_bounds_mm = nb_g;
        ch.mat_id = nb->primary_mat_id;
        ch.hub_lx = static_cast<double>(nb->hub_lx);
        ch.hub_ly = static_cast<double>(nb->hub_ly);
        ch.hub_lz = static_cast<double>(nb->hub_lz);
        ch.floor_ly = static_cast<double>(nb->floor_ly);
        ch.water_ly = static_cast<double>(nb->water_ly);
        const double hub_rx = static_cast<double>(nb->hub_rx);
        const double hub_ry = static_cast<double>(nb->hub_ry);
        const double hub_rz = static_cast<double>(nb->hub_rz);

        double smin_x = 0.0, smin_y = 0.0, smin_z = 0.0;
        double smax_x = 0.0, smax_y = 0.0, smax_z = 0.0;
        double min_slope = 1.0;

        auto include_aabb = [&](double min_x, double min_y, double min_z, double max_x, double max_y, double max_z,
                                bool first) {
            if (first) {
                smin_x = min_x;
                smin_y = min_y;
                smin_z = min_z;
                smax_x = max_x;
                smax_y = max_y;
                smax_z = max_z;
            } else {
                smin_x = std::min(smin_x, min_x);
                smin_y = std::min(smin_y, min_y);
                smin_z = std::min(smin_z, min_z);
                smax_x = std::max(smax_x, max_x);
                smax_y = std::max(smax_y, max_y);
                smax_z = std::max(smax_z, max_z);
            }
        };

        auto set_ellipsoid = [&](double rx, double ry, double rz, double cy, bool first) {
            const double erx = std::max(rx, 1.0);
            const double ery = std::max(ry, 1.0);
            const double erz = std::max(rz, 1.0);
            ch.ell_rx = erx;
            ch.ell_ry = ery;
            ch.ell_rz = erz;
            ch.ell_cy = cy;
            ch.ell_irx = 1.0 / erx;
            ch.ell_iry = 1.0 / ery;
            ch.ell_irz = 1.0 / erz;
            ch.ell_min_r = std::min({rx, ry, rz});
            ch.ell_min_r_ax = std::min({erx, ery, erz});
            ch.ell_max_r = std::max({erx, ery, erz});
            ch.ell_inv_min_r_ax = 1.0 / ch.ell_min_r_ax;
            min_slope = std::min(min_slope, ch.ell_min_r_ax / ch.ell_max_r);
            include_aabb(ch.hub_lx - erx, cy - ery, ch.hub_lz - erz, ch.hub_lx + erx, cy + ery, ch.hub_lz + erz, first);
        };

        if (nb->archetype == ChunkArchetype::AncientDungeon || nb->archetype == ChunkArchetype::DelverMine ||
            nb->archetype == ChunkArchetype::SubterraneanSettlement) {
            ch.shell_kind = 1u;
            double ell_rx = 0.0, ell_ry = 0.0, ell_rz = 0.0, ell_cy = 0.0;
            if (nb->archetype == ChunkArchetype::AncientDungeon) {
                ch.box_cy = ch.floor_ly + 2.6;
                ch.box_hx = hub_rx * 0.78;
                ch.box_hy = 3.0;
                ch.box_hz = hub_rz * 0.78;
                ell_cy = ch.floor_ly + 4.4;
                ell_rx = hub_rx * 0.86;
                ell_ry = 5.2;
                ell_rz = hub_rz * 0.86;
                ch.smin_k = 0.85;
            } else if (nb->archetype == ChunkArchetype::DelverMine) {
                ch.box_cy = ch.floor_ly + 2.4;
                ch.box_hx = hub_rx * 0.82;
                ch.box_hy = 2.8;
                ch.box_hz = hub_rz * 0.72;
                ell_cy = ch.floor_ly + 4.0;
                ell_rx = hub_rx * 0.88;
                ell_ry = 4.6;
                ell_rz = hub_rz * 0.80;
                ch.smin_k = 1.1;
            } else {
                ch.box_cy = ch.floor_ly + 3.6;
                ch.box_hx = 12.4;
                ch.box_hy = 4.0;
                ch.box_hz = 12.4;
                ell_cy = ch.floor_ly + 5.8;
                ell_rx = 13.8;
                ell_ry = 7.0;
                ell_rz = 13.8;
                ch.smin_k = 1.25;
            }
            include_aabb(ch.hub_lx - ch.box_hx, ch.box_cy - ch.box_hy, ch.hub_lz - ch.box_hz, ch.hub_lx + ch.box_hx,
                         ch.box_cy + ch.box_hy, ch.hub_lz + ch.box_hz, true);
            set_ellipsoid(ell_rx, ell_ry, ell_rz, ell_cy, false);
            ch.shell_lb_bias = 0.25 * ch.smin_k + 0.01;
        } else {
            ch.shell_kind = 0u;
            set_ellipsoid(hub_rx, hub_ry, hub_rz, ch.hub_ly, true);
            const std::size_t nl = nb->secondary_lobes.size();
            ch.num_lobes = static_cast<std::uint8_t>(std::min<std::size_t>(nl, 2u));
            ch.has_extra_lobes = (nl > 2u);
            for (std::size_t i = 0; i < nl; ++i) {
                const auto& lb = nb->secondary_lobes[i];
                const double cx = static_cast<double>(lb.cx);
                const double cy = static_cast<double>(lb.cy);
                const double cz = static_cast<double>(lb.cz);
                const double rx = static_cast<double>(lb.rx);
                const double ry = static_cast<double>(lb.ry);
                const double rz = static_cast<double>(lb.rz);
                const double erx = std::max(rx, 1.0);
                const double ery = std::max(ry, 1.0);
                const double erz = std::max(rz, 1.0);
                min_slope = std::min(min_slope, std::min({erx, ery, erz}) / std::max({erx, ery, erz}));
                include_aabb(cx - erx, cy - ery, cz - erz, cx + erx, cy + ery, cz + erz, false);
                if (i < 2u) {
                    LobePrecomp& dst = ch.lobes[i];
                    dst.cx = cx;
                    dst.cy = cy;
                    dst.cz = cz;
                    dst.irx = 1.0 / erx;
                    dst.iry = 1.0 / ery;
                    dst.irz = 1.0 / erz;
                    dst.min_r = std::min({rx, ry, rz});
                    dst.rx = erx;
                    dst.ry = ery;
                    dst.rz = erz;
                    dst.min_r_ax = std::min({erx, ery, erz});
                    dst.max_r_ax = std::max({erx, ery, erz});
                    dst.inv_min_r_ax = 1.0 / dst.min_r_ax;
                    dst.bmin_x = static_cast<double>(lb.bounds.min_x);
                    dst.bmin_y = static_cast<double>(lb.bounds.min_y);
                    dst.bmin_z = static_cast<double>(lb.bounds.min_z);
                    dst.bmax_x = static_cast<double>(lb.bounds.max_x);
                    dst.bmax_y = static_cast<double>(lb.bounds.max_y);
                    dst.bmax_z = static_cast<double>(lb.bounds.max_z);
                }
            }
            ch.shell_lb_bias = 0.25 * 2.2 * static_cast<double>(nl) + 0.01;
        }

        ch.has_secret_vault = nb->has_secret_vault;
        if (nb->has_secret_vault) {
            ch.sv_lx = static_cast<double>(nb->secret_vault_lx);
            ch.sv_ly = static_cast<double>(nb->secret_vault_ly);
            ch.sv_lz = static_cast<double>(nb->secret_vault_lz);
            ch.sv_r = static_cast<double>(nb->secret_vault_r);
            const double damp_r = ch.sv_r + 1.5;
            ch.sv_damp_r2 = damp_r * damp_r;
            include_aabb(ch.sv_lx - ch.sv_r, ch.sv_ly - 1.95, ch.sv_lz - ch.sv_r, ch.sv_lx + ch.sv_r, ch.sv_ly + 1.95,
                         ch.sv_lz + ch.sv_r, false);
        }

        ch.shell_min_x = smin_x;
        ch.shell_min_y = smin_y;
        ch.shell_min_z = smin_z;
        ch.shell_max_x = smax_x;
        ch.shell_max_y = smax_y;
        ch.shell_max_z = smax_z;
        ch.shell_lb_slope = 0.99 * min_slope;

        ch.has_water = nb->has_water;
        ch.is_settlement = (nb->archetype == ChunkArchetype::SubterraneanSettlement);
        ch.portal_down = nb->portal_down;
        ch.portal_up = nb->portal_up;
        ch.has_damp_zones = nb->has_secret_vault || (nb->has_water && (nb->portal_down || nb->portal_up));
        ch.floor_rx_den = std::max(hub_rx * hub_rx * 0.56, 4.0);
        ch.floor_rz_den = std::max(hub_rz * hub_rz * 0.56, 4.0);
        if (nb->portal_down) {
            ch.down_lx = static_cast<double>(nb->down_shaft_lx);
            ch.down_lz = static_cast<double>(nb->down_shaft_lz);
            const double sr = static_cast<double>(nb->down_shaft_r);
            ch.down_r0 = sr + 0.10;
            ch.down_r1 = sr + (ch.is_settlement ? 2.35 : 2.45);
            ch.down_r1_guard_sq = (ch.down_r1 + 1e-6) * (ch.down_r1 + 1e-6);
            ch.down_r_range = std::max(ch.down_r1 - ch.down_r0, 0.2);
            ch.down_base_y = ch.floor_ly - (ch.is_settlement ? 0.85 : 0.45);
            ch.down_lip_y = ch.is_settlement ? (ch.water_ly - 0.16) : (ch.floor_ly + 0.24);
            const double dr = sr + 2.4;
            ch.down_damp_r2 = dr * dr;
        }
        if (nb->portal_up) {
            ch.up_lx = static_cast<double>(nb->up_shaft_lx);
            ch.up_lz = static_cast<double>(nb->up_shaft_lz);
            const double ur = static_cast<double>(nb->up_shaft_r);
            ch.up_shoal_r = ur + 1.35;
            ch.up_shoal_r2 = ch.up_shoal_r * ch.up_shoal_r;
            const double dr = ur + 1.8;
            ch.up_damp_r2 = dr * dr;
        }
        return ch;
    }

    [[nodiscard]] ISLWE_FORCEINLINE static double eval_chamber_shell_precomp_d(const TaggedChamber& ch, double lx,
                                                                               double ly, double lz) noexcept {
        double d = 0.0;
        if (ch.shell_kind != 0u) {
            const double bx = eval_box_d(lx, ly, lz, ch.hub_lx, ch.box_cy, ch.hub_lz, ch.box_hx, ch.box_hy, ch.box_hz);
            const double dx = (lx - ch.hub_lx) * ch.ell_irx;
            const double dy = (ly - ch.ell_cy) * ch.ell_iry;
            const double dz = (lz - ch.hub_lz) * ch.ell_irz;
            const double u2 = dx * dx + dy * dy + dz * dz;
            const double req_val = bx + ch.smin_k;
            bool skip_dome = false;
            if (req_val >= 0.0) {
                const double req_k0 = 1.0 + req_val * ch.ell_inv_min_r_ax + 1e-4;
                skip_dome = (u2 >= req_k0 * req_k0);
            }
            if (skip_dome) {
                d = bx;
            } else {
                const double k0 = math::fast_sqrt_d(u2);
                double dome = -ch.ell_min_r;
                if (k0 >= 1e-9) {
                    const double gx = dx * ch.ell_irx, gy = dy * ch.ell_iry, gz = dz * ch.ell_irz;
                    const double k1 = std::max(math::fast_sqrt_d(gx * gx + gy * gy + gz * gz), 1e-9);
                    dome = k0 * (k0 - 1.0) / k1;
                }
                d = smin_pos_d(bx, dome, ch.smin_k);
            }
        } else {
            d = eval_ellipsoid_precomp_d(lx, ly, lz, ch.hub_lx, ch.hub_ly, ch.hub_lz, ch.ell_irx, ch.ell_iry,
                                         ch.ell_irz, ch.ell_min_r);
            if (!ch.has_extra_lobes) {
                for (std::uint8_t li = 0u; li < ch.num_lobes; ++li) {
                    const LobePrecomp& lb = ch.lobes[li];
                    if (lx < lb.bmin_x || lx > lb.bmax_x || ly < lb.bmin_y || ly > lb.bmax_y || lz < lb.bmin_z ||
                        lz > lb.bmax_z) {
                        continue;
                    }
                    const double dl =
                        eval_ellipsoid_precomp_d(lx, ly, lz, lb.cx, lb.cy, lb.cz, lb.irx, lb.iry, lb.irz, lb.min_r);
                    d = smin_pos_d(d, dl, 2.2);
                }
            } else {
                for (const auto& lobe : ch.plan->secondary_lobes) {
                    if (!aabb3f_contains_d(lobe.bounds, lx, ly, lz)) continue;
                    const double dl =
                        eval_ellipsoid_d(lx, ly, lz, static_cast<double>(lobe.cx), static_cast<double>(lobe.cy),
                                         static_cast<double>(lobe.cz), static_cast<double>(lobe.rx),
                                         static_cast<double>(lobe.ry), static_cast<double>(lobe.rz));
                    d = smin_pos_d(d, dl, 2.2);
                }
            }
        }
        if (ch.has_secret_vault) {
            const double sv_qx = math::fast_fabs_d(lx - ch.sv_lx) - ch.sv_r;
            if (sv_qx < d) {
                const double sv_qy = math::fast_fabs_d(ly - ch.sv_ly) - 1.95;
                if (sv_qy < d) {
                    const double sv_qz = math::fast_fabs_d(lz - ch.sv_lz) - ch.sv_r;
                    if (sv_qz < d) {
                        const double qmax = std::max({sv_qx, sv_qy, sv_qz});
                        double d_sv = qmax;
                        if (qmax == 0.0) {
                            d_sv = 0.0;
                        } else if (qmax > 0.0) {
                            const double ox = std::max(sv_qx, 0.0), oy = std::max(sv_qy, 0.0),
                                         oz = std::max(sv_qz, 0.0);
                            d_sv = math::fast_sqrt_d(ox * ox + oy * oy + oz * oz);
                        }
                        d = std::min(d, d_sv);
                    }
                }
            }
        }
        return d;
    }

    [[nodiscard]] ISLWE_FORCEINLINE static double eval_chamber_floor_precomp_d(const TaggedChamber& ch, double lx,
                                                                               double lz) noexcept {
        double y_fl = ch.floor_ly;
        if (!ch.has_water) return y_fl;

        if (ch.is_settlement) {
            const double abs_dz = math::fast_fabs_d(lz - ch.hub_lz);
            constexpr double kBankInner = 1.55;
            constexpr double kBankOuter = 2.35;
            if (abs_dz < kBankOuter) {
                const double t = 1.0 - std::clamp((abs_dz - kBankInner) / (kBankOuter - kBankInner), 0.0, 1.0);
                const double smooth = t * t * (3.0 - 2.0 * t);
                y_fl -= 1.36 * smooth;
            }
            if (ch.portal_down) {
                const double sx = lx - ch.down_lx;
                const double sz = lz - ch.down_lz;
                const double sd2 = sx * sx + sz * sz;
                if (sd2 < ch.down_r1_guard_sq) {
                    const double sd = math::fast_sqrt_d(sd2);
                    if (sd < ch.down_r1) {
                        const double t = 1.0 - std::clamp((sd - ch.down_r0) / ch.down_r_range, 0.0, 1.0);
                        y_fl = std::max(y_fl,
                                        ch.down_base_y + (ch.down_lip_y - ch.down_base_y) * (t * t * (3.0 - 2.0 * t)));
                    }
                }
            }
            return y_fl;
        }

        const double dx = lx - ch.hub_lx;
        const double dz = lz - ch.hub_lz;
        const double r_norm2 = (dx * dx) / ch.floor_rx_den + (dz * dz) / ch.floor_rz_den;
        const double bowl = std::clamp((1.0 - r_norm2) * 1.85, 0.0, 1.0);
        y_fl -= 1.38 * (bowl * bowl * (3.0 - 2.0 * bowl));

        if (ch.portal_up) {
            const double ux = lx - ch.up_lx;
            const double uz = lz - ch.up_lz;
            const double ud2 = ux * ux + uz * uz;
            if (ud2 < ch.up_shoal_r2) {
                const double st = 1.0 - math::fast_sqrt_d(ud2) / ch.up_shoal_r;
                const double shoal_y = ch.floor_ly + 0.22;
                y_fl = y_fl + (shoal_y - y_fl) * std::clamp(st * 1.9, 0.0, 1.0);
            }
        }

        if (ch.portal_down) {
            const double sx = lx - ch.down_lx;
            const double sz = lz - ch.down_lz;
            const double sd2 = sx * sx + sz * sz;
            if (sd2 < ch.down_r1_guard_sq) {
                const double sd = math::fast_sqrt_d(sd2);
                if (sd < ch.down_r1) {
                    const double t = 1.0 - std::clamp((sd - ch.down_r0) / ch.down_r_range, 0.0, 1.0);
                    y_fl =
                        std::max(y_fl, ch.down_base_y + (ch.down_lip_y - ch.down_base_y) * (t * t * (3.0 - 2.0 * t)));
                }
            }
        }
        return y_fl;
    }

    static TaggedCapsule make_tagged_capsule(ChunkCoord3D owner, const SdfCapsule3f& c, const AabbMm& g_bounds,
                                             std::uint16_t mat_id) noexcept {
        TaggedCapsule tc{};
        tc.origin_mm = Vec3Mm{owner.x * kChunkExtentMm, owner.y * kChunkExtentMm, owner.z * kChunkExtentMm};
        tc.global_bounds_mm = g_bounds;
        tc.bmin_x = static_cast<double>(c.bounds.min_x);
        tc.bmin_y = static_cast<double>(c.bounds.min_y);
        tc.bmin_z = static_cast<double>(c.bounds.min_z);
        tc.bmax_x = static_cast<double>(c.bounds.max_x);
        tc.bmax_y = static_cast<double>(c.bounds.max_y);
        tc.bmax_z = static_cast<double>(c.bounds.max_z);
        tc.ax = static_cast<double>(c.ax);
        tc.ay = static_cast<double>(c.ay);
        tc.az = static_cast<double>(c.az);
        const double bx = static_cast<double>(c.bx);
        const double by = static_cast<double>(c.by);
        const double bz = static_cast<double>(c.bz);
        tc.seg_min_x = std::min(tc.ax, bx) - 1e-4;
        tc.seg_min_y = std::min(tc.ay, by) - 1e-4;
        tc.seg_min_z = std::min(tc.az, bz) - 1e-4;
        tc.seg_max_x = std::max(tc.ax, bx) + 1e-4;
        tc.seg_max_y = std::max(tc.ay, by) + 1e-4;
        tc.seg_max_z = std::max(tc.az, bz) + 1e-4;
        tc.bax = bx - tc.ax;
        tc.bay = by - tc.ay;
        tc.baz = bz - tc.az;
        tc.baba = tc.bax * tc.bax + tc.bay * tc.bay + tc.baz * tc.baz;
        tc.ra = static_cast<double>(c.ra);
        tc.rb = static_cast<double>(c.rb);
        tc.r_max = std::max(tc.ra, tc.rb);
        tc.floor_a = static_cast<double>(c.floor_a);
        tc.floor_b = static_cast<double>(c.floor_b);
        tc.min_fl = std::min(tc.floor_a, tc.floor_b);
        tc.max_fl = std::max(tc.floor_a, tc.floor_b);
        tc.seg_len = math::fast_sqrt_d(tc.bax * tc.bax + tc.baz * tc.baz);
        tc.half_seg_len = tc.seg_len * 0.5;
        tc.qa_ext = tc.half_seg_len + 0.45;
        tc.r_max_94 = tc.r_max * 0.94;
        if (tc.seg_len > 1e-3) {
            tc.tx = tc.bax / tc.seg_len;
            tc.tz = tc.baz / tc.seg_len;
        }
        tc.has_floor = c.has_floor;
        tc.is_arch_vault = c.is_arch_vault;
        const double slope_r =
            (tc.baba > 1e-12) ? (math::fast_fabs_d(tc.rb - tc.ra) / math::fast_sqrt_d(tc.baba)) : 0.0;
        tc.lip = (tc.is_arch_vault ? 1.10 : 1.0) + slope_r;
        tc.mat_id = mat_id;
        return tc;
    }

    [[nodiscard]] ISLWE_FORCEINLINE static bool capsule_aabb_contains(const TaggedCapsule& tc, double x, double y,
                                                                      double z) noexcept {
        return x >= tc.bmin_x && x <= tc.bmax_x && y >= tc.bmin_y && y <= tc.bmax_y && z >= tc.bmin_z && z <= tc.bmax_z;
    }

    [[nodiscard]] static bool box_hits_damp_zones(const TaggedChamber& ch, double lmin_x, double lmax_x, double lmin_z,
                                                  double lmax_z) noexcept {
        if (!ch.has_damp_zones) return false;
        auto circle_hits = [&](double cx, double cz, double r2) noexcept -> bool {
            const double dx = (cx < lmin_x) ? (lmin_x - cx) : ((cx > lmax_x) ? (cx - lmax_x) : 0.0);
            const double dz = (cz < lmin_z) ? (lmin_z - cz) : ((cz > lmax_z) ? (cz - lmax_z) : 0.0);
            return (dx * dx + dz * dz) < (r2 + 1e-6);
        };
        if (ch.has_secret_vault && circle_hits(ch.sv_lx, ch.sv_lz, ch.sv_damp_r2)) return true;
        if (ch.has_water && ch.portal_down && circle_hits(ch.down_lx, ch.down_lz, ch.down_damp_r2)) return true;
        if (ch.has_water && ch.portal_up && circle_hits(ch.up_lx, ch.up_lz, ch.up_damp_r2)) return true;
        return false;
    }

    [[nodiscard]] ISLWE_FORCEINLINE static double capsule_box_seg_lb_sq(const TaggedCapsule& tc, double lmin_x,
                                                                        double lmin_y, double lmin_z, double lmax_x,
                                                                        double lmax_y, double lmax_z) noexcept {
        const double cdx = (lmax_x < tc.seg_min_x) ? (tc.seg_min_x - lmax_x)
                                                   : ((lmin_x > tc.seg_max_x) ? (lmin_x - tc.seg_max_x) : 0.0);
        const double cdy = (lmax_y < tc.seg_min_y) ? (tc.seg_min_y - lmax_y)
                                                   : ((lmin_y > tc.seg_max_y) ? (lmin_y - tc.seg_max_y) : 0.0);
        const double cdz = (lmax_z < tc.seg_min_z) ? (tc.seg_min_z - lmax_z)
                                                   : ((lmin_z > tc.seg_max_z) ? (lmin_z - tc.seg_max_z) : 0.0);
        return tc.is_arch_vault ? (cdx * cdx + cdz * cdz + 0.7056 * cdy * cdy) : (cdx * cdx + cdy * cdy + cdz * cdz);
    }

    [[nodiscard]] ISLWE_FORCEINLINE static double eval_tagged_capsule_raw_d(const TaggedCapsule& tc, double wx,
                                                                            double wy, double wz) noexcept {
        const double pax = wx - tc.ax, pay = wy - tc.ay, paz = wz - tc.az;
        const double h =
            (tc.baba > 1e-12) ? std::clamp((pax * tc.bax + pay * tc.bay + paz * tc.baz) / tc.baba, 0.0, 1.0) : 0.0;
        const double dx = pax - tc.bax * h;
        const double dy = pay - tc.bay * h;
        const double dz = paz - tc.baz * h;
        const double r = tc.ra + (tc.rb - tc.ra) * h;
        if (tc.is_arch_vault) {
            const double h2 = dx * dx + dz * dz;
            const double arch_y = (dy > 0.0) ? (dy * 0.84) : (dy * 1.10);
            return math::fast_sqrt_d(h2 + arch_y * arch_y) - r;
        }
        return math::fast_sqrt_d(dx * dx + dy * dy + dz * dz) - r;
    }

    [[nodiscard]] ISLWE_FORCEINLINE static std::pair<double, double>
    ellipsoid_interval_precomp(double lmin_x, double lmin_y, double lmin_z, double lmax_x, double lmax_y, double lmax_z,
                               double cx, double cy, double cz, double irx, double iry, double irz, double min_r_ax,
                               double max_r_ax, double min_r) noexcept {
        auto abs_range = [](double a, double b, double c) noexcept -> std::pair<double, double> {
            const double lo = (a <= c && c <= b) ? 0.0 : std::min(math::fast_fabs_d(a - c), math::fast_fabs_d(b - c));
            const double hi = std::max(math::fast_fabs_d(a - c), math::fast_fabs_d(b - c));
            return {lo, hi};
        };
        const auto [ax_lo, ax_hi] = abs_range(lmin_x, lmax_x, cx);
        const auto [ay_lo, ay_hi] = abs_range(lmin_y, lmax_y, cy);
        const auto [az_lo, az_hi] = abs_range(lmin_z, lmax_z, cz);
        const double ux_lo = ax_lo * irx, uy_lo = ay_lo * iry, uz_lo = az_lo * irz;
        const double ux_hi = ax_hi * irx, uy_hi = ay_hi * iry, uz_hi = az_hi * irz;
        const double k0_lo = math::fast_sqrt_d(ux_lo * ux_lo + uy_lo * uy_lo + uz_lo * uz_lo);
        const double k0_hi = math::fast_sqrt_d(ux_hi * ux_hi + uy_hi * uy_hi + uz_hi * uz_hi);
        double lo = (k0_lo >= 1.0) ? ((k0_lo - 1.0) * min_r_ax) : ((k0_lo - 1.0) * max_r_ax);
        double hi = (k0_hi >= 1.0) ? ((k0_hi - 1.0) * max_r_ax) : ((k0_hi - 1.0) * min_r_ax);
        if (k0_lo < 1e-7) {
            lo = std::min(lo, -min_r);
            hi = std::max(hi, -min_r);
        }
        return {lo - 1e-4, hi + 1e-4};
    }

    [[nodiscard]] static std::pair<double, double> ellipsoid_interval(double lmin_x, double lmin_y, double lmin_z,
                                                                      double lmax_x, double lmax_y, double lmax_z,
                                                                      double cx, double cy, double cz, double irx,
                                                                      double iry, double irz, double min_r) noexcept {
        const double rx = 1.0 / irx;
        const double ry = 1.0 / iry;
        const double rz = 1.0 / irz;
        return ellipsoid_interval_precomp(lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, cx, cy, cz, irx, iry, irz,
                                          std::min({rx, ry, rz}), std::max({rx, ry, rz}), min_r);
    }

    void prune_box_masks(const AabbMm& box_mm, CellMasks& masks) const noexcept {
        if ((masks.chambers | masks.shafts | masks.csgs) == 0u &&
            (masks.horiz | masks.sloped_ramps | masks.all_ramps | masks.speleothems) == 0ull) {
            masks.ch_hits_damp = 0u;
            return;
        }
        const Vec3Mm mid_mm{(box_mm.min.x + box_mm.max.x) / 2, (box_mm.min.y + box_mm.max.y) / 2,
                            (box_mm.min.z + box_mm.max.z) / 2};
        const double bx_m = static_cast<double>(box_mm.max.x - box_mm.min.x) * 0.001;
        const double by_m = static_cast<double>(box_mm.max.y - box_mm.min.y) * 0.001;
        const double bz_m = static_cast<double>(box_mm.max.z - box_mm.min.z) * 0.001;
        const double R_m = 0.5 * math::fast_sqrt_d(bx_m * bx_m + by_m * by_m + bz_m * bz_m) + 1e-4;

        double L_ch_arr[32];
        double ub_s_cheb[32];
        double el_lo_arr[32];
        double bx_lo_arr[32];
        double lmin_y_arr[32];
        double y_fl_max_arr[32];
        bool hits_damp[32];
        double L_ch = -16.384;
        int best_ch_idx = -1;
        std::uint32_t damp_bits = 0u;
        for (std::uint32_t m = masks.chambers; m != 0u; m &= (m - 1u)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            const TaggedChamber& ch = chambers[idx];
            const double lmin_x = static_cast<double>(box_mm.min.x - ch.origin_mm.x) * 0.001 - 1e-6;
            const double lmax_x = static_cast<double>(box_mm.max.x - ch.origin_mm.x) * 0.001 + 1e-6;
            const double lmin_y = static_cast<double>(box_mm.min.y - ch.origin_mm.y) * 0.001 - 1e-6;
            const double lmax_y = static_cast<double>(box_mm.max.y - ch.origin_mm.y) * 0.001 + 1e-6;
            const double lmin_z = static_cast<double>(box_mm.min.z - ch.origin_mm.z) * 0.001 - 1e-6;
            const double lmax_z = static_cast<double>(box_mm.max.z - ch.origin_mm.z) * 0.001 + 1e-6;
            lmin_y_arr[idx] = lmin_y;
            const double y_fl_max =
                !ch.has_water ? ch.floor_ly
                              : (ch.is_settlement ? std::max(ch.floor_ly, ch.water_ly - 0.16) : (ch.floor_ly + 0.24));
            y_fl_max_arr[idx] = y_fl_max;

            const bool hd = box_hits_damp_zones(ch, lmin_x, lmax_x, lmin_z, lmax_z);
            hits_damp[idx] = hd;
            if (hd) damp_bits |= (1u << idx);

            const double cdx = (lmax_x < ch.shell_min_x)
                                   ? (ch.shell_min_x - lmax_x)
                                   : ((lmin_x > ch.shell_max_x) ? (lmin_x - ch.shell_max_x) : 0.0);
            const double cdy = (lmax_y < ch.shell_min_y)
                                   ? (ch.shell_min_y - lmax_y)
                                   : ((lmin_y > ch.shell_max_y) ? (lmin_y - ch.shell_max_y) : 0.0);
            const double cdz = (lmax_z < ch.shell_min_z)
                                   ? (ch.shell_min_z - lmax_z)
                                   : ((lmin_z > ch.shell_max_z) ? (lmin_z - ch.shell_max_z) : 0.0);
            const double cheb_box = std::max({cdx, cdy, cdz});
            const double ub_s_c = (cheb_box > 0.0) ? (ch.shell_lb_bias - cheb_box * ch.shell_lb_slope) : 1e9;
            ub_s_cheb[idx] = ub_s_c;
            if (ub_s_c <= -17.634 - 1e-4 && !hd) {
                masks.chambers &= ~(1u << idx);
                continue;
            }

            const double ell_y = (ch.shell_kind != 0u) ? ch.ell_cy : ch.hub_ly;
            const auto [el_lo, el_hi] = ellipsoid_interval_precomp(
                lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, ch.hub_lx, ell_y, ch.hub_lz, ch.ell_irx, ch.ell_iry,
                ch.ell_irz, ch.ell_min_r_ax, ch.ell_max_r, ch.ell_min_r);
            el_lo_arr[idx] = el_lo;
            double bx_hi = 0.0;
            if (ch.shell_kind != 0u) {
                const auto [blo, bhi] = box_interval_d(lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, ch.hub_lx,
                                                       ch.box_cy, ch.hub_lz, ch.box_hx, ch.box_hy, ch.box_hz);
                bx_lo_arr[idx] = blo;
                bx_hi = bhi;
            }

            L_ch_arr[idx] = -16.384;
            if (ch.global_bounds_mm.contains(box_mm.min) && ch.global_bounds_mm.contains(box_mm.max)) {
                const double d_shell_ub = (ch.shell_kind != 0u) ? std::min(bx_hi, el_hi) : el_hi;
                const double d_ch_lb = std::min(-d_shell_ub, lmin_y - y_fl_max);
                L_ch_arr[idx] = d_ch_lb;
                if (d_ch_lb > L_ch) {
                    L_ch = d_ch_lb;
                    best_ch_idx = static_cast<int>(idx);
                }
            }
        }

        double ub_ch[32];
        bool can_fl_damp[32];
        const double early_skip_lim = std::min(L_ch - 1.25 - 1e-4, -1.2 - 1e-4);
        for (std::uint32_t m = masks.chambers; m != 0u; m &= (m - 1u)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            const TaggedChamber& ch = chambers[idx];
            const double lmax_y = static_cast<double>(box_mm.max.y - ch.origin_mm.y) * 0.001 + 1e-6;
            double ub_s = ub_s_cheb[idx];
            if (ub_s > early_skip_lim) {
                double shell_neg_lo = el_lo_arr[idx];
                const double lmin_x = static_cast<double>(box_mm.min.x - ch.origin_mm.x) * 0.001 - 1e-6;
                const double lmax_x = static_cast<double>(box_mm.max.x - ch.origin_mm.x) * 0.001 + 1e-6;
                const double lmin_y = lmin_y_arr[idx];
                const double lmin_z = static_cast<double>(box_mm.min.z - ch.origin_mm.z) * 0.001 - 1e-6;
                const double lmax_z = static_cast<double>(box_mm.max.z - ch.origin_mm.z) * 0.001 + 1e-6;
                if (ch.shell_kind != 0u) {
                    shell_neg_lo = smin_pos_d(bx_lo_arr[idx], shell_neg_lo, ch.smin_k);
                } else {
                    if (!ch.has_extra_lobes) {
                        for (std::uint8_t li = 0u; li < ch.num_lobes; ++li) {
                            const LobePrecomp& lb = ch.lobes[li];
                            if (lmax_x < lb.bmin_x || lmin_x > lb.bmax_x || lmax_y < lb.bmin_y || lmin_y > lb.bmax_y ||
                                lmax_z < lb.bmin_z || lmin_z > lb.bmax_z) {
                                continue;
                            }
                            const auto [dl_lo, dl_hi] = ellipsoid_interval_precomp(
                                lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, lb.cx, lb.cy, lb.cz, lb.irx, lb.iry,
                                lb.irz, lb.min_r_ax, lb.max_r_ax, lb.min_r);
                            (void)dl_hi;
                            shell_neg_lo = smin_pos_d(shell_neg_lo, dl_lo, 2.2);
                        }
                    } else {
                        for (const auto& lb : ch.plan->secondary_lobes) {
                            if (lmax_x < lb.bounds.min_x || lmin_x > lb.bounds.max_x || lmax_y < lb.bounds.min_y ||
                                lmin_y > lb.bounds.max_y || lmax_z < lb.bounds.min_z || lmin_z > lb.bounds.max_z) {
                                continue;
                            }
                            const double rx = std::max(static_cast<double>(lb.rx), 1.0);
                            const double ry = std::max(static_cast<double>(lb.ry), 1.0);
                            const double rz = std::max(static_cast<double>(lb.rz), 1.0);
                            const auto [dl_lo, dl_hi] = ellipsoid_interval(
                                lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, static_cast<double>(lb.cx),
                                static_cast<double>(lb.cy), static_cast<double>(lb.cz), 1.0 / rx, 1.0 / ry, 1.0 / rz,
                                std::min({static_cast<double>(lb.rx), static_cast<double>(lb.ry),
                                          static_cast<double>(lb.rz)}));
                            (void)dl_hi;
                            shell_neg_lo = smin_pos_d(shell_neg_lo, dl_lo, 2.2);
                        }
                    }
                }
                if (ch.has_secret_vault) {
                    const auto [sv_lo, sv_hi] = box_interval_d(lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, ch.sv_lx,
                                                               ch.sv_ly, ch.sv_lz, ch.sv_r, 1.95, ch.sv_r);
                    (void)sv_hi;
                    shell_neg_lo = std::min(shell_neg_lo, sv_lo);
                }
                ub_s = std::min(ub_s, -shell_neg_lo);
            }
            const double y_fl_lo = !ch.has_water ? ch.floor_ly : (ch.floor_ly - 1.40);
            ub_ch[idx] = std::min(ub_s, lmax_y - y_fl_lo);
            can_fl_damp[idx] = (ub_s > -1.2 - 1e-4) && (lmin_y_arr[idx] - y_fl_max_arr[idx] < ub_s + 0.6 + 1e-4);
            if (ub_s <= -17.634 - 1e-4 && !hits_damp[idx]) {
                masks.chambers &= ~(1u << idx);
            }
        }

        {
            double u_run = -16.384;
            int dom_before = -1;
            for (std::uint32_t m = masks.chambers; m != 0u; m &= (m - 1u)) {
                const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
                if (L_ch_arr[idx] > -16.383 && u_run <= L_ch_arr[idx] - 1.25 - 1e-4) {
                    dom_before = static_cast<int>(idx);
                }
                u_run = smax_pos_d(u_run, ub_ch[idx], 1.25);
            }
            if (dom_before > 0) {
                for (std::uint32_t m = masks.chambers & ((1u << static_cast<unsigned>(dom_before)) - 1u); m != 0u;
                     m &= (m - 1u)) {
                    const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
                    if (!can_fl_damp[idx] && !hits_damp[idx]) {
                        masks.chambers &= ~(1u << idx);
                    }
                }
            }
        }

        if (best_ch_idx >= 0) {
            const std::uint32_t after_mask =
                masks.chambers &
                ~((best_ch_idx >= 31) ? 0xFFFFFFFFu : ((1u << static_cast<unsigned>(best_ch_idx + 1)) - 1u));
            for (std::uint32_t m = after_mask; m != 0u; m &= (m - 1u)) {
                const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
                if (ub_ch[idx] <= L_ch - 1.25 - 1e-4 && !can_fl_damp[idx] && !hits_damp[idx]) {
                    masks.chambers &= ~(1u << idx);
                }
            }
        }

        double U_world = -16.384;
        for (std::uint32_t m = masks.chambers; m != 0u; m &= (m - 1u)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            U_world = smax_pos_d(U_world, ub_ch[idx], 1.25);
        }

        double L_run_h = L_ch;
        const bool need_L_after_horiz =
            (masks.all_ramps != 0ull || masks.shafts != 0u || masks.csgs != 0u || masks.speleothems != 0ull);
        for (std::uint64_t m = masks.horiz; m != 0ull; m &= (m - 1ull)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            const TaggedCapsule& tc = horiz[idx];
            const double lmin_x = static_cast<double>(box_mm.min.x - tc.origin_mm.x) * 0.001 - 1e-6;
            const double lmax_x = static_cast<double>(box_mm.max.x - tc.origin_mm.x) * 0.001 + 1e-6;
            const double lmin_y = static_cast<double>(box_mm.min.y - tc.origin_mm.y) * 0.001 - 1e-6;
            const double lmax_y = static_cast<double>(box_mm.max.y - tc.origin_mm.y) * 0.001 + 1e-6;
            const double lmin_z = static_cast<double>(box_mm.min.z - tc.origin_mm.z) * 0.001 - 1e-6;
            const double lmax_z = static_cast<double>(box_mm.max.z - tc.origin_mm.z) * 0.001 + 1e-6;
            const bool can_damp = tc.has_floor && (lmin_y < tc.max_fl + tc.r_max + 0.6 + 1e-4);
            const double need_h = can_damp ? std::min(L_run_h - 1.15, -1.2) : (L_run_h - 1.15);
            const double max_d = tc.r_max - need_h + 1e-3;
            const double seg_lb_sq = capsule_box_seg_lb_sq(tc, lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z);
            if (need_h >= tc.r_max + 1e-3 || (max_d > 0.0 && seg_lb_sq > max_d * max_d)) {
                masks.horiz &= ~(1ull << idx);
                continue;
            }
            double dc_ub = tc.r_max - math::fast_sqrt_d(seg_lb_sq) + 1e-3;
            const bool contains_tc = need_L_after_horiz && tc.global_bounds_mm.contains(box_mm.min) &&
                                     tc.global_bounds_mm.contains(box_mm.max) && lmin_x >= tc.bmin_x &&
                                     lmax_x <= tc.bmax_x && lmin_y >= tc.bmin_y && lmax_y <= tc.bmax_y &&
                                     lmin_z >= tc.bmin_z && lmax_z <= tc.bmax_z;
            double d_cap_mid = 0.0;
            bool have_mid = false;
            if (R_m <= 0.75 || contains_tc) {
                const double lmid_x = static_cast<double>(mid_mm.x - tc.origin_mm.x) * 0.001;
                const double lmid_y = static_cast<double>(mid_mm.y - tc.origin_mm.y) * 0.001;
                const double lmid_z = static_cast<double>(mid_mm.z - tc.origin_mm.z) * 0.001;
                d_cap_mid = eval_tagged_capsule_raw_d(tc, lmid_x, lmid_y, lmid_z);
                dc_ub = std::min(dc_ub, -d_cap_mid + tc.lip * R_m + 1e-3);
                have_mid = true;
            }
            const bool can_damp_t = tc.has_floor && (dc_ub > -1.2 - 1e-4) && (lmin_y - tc.max_fl < dc_ub + 0.6 + 1e-4);
            const double need_h_tight = can_damp_t ? std::min(L_run_h - 1.15, -1.2) : (L_run_h - 1.15);
            if (dc_ub <= need_h_tight - 1e-4) {
                masks.horiz &= ~(1ull << idx);
                continue;
            }
            const double dc_ub_eff = tc.has_floor ? std::min(dc_ub, lmax_y - tc.min_fl) : dc_ub;
            U_world = smax_pos_d(U_world, dc_ub_eff, 1.15);
            if (contains_tc && have_mid) {
                double dc_lb = -d_cap_mid - tc.lip * R_m;
                if (tc.has_floor) {
                    dc_lb = std::min(dc_lb, lmin_y - tc.max_fl);
                }
                L_run_h = std::max(L_run_h, dc_lb);
            }
        }
        const double L_after_horiz = L_run_h;

        double min_sr_lb = 16.384;
        if (masks.sloped_ramps != 0ull) {
            const double sr_thresh = std::max(U_world, 0.60) + 1e-3;
            for (std::uint64_t m = masks.sloped_ramps; m != 0ull; m &= (m - 1ull)) {
                const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
                const TaggedCapsule& tr = sloped_ramps[idx];
                const double lmin_x = static_cast<double>(box_mm.min.x - tr.origin_mm.x) * 0.001 - 1e-6;
                const double lmax_x = static_cast<double>(box_mm.max.x - tr.origin_mm.x) * 0.001 + 1e-6;
                const double lmin_y = static_cast<double>(box_mm.min.y - tr.origin_mm.y) * 0.001 - 1e-6;
                const double lmax_y = static_cast<double>(box_mm.max.y - tr.origin_mm.y) * 0.001 + 1e-6;
                const double lmin_z = static_cast<double>(box_mm.min.z - tr.origin_mm.z) * 0.001 - 1e-6;
                const double lmax_z = static_cast<double>(box_mm.max.z - tr.origin_mm.z) * 0.001 + 1e-6;
                if (lmax_y < tr.min_fl - 1.44 - sr_thresh || lmin_y > tr.max_fl + sr_thresh) {
                    masks.sloped_ramps &= ~(1ull << idx);
                    continue;
                }
                const double ax_lo = (tr.tx >= 0.0) ? (lmin_x - tr.ax) * tr.tx : (lmax_x - tr.ax) * tr.tx;
                const double ax_hi = (tr.tx >= 0.0) ? (lmax_x - tr.ax) * tr.tx : (lmin_x - tr.ax) * tr.tx;
                const double az_lo = (tr.tz >= 0.0) ? (lmin_z - tr.az) * tr.tz : (lmax_z - tr.az) * tr.tz;
                const double az_hi = (tr.tz >= 0.0) ? (lmax_z - tr.az) * tr.tz : (lmin_z - tr.az) * tr.tz;
                const double along_lo = ax_lo + az_lo;
                const double along_hi = ax_hi + az_hi;
                const double half_sl = tr.half_seg_len;
                const double abs_along_lo =
                    (along_lo <= half_sl && half_sl <= along_hi)
                        ? 0.0
                        : std::min(math::fast_fabs_d(along_lo - half_sl), math::fast_fabs_d(along_hi - half_sl));
                const double qa_lb = abs_along_lo - tr.qa_ext;
                if (qa_lb >= sr_thresh) {
                    masks.sloped_ramps &= ~(1ull << idx);
                    continue;
                }
                const double nx_c = -tr.tz;
                const double nz_c = tr.tx;
                const double px_lo = (nx_c >= 0.0) ? (lmin_x - tr.ax) * nx_c : (lmax_x - tr.ax) * nx_c;
                const double px_hi = (nx_c >= 0.0) ? (lmax_x - tr.ax) * nx_c : (lmin_x - tr.ax) * nx_c;
                const double pz_lo = (nz_c >= 0.0) ? (lmin_z - tr.az) * nz_c : (lmax_z - tr.az) * nz_c;
                const double pz_hi = (nz_c >= 0.0) ? (lmax_z - tr.az) * nz_c : (lmin_z - tr.az) * nz_c;
                const double p_lo = px_lo + pz_lo;
                const double p_hi = px_hi + pz_hi;
                const double perp_lb =
                    (p_lo <= 0.0 && 0.0 <= p_hi) ? 0.0 : std::min(math::fast_fabs_d(p_lo), math::fast_fabs_d(p_hi));
                const double qp_lb = perp_lb - tr.r_max_94;
                if (qp_lb >= sr_thresh) {
                    masks.sloped_ramps &= ~(1ull << idx);
                    continue;
                }
                const double deck_lb = std::max({-0.72, tr.min_fl - 1.44 - lmax_y, lmin_y - tr.max_fl, qa_lb, qp_lb});
                min_sr_lb = std::min(min_sr_lb, deck_lb);
            }
        }

        const double L_after_sr = (masks.sloped_ramps == 0ull) ? L_after_horiz : std::min(L_after_horiz, min_sr_lb);
        double L_run_r = L_after_sr;
        double u_run_r = U_world;
        bool can_damp_r[64]{};
        int dom_before_r = -1;
        for (std::uint64_t m = masks.all_ramps; m != 0ull; m &= (m - 1ull)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            const TaggedCapsule& tr = all_ramps[idx];
            const double lmin_x = static_cast<double>(box_mm.min.x - tr.origin_mm.x) * 0.001 - 1e-6;
            const double lmax_x = static_cast<double>(box_mm.max.x - tr.origin_mm.x) * 0.001 + 1e-6;
            const double lmin_y = static_cast<double>(box_mm.min.y - tr.origin_mm.y) * 0.001 - 1e-6;
            const double lmax_y = static_cast<double>(box_mm.max.y - tr.origin_mm.y) * 0.001 + 1e-6;
            const double lmin_z = static_cast<double>(box_mm.min.z - tr.origin_mm.z) * 0.001 - 1e-6;
            const double lmax_z = static_cast<double>(box_mm.max.z - tr.origin_mm.z) * 0.001 + 1e-6;
            const bool can_damp = tr.has_floor && (lmin_y < tr.max_fl + tr.r_max + 0.7 + 1e-4);
            const double need_r = can_damp ? std::min(L_run_r - 0.50, -1.2) : (L_run_r - 0.50);
            const double max_d = tr.r_max - need_r + 1e-3;
            const double seg_lb_sq = capsule_box_seg_lb_sq(tr, lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z);
            if (need_r >= tr.r_max + 1e-3 || (max_d > 0.0 && seg_lb_sq > max_d * max_d)) {
                masks.all_ramps &= ~(1ull << idx);
                continue;
            }
            double dr_ub = tr.r_max - math::fast_sqrt_d(seg_lb_sq) + 1e-3;
            const bool contains_tr = tr.global_bounds_mm.contains(box_mm.min) &&
                                     tr.global_bounds_mm.contains(box_mm.max) && lmin_x >= tr.bmin_x &&
                                     lmax_x <= tr.bmax_x && lmin_y >= tr.bmin_y && lmax_y <= tr.bmax_y &&
                                     lmin_z >= tr.bmin_z && lmax_z <= tr.bmax_z;
            double d_cap_mid = 0.0;
            bool have_mid = false;
            if (R_m <= 0.75 || contains_tr) {
                const double lmid_x = static_cast<double>(mid_mm.x - tr.origin_mm.x) * 0.001;
                const double lmid_y = static_cast<double>(mid_mm.y - tr.origin_mm.y) * 0.001;
                const double lmid_z = static_cast<double>(mid_mm.z - tr.origin_mm.z) * 0.001;
                d_cap_mid = eval_tagged_capsule_raw_d(tr, lmid_x, lmid_y, lmid_z);
                dr_ub = std::min(dr_ub, -d_cap_mid + tr.lip * R_m + 1e-3);
                have_mid = true;
            }
            const bool can_damp_t = tr.has_floor && (dr_ub > -1.2 - 1e-4) && (lmin_y - tr.max_fl < dr_ub + 0.7 + 1e-4);
            const double need_r_tight = can_damp_t ? std::min(L_run_r - 0.50, -1.2) : (L_run_r - 0.50);
            if (dr_ub <= need_r_tight - 1e-4) {
                masks.all_ramps &= ~(1ull << idx);
                continue;
            }
            can_damp_r[idx] = can_damp_t;
            const double dr_ub_eff = tr.has_floor ? std::min(dr_ub, lmax_y - tr.min_fl) : dr_ub;
            if (contains_tr && have_mid) {
                double dr_lb = -d_cap_mid - tr.lip * R_m;
                if (tr.has_floor) {
                    dr_lb = std::min(dr_lb, lmin_y - tr.max_fl);
                }
                if (dr_lb > -16.383 && u_run_r <= dr_lb - 0.50 - 1e-4) {
                    dom_before_r = static_cast<int>(idx);
                }
                L_run_r = std::max(L_run_r, dr_lb);
            }
            if (masks.speleothems != 0ull || (m & (m - 1ull)) != 0ull) {
                u_run_r = smax_050_d(u_run_r, dr_ub_eff);
            }
        }
        if (dom_before_r > 0 && dom_before_r < 64) {
            for (std::uint64_t m = masks.all_ramps & ((1ull << static_cast<unsigned>(dom_before_r)) - 1ull); m != 0ull;
                 m &= (m - 1ull)) {
                const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
                if (!can_damp_r[idx]) {
                    masks.all_ramps &= ~(1ull << idx);
                }
            }
        }
        const double L_after_ramps = L_run_r;
        double U_after_all = u_run_r;

        for (std::uint32_t m = masks.shafts; m != 0u; m &= (m - 1u)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            const TaggedCapsule& ts = shafts[idx];
            const double lmin_x = static_cast<double>(box_mm.min.x - ts.origin_mm.x) * 0.001 - 1e-6;
            const double lmax_x = static_cast<double>(box_mm.max.x - ts.origin_mm.x) * 0.001 + 1e-6;
            const double lmin_y = static_cast<double>(box_mm.min.y - ts.origin_mm.y) * 0.001 - 1e-6;
            const double lmax_y = static_cast<double>(box_mm.max.y - ts.origin_mm.y) * 0.001 + 1e-6;
            const double lmin_z = static_cast<double>(box_mm.min.z - ts.origin_mm.z) * 0.001 - 1e-6;
            const double lmax_z = static_cast<double>(box_mm.max.z - ts.origin_mm.z) * 0.001 + 1e-6;
            const double need_s = L_after_ramps - 0.85;
            const double max_d = ts.r_max - need_s + 1e-3;
            const double seg_lb_sq = capsule_box_seg_lb_sq(ts, lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z);
            if (need_s >= ts.r_max + 1e-3 || (max_d > 0.0 && seg_lb_sq > max_d * max_d)) {
                masks.shafts &= ~(1u << idx);
            } else if (masks.speleothems != 0ull) {
                const double ds_ub = ts.r_max - math::fast_sqrt_d(seg_lb_sq) + 1e-3;
                U_after_all = smax_pos_d(U_after_all, ds_ub, 0.85);
            }
        }

        if (masks.csgs != 0u) {
            const std::int64_t lb_world_mm = math::fast_floor_i64(L_after_ramps * 1000.0) - 2LL;
            const std::int64_t r_mm = math::fast_ceil_i64(R_m * 1000.0) + 4LL;
            for (std::uint32_t m = masks.csgs; m != 0u; m &= (m - 1u)) {
                const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
                const TaggedCsg& tc = csgs[idx];
                const Vec3Mm rel_mid{mid_mm.x - tc.origin_mm.x, mid_mm.y - tc.origin_mm.y, mid_mm.z - tc.origin_mm.z};
                const std::int64_t lb_csg_mm = tc.graph->lower_bound_mm(tc.root, rel_mid);
                if (lb_csg_mm - r_mm >= -lb_world_mm) {
                    masks.csgs &= ~(1u << idx);
                } else if (masks.speleothems != 0ull) {
                    const double lip = static_cast<double>(tc.graph->lipschitz_bound_q16(tc.root)) / 65536.0;
                    const double lb_mid = static_cast<double>(lb_csg_mm) * 0.001;
                    U_after_all = std::max(U_after_all, -lb_mid + lip * R_m + 1e-3);
                }
            }
        }

        if (masks.speleothems != 0ull) {
            for (const auto& mv : mega_vaults) {
                const double mv_mid = eval_mega_cavern_vault_m_d(mv.spec, mid_mm);
                U_after_all = std::max(U_after_all, mv_mid + R_m + 1e-3);
            }
            const double sp_thresh = std::max(U_after_all, 0.60) + 1e-3;
            for (std::uint64_t m = masks.speleothems; m != 0ull; m &= (m - 1ull)) {
                const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
                const TaggedCapsule& sp = speleothems[idx];
                const double lmin_x = static_cast<double>(box_mm.min.x - sp.origin_mm.x) * 0.001 - 1e-6;
                const double lmax_x = static_cast<double>(box_mm.max.x - sp.origin_mm.x) * 0.001 + 1e-6;
                const double lmin_y = static_cast<double>(box_mm.min.y - sp.origin_mm.y) * 0.001 - 1e-6;
                const double lmax_y = static_cast<double>(box_mm.max.y - sp.origin_mm.y) * 0.001 + 1e-6;
                const double lmin_z = static_cast<double>(box_mm.min.z - sp.origin_mm.z) * 0.001 - 1e-6;
                const double lmax_z = static_cast<double>(box_mm.max.z - sp.origin_mm.z) * 0.001 + 1e-6;
                const double max_d = sp_thresh + sp.r_max;
                const double seg_lb_sq = capsule_box_seg_lb_sq(sp, lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z);
                if (max_d <= 0.0 || seg_lb_sq >= max_d * max_d) {
                    masks.speleothems &= ~(1ull << idx);
                }
            }
        }
        masks.ch_hits_damp = damp_bits & masks.chambers;
    }

    void ensure_cell_pruned(std::size_t cell_idx, int bx, int by, int bz) const noexcept {
        if (cell_pruned_[cell_idx] != 0u) return;
        const std::int64_t x0 =
            std::min(grid_domain_mm_.max.x, grid_domain_mm_.min.x + static_cast<std::int64_t>(bx) * cell_step_x_);
        const std::int64_t x1 =
            std::min(grid_domain_mm_.max.x, grid_domain_mm_.min.x + static_cast<std::int64_t>(bx + 1) * cell_step_x_);
        const std::int64_t y0 =
            std::min(grid_domain_mm_.max.y, grid_domain_mm_.min.y + static_cast<std::int64_t>(by) * cell_step_y_);
        const std::int64_t y1 =
            std::min(grid_domain_mm_.max.y, grid_domain_mm_.min.y + static_cast<std::int64_t>(by + 1) * cell_step_y_);
        const std::int64_t z0 =
            std::min(grid_domain_mm_.max.z, grid_domain_mm_.min.z + static_cast<std::int64_t>(bz) * cell_step_z_);
        const std::int64_t z1 =
            std::min(grid_domain_mm_.max.z, grid_domain_mm_.min.z + static_cast<std::int64_t>(bz + 1) * cell_step_z_);
        CellMasks& cm = cell_masks_[cell_idx];
        prune_box_masks(AabbMm{Vec3Mm{x0, y0, z0}, Vec3Mm{x1, y1, z1}}, cm);
        if (mega_vaults.empty()) {
            std::int16_t u_mat = -1;
            auto fold_mat = [&](std::uint16_t mat_id) noexcept {
                const auto mid = static_cast<std::int16_t>(mat_id);
                if (u_mat == -1) {
                    u_mat = mid;
                } else if (u_mat != mid) {
                    u_mat = -2;
                }
            };
            for (std::uint32_t m = cm.chambers; m != 0u && u_mat != -2; m &= (m - 1u))
                fold_mat(chambers[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
            for (std::uint64_t m = cm.horiz; m != 0ull && u_mat != -2; m &= (m - 1ull))
                fold_mat(horiz[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
            for (std::uint64_t m = cm.sloped_ramps; m != 0ull && u_mat != -2; m &= (m - 1ull))
                fold_mat(sloped_ramps[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
            for (std::uint64_t m = cm.all_ramps; m != 0ull && u_mat != -2; m &= (m - 1ull))
                fold_mat(all_ramps[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
            for (std::uint32_t m = cm.shafts; m != 0u && u_mat != -2; m &= (m - 1u))
                fold_mat(shafts[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
            for (std::uint32_t m = cm.csgs; m != 0u && u_mat != -2; m &= (m - 1u))
                fold_mat(csgs[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
            for (std::uint64_t m = cm.speleothems; m != 0ull && u_mat != -2; m &= (m - 1ull))
                fold_mat(speleothems[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
            cm.uniform_mat_id = (u_mat >= 0) ? u_mat : static_cast<std::int16_t>(-2);
        }
        cell_pruned_[cell_idx] = 1u;
    }

    ISLWE_FORCEINLINE static bool eval_tagged_capsule_if_above_d(const TaggedCapsule& tc, double wx, double wy,
                                                                 double wz, double need, double& h_out,
                                                                 double& dc_out) noexcept {
        if (need >= tc.r_max + 1e-4) return false;
        const double max_d = tc.r_max - need + 1e-4;
        if (max_d > 0.0) {
            const double cdx =
                (wx < tc.seg_min_x) ? (tc.seg_min_x - wx) : ((wx > tc.seg_max_x) ? (wx - tc.seg_max_x) : 0.0);
            const double cdy =
                (wy < tc.seg_min_y) ? (tc.seg_min_y - wy) : ((wy > tc.seg_max_y) ? (wy - tc.seg_max_y) : 0.0);
            const double cdz =
                (wz < tc.seg_min_z) ? (tc.seg_min_z - wz) : ((wz > tc.seg_max_z) ? (wz - tc.seg_max_z) : 0.0);
            const double seg_lb_sq =
                tc.is_arch_vault ? (cdx * cdx + cdz * cdz + 0.7056 * cdy * cdy) : (cdx * cdx + cdy * cdy + cdz * cdz);
            if (seg_lb_sq > max_d * max_d) return false;
        }
        const double pax = wx - tc.ax, pay = wy - tc.ay, paz = wz - tc.az;
        double h = 0.0;
        if (tc.baba > 1e-12) {
            const double dot = pax * tc.bax + pay * tc.bay + paz * tc.baz;
            if (dot <= 0.0) {
                h = 0.0;
            } else if (dot >= tc.baba) {
                h = 1.0;
            } else {
                h = dot / tc.baba;
            }
        }
        h_out = h;
        const double dx = pax - tc.bax * h;
        const double dy = pay - tc.bay * h;
        const double dz = paz - tc.baz * h;
        const double r = tc.ra + (tc.rb - tc.ra) * h;
        const double lim = r - need + 1e-4;
        if (tc.is_arch_vault) {
            const double h2 = dx * dx + dz * dz;
            const double arch_y = (dy > 0.0) ? (dy * 0.84) : (dy * 1.10);
            if (lim > 0.0 && h2 + arch_y * arch_y > lim * lim) return false;
            const double horiz_d = math::fast_sqrt_d(h2);
            dc_out = -(math::fast_sqrt_d(horiz_d * horiz_d + arch_y * arch_y) - r);
            return true;
        }
        const double d2 = dx * dx + dy * dy + dz * dz;
        if (lim > 0.0 && d2 > lim * lim) return false;
        dc_out = -(math::fast_sqrt_d(d2) - r);
        return true;
    }

    static AabbMm local_aabb_to_global_mm(ChunkCoord3D c, const Aabb3f& b) noexcept {
        return AabbMm{Vec3Mm{c.x * kChunkExtentMm + math::fast_floor_i64(static_cast<double>(b.min_x) * 1000.0),
                             c.y * kChunkExtentMm + math::fast_floor_i64(static_cast<double>(b.min_y) * 1000.0),
                             c.z * kChunkExtentMm + math::fast_floor_i64(static_cast<double>(b.min_z) * 1000.0)},
                      Vec3Mm{c.x * kChunkExtentMm + math::fast_ceil_i64(static_cast<double>(b.max_x) * 1000.0),
                             c.y * kChunkExtentMm + math::fast_ceil_i64(static_cast<double>(b.max_y) * 1000.0),
                             c.z * kChunkExtentMm + math::fast_ceil_i64(static_cast<double>(b.max_z) * 1000.0)}};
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
        mega_vaults.clear();
        speleothems.clear();
        held_plans.clear();
        prop_groups.clear();
        flat_props.clear();
        cell_props_.clear();
        cell_props_begin_.clear();
        use_grid_masks_ = false;
        same_as_plans = true;
        chambers.reserve(8);
        horiz.reserve(16);
        sloped_ramps.reserve(24);
        all_ramps.reserve(28);
        shafts.reserve(8);
        csgs.reserve(4);
        speleothems.reserve(16);
        held_plans.reserve(neighbors.size());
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
            if (!nb_g.intersects(domain_mm)) {
                if (nb->mega_vault.active) same_as_plans = false; // A vault has no bounds in the plans
                continue;
            }
            held_plans.push_back(nb);
            constexpr std::size_t kPropsInGroup = 12u;
            bool new_group = true;
            for (const auto& col : nb->prop_colliders) {
                if (col.climbable) continue;
                const std::int64_t hx = col.half_extents_mm.x;
                const std::int64_t hy = (col.shape == ColliderShape::Sphere) ? hx : col.half_extents_mm.y;
                const std::int64_t hz = (col.shape == ColliderShape::Box) ? col.half_extents_mm.z : hx;
                const AabbMm b{Vec3Mm{col.local_mm.x - hx, col.local_mm.y - hy, col.local_mm.z - hz},
                               Vec3Mm{col.local_mm.x + hx, col.local_mm.y + hy, col.local_mm.z + hz}};
                if (new_group || prop_groups.back().colliders.size() >= kPropsInGroup) {
                    prop_groups.push_back(PrecompPropGroup{nb->coord, orig_mm, nb->expanded_bounds_mm, b, false, {}});
                    new_group = false;
                }
                auto& pg = prop_groups.back();
                pg.has_gate |= col.is_gate;
                auto& tight = pg.tight_bounds_mm;
                tight.min = {std::min(tight.min.x, b.min.x), std::min(tight.min.y, b.min.y),
                             std::min(tight.min.z, b.min.z)};
                tight.max = {std::max(tight.max.x, b.max.x), std::max(tight.max.y, b.max.y),
                             std::max(tight.max.z, b.max.z)};
                pg.colliders.push_back(col);
                flat_props.push_back(FlatPropCollider{nb->coord, orig_mm, nb->expanded_bounds_mm, col, hx, hy, hz});
            }
            if (first_m) {
                single_mat_id = nb->primary_mat_id;
                first_m = false;
            } else if (nb->primary_mat_id != single_mat_id) {
                uniform_mat = false;
            }
            chambers.push_back(make_tagged_chamber(nb.get(), orig_mm, nb_g));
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
                    same_as_plans = false;
                    // Expand top-level SdfNodeKind::Union BVH nodes into tight per-subtree TaggedCsg entries
                    // (capped at <= 32 total csgs across the neighborhood) so 16^3 cell_masks_ and brick pruning
                    // skip disjoint dungeon rooms in O(1) without changing the bit-identical CSG union value.
                    const std::size_t base_idx = csgs.size();
                    std::vector<geometry::SdfGraph::NodeId> work{nb->csg_root};
                    auto node_global_box = [&](geometry::SdfGraph::NodeId nid) noexcept -> AabbMm {
                        const auto& nd = nb->csg_graph->node(nid);
                        if (!nd.has_bounds) return csg_g;
                        return AabbMm{Vec3Mm{orig_mm.x + nd.bounds.min.x - 16LL, orig_mm.y + nd.bounds.min.y - 16LL,
                                             orig_mm.z + nd.bounds.min.z - 16LL},
                                      Vec3Mm{orig_mm.x + nd.bounds.max.x + 16LL, orig_mm.y + nd.bounds.max.y + 16LL,
                                             orig_mm.z + nd.bounds.max.z + 16LL}};
                    };
                    std::size_t wi = 0u;
                    while (wi < work.size() && (work.size() + csgs.size() < 28u)) {
                        const auto nid = work[wi];
                        const auto& nd = nb->csg_graph->node(nid);
                        if (nd.kind == geometry::SdfNodeKind::Union && nd.child_a != geometry::SdfGraph::kInvalidNode &&
                            nd.child_b != geometry::SdfGraph::kInvalidNode) {
                            const AabbMm ba = node_global_box(nd.child_a);
                            const AabbMm bb = node_global_box(nd.child_b);
                            work[wi] = work.back();
                            work.pop_back();
                            if (ba.intersects(domain_mm)) work.push_back(nd.child_a);
                            if (bb.intersects(domain_mm)) work.push_back(nd.child_b);
                        } else {
                            ++wi;
                        }
                    }
                    if (work.size() + base_idx <= 32u) {
                        for (const auto nid : work) {
                            const AabbMm gb = node_global_box(nid);
                            if (gb.intersects(domain_mm)) {
                                csgs.push_back(TaggedCsg{orig_mm, gb, nb->csg_graph.get(), nid, nb->primary_mat_id});
                            }
                        }
                    } else {
                        csgs.push_back(
                            TaggedCsg{orig_mm, csg_g, nb->csg_graph.get(), nb->csg_root, nb->primary_mat_id});
                    }
                }
            }
            if (nb->mega_vault.active) {
                const bool dup =
                    std::any_of(mega_vaults.begin(), mega_vaults.end(), [&](const TaggedMegaVault& existing) {
                        return existing.spec.center_mm == nb->mega_vault.center_mm;
                    });
                if (!dup) mega_vaults.push_back(TaggedMegaVault{nb->mega_vault, nb->primary_mat_id});
            }
            for (const auto& sp : nb->solid_speleothems) {
                const AabbMm sp_g = local_aabb_to_global_mm(nb->coord, sp.bounds);
                if (sp_g.intersects(domain_mm)) {
                    speleothems.push_back(make_tagged_capsule(nb->coord, sp, sp_g, sp.mat_id));
                    if (first_m) {
                        single_mat_id = sp.mat_id;
                        first_m = false;
                    } else if (sp.mat_id != single_mat_id) {
                        uniform_mat = false;
                    }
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
        const AabbMm val_domain_w_mm{
            Vec3Mm{domain_w_mm.min.x - 4400LL, domain_w_mm.min.y - 1800LL, domain_w_mm.min.z - 4400LL},
            Vec3Mm{domain_w_mm.max.x + 4400LL, domain_w_mm.max.y + 1800LL, domain_w_mm.max.z + 4400LL}};
        relief_val_.build(wk, 202u, 3226LL, val_domain_w_mm);

        if (chambers.size() <= 32u && horiz.size() <= 64u && sloped_ramps.size() <= 64u && all_ramps.size() <= 64u &&
            shafts.size() <= 32u && csgs.size() <= 32u && speleothems.size() <= 64u) {
            grid_domain_mm_ = domain_mm.expand(512LL);
            const std::int64_t ext_x = std::max<std::int64_t>(4096LL, grid_domain_mm_.max.x - grid_domain_mm_.min.x);
            const std::int64_t ext_y = std::max<std::int64_t>(4096LL, grid_domain_mm_.max.y - grid_domain_mm_.min.y);
            const std::int64_t ext_z = std::max<std::int64_t>(4096LL, grid_domain_mm_.max.z - grid_domain_mm_.min.z);
            if (ext_x < (1LL << 30) && ext_y < (1LL << 30) && ext_z < (1LL << 30)) {
                auto pick_step = [](std::int64_t extent) noexcept -> std::pair<std::int64_t, std::uint64_t> {
                    const std::int64_t step = std::max<std::int64_t>(256LL, (extent + 15LL) / 16LL);
                    const std::uint64_t inv32 = (1ull << 32) / static_cast<std::uint64_t>(step);
                    return {step, inv32};
                };
                const auto [sx, ix] = pick_step(ext_x);
                const auto [sy, iy] = pick_step(ext_y);
                const auto [sz, iz] = pick_step(ext_z);
                cell_step_x_ = sx;
                cell_step_y_ = sy;
                cell_step_z_ = sz;
                inv_step_x_q32_ = ix;
                inv_step_y_q32_ = iy;
                inv_step_z_q32_ = iz;
                cell_masks_.assign(4096u, CellMasks{});

                auto stamp_box = [&](const AabbMm& b, auto field_ptr, int idx, std::uint16_t mat_id) {
                    const int x0 = grid_cell_16(std::min(b.min.x - grid_domain_mm_.min.x, ext_x), sx, ix);
                    const int y0 = grid_cell_16(std::min(b.min.y - grid_domain_mm_.min.y, ext_y), sy, iy);
                    const int z0 = grid_cell_16(std::min(b.min.z - grid_domain_mm_.min.z, ext_z), sz, iz);
                    const int x1 = grid_cell_16(std::min(b.max.x - grid_domain_mm_.min.x, ext_x), sx, ix);
                    const int y1 = grid_cell_16(std::min(b.max.y - grid_domain_mm_.min.y, ext_y), sy, iy);
                    const int z1 = grid_cell_16(std::min(b.max.z - grid_domain_mm_.min.z, ext_z), sz, iz);
                    using MaskT = std::remove_reference_t<decltype(CellMasks{}.*field_ptr)>;
                    const MaskT bit = static_cast<MaskT>(1) << static_cast<unsigned>(idx);
                    const auto mid = static_cast<std::int16_t>(mat_id);
                    for (int gz = z0; gz <= z1; ++gz) {
                        for (int gy = y0; gy <= y1; ++gy) {
                            for (int gx = x0; gx <= x1; ++gx) {
                                CellMasks& dst = cell_masks_[static_cast<std::size_t>((gz * 16 + gy) * 16 + gx)];
                                dst.*field_ptr |= bit;
                                if (dst.uniform_mat_id == -1) {
                                    dst.uniform_mat_id = mid;
                                } else if (dst.uniform_mat_id != mid) {
                                    dst.uniform_mat_id = -2;
                                }
                            }
                        }
                    }
                };
                for (int i = 0; i < static_cast<int>(chambers.size()); ++i)
                    stamp_box(chambers[static_cast<std::size_t>(i)].global_bounds_mm, &CellMasks::chambers, i,
                              chambers[static_cast<std::size_t>(i)].mat_id);
                for (int i = 0; i < static_cast<int>(horiz.size()); ++i)
                    stamp_box(horiz[static_cast<std::size_t>(i)].global_bounds_mm, &CellMasks::horiz, i,
                              horiz[static_cast<std::size_t>(i)].mat_id);
                for (int i = 0; i < static_cast<int>(sloped_ramps.size()); ++i)
                    stamp_box(sloped_ramps[static_cast<std::size_t>(i)].global_bounds_mm, &CellMasks::sloped_ramps, i,
                              sloped_ramps[static_cast<std::size_t>(i)].mat_id);
                for (int i = 0; i < static_cast<int>(all_ramps.size()); ++i)
                    stamp_box(all_ramps[static_cast<std::size_t>(i)].global_bounds_mm, &CellMasks::all_ramps, i,
                              all_ramps[static_cast<std::size_t>(i)].mat_id);
                for (int i = 0; i < static_cast<int>(shafts.size()); ++i)
                    stamp_box(shafts[static_cast<std::size_t>(i)].global_bounds_mm, &CellMasks::shafts, i,
                              shafts[static_cast<std::size_t>(i)].mat_id);
                for (int i = 0; i < static_cast<int>(csgs.size()); ++i)
                    stamp_box(csgs[static_cast<std::size_t>(i)].global_bounds_mm, &CellMasks::csgs, i,
                              csgs[static_cast<std::size_t>(i)].mat_id);
                for (int i = 0; i < static_cast<int>(speleothems.size()); ++i)
                    stamp_box(speleothems[static_cast<std::size_t>(i)].global_bounds_mm, &CellMasks::speleothems, i,
                              speleothems[static_cast<std::size_t>(i)].mat_id);
                cell_pruned_.fill(0u);
                use_grid_masks_ = true;
                constexpr std::int64_t kPropReachMm = 600LL;
                const auto each_cell_near = [&](const FlatPropCollider& fp, auto&& with_cell) {
                    const Vec3Mm gc{fp.origin_mm.x + fp.col.local_mm.x, fp.origin_mm.y + fp.col.local_mm.y,
                                    fp.origin_mm.z + fp.col.local_mm.z};
                    const AabbMm pb = AabbMm{Vec3Mm{gc.x - fp.hx_mm, gc.y - fp.hy_mm, gc.z - fp.hz_mm},
                                             Vec3Mm{gc.x + fp.hx_mm, gc.y + fp.hy_mm, gc.z + fp.hz_mm}}
                                          .expand(kPropReachMm);
                    if (!pb.intersects(grid_domain_mm_)) return;
                    const int x0 = grid_cell_16(std::min(pb.min.x - grid_domain_mm_.min.x, ext_x), sx, ix);
                    const int y0 = grid_cell_16(std::min(pb.min.y - grid_domain_mm_.min.y, ext_y), sy, iy);
                    const int z0 = grid_cell_16(std::min(pb.min.z - grid_domain_mm_.min.z, ext_z), sz, iz);
                    const int x1 = grid_cell_16(std::min(pb.max.x - grid_domain_mm_.min.x, ext_x), sx, ix);
                    const int y1 = grid_cell_16(std::min(pb.max.y - grid_domain_mm_.min.y, ext_y), sy, iy);
                    const int z1 = grid_cell_16(std::min(pb.max.z - grid_domain_mm_.min.z, ext_z), sz, iz);
                    for (int gz = z0; gz <= z1; ++gz) {
                        for (int gy = y0; gy <= y1; ++gy) {
                            for (int gx = x0; gx <= x1; ++gx) {
                                with_cell(static_cast<std::size_t>((gz * 16 + gy) * 16 + gx));
                            }
                        }
                    }
                };
                cell_props_begin_.assign(4097u, 0u);
                for (const auto& fp : flat_props)
                    each_cell_near(fp, [&](std::size_t cell) { ++cell_props_begin_[cell + 1u]; });
                std::partial_sum(cell_props_begin_.begin(), cell_props_begin_.end(), cell_props_begin_.begin());
                cell_props_.resize(cell_props_begin_.back());
                std::vector<std::uint32_t> next(cell_props_begin_.begin(), cell_props_begin_.end() - 1);
                for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(flat_props.size()); ++i)
                    each_cell_near(flat_props[i], [&](std::size_t cell) { cell_props_[next[cell]++] = i; });
            }
        }
    }

    // Single authoritative chunk-relative binary64 evaluator returning exact millimetres (V3 solid-negative: <0 solid,
    // >0 void, §7.3)
    [[nodiscard]] static double eval_plans_mm_d(const WorldKey& wk, MacroCoord macro, Vec3Mm p_mm,
                                                const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                                std::uint16_t* mat_id_out = nullptr, SdfEditEvalHook edit_hook = {},
                                                bool include_speleothems = true) noexcept {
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
            d_world = smax_d(d_world, d_ch, 1.25);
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
                d_world = smax_d(d_world, dc, 1.15);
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
                const double seg_len = math::fast_sqrt_d(bax * bax + baz * baz);
                if (seg_len <= 1e-3) continue;
                const double tx = bax / seg_len, tz = baz / seg_len;
                const double pax = lx - rax, paz = lz - raz;
                const double along = pax * tx + paz * tz;
                const double perp = math::fast_fabs_d(pax * (-tz) + paz * tx);
                const double h2 = std::clamp(along / seg_len, 0.0, 1.0);
                const double fa = static_cast<double>(ramp.floor_a), fb = static_cast<double>(ramp.floor_b);
                const double rfl = fa + (fb - fa) * h2;
                const double ra = static_cast<double>(ramp.ra), rb = static_cast<double>(ramp.rb);
                const double r_use = ra + (rb - ra) * h2;
                const double qa = math::fast_fabs_d(along - seg_len * 0.5) - (seg_len * 0.5 + 0.45);
                const double qp = perp - (r_use * 0.94);
                const double qv = math::fast_fabs_d(ly - (rfl - 0.72)) - 0.72;
                const double oa = std::max(qa, 0.0), op = std::max(qp, 0.0), ov = std::max(qv, 0.0);
                const double d_deck =
                    math::fast_sqrt_d(oa * oa + op * op + ov * ov) + std::min(std::max({qa, qp, qv}), 0.0);
                if (d_deck < d_world) {
                    best_mat = nb->primary_mat_id;
                    d_world = d_deck;
                }
                if (math::fast_fabs_d(d_deck) < 0.60) near_floor_damp = std::min(near_floor_damp, 0.10);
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
                d_world = smax_d(d_world, ds, 0.85);
            }
            if (nb->csg_graph && nb->csg_root != geometry::SdfGraph::kInvalidNode) {
                if (nb->csg_bounds_mm.contains(rel_mm)) {
                    const std::int64_t lb_mm = math::fast_floor_i64(d_world * 1000.0) - 2LL;
                    const double d_csg =
                        static_cast<double>(nb->csg_graph->evaluate_mm(nb->csg_root, rel_mm, &wk, nullptr, lb_mm)) *
                        0.001;
                    if (d_csg > d_world) best_mat = nb->primary_mat_id;
                    d_world = std::max(d_world, d_csg);
                }
            }
        }

        for (const auto& nb : neighbors) {
            if (!nb || !nb->mega_vault.active) continue;
            const double d_mv = eval_mega_cavern_vault_m_d(nb->mega_vault, p_mm);
            if (d_mv > d_world) {
                d_world = d_mv;
                best_mat = nb->primary_mat_id;
            }
        }

        if (include_speleothems) {
            for (const auto& nb : neighbors) {
                if (!nb || nb->solid_speleothems.empty()) continue;
                const Vec3Mm rel_mm{p_mm.x - nb->coord.x * kChunkExtentMm, p_mm.y - nb->coord.y * kChunkExtentMm,
                                    p_mm.z - nb->coord.z * kChunkExtentMm};
                if (!nb->expanded_bounds_mm.contains(rel_mm)) continue;
                const double lx = static_cast<double>(rel_mm.x) * 0.001;
                const double ly = static_cast<double>(rel_mm.y) * 0.001;
                const double lz = static_cast<double>(rel_mm.z) * 0.001;
                for (const SdfCapsule3f& sp : nb->solid_speleothems) {
                    if (!aabb3f_contains_d(sp.bounds, lx, ly, lz)) continue;
                    double h_unused = 0.0;
                    const double d_sp = eval_capsule_d(sp, lx, ly, lz, h_unused);
                    if (d_sp < 0.60) {
                        near_floor_damp = std::min(near_floor_damp, 0.08);
                    }
                    if (d_sp < d_world) {
                        d_world = d_sp;
                        if (d_sp <= 0.12) best_mat = sp.mat_id;
                    }
                }
            }
        }

        if (edit_hook.fn != nullptr) {
            const std::int64_t base_mm = math::fast_llround_i64(d_world * 1000.0);
            std::int64_t edited_mm = base_mm;
            if (edit_hook.fn(edit_hook.ctx, p_mm, base_mm, &edited_mm)) {
                const double edit_delta = math::fast_fabs_d(static_cast<double>(edited_mm - base_mm) * 0.001);
                const double edit_damp = 1.0 - 0.85 * std::clamp(edit_delta * 2.0, 0.0, 1.0);
                d_world = static_cast<double>(edited_mm) * 0.001;
                near_floor_damp = std::min(near_floor_damp, edit_damp);
            }
        }

        if (mat_id_out) *mat_id_out = best_mat;
        if (d_world < -2.4 || d_world > 3.2) return d_world * 1000.0;
        return (d_world - rock_geological_relief_m_d(wk, macro, p_mm, best_mat) * near_floor_damp) * 1000.0;
    }

    [[nodiscard]] static float eval_plans_mm(const WorldKey& wk, MacroCoord macro, Vec3Mm p_mm,
                                             const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                             std::uint16_t* mat_id_out = nullptr) noexcept {
        return static_cast<float>(eval_plans_mm_d(wk, macro, p_mm, neighbors, mat_id_out) * 0.001);
    }

    ISLWE_FORCEINLINE static void accum_chamber_damp_zones(const TaggedChamber& ch, double lx, double lz,
                                                           bool may_hit_damp, double& near_floor_damp) noexcept {
        if (may_hit_damp && ch.has_damp_zones) {
            if (ch.has_secret_vault) {
                const double svdx = lx - ch.sv_lx;
                const double svdz = lz - ch.sv_lz;
                if (svdx * svdx + svdz * svdz < ch.sv_damp_r2) {
                    near_floor_damp = std::min(near_floor_damp, 0.08);
                }
            }
            if (ch.has_water && ch.portal_down) {
                const double fdx = lx - ch.down_lx;
                const double fdz = lz - ch.down_lz;
                if (fdx * fdx + fdz * fdz < ch.down_damp_r2) {
                    near_floor_damp = std::min(near_floor_damp, 0.05);
                }
            }
            if (ch.has_water && ch.portal_up) {
                const double fdx = lx - ch.up_lx;
                const double fdz = lz - ch.up_lz;
                if (fdx * fdx + fdz * fdz < ch.up_damp_r2) {
                    near_floor_damp = std::min(near_floor_damp, 0.05);
                }
            }
        }
    }

    template <bool NeedRelief, bool WantMat = true, bool HasEdits = true, bool SignOnly = false,
              bool EarlyNegSolid = false, bool SafeMmRoundMargin = false>
    [[nodiscard]] double eval_mm_d_with_masks(Vec3Mm p_mm, const CellMasks& cm, std::uint16_t* mat_id_out = nullptr,
                                              SdfEditEvalHook edit_hook = {}, ReliefAxisMemo* relief_memo = nullptr,
                                              bool* is_exact_out = nullptr, double sign_max_rel_any = 1.131,
                                              double pos_early_m = 0.0) const noexcept {
        double d_world = -16.384;
        std::uint16_t best_mat = 0;
        double near_floor_damp = 1.0;
        const bool can_early_pos_pre_sr =
            SignOnly && !HasEdits && (cm.sloped_ramps == 0ull) && (cm.speleothems == 0ull);
        const bool can_early_pos_post_sr = SignOnly && !HasEdits && (cm.speleothems == 0ull);
        const double early_pos_ret_mm = (pos_early_m + 1.0) * 1000.0;

        for (std::uint32_t m = cm.chambers; m != 0u; m &= (m - 1u)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            const TaggedChamber& ch = chambers[idx];
            const bool may_hit_damp = (cm.ch_hits_damp & (1u << idx)) != 0u;
            if (!ch.global_bounds_mm.contains(p_mm)) continue;
            const double lx = static_cast<double>(p_mm.x - ch.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - ch.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - ch.origin_mm.z) * 0.001;

            const bool can_fl_damp = NeedRelief && (near_floor_damp > 0.22);
            const double need = can_fl_damp ? (std::min(d_world - 1.25, -1.2) - 1e-6) : (d_world - 1.25 - 1e-6);
            const double cdx =
                (lx < ch.shell_min_x) ? (ch.shell_min_x - lx) : ((lx > ch.shell_max_x) ? (lx - ch.shell_max_x) : 0.0);
            const double cdy =
                (ly < ch.shell_min_y) ? (ch.shell_min_y - ly) : ((ly > ch.shell_max_y) ? (ly - ch.shell_max_y) : 0.0);
            const double cdz =
                (lz < ch.shell_min_z) ? (ch.shell_min_z - lz) : ((lz > ch.shell_max_z) ? (lz - ch.shell_max_z) : 0.0);
            const double cheb = std::max({cdx, cdy, cdz});
            if (cheb > 0.0 && (ch.shell_lb_bias - cheb * ch.shell_lb_slope) <= need) {
                if constexpr (NeedRelief) accum_chamber_damp_zones(ch, lx, lz, may_hit_damp, near_floor_damp);
                continue;
            }

            double d_ch = 0.0;
            bool shell_done = false;
            if (ch.shell_kind == 0u && !ch.has_secret_vault && !ch.has_extra_lobes) {
                bool hits_lobe = false;
                for (std::uint8_t li = 0u; li < ch.num_lobes; ++li) {
                    const LobePrecomp& lb = ch.lobes[li];
                    if (lx >= lb.bmin_x && lx <= lb.bmax_x && ly >= lb.bmin_y && ly <= lb.bmax_y && lz >= lb.bmin_z &&
                        lz <= lb.bmax_z) {
                        hits_lobe = true;
                        break;
                    }
                }
                if (!hits_lobe) {
                    const double dx = (lx - ch.hub_lx) * ch.ell_irx;
                    const double dy = (ly - ch.hub_ly) * ch.ell_iry;
                    const double dz = (lz - ch.hub_lz) * ch.ell_irz;
                    const double u2 = dx * dx + dy * dy + dz * dz;
                    if (need < 0.0) {
                        const double req_k0 = 1.0 + (-need) * ch.ell_inv_min_r_ax + 1e-4;
                        if (u2 >= req_k0 * req_k0) {
                            if constexpr (NeedRelief)
                                accum_chamber_damp_zones(ch, lx, lz, may_hit_damp, near_floor_damp);
                            continue;
                        }
                    }
                    const double k0 = math::fast_sqrt_d(u2);
                    double d_ell = -ch.ell_min_r;
                    if (k0 >= 1e-9) {
                        const double gx = dx * ch.ell_irx, gy = dy * ch.ell_iry, gz = dz * ch.ell_irz;
                        const double k1 = std::max(math::fast_sqrt_d(gx * gx + gy * gy + gz * gz), 1e-9);
                        d_ell = k0 * (k0 - 1.0) / k1;
                    }
                    d_ch = -d_ell;
                    shell_done = true;
                }
            } else if (ch.shell_kind != 0u && !ch.has_secret_vault) {
                const double bx =
                    eval_box_d(lx, ly, lz, ch.hub_lx, ch.box_cy, ch.hub_lz, ch.box_hx, ch.box_hy, ch.box_hz);
                const double dx = (lx - ch.hub_lx) * ch.ell_irx;
                const double dy = (ly - ch.ell_cy) * ch.ell_iry;
                const double dz = (lz - ch.hub_lz) * ch.ell_irz;
                const double u2 = dx * dx + dy * dy + dz * dz;
                if (need < 0.0) {
                    const double req_need = -need + 0.25 * ch.smin_k + 1e-4;
                    const double req_k0_need = 1.0 + req_need * ch.ell_inv_min_r_ax + 1e-4;
                    if (bx >= req_need && u2 >= req_k0_need * req_k0_need) {
                        if constexpr (NeedRelief) accum_chamber_damp_zones(ch, lx, lz, may_hit_damp, near_floor_damp);
                        continue;
                    }
                }
                const double req_val = bx + ch.smin_k;
                bool skip_dome = false;
                if (req_val >= 0.0) {
                    const double req_k0 = 1.0 + req_val * ch.ell_inv_min_r_ax + 1e-4;
                    skip_dome = (u2 >= req_k0 * req_k0);
                }
                double d_shell = bx;
                if (!skip_dome) {
                    const double k0 = math::fast_sqrt_d(u2);
                    double dome = -ch.ell_min_r;
                    if (k0 >= 1e-9) {
                        const double gx = dx * ch.ell_irx, gy = dy * ch.ell_iry, gz = dz * ch.ell_irz;
                        const double k1 = std::max(math::fast_sqrt_d(gx * gx + gy * gy + gz * gz), 1e-9);
                        dome = k0 * (k0 - 1.0) / k1;
                    }
                    d_shell = smin_pos_d(bx, dome, ch.smin_k);
                }
                d_ch = -d_shell;
                shell_done = true;
            }
            if (!shell_done) {
                d_ch = -eval_chamber_shell_precomp_d(ch, lx, ly, lz);
            }
            if constexpr (NeedRelief) accum_chamber_damp_zones(ch, lx, lz, may_hit_damp, near_floor_damp);
            if (d_ch <= need) continue;

            const double y_fl = ch.has_water ? eval_chamber_floor_precomp_d(ch, lx, lz) : ch.floor_ly;
            const double d_fl = ly - y_fl;
            if constexpr (NeedRelief) {
                if (d_fl < d_ch + 0.6 && d_ch > -1.2) {
                    near_floor_damp = std::min(near_floor_damp, 0.22);
                }
            }
            d_ch = std::min(d_ch, d_fl);
            if (d_ch > d_world) best_mat = ch.mat_id;
            d_world = smax_pos_d(d_world, d_ch, 1.25);
            if constexpr (SignOnly) {
                if (can_early_pos_pre_sr && d_world > sign_max_rel_any) {
                    if (is_exact_out) *is_exact_out = false;
                    return early_pos_ret_mm;
                }
            }
        }

        for (std::uint64_t m = cm.horiz; m != 0ull; m &= (m - 1ull)) {
            const TaggedCapsule& tc = horiz[static_cast<std::size_t>(std::countr_zero(m))];
            const double lx = static_cast<double>(p_mm.x - tc.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - tc.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - tc.origin_mm.z) * 0.001;
            if (!capsule_aabb_contains(tc, lx, ly, lz)) continue;
            const bool can_damp =
                NeedRelief && (near_floor_damp > 0.18) && tc.has_floor && (ly < tc.max_fl + tc.r_max + 0.6 + 1e-4);
            const double need = can_damp ? std::min(d_world - 1.15, -1.2) : (d_world - 1.15);
            double h_param = 0.0;
            double dc = 0.0;
            if (!eval_tagged_capsule_if_above_d(tc, lx, ly, lz, need, h_param, dc)) continue;
            if (tc.has_floor) {
                const double cap_fl = tc.floor_a + (tc.floor_b - tc.floor_a) * h_param;
                const double cfl_d = ly - cap_fl;
                if constexpr (NeedRelief) {
                    if (cfl_d < dc + 0.6 && dc > -1.2) near_floor_damp = std::min(near_floor_damp, 0.18);
                }
                dc = std::min(dc, cfl_d);
            }
            if (dc > d_world) best_mat = tc.mat_id;
            d_world = smax_pos_d(d_world, dc, 1.15);
            if constexpr (SignOnly) {
                if (can_early_pos_pre_sr && d_world > sign_max_rel_any) {
                    if (is_exact_out) *is_exact_out = false;
                    return early_pos_ret_mm;
                }
            }
        }

        for (std::uint64_t m = cm.sloped_ramps; m != 0ull; m &= (m - 1ull)) {
            const TaggedCapsule& tr = sloped_ramps[static_cast<std::size_t>(std::countr_zero(m))];
            const double lx = static_cast<double>(p_mm.x - tr.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - tr.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - tr.origin_mm.z) * 0.001;
            if (!capsule_aabb_contains(tr, lx, ly, lz)) continue;
            const double thresh = (NeedRelief && near_floor_damp > 0.10 ? std::max(d_world, 0.60) : d_world) + 1e-6;
            if (ly < tr.min_fl - 1.44 - thresh || ly > tr.max_fl + thresh) continue;
            const double pax = lx - tr.ax, paz = lz - tr.az;
            const double along = pax * tr.tx + paz * tr.tz;
            const double qa = math::fast_fabs_d(along - tr.half_seg_len) - tr.qa_ext;
            if (qa >= thresh) continue;
            const double perp = math::fast_fabs_d(pax * (-tr.tz) + paz * tr.tx);
            if (perp - tr.r_max_94 >= thresh + 1e-9) continue;
            const double h2 = std::clamp(along / tr.seg_len, 0.0, 1.0);
            const double rfl = tr.floor_a + (tr.floor_b - tr.floor_a) * h2;
            const double r_use = tr.ra + (tr.rb - tr.ra) * h2;
            const double qp = perp - (r_use * 0.94);
            const double qv = math::fast_fabs_d(ly - (rfl - 0.72)) - 0.72;
            const double qmax = std::max({qa, qp, qv});
            if (qmax >= thresh) continue;
            double d_deck = qmax;
            if (qmax > 0.0) {
                const double oa = std::max(qa, 0.0), op = std::max(qp, 0.0), ov = std::max(qv, 0.0);
                d_deck = math::fast_sqrt_d(oa * oa + op * op + ov * ov);
            }
            if (d_deck < d_world) {
                best_mat = tr.mat_id;
                d_world = d_deck;
            }
            if constexpr (NeedRelief) {
                if (math::fast_fabs_d(d_deck) < 0.60) near_floor_damp = std::min(near_floor_damp, 0.10);
            }
        }

        for (std::uint64_t m = cm.all_ramps; m != 0ull; m &= (m - 1ull)) {
            const TaggedCapsule& tr = all_ramps[static_cast<std::size_t>(std::countr_zero(m))];
            const double lx = static_cast<double>(p_mm.x - tr.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - tr.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - tr.origin_mm.z) * 0.001;
            if (!capsule_aabb_contains(tr, lx, ly, lz)) continue;
            const bool can_damp =
                NeedRelief && (near_floor_damp > 0.10) && tr.has_floor && (ly < tr.max_fl + tr.r_max + 0.7 + 1e-4);
            const double need = can_damp ? std::min(d_world - 0.50, -1.2) : (d_world - 0.50);
            double h_param = 0.0;
            double dr = 0.0;
            if (!eval_tagged_capsule_if_above_d(tr, lx, ly, lz, need, h_param, dr)) continue;
            if (tr.has_floor) {
                const double rfl = tr.floor_a + (tr.floor_b - tr.floor_a) * h_param;
                const double rfl_d = ly - rfl;
                if constexpr (NeedRelief) {
                    if (rfl_d < dr + 0.7 && dr > -1.2) near_floor_damp = std::min(near_floor_damp, 0.10);
                }
                dr = std::min(dr, rfl_d);
            }
            if (dr > d_world) best_mat = tr.mat_id;
            d_world = smax_050_d(d_world, dr);
            if constexpr (SignOnly) {
                if (can_early_pos_post_sr && d_world > sign_max_rel_any) {
                    if (is_exact_out) *is_exact_out = false;
                    return early_pos_ret_mm;
                }
            }
        }

        for (std::uint32_t m = cm.shafts; m != 0u; m &= (m - 1u)) {
            const TaggedCapsule& ts = shafts[static_cast<std::size_t>(std::countr_zero(m))];
            const double lx = static_cast<double>(p_mm.x - ts.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - ts.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - ts.origin_mm.z) * 0.001;
            if (!capsule_aabb_contains(ts, lx, ly, lz)) continue;
            double h_unused = 0.0;
            double ds = 0.0;
            if (!eval_tagged_capsule_if_above_d(ts, lx, ly, lz, d_world - 0.85, h_unused, ds)) continue;
            if (ds > d_world) best_mat = ts.mat_id;
            d_world = smax_pos_d(d_world, ds, 0.85);
            if constexpr (SignOnly) {
                if (can_early_pos_post_sr && d_world > sign_max_rel_any) {
                    if (is_exact_out) *is_exact_out = false;
                    return early_pos_ret_mm;
                }
            }
        }

        for (std::uint32_t m = cm.csgs; m != 0u; m &= (m - 1u)) {
            const TaggedCsg& tc = csgs[static_cast<std::size_t>(std::countr_zero(m))];
            if (!tc.global_bounds_mm.contains(p_mm)) continue;
            const Vec3Mm rel_mm{p_mm.x - tc.origin_mm.x, p_mm.y - tc.origin_mm.y, p_mm.z - tc.origin_mm.z};
            const std::int64_t lb_mm = math::fast_floor_i64(d_world * 1000.0) - 2LL;
            const double d_csg =
                static_cast<double>(tc.graph->evaluate_mm(tc.root, rel_mm, &world_key_, nullptr, lb_mm)) * 0.001;
            if (d_csg > d_world) best_mat = tc.mat_id;
            d_world = std::max(d_world, d_csg);
            if constexpr (SignOnly) {
                if (can_early_pos_post_sr && d_world > sign_max_rel_any) {
                    if (is_exact_out) *is_exact_out = false;
                    return early_pos_ret_mm;
                }
            }
        }

        for (const auto& mv : mega_vaults) {
            const double d_mv = eval_mega_cavern_vault_m_d(mv.spec, p_mm);
            if (d_mv > d_world) {
                d_world = d_mv;
                best_mat = mv.mat_id;
            }
            if constexpr (SignOnly) {
                if (can_early_pos_post_sr && d_world > sign_max_rel_any) {
                    if (is_exact_out) *is_exact_out = false;
                    return early_pos_ret_mm;
                }
            }
        }

        for (std::uint64_t m = cm.speleothems; m != 0ull; m &= (m - 1ull)) {
            const TaggedCapsule& sp = speleothems[static_cast<std::size_t>(std::countr_zero(m))];
            const double lx = static_cast<double>(p_mm.x - sp.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - sp.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - sp.origin_mm.z) * 0.001;
            if (!capsule_aabb_contains(sp, lx, ly, lz)) continue;
            const double d_sp = eval_tagged_capsule_raw_d(sp, lx, ly, lz);
            if constexpr (NeedRelief) {
                if (d_sp < 0.60) near_floor_damp = std::min(near_floor_damp, 0.08);
            }
            if (d_sp < d_world) {
                d_world = d_sp;
                if (d_sp <= 0.12) best_mat = sp.mat_id;
            }
        }

        if constexpr (HasEdits) {
            if (edit_hook.fn != nullptr) {
                const std::int64_t base_mm = math::fast_llround_i64(d_world * 1000.0);
                std::int64_t edited_mm = base_mm;
                if (edit_hook.fn(edit_hook.ctx, p_mm, base_mm, &edited_mm)) {
                    const double edit_delta = math::fast_fabs_d(static_cast<double>(edited_mm - base_mm) * 0.001);
                    const double edit_damp = 1.0 - 0.85 * std::clamp(edit_delta * 2.0, 0.0, 1.0);
                    d_world = static_cast<double>(edited_mm) * 0.001;
                    near_floor_damp = std::min(near_floor_damp, edit_damp);
                }
            }
        }

        if constexpr (WantMat) {
            if (mat_id_out) *mat_id_out = best_mat;
        }
        if constexpr (!NeedRelief) {
            if constexpr (SignOnly) {
                if (is_exact_out) *is_exact_out = true;
            }
            return d_world * 1000.0;
        } else {
            if (d_world < -2.4 || d_world > 3.2) {
                if constexpr (SignOnly) {
                    if (is_exact_out) *is_exact_out = true;
                }
                return d_world * 1000.0;
            }
            if constexpr (SignOnly || EarlyNegSolid) {
                constexpr double kPad = SafeMmRoundMargin ? 0.0021 : 1e-4;
                const double rel_bound =
                    ((best_mat == 1u) ? 0.165 : ((best_mat == 7u) ? 0.90 : 1.15)) * near_floor_damp + kPad;
                if constexpr (SignOnly) {
                    if (d_world > pos_early_m + rel_bound) {
                        if (is_exact_out) *is_exact_out = false;
                        return early_pos_ret_mm;
                    }
                }
                if (d_world < -rel_bound) {
                    if constexpr (SignOnly) {
                        if (is_exact_out) *is_exact_out = false;
                    }
                    return -1000.0;
                }
                if (relief_memo != nullptr) {
                    constexpr double kMemoPad = SafeMmRoundMargin ? 0.0021 : 1e-6;
                    const Vec3Mm w_mm{p_mm.x + macro_shift_.x * kMacroExtentMm,
                                      p_mm.y + macro_shift_.y * kMacroExtentMm,
                                      p_mm.z + macro_shift_.z * kMacroExtentMm};
                    const auto g_st = relief_grad_.sample_val_only_memo(w_mm, relief_memo->grad);
                    const double n1 = static_cast<double>(g_st.val) * (1.0 / 65536.0);
                    double base_rel = 0.0;
                    double rem_lo = 0.0;
                    double rem_hi = 0.0;
                    if (best_mat == 1u) {
                        base_rel = n1 * 0.10;
                        rem_lo = -0.0505;
                        rem_hi = 0.0505;
                    } else if (best_mat == 7u) {
                        base_rel = n1 * 0.40;
                        rem_lo = -0.465;
                        rem_hi = 0.417;
                    } else {
                        base_rel = n1 * 0.44;
                        rem_lo = -0.671;
                        rem_hi = 0.671;
                    }
                    if constexpr (SignOnly) {
                        if (d_world > pos_early_m + (base_rel + rem_hi) * near_floor_damp + kMemoPad) {
                            if (is_exact_out) *is_exact_out = false;
                            return early_pos_ret_mm;
                        }
                    }
                    if (d_world < (base_rel + rem_lo) * near_floor_damp - kMemoPad) {
                        if constexpr (SignOnly) {
                            if (is_exact_out) *is_exact_out = false;
                        }
                        return -1000.0;
                    }
                    const auto g1 = math::detail::complete_grad_noise3_memo(relief_memo->grad, g_st);
                    const Vec3Mm w2_mm{w_mm.x + math::mul_q16(g1.dx_q16, 480LL) + math::mul_q16(g1.value_q16, 2200LL),
                                       w_mm.y + math::mul_q16(g1.dy_q16, 360LL),
                                       w_mm.z + math::mul_q16(g1.dz_q16, 480LL) - math::mul_q16(g1.value_q16, 1900LL)};
                    const std::int64_t n2_q = relief_val_.sample_memo(w2_mm, relief_memo->val);
                    const double rel_m =
                        rock_geological_relief_from_samples_memo_m_d(w_mm, g1, n2_q, best_mat, *relief_memo);
                    if constexpr (SignOnly) {
                        if (is_exact_out) *is_exact_out = true;
                    }
                    return (d_world - rel_m * near_floor_damp) * 1000.0;
                }
                if constexpr (SignOnly) {
                    if (is_exact_out) *is_exact_out = true;
                }
            }
            const double rel_m =
                (relief_memo != nullptr)
                    ? rock_geological_relief_cached_memo_m_d(relief_grad_, relief_val_, macro_shift_, p_mm, best_mat,
                                                             *relief_memo)
                    : rock_geological_relief_cached_m_d(relief_grad_, relief_val_, macro_shift_, p_mm, best_mat);
            return (d_world - rel_m * near_floor_damp) * 1000.0;
        }
    }

    void filter_masks_for_box(const AabbMm& box_mm, const CellMasks& cand, CellMasks& out) const noexcept {
        out = CellMasks{};
        for (std::uint32_t m = cand.chambers; m != 0u; m &= (m - 1u)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            if (chambers[idx].global_bounds_mm.intersects(box_mm)) {
                out.chambers |= (1u << idx);
            }
        }
        auto capsule_overlaps = [&](const TaggedCapsule& tc) noexcept -> bool {
            if (!tc.global_bounds_mm.intersects(box_mm)) return false;
            const double lmin_x = static_cast<double>(box_mm.min.x - tc.origin_mm.x) * 0.001 - 1e-6;
            const double lmax_x = static_cast<double>(box_mm.max.x - tc.origin_mm.x) * 0.001 + 1e-6;
            if (tc.bmax_x < lmin_x || tc.bmin_x > lmax_x) return false;
            const double lmin_y = static_cast<double>(box_mm.min.y - tc.origin_mm.y) * 0.001 - 1e-6;
            const double lmax_y = static_cast<double>(box_mm.max.y - tc.origin_mm.y) * 0.001 + 1e-6;
            if (tc.bmax_y < lmin_y || tc.bmin_y > lmax_y) return false;
            const double lmin_z = static_cast<double>(box_mm.min.z - tc.origin_mm.z) * 0.001 - 1e-6;
            const double lmax_z = static_cast<double>(box_mm.max.z - tc.origin_mm.z) * 0.001 + 1e-6;
            return tc.bmax_z >= lmin_z && tc.bmin_z <= lmax_z;
        };
        for (std::uint64_t m = cand.horiz; m != 0ull; m &= (m - 1ull)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            if (capsule_overlaps(horiz[idx])) out.horiz |= (1ull << idx);
        }
        for (std::uint64_t m = cand.sloped_ramps; m != 0ull; m &= (m - 1ull)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            if (capsule_overlaps(sloped_ramps[idx])) out.sloped_ramps |= (1ull << idx);
        }
        for (std::uint64_t m = cand.all_ramps; m != 0ull; m &= (m - 1ull)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            if (capsule_overlaps(all_ramps[idx])) out.all_ramps |= (1ull << idx);
        }
        for (std::uint32_t m = cand.shafts; m != 0u; m &= (m - 1u)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            if (capsule_overlaps(shafts[idx])) out.shafts |= (1u << idx);
        }
        for (std::uint32_t m = cand.csgs; m != 0u; m &= (m - 1u)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            if (csgs[idx].global_bounds_mm.intersects(box_mm)) {
                out.csgs |= (1u << idx);
            }
        }
        for (std::uint64_t m = cand.speleothems; m != 0ull; m &= (m - 1ull)) {
            const unsigned idx = static_cast<unsigned>(std::countr_zero(m));
            if (capsule_overlaps(speleothems[idx])) out.speleothems |= (1ull << idx);
        }
    }

    // Fills in the masks of every cell in the box. Afterwards several threads may evaluate points there at once.
    void prune_cells_in(const AabbMm& box_mm) const noexcept {
        if (!use_grid_masks_ || !grid_domain_mm_.contains(box_mm.min) || !grid_domain_mm_.contains(box_mm.max)) return;
        const int x1 = grid_cell_16(box_mm.max.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
        const int y1 = grid_cell_16(box_mm.max.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
        const int z1 = grid_cell_16(box_mm.max.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
        for (int gz = grid_cell_16(box_mm.min.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_); gz <= z1; ++gz)
            for (int gy = grid_cell_16(box_mm.min.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_); gy <= y1;
                 ++gy)
                for (int gx = grid_cell_16(box_mm.min.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
                     gx <= x1; ++gx)
                    ensure_cell_pruned(static_cast<std::size_t>((gz * 16 + gy) * 16 + gx), gx, gy, gz);
    }

    [[nodiscard]] bool gather_raw_box_masks(const AabbMm& box_mm, CellMasks& out) const noexcept {
        if (!use_grid_masks_ || !grid_domain_mm_.contains(box_mm.min) || !grid_domain_mm_.contains(box_mm.max)) {
            return false;
        }
        const int x0 = grid_cell_16(box_mm.min.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
        const int y0 = grid_cell_16(box_mm.min.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
        const int z0 = grid_cell_16(box_mm.min.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
        const int x1 = grid_cell_16(box_mm.max.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
        const int y1 = grid_cell_16(box_mm.max.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
        const int z1 = grid_cell_16(box_mm.max.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
        CellMasks cand{};
        for (int gz = z0; gz <= z1; ++gz) {
            for (int gy = y0; gy <= y1; ++gy) {
                for (int gx = x0; gx <= x1; ++gx) {
                    const auto cell_idx = static_cast<std::size_t>((gz * 16 + gy) * 16 + gx);
                    const CellMasks& cm = cell_masks_[cell_idx];
                    cand.chambers |= cm.chambers;
                    cand.horiz |= cm.horiz;
                    cand.sloped_ramps |= cm.sloped_ramps;
                    cand.all_ramps |= cm.all_ramps;
                    cand.shafts |= cm.shafts;
                    cand.csgs |= cm.csgs;
                    cand.speleothems |= cm.speleothems;
                }
            }
        }
        filter_masks_for_box(box_mm, cand, out);
        return true;
    }

    [[nodiscard]] bool build_box_masks(const AabbMm& box_mm, CellMasks& out) const noexcept {
        if (!use_grid_masks_ || !grid_domain_mm_.contains(box_mm.min) || !grid_domain_mm_.contains(box_mm.max)) {
            return false;
        }
        const int x0 = grid_cell_16(box_mm.min.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
        const int y0 = grid_cell_16(box_mm.min.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
        const int z0 = grid_cell_16(box_mm.min.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
        const int x1 = grid_cell_16(box_mm.max.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
        const int y1 = grid_cell_16(box_mm.max.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
        const int z1 = grid_cell_16(box_mm.max.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
        CellMasks cand{};
        for (int gz = z0; gz <= z1; ++gz) {
            for (int gy = y0; gy <= y1; ++gy) {
                for (int gx = x0; gx <= x1; ++gx) {
                    const auto cell_idx = static_cast<std::size_t>((gz * 16 + gy) * 16 + gx);
                    ensure_cell_pruned(cell_idx, gx, gy, gz);
                    const CellMasks& cm = cell_masks_[cell_idx];
                    cand.chambers |= cm.chambers;
                    cand.horiz |= cm.horiz;
                    cand.sloped_ramps |= cm.sloped_ramps;
                    cand.all_ramps |= cm.all_ramps;
                    cand.shafts |= cm.shafts;
                    cand.csgs |= cm.csgs;
                    cand.speleothems |= cm.speleothems;
                }
            }
        }
        filter_masks_for_box(box_mm, cand, out);
        prune_box_masks(box_mm, out);
        return true;
    }

    template <bool NeedRelief>
    [[nodiscard]] double eval_mm_d_impl(Vec3Mm p_mm, std::uint16_t* mat_id_out = nullptr,
                                        SdfEditEvalHook edit_hook = {}) const noexcept {
        if (use_grid_masks_ && grid_domain_mm_.contains(p_mm)) {
            const int bx = grid_cell_16(p_mm.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
            const int by = grid_cell_16(p_mm.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
            const int bz = grid_cell_16(p_mm.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
            const auto cell_idx = static_cast<std::size_t>((bz * 16 + by) * 16 + bx);
            ensure_cell_pruned(cell_idx, bx, by, bz);
            return eval_mm_d_with_masks<NeedRelief>(p_mm, cell_masks_[cell_idx], mat_id_out, edit_hook);
        }

        double d_world = -16.384;
        std::uint16_t best_mat = 0;
        double near_floor_damp = 1.0;

        auto eval_chamber_item = [&](const TaggedChamber& ch) noexcept {
            if (!ch.global_bounds_mm.contains(p_mm)) return;
            const double lx = static_cast<double>(p_mm.x - ch.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - ch.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - ch.origin_mm.z) * 0.001;

            auto check_damp_zones = [&]() noexcept {
                if constexpr (NeedRelief) {
                    if (ch.has_damp_zones) {
                        if (ch.has_secret_vault) {
                            const double svdx = lx - ch.sv_lx;
                            const double svdz = lz - ch.sv_lz;
                            if (svdx * svdx + svdz * svdz < ch.sv_damp_r2) {
                                near_floor_damp = std::min(near_floor_damp, 0.08);
                            }
                        }
                        if (ch.has_water && ch.portal_down) {
                            const double fdx = lx - ch.down_lx;
                            const double fdz = lz - ch.down_lz;
                            if (fdx * fdx + fdz * fdz < ch.down_damp_r2) {
                                near_floor_damp = std::min(near_floor_damp, 0.05);
                            }
                        }
                        if (ch.has_water && ch.portal_up) {
                            const double fdx = lx - ch.up_lx;
                            const double fdz = lz - ch.up_lz;
                            if (fdx * fdx + fdz * fdz < ch.up_damp_r2) {
                                near_floor_damp = std::min(near_floor_damp, 0.05);
                            }
                        }
                    }
                }
            };

            const double need = NeedRelief ? (std::min(d_world - 1.25, -1.2) - 1e-6) : (d_world - 1.25 - 1e-6);
            const double cdx =
                (lx < ch.shell_min_x) ? (ch.shell_min_x - lx) : ((lx > ch.shell_max_x) ? (lx - ch.shell_max_x) : 0.0);
            const double cdy =
                (ly < ch.shell_min_y) ? (ch.shell_min_y - ly) : ((ly > ch.shell_max_y) ? (ly - ch.shell_max_y) : 0.0);
            const double cdz =
                (lz < ch.shell_min_z) ? (ch.shell_min_z - lz) : ((lz > ch.shell_max_z) ? (lz - ch.shell_max_z) : 0.0);
            const double cheb = std::max({cdx, cdy, cdz});
            if (cheb > 0.0 && (ch.shell_lb_bias - cheb * ch.shell_lb_slope) <= need) {
                check_damp_zones();
                return;
            }

            double d_ch = -eval_chamber_shell_precomp_d(ch, lx, ly, lz);
            check_damp_zones();
            if (d_ch <= need) {
                return;
            }

            const double y_fl = eval_chamber_floor_precomp_d(ch, lx, lz);
            const double d_fl = ly - y_fl;
            if constexpr (NeedRelief) {
                if (d_fl < d_ch + 0.6 && d_ch > -1.2) {
                    near_floor_damp = std::min(near_floor_damp, 0.22);
                }
            }
            d_ch = std::min(d_ch, d_fl);
            if (d_ch > d_world) best_mat = ch.mat_id;
            d_world = smax_d(d_world, d_ch, 1.25);
        };

        auto eval_horiz_item = [&](const TaggedCapsule& tc) noexcept {
            if (!tc.global_bounds_mm.contains(p_mm)) return;
            const double lx = static_cast<double>(p_mm.x - tc.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - tc.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - tc.origin_mm.z) * 0.001;
            if (!capsule_aabb_contains(tc, lx, ly, lz)) return;
            const double need = (NeedRelief && tc.has_floor) ? std::min(d_world - 1.15, -1.2) : (d_world - 1.15);
            double h_param = 0.0;
            double dc = 0.0;
            if (!eval_tagged_capsule_if_above_d(tc, lx, ly, lz, need, h_param, dc)) return;
            if (tc.has_floor) {
                const double cap_fl = tc.floor_a + (tc.floor_b - tc.floor_a) * h_param;
                const double cfl_d = ly - cap_fl;
                if constexpr (NeedRelief) {
                    if (cfl_d < dc + 0.6 && dc > -1.2) near_floor_damp = std::min(near_floor_damp, 0.18);
                }
                dc = std::min(dc, cfl_d);
            }
            if (dc > d_world) best_mat = tc.mat_id;
            d_world = smax_d(d_world, dc, 1.15);
        };

        auto eval_sloped_ramp_item = [&](const TaggedCapsule& tr) noexcept {
            if (!tr.global_bounds_mm.contains(p_mm)) return;
            const double lx = static_cast<double>(p_mm.x - tr.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - tr.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - tr.origin_mm.z) * 0.001;
            if (!capsule_aabb_contains(tr, lx, ly, lz)) return;
            const double thresh = (NeedRelief ? std::max(d_world, 0.60) : d_world) + 1e-6;
            if (ly < tr.min_fl - 1.44 - thresh || ly > tr.max_fl + thresh) return;
            const double pax = lx - tr.ax, paz = lz - tr.az;
            const double along = pax * tr.tx + paz * tr.tz;
            const double qa = math::fast_fabs_d(along - tr.seg_len * 0.5) - (tr.seg_len * 0.5 + 0.45);
            if (qa >= thresh) return;
            const double perp = math::fast_fabs_d(pax * (-tr.tz) + paz * tr.tx);
            if (perp - (tr.r_max * 0.94) >= thresh + 1e-9) return;
            const double h2 = std::clamp(along / tr.seg_len, 0.0, 1.0);
            const double rfl = tr.floor_a + (tr.floor_b - tr.floor_a) * h2;
            const double r_use = tr.ra + (tr.rb - tr.ra) * h2;
            const double qp = perp - (r_use * 0.94);
            const double qv = math::fast_fabs_d(ly - (rfl - 0.72)) - 0.72;
            const double qmax = std::max({qa, qp, qv});
            if (qmax >= thresh) return;
            double d_deck = qmax;
            if (qmax > 0.0) {
                const double oa = std::max(qa, 0.0), op = std::max(qp, 0.0), ov = std::max(qv, 0.0);
                d_deck = math::fast_sqrt_d(oa * oa + op * op + ov * ov);
            }
            if (d_deck < d_world) {
                best_mat = tr.mat_id;
                d_world = d_deck;
            }
            if constexpr (NeedRelief) {
                if (math::fast_fabs_d(d_deck) < 0.60) near_floor_damp = std::min(near_floor_damp, 0.10);
            }
        };

        auto eval_all_ramp_item = [&](const TaggedCapsule& tr) noexcept {
            if (!tr.global_bounds_mm.contains(p_mm)) return;
            const double lx = static_cast<double>(p_mm.x - tr.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - tr.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - tr.origin_mm.z) * 0.001;
            if (!capsule_aabb_contains(tr, lx, ly, lz)) return;
            const double need = (NeedRelief && tr.has_floor) ? std::min(d_world - 0.50, -1.2) : (d_world - 0.50);
            double h_param = 0.0;
            double dr = 0.0;
            if (!eval_tagged_capsule_if_above_d(tr, lx, ly, lz, need, h_param, dr)) return;
            if (tr.has_floor) {
                const double rfl = tr.floor_a + (tr.floor_b - tr.floor_a) * h_param;
                const double rfl_d = ly - rfl;
                if constexpr (NeedRelief) {
                    if (rfl_d < dr + 0.7 && dr > -1.2) near_floor_damp = std::min(near_floor_damp, 0.10);
                }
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
            if (!capsule_aabb_contains(ts, lx, ly, lz)) return;
            double h_unused = 0.0;
            double ds = 0.0;
            if (!eval_tagged_capsule_if_above_d(ts, lx, ly, lz, d_world - 0.85, h_unused, ds)) return;
            if (ds > d_world) best_mat = ts.mat_id;
            d_world = smax_pos_d(d_world, ds, 0.85);
        };

        auto eval_csg_item = [&](const TaggedCsg& tc) noexcept {
            if (!tc.global_bounds_mm.contains(p_mm)) return;
            const Vec3Mm rel_mm{p_mm.x - tc.origin_mm.x, p_mm.y - tc.origin_mm.y, p_mm.z - tc.origin_mm.z};
            const std::int64_t lb_mm = math::fast_floor_i64(d_world * 1000.0) - 2LL;
            const double d_csg =
                static_cast<double>(tc.graph->evaluate_mm(tc.root, rel_mm, &world_key_, nullptr, lb_mm)) * 0.001;
            if (d_csg > d_world) best_mat = tc.mat_id;
            d_world = std::max(d_world, d_csg);
        };

        auto eval_speleothem_item = [&](const TaggedCapsule& sp) noexcept {
            if (!sp.global_bounds_mm.contains(p_mm)) return;
            const double lx = static_cast<double>(p_mm.x - sp.origin_mm.x) * 0.001;
            const double ly = static_cast<double>(p_mm.y - sp.origin_mm.y) * 0.001;
            const double lz = static_cast<double>(p_mm.z - sp.origin_mm.z) * 0.001;
            if (!capsule_aabb_contains(sp, lx, ly, lz)) return;
            const double d_sp = eval_tagged_capsule_raw_d(sp, lx, ly, lz);
            if constexpr (NeedRelief) {
                if (d_sp < 0.60) near_floor_damp = std::min(near_floor_damp, 0.08);
            }
            if (d_sp < d_world) {
                d_world = d_sp;
                if (d_sp <= 0.12) best_mat = sp.mat_id;
            }
        };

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
        for (const auto& mv : mega_vaults) {
            const double d_mv = eval_mega_cavern_vault_m_d(mv.spec, p_mm);
            if (d_mv > d_world) {
                d_world = d_mv;
                best_mat = mv.mat_id;
            }
        }
        for (const auto& sp : speleothems)
            eval_speleothem_item(sp);

        if (edit_hook.fn != nullptr) {
            const std::int64_t base_mm = math::fast_llround_i64(d_world * 1000.0);
            std::int64_t edited_mm = base_mm;
            if (edit_hook.fn(edit_hook.ctx, p_mm, base_mm, &edited_mm)) {
                const double edit_delta = math::fast_fabs_d(static_cast<double>(edited_mm - base_mm) * 0.001);
                const double edit_damp = 1.0 - 0.85 * std::clamp(edit_delta * 2.0, 0.0, 1.0);
                d_world = static_cast<double>(edited_mm) * 0.001;
                near_floor_damp = std::min(near_floor_damp, edit_damp);
            }
        }

        if (mat_id_out) *mat_id_out = best_mat;
        if constexpr (!NeedRelief) {
            return d_world * 1000.0;
        } else {
            if (d_world < -2.4 || d_world > 3.2) return d_world * 1000.0;
            return (d_world -
                    rock_geological_relief_cached_m_d(relief_grad_, relief_val_, macro_shift_, p_mm, best_mat) *
                        near_floor_damp) *
                   1000.0;
        }
    }

    [[nodiscard]] std::pair<std::int64_t, std::int64_t> brick_interval_mm(const AabbMm& box_mm) const noexcept {
        CellMasks masks{};
        const bool have_masks = gather_raw_box_masks(box_mm, masks);

        const Vec3Mm mid_mm{(box_mm.min.x + box_mm.max.x) / 2, (box_mm.min.y + box_mm.max.y) / 2,
                            (box_mm.min.z + box_mm.max.z) / 2};
        const double bx_m = static_cast<double>(box_mm.max.x - box_mm.min.x) * 0.001;
        const double by_m = static_cast<double>(box_mm.max.y - box_mm.min.y) * 0.001;
        const double bz_m = static_cast<double>(box_mm.max.z - box_mm.min.z) * 0.001;
        const double R_m = 0.5 * math::fast_sqrt_d(bx_m * bx_m + by_m * by_m + bz_m * bz_m) + 2e-3;

        auto capsule_full_contained = [&](const TaggedCapsule& tc) noexcept -> bool {
            if (!tc.global_bounds_mm.contains(box_mm.min) || !tc.global_bounds_mm.contains(box_mm.max)) return false;
            const double lmin_x = static_cast<double>(box_mm.min.x - tc.origin_mm.x) * 0.001;
            const double lmax_x = static_cast<double>(box_mm.max.x - tc.origin_mm.x) * 0.001;
            const double lmin_y = static_cast<double>(box_mm.min.y - tc.origin_mm.y) * 0.001;
            const double lmax_y = static_cast<double>(box_mm.max.y - tc.origin_mm.y) * 0.001;
            const double lmin_z = static_cast<double>(box_mm.min.z - tc.origin_mm.z) * 0.001;
            const double lmax_z = static_cast<double>(box_mm.max.z - tc.origin_mm.z) * 0.001;
            return lmin_x >= tc.bmin_x && lmax_x <= tc.bmax_x && lmin_y >= tc.bmin_y && lmax_y <= tc.bmax_y &&
                   lmin_z >= tc.bmin_z && lmax_z <= tc.bmax_z;
        };

        double d_lo = -16.384;
        double d_hi = -16.384;
        bool any_prim = false;

        auto accum_chamber = [&](const TaggedChamber& ch) noexcept {
            if (!ch.global_bounds_mm.intersects(box_mm)) return;
            any_prim = true;
            const double lmin_x = static_cast<double>(box_mm.min.x - ch.origin_mm.x) * 0.001;
            const double lmin_y = static_cast<double>(box_mm.min.y - ch.origin_mm.y) * 0.001;
            const double lmin_z = static_cast<double>(box_mm.min.z - ch.origin_mm.z) * 0.001;
            const double lmax_x = static_cast<double>(box_mm.max.x - ch.origin_mm.x) * 0.001;
            const double lmax_y = static_cast<double>(box_mm.max.y - ch.origin_mm.y) * 0.001;
            const double lmax_z = static_cast<double>(box_mm.max.z - ch.origin_mm.z) * 0.001;

            const double cdx = (lmax_x < ch.shell_min_x)
                                   ? (ch.shell_min_x - lmax_x)
                                   : ((lmin_x > ch.shell_max_x) ? (lmin_x - ch.shell_max_x) : 0.0);
            const double cdy = (lmax_y < ch.shell_min_y)
                                   ? (ch.shell_min_y - lmax_y)
                                   : ((lmin_y > ch.shell_max_y) ? (lmin_y - ch.shell_max_y) : 0.0);
            const double cdz = (lmax_z < ch.shell_min_z)
                                   ? (ch.shell_min_z - lmax_z)
                                   : ((lmin_z > ch.shell_max_z) ? (lmin_z - ch.shell_max_z) : 0.0);
            const double cheb_box = std::max({cdx, cdy, cdz});
            if (cheb_box > 0.0 && (ch.shell_lb_bias - cheb_box * ch.shell_lb_slope) <= d_lo - 1.25 - 1e-4) {
                return;
            }

            double shell_neg_lo = 0.0;
            double shell_neg_hi = 0.0;
            if (ch.shell_kind != 0u) {
                const auto [bx_lo, bx_hi] = box_interval_d(lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, ch.hub_lx,
                                                           ch.box_cy, ch.hub_lz, ch.box_hx, ch.box_hy, ch.box_hz);
                const auto [el_lo, el_hi] = ellipsoid_interval_precomp(
                    lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, ch.hub_lx, ch.ell_cy, ch.hub_lz, ch.ell_irx,
                    ch.ell_iry, ch.ell_irz, ch.ell_min_r_ax, ch.ell_max_r, ch.ell_min_r);
                shell_neg_lo = smin_pos_d(bx_lo, el_lo, ch.smin_k);
                shell_neg_hi = smin_pos_d(bx_hi, el_hi, ch.smin_k);
            } else {
                auto [cur_lo, cur_hi] = ellipsoid_interval_precomp(
                    lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, ch.hub_lx, ch.hub_ly, ch.hub_lz, ch.ell_irx,
                    ch.ell_iry, ch.ell_irz, ch.ell_min_r_ax, ch.ell_max_r, ch.ell_min_r);
                if (!ch.has_extra_lobes) {
                    for (std::uint8_t li = 0u; li < ch.num_lobes; ++li) {
                        const LobePrecomp& lb = ch.lobes[li];
                        if (lmax_x < lb.bmin_x || lmin_x > lb.bmax_x || lmax_y < lb.bmin_y || lmin_y > lb.bmax_y ||
                            lmax_z < lb.bmin_z || lmin_z > lb.bmax_z) {
                            continue;
                        }
                        const auto [dl_lo, dl_hi] = ellipsoid_interval_precomp(
                            lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, lb.cx, lb.cy, lb.cz, lb.irx, lb.iry, lb.irz,
                            lb.min_r_ax, lb.max_r_ax, lb.min_r);
                        cur_lo = smin_pos_d(cur_lo, dl_lo, 2.2);
                        if (lmin_x >= lb.bmin_x && lmax_x <= lb.bmax_x && lmin_y >= lb.bmin_y && lmax_y <= lb.bmax_y &&
                            lmin_z >= lb.bmin_z && lmax_z <= lb.bmax_z) {
                            cur_hi = smin_pos_d(cur_hi, dl_hi, 2.2);
                        }
                    }
                } else {
                    for (const auto& lb : ch.plan->secondary_lobes) {
                        if (lmax_x < lb.bounds.min_x || lmin_x > lb.bounds.max_x || lmax_y < lb.bounds.min_y ||
                            lmin_y > lb.bounds.max_y || lmax_z < lb.bounds.min_z || lmin_z > lb.bounds.max_z) {
                            continue;
                        }
                        const double rx = std::max(static_cast<double>(lb.rx), 1.0);
                        const double ry = std::max(static_cast<double>(lb.ry), 1.0);
                        const double rz = std::max(static_cast<double>(lb.rz), 1.0);
                        const auto [dl_lo, dl_hi] = ellipsoid_interval(
                            lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, static_cast<double>(lb.cx),
                            static_cast<double>(lb.cy), static_cast<double>(lb.cz), 1.0 / rx, 1.0 / ry, 1.0 / rz,
                            std::min(
                                {static_cast<double>(lb.rx), static_cast<double>(lb.ry), static_cast<double>(lb.rz)}));
                        cur_lo = smin_pos_d(cur_lo, dl_lo, 2.2);
                        if (lmin_x >= lb.bounds.min_x && lmax_x <= lb.bounds.max_x && lmin_y >= lb.bounds.min_y &&
                            lmax_y <= lb.bounds.max_y && lmin_z >= lb.bounds.min_z && lmax_z <= lb.bounds.max_z) {
                            cur_hi = smin_pos_d(cur_hi, dl_hi, 2.2);
                        }
                    }
                }
                shell_neg_lo = cur_lo;
                shell_neg_hi = cur_hi;
            }
            if (ch.has_secret_vault) {
                const auto [sv_lo, sv_hi] = box_interval_d(lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z, ch.sv_lx,
                                                           ch.sv_ly, ch.sv_lz, ch.sv_r, 1.95, ch.sv_r);
                shell_neg_lo = std::min(shell_neg_lo, sv_lo);
                shell_neg_hi = std::min(shell_neg_hi, sv_hi);
            }
            const double d_shell_lo = -shell_neg_hi;
            const double d_shell_hi = -shell_neg_lo;
            const double y_fl_lo = !ch.has_water ? ch.floor_ly : (ch.floor_ly - 1.40);
            const double y_fl_hi = !ch.has_water ? ch.floor_ly : std::max(ch.floor_ly + 0.25, ch.down_lip_y + 0.05);
            const double d_fl_lo = lmin_y - y_fl_hi;
            const double d_fl_hi = lmax_y - y_fl_lo;
            const double ch_hi = std::min(d_shell_hi, d_fl_hi);
            const bool full_cov = ch.global_bounds_mm.contains(box_mm.min) && ch.global_bounds_mm.contains(box_mm.max);
            const double ch_lo = full_cov ? std::min(d_shell_lo, d_fl_lo) : -16.384;
            d_lo = smax_pos_d(d_lo, ch_lo, 1.25);
            d_hi = smax_pos_d(d_hi, ch_hi, 1.25);
        };

        auto accum_void_capsule = [&](const TaggedCapsule& tc, double smax_k) noexcept {
            any_prim = true;
            const double lmin_x = static_cast<double>(box_mm.min.x - tc.origin_mm.x) * 0.001 - 1e-6;
            const double lmax_x = static_cast<double>(box_mm.max.x - tc.origin_mm.x) * 0.001 + 1e-6;
            const double lmin_y = static_cast<double>(box_mm.min.y - tc.origin_mm.y) * 0.001;
            const double lmax_y = static_cast<double>(box_mm.max.y - tc.origin_mm.y) * 0.001;
            const double lmin_z = static_cast<double>(box_mm.min.z - tc.origin_mm.z) * 0.001 - 1e-6;
            const double lmax_z = static_cast<double>(box_mm.max.z - tc.origin_mm.z) * 0.001 + 1e-6;
            const double need = d_lo - smax_k - 1e-3;
            const double max_d = tc.r_max - need;
            const double seg_lb_sq =
                capsule_box_seg_lb_sq(tc, lmin_x, lmin_y - 1e-6, lmin_z, lmax_x, lmax_y + 1e-6, lmax_z);
            if (need >= tc.r_max || (max_d > 0.0 && seg_lb_sq > max_d * max_d)) {
                return;
            }
            const double lmid_x = static_cast<double>(mid_mm.x - tc.origin_mm.x) * 0.001;
            const double lmid_y = static_cast<double>(mid_mm.y - tc.origin_mm.y) * 0.001;
            const double lmid_z = static_cast<double>(mid_mm.z - tc.origin_mm.z) * 0.001;
            const double dc_mid = -eval_tagged_capsule_raw_d(tc, lmid_x, lmid_y, lmid_z);
            double hi = std::min(dc_mid + tc.lip * R_m, tc.r_max - math::fast_sqrt_d(seg_lb_sq) + 1e-3);
            double lo = dc_mid - tc.lip * R_m;
            if (tc.has_floor) {
                hi = std::min(hi, lmax_y - tc.min_fl);
                lo = std::min(lo, lmin_y - tc.max_fl);
            }
            if (!capsule_full_contained(tc)) lo = -16.384;
            d_lo = smax_pos_d(d_lo, lo, smax_k);
            d_hi = smax_pos_d(d_hi, hi, smax_k);
        };

        auto accum_csg = [&](const TaggedCsg& tc) noexcept {
            if (!tc.global_bounds_mm.intersects(box_mm)) return;
            any_prim = true;
            const Vec3Mm rel_mid{mid_mm.x - tc.origin_mm.x, mid_mm.y - tc.origin_mm.y, mid_mm.z - tc.origin_mm.z};
            const double lip = static_cast<double>(tc.graph->lipschitz_bound_q16(tc.root)) / 65536.0;
            const double lb_mid = static_cast<double>(tc.graph->lower_bound_mm(tc.root, rel_mid)) * 0.001;
            const double csg_hi = -lb_mid + lip * R_m;
            d_hi = std::max(d_hi, csg_hi);
        };

        auto accum_speleo = [&](const TaggedCapsule& sp) noexcept {
            if (!sp.global_bounds_mm.intersects(box_mm)) return;
            any_prim = true;
            const double lmin_x = static_cast<double>(box_mm.min.x - sp.origin_mm.x) * 0.001 - 1e-6;
            const double lmax_x = static_cast<double>(box_mm.max.x - sp.origin_mm.x) * 0.001 + 1e-6;
            const double lmin_y = static_cast<double>(box_mm.min.y - sp.origin_mm.y) * 0.001 - 1e-6;
            const double lmax_y = static_cast<double>(box_mm.max.y - sp.origin_mm.y) * 0.001 + 1e-6;
            const double lmin_z = static_cast<double>(box_mm.min.z - sp.origin_mm.z) * 0.001 - 1e-6;
            const double lmax_z = static_cast<double>(box_mm.max.z - sp.origin_mm.z) * 0.001 + 1e-6;
            const double max_d = d_lo + sp.r_max;
            const double seg_lb_sq = capsule_box_seg_lb_sq(sp, lmin_x, lmin_y, lmin_z, lmax_x, lmax_y, lmax_z);
            if (max_d <= 0.0 || seg_lb_sq >= max_d * max_d) {
                return;
            }
            const double lmid_x = static_cast<double>(mid_mm.x - sp.origin_mm.x) * 0.001;
            const double lmid_y = static_cast<double>(mid_mm.y - sp.origin_mm.y) * 0.001;
            const double lmid_z = static_cast<double>(mid_mm.z - sp.origin_mm.z) * 0.001;
            const double d_sp_lo = eval_tagged_capsule_raw_d(sp, lmid_x, lmid_y, lmid_z) - sp.lip * R_m;
            d_lo = std::min(d_lo, d_sp_lo);
        };

        auto accum_sloped_ramp = [&](const TaggedCapsule& tr) noexcept {
            if (!tr.global_bounds_mm.intersects(box_mm)) return;
            any_prim = true;
            if (d_hi < -0.72 - 1e-3) return;
            const double sr_thresh = std::max(d_hi, 0.0) + 1e-3;
            const double lmin_x = static_cast<double>(box_mm.min.x - tr.origin_mm.x) * 0.001 - 1e-6;
            const double lmax_x = static_cast<double>(box_mm.max.x - tr.origin_mm.x) * 0.001 + 1e-6;
            const double lmin_y = static_cast<double>(box_mm.min.y - tr.origin_mm.y) * 0.001 - 1e-6;
            const double lmax_y = static_cast<double>(box_mm.max.y - tr.origin_mm.y) * 0.001 + 1e-6;
            const double lmin_z = static_cast<double>(box_mm.min.z - tr.origin_mm.z) * 0.001 - 1e-6;
            const double lmax_z = static_cast<double>(box_mm.max.z - tr.origin_mm.z) * 0.001 + 1e-6;
            if (lmax_y < tr.min_fl - 1.44 - sr_thresh || lmin_y > tr.max_fl + sr_thresh) return;
            const double ax_lo = (tr.tx >= 0.0) ? (lmin_x - tr.ax) * tr.tx : (lmax_x - tr.ax) * tr.tx;
            const double ax_hi = (tr.tx >= 0.0) ? (lmax_x - tr.ax) * tr.tx : (lmin_x - tr.ax) * tr.tx;
            const double az_lo = (tr.tz >= 0.0) ? (lmin_z - tr.az) * tr.tz : (lmax_z - tr.az) * tr.tz;
            const double az_hi = (tr.tz >= 0.0) ? (lmax_z - tr.az) * tr.tz : (lmin_z - tr.az) * tr.tz;
            const double along_lo = ax_lo + az_lo;
            const double along_hi = ax_hi + az_hi;
            const double half_sl = tr.half_seg_len;
            const double abs_along_lo =
                (along_lo <= half_sl && half_sl <= along_hi)
                    ? 0.0
                    : std::min(math::fast_fabs_d(along_lo - half_sl), math::fast_fabs_d(along_hi - half_sl));
            const double qa_lb = abs_along_lo - tr.qa_ext;
            if (qa_lb >= sr_thresh) return;
            const double nx_c = -tr.tz;
            const double nz_c = tr.tx;
            const double px_lo = (nx_c >= 0.0) ? (lmin_x - tr.ax) * nx_c : (lmax_x - tr.ax) * nx_c;
            const double px_hi = (nx_c >= 0.0) ? (lmax_x - tr.ax) * nx_c : (lmin_x - tr.ax) * nx_c;
            const double pz_lo = (nz_c >= 0.0) ? (lmin_z - tr.az) * nz_c : (lmax_z - tr.az) * nz_c;
            const double pz_hi = (nz_c >= 0.0) ? (lmax_z - tr.az) * nz_c : (lmin_z - tr.az) * nz_c;
            const double p_lo = px_lo + pz_lo;
            const double p_hi = px_hi + pz_hi;
            const double perp_lb =
                (p_lo <= 0.0 && 0.0 <= p_hi) ? 0.0 : std::min(math::fast_fabs_d(p_lo), math::fast_fabs_d(p_hi));
            const double qp_lb = perp_lb - tr.r_max_94;
            if (qp_lb >= sr_thresh) return;
            const double deck_lb = std::max({-0.72, tr.min_fl - 1.44 - lmax_y, lmin_y - tr.max_fl, qa_lb, qp_lb});
            d_lo = std::min(d_lo, deck_lb);
        };

        if (have_masks) {
            for (std::uint32_t m = masks.chambers; m != 0u; m &= (m - 1u))
                accum_chamber(chambers[static_cast<std::size_t>(std::countr_zero(m))]);
            for (std::uint64_t m = masks.horiz; m != 0ull; m &= (m - 1ull)) {
                const TaggedCapsule& tc = horiz[static_cast<std::size_t>(std::countr_zero(m))];
                if (tc.global_bounds_mm.intersects(box_mm)) accum_void_capsule(tc, 1.15);
            }
            for (std::uint64_t m = masks.all_ramps; m != 0ull; m &= (m - 1ull)) {
                const TaggedCapsule& tr = all_ramps[static_cast<std::size_t>(std::countr_zero(m))];
                if (tr.global_bounds_mm.intersects(box_mm)) accum_void_capsule(tr, 0.50);
            }
            for (std::uint32_t m = masks.shafts; m != 0u; m &= (m - 1u)) {
                const TaggedCapsule& ts = shafts[static_cast<std::size_t>(std::countr_zero(m))];
                if (ts.global_bounds_mm.intersects(box_mm)) accum_void_capsule(ts, 0.85);
            }
            for (std::uint32_t m = masks.csgs; m != 0u; m &= (m - 1u))
                accum_csg(csgs[static_cast<std::size_t>(std::countr_zero(m))]);
        } else {
            for (const auto& ch : chambers)
                accum_chamber(ch);
            for (const auto& tc : horiz) {
                if (tc.global_bounds_mm.intersects(box_mm)) accum_void_capsule(tc, 1.15);
            }
            for (const auto& tr : all_ramps) {
                if (tr.global_bounds_mm.intersects(box_mm)) accum_void_capsule(tr, 0.50);
            }
            for (const auto& ts : shafts) {
                if (ts.global_bounds_mm.intersects(box_mm)) accum_void_capsule(ts, 0.85);
            }
            for (const auto& tc : csgs)
                accum_csg(tc);
        }
        for (const auto& mv : mega_vaults) {
            any_prim = true;
            const double mv_mid = eval_mega_cavern_vault_m_d(mv.spec, mid_mm);
            d_hi = std::max(d_hi, mv_mid + R_m);
            if (mv_mid - R_m > 0.0) {
                d_lo = std::max(d_lo, mv_mid - R_m);
            }
        }
        if (have_masks) {
            for (std::uint64_t m = masks.sloped_ramps; m != 0ull; m &= (m - 1ull))
                accum_sloped_ramp(sloped_ramps[static_cast<std::size_t>(std::countr_zero(m))]);
        } else {
            for (const auto& tr : sloped_ramps)
                accum_sloped_ramp(tr);
        }
        if (have_masks) {
            for (std::uint64_t m = masks.speleothems; m != 0ull; m &= (m - 1ull))
                accum_speleo(speleothems[static_cast<std::size_t>(std::countr_zero(m))]);
        } else {
            for (const auto& sp : speleothems)
                accum_speleo(sp);
        }

        if (!any_prim) {
            return {-16'384LL, -16'384LL};
        }
        if (d_hi >= -2.4 && d_lo <= 3.2) {
            d_lo -= 1.15;
            d_hi += 1.15;
        }
        d_lo = std::clamp(d_lo, -64.0, 64.0);
        d_hi = std::clamp(d_hi, -64.0, 64.0);
        return {math::fast_floor_i64(d_lo * 1000.0) - 2LL, math::fast_ceil_i64(d_hi * 1000.0) + 2LL};
    }

    [[nodiscard]] double eval_mm_d(Vec3Mm p_mm, std::uint16_t* mat_id_out = nullptr,
                                   SdfEditEvalHook edit_hook = {}) const noexcept {
        return eval_mm_d_impl<true>(p_mm, mat_id_out, edit_hook);
    }

    [[nodiscard]] double eval_mm_d_fast(Vec3Mm p_mm, ReliefAxisMemo* memo = nullptr) const noexcept {
        if (use_grid_masks_ && grid_domain_mm_.contains(p_mm)) {
            const int bx = grid_cell_16(p_mm.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
            const int by = grid_cell_16(p_mm.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
            const int bz = grid_cell_16(p_mm.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
            const auto cell_idx = static_cast<std::size_t>((bz * 16 + by) * 16 + bx);
            ensure_cell_pruned(cell_idx, bx, by, bz);
            return eval_mm_d_with_masks<true, false, false, false, false, false>(p_mm, cell_masks_[cell_idx], nullptr,
                                                                                 {}, memo);
        }
        return eval_mm_d_impl<true>(p_mm, nullptr, {});
    }

    // Exact on all positive distances and guaranteed <= 0 whenever the exact distance is <= 0; skips relief noise deep
    // inside solid rock (for ray marches & stop-on-solid collision checks).
    [[nodiscard]] double eval_mm_d_ray(Vec3Mm p_mm, ReliefAxisMemo* memo = nullptr) const noexcept {
        if (use_grid_masks_ && grid_domain_mm_.contains(p_mm)) {
            const int bx = grid_cell_16(p_mm.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
            const int by = grid_cell_16(p_mm.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
            const int bz = grid_cell_16(p_mm.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
            const auto cell_idx = static_cast<std::size_t>((bz * 16 + by) * 16 + bx);
            ensure_cell_pruned(cell_idx, bx, by, bz);
            return eval_mm_d_with_masks<true, false, false, false, true, true>(p_mm, cell_masks_[cell_idx], nullptr, {},
                                                                               memo);
        }
        return eval_mm_d_impl<true>(p_mm, nullptr, {});
    }

    // Exact for all values in (0, pos_early_m]; returns > pos_early_m*1000 when strictly above pos_early_m and
    // returns <= 0 whenever exact <= 0 (skipping relief noise and trailing primitives away from the threshold).
    [[nodiscard]] double eval_mm_d_thresh(Vec3Mm p_mm, double pos_early_m, ReliefAxisMemo* memo = nullptr,
                                          bool* is_exact_out = nullptr) const noexcept {
        if (use_grid_masks_ && grid_domain_mm_.contains(p_mm)) {
            const int bx = grid_cell_16(p_mm.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
            const int by = grid_cell_16(p_mm.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
            const int bz = grid_cell_16(p_mm.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
            const auto cell_idx = static_cast<std::size_t>((bz * 16 + by) * 16 + bx);
            ensure_cell_pruned(cell_idx, bx, by, bz);
            const double max_rel =
                uniform_mat ? ((single_mat_id == 1u) ? 0.170 : ((single_mat_id == 7u) ? 0.905 : 1.155)) : 1.155;
            return eval_mm_d_with_masks<true, false, false, true, false, true>(
                p_mm, cell_masks_[cell_idx], nullptr, {}, memo, is_exact_out, pos_early_m + max_rel, pos_early_m);
        }
        if (is_exact_out) *is_exact_out = true;
        return eval_mm_d_impl<true>(p_mm, nullptr, {});
    }

    // Preserves llround(d_mm) > 0 vs <= 0 bit-identically while skipping relief noise & trailing primitives away from
    // the surface (for pure sign checks such as midpoint clearance and floor binary search).
    [[nodiscard]] double eval_mm_d_sign(Vec3Mm p_mm, ReliefAxisMemo* memo = nullptr,
                                        bool* is_exact_out = nullptr) const noexcept {
        return eval_mm_d_thresh(p_mm, 0.0, memo, is_exact_out);
    }

    // Which of flat_props can be within 600 mm of p_mm; nothing where there are no cells
    [[nodiscard]] std::optional<std::span<const std::uint32_t>> props_near(Vec3Mm p_mm) const noexcept {
        if (cell_props_begin_.empty() || !grid_domain_mm_.contains(p_mm)) return std::nullopt;
        const int bx = grid_cell_16(p_mm.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
        const int by = grid_cell_16(p_mm.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
        const int bz = grid_cell_16(p_mm.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
        const auto cell = static_cast<std::size_t>((bz * 16 + by) * 16 + bx);
        return std::span(cell_props_)
            .subspan(cell_props_begin_[cell], cell_props_begin_[cell + 1u] - cell_props_begin_[cell]);
    }

    [[nodiscard]] float eval_mm_scoped(Vec3Mm p_mm, const CellMasks& cm,
                                       SdfEditEvalHook edit_hook = {}) const noexcept {
        return static_cast<float>(eval_mm_d_with_masks<true>(p_mm, cm, nullptr, edit_hook) * 0.001);
    }

    [[nodiscard]] double max_relief_bound_for_masks(const CellMasks& cm) const noexcept {
        if (uniform_mat) {
            return (single_mat_id == 1u) ? 0.166 : ((single_mat_id == 7u) ? 0.901 : 1.151);
        }
        double b = 0.166;
        auto fold = [&](std::uint16_t mid) noexcept {
            if (mid == 1u) return;
            b = std::max(b, (mid == 7u) ? 0.901 : 1.151);
        };
        for (std::uint32_t m = cm.chambers; m != 0u; m &= (m - 1u))
            fold(chambers[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
        for (std::uint64_t m = cm.horiz; m != 0ull; m &= (m - 1ull))
            fold(horiz[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
        for (std::uint64_t m = cm.sloped_ramps; m != 0ull; m &= (m - 1ull))
            fold(sloped_ramps[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
        for (std::uint64_t m = cm.all_ramps; m != 0ull; m &= (m - 1ull))
            fold(all_ramps[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
        for (std::uint32_t m = cm.shafts; m != 0u; m &= (m - 1u))
            fold(shafts[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
        for (std::uint32_t m = cm.csgs; m != 0u; m &= (m - 1u))
            fold(csgs[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
        for (const auto& mv : mega_vaults)
            fold(mv.mat_id);
        for (std::uint64_t m = cm.speleothems; m != 0ull; m &= (m - 1ull))
            fold(speleothems[static_cast<std::size_t>(std::countr_zero(m))].mat_id);
        return b;
    }

    [[nodiscard]] float eval_mm_fast_no_edits(Vec3Mm p_mm, const CellMasks& cm, ReliefAxisMemo& memo) const noexcept {
        return static_cast<float>(eval_mm_d_with_masks<true, false, false>(p_mm, cm, nullptr, {}, &memo) * 0.001);
    }

    [[nodiscard]] float eval_mm_sign_no_edits(Vec3Mm p_mm, const CellMasks& cm, ReliefAxisMemo& memo,
                                              double max_rel_any, bool& is_exact_out) const noexcept {
        return static_cast<float>(
            eval_mm_d_with_masks<true, false, false, true>(p_mm, cm, nullptr, {}, &memo, &is_exact_out, max_rel_any) *
            0.001);
    }

    [[nodiscard]] float eval_mm_cell_fast_no_edits(Vec3Mm p_mm, ReliefAxisMemo& memo) const noexcept {
        if (use_grid_masks_ && grid_domain_mm_.contains(p_mm)) {
            const int bx = grid_cell_16(p_mm.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
            const int by = grid_cell_16(p_mm.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
            const int bz = grid_cell_16(p_mm.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
            const auto cell_idx = static_cast<std::size_t>((bz * 16 + by) * 16 + bx);
            ensure_cell_pruned(cell_idx, bx, by, bz);
            return static_cast<float>(
                eval_mm_d_with_masks<true, false, false>(p_mm, cell_masks_[cell_idx], nullptr, {}, &memo) * 0.001);
        }
        return eval_mm(p_mm);
    }

    [[nodiscard]] std::uint16_t eval_mat_id_only(Vec3Mm p_mm) const noexcept {
        if (uniform_mat) return single_mat_id;
        std::uint16_t mid = 0;
        if (use_grid_masks_ && grid_domain_mm_.contains(p_mm)) {
            const int bx = grid_cell_16(p_mm.x - grid_domain_mm_.min.x, cell_step_x_, inv_step_x_q32_);
            const int by = grid_cell_16(p_mm.y - grid_domain_mm_.min.y, cell_step_y_, inv_step_y_q32_);
            const int bz = grid_cell_16(p_mm.z - grid_domain_mm_.min.z, cell_step_z_, inv_step_z_q32_);
            const auto cell_idx = static_cast<std::size_t>((bz * 16 + by) * 16 + bx);
            ensure_cell_pruned(cell_idx, bx, by, bz);
            const CellMasks& cm = cell_masks_[cell_idx];
            if (cm.uniform_mat_id >= 0) return static_cast<std::uint16_t>(cm.uniform_mat_id);
            (void)eval_mm_d_with_masks<false>(p_mm, cm, &mid);
            return mid;
        }
        (void)eval_mm_d_impl<false>(p_mm, &mid);
        return mid;
    }

    [[nodiscard]] float eval_mm(Vec3Mm p_mm, std::uint16_t* mat_id_out = nullptr) const noexcept {
        return static_cast<float>(eval_mm_d(p_mm, mat_id_out) * 0.001);
    }
};

// What the open fires of a room send to somebody at a place in it
[[nodiscard]] inline float warmth_of_fires_kw(const ChunkPlan& room, float lx, float ly, float lz) noexcept {
    float kw = 0.0f;
    for (const auto& l : room.lights) {
        const float dx = lx - l.lx, dy = ly - l.ly, dz = lz - l.lz, d2 = dx * dx + dy * dy + dz * dz;
        if (l.flame() && d2 < 36.0f) kw += 3.2f / (1.0f + 0.35f * d2);
    }
    return kw;
}

} // namespace islwe::runtime::detail
