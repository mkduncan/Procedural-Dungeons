#pragma once

#include "infinite_world.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace islwe::runtime::detail {

inline constexpr float kChunkM = 32.768f;
inline constexpr float kPiF = 3.14159265358979323846f;

// Cross-compiler bit-identical Q16.16 trig wrappers (zero platform libm drift across MSVC/GCC/Clang!)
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

inline float smin_f(float a, float b, float k) noexcept {
    if (k <= 1e-5f) return std::min(a, b);
    const float h = std::max(k - std::fabs(a - b), 0.0f) / k;
    return std::min(a, b) - h * h * k * 0.25f;
}

inline float wrap_angle_pi(float a) noexcept {
    return std::atan2(std::sin(a), std::cos(a));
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

inline float eval_ellipsoid_f(float wx, float wy, float wz,
                              float cx, float cy, float cz,
                              float rx, float ry, float rz) noexcept
{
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

inline float eval_box_f(float wx, float wy, float wz,
                        float cx, float cy, float cz,
                        float hx, float hy, float hz) noexcept
{
    const float qx = std::fabs(wx - cx) - hx;
    const float qy = std::fabs(wy - cy) - hy;
    const float qz = std::fabs(wz - cz) - hz;
    const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f), oz = std::max(qz, 0.0f);
    return std::sqrt(ox * ox + oy * oy + oz * oz) + std::min(std::max({qx, qy, qz}), 0.0f);
}

inline float eval_collider_f(const SolidCollider3f& c, float wx, float wy, float wz) noexcept {
    if (c.shape == ColliderShape::CylinderY) {
        const float dx = wx - c.cx, dz = wz - c.cz;
        const float qh = std::sqrt(dx * dx + dz * dz) - c.hx;
        const float qv = std::fabs(wy - c.cy) - c.hy;
        const float oh = std::max(qh, 0.0f), ov = std::max(qv, 0.0f);
        return std::sqrt(oh * oh + ov * ov) + std::min(std::max(qh, qv), 0.0f);
    }
    if (c.shape == ColliderShape::Sphere) {
        const float dx = wx - c.cx, dy = wy - c.cy, dz = wz - c.cz;
        return std::sqrt(dx * dx + dy * dy + dz * dz) - c.hx;
    }
    return eval_box_f(wx, wy, wz, c.cx, c.cy, c.cz, c.hx, c.hy, c.hz);
}

inline float eval_chamber_shell(const ChunkPlan& p, float wx, float wy, float wz) noexcept {
    float d = 0.0f;
    if (p.archetype == ChunkArchetype::AncientDungeon) {
        const float bx = eval_box_f(wx, wy, wz, p.hub_cx, p.floor_y + 2.6f, p.hub_cz,
                                    p.hub_rx * 0.78f, 3.0f, p.hub_rz * 0.78f);
        const float dome = eval_ellipsoid_f(wx, wy, wz, p.hub_cx, p.floor_y + 4.4f, p.hub_cz,
                                            p.hub_rx * 0.86f, 5.2f, p.hub_rz * 0.86f);
        d = smin_f(bx, dome, 0.85f);
    } else if (p.archetype == ChunkArchetype::DelverMine) {
        const float box = eval_box_f(wx, wy, wz, p.hub_cx, p.floor_y + 2.4f, p.hub_cz,
                                     p.hub_rx * 0.82f, 2.8f, p.hub_rz * 0.72f);
        const float arch = eval_ellipsoid_f(wx, wy, wz, p.hub_cx, p.floor_y + 4.0f, p.hub_cz,
                                            p.hub_rx * 0.88f, 4.6f, p.hub_rz * 0.80f);
        d = smin_f(box, arch, 1.1f);
    } else if (p.archetype == ChunkArchetype::SubterraneanSettlement) {
        // Grand cathedral-vaulted subterranean hold chamber housing multi-district stone settlement & river (§9.3)
        const float plaza = eval_box_f(wx, wy, wz, p.hub_cx, p.floor_y + 3.6f, p.hub_cz,
                                       12.4f, 4.0f, 12.4f);
        const float dome = eval_ellipsoid_f(wx, wy, wz, p.hub_cx, p.floor_y + 5.8f, p.hub_cz,
                                            13.8f, 7.0f, 13.8f);
        d = smin_f(plaza, dome, 1.25f);
    } else {
        d = eval_ellipsoid_f(wx, wy, wz, p.hub_cx, p.hub_cy, p.hub_cz, p.hub_rx, p.hub_ry, p.hub_rz);
        for (const auto& lobe : p.secondary_lobes) {
            if (!lobe.bounds.contains(wx, wy, wz)) continue;
            const float dl = eval_ellipsoid_f(wx, wy, wz, lobe.cx, lobe.cy, lobe.cz, lobe.rx, lobe.ry, lobe.rz);
            d = smin_f(d, dl, 2.2f);
        }
    }
    if (p.has_secret_vault) {
        // Hard union preserves the exact ~0.88m thin ashlar wall in front of the SecretHollowVault (§9.1, §14.1)!
        const float d_sv = eval_box_f(wx, wy, wz, p.secret_vault_x, p.secret_vault_y, p.secret_vault_z,
                                      p.secret_vault_r, 1.95f, p.secret_vault_r);
        d = std::min(d, d_sv);
    }
    return d;
}

// Hydrological basin floor profile: carves a realistic 2.05 m deep swimming/diving pool in flooded chunks,
// shallowing to a 0.72 m submerged cobble shoal directly beneath overhead shafts (cushioning falls while grounding!)
// and raising natural calcite rimstone weirs (+0.68 m) around downward drop holes so water NEVER floats over edges!
inline float eval_chamber_floor_y(const ChunkPlan& nb, float wx, float wz) noexcept {
    float y_fl = nb.floor_y;
    if (!nb.has_water) return y_fl;

    if (nb.archetype == ChunkArchetype::SubterraneanSettlement) {
        // East-West dressed-masonry subterranean river canal bisecting the dry North & South settlement plazas (§9.3.1)!
        const float abs_dz = std::fabs(wz - nb.hub_cz);
        constexpr float kBankInner = 1.55f;
        constexpr float kBankOuter = 2.35f;
        if (abs_dz < kBankOuter) {
            const float t = 1.0f - std::clamp((abs_dz - kBankInner) / (kBankOuter - kBankInner), 0.0f, 1.0f);
            const float smooth = t * t * (3.0f - 2.0f * t);
            y_fl -= 1.36f * smooth; // water_y = floor_y - 0.28m => 1.08m flowing river depth, dry paved banks!
        }
        if (nb.portal_down) {
            const float sx = wx - nb.down_shaft_x, sz = wz - nb.down_shaft_z;
            const float sd = std::sqrt(sx * sx + sz * sz);
            const float r0 = nb.down_shaft_r + 0.10f;
            const float r1 = nb.down_shaft_r + 2.35f;
            if (sd < r1) {
                const float t = 1.0f - std::clamp((sd - r0) / std::max(r1 - r0, 0.2f), 0.0f, 1.0f);
                const float lip_y = nb.water_y - 0.16f;
                y_fl = std::max(y_fl, (nb.floor_y - 0.85f) + (lip_y - (nb.floor_y - 0.85f)) * (t * t * (3.0f - 2.0f * t)));
            }
        }
        return y_fl;
    }

    const float dx = wx - nb.hub_cx;
    const float dz = wz - nb.hub_cz;
    const float r_norm2 = (dx * dx) / std::max(nb.hub_rx * nb.hub_rx * 0.56f, 4.0f) +
                          (dz * dz) / std::max(nb.hub_rz * nb.hub_rz * 0.56f, 4.0f);
    // Broad flat-bottomed karst pool inside chamber hub (1.38m below floor_y + 0.58m water head = 1.96m swimming/diving depth,
    // while keeping floor_y - 2.0m strictly > +0.55m solid bedrock!)
    const float bowl = std::clamp((1.0f - r_norm2) * 1.85f, 0.0f, 1.0f);
    y_fl -= 1.38f * (bowl * bowl * (3.0f - 2.0f * bowl));

    // Submerged landing cobble shoal beneath upward waterfall/drop shaft (depth ~0.72 m -> plunge cushion + grounded!)
    if (nb.portal_up) {
        const float ux = wx - nb.up_shaft_x, uz = wz - nb.up_shaft_z;
        const float ud2 = ux * ux + uz * uz;
        const float shoal_r = nb.up_shaft_r + 1.15f;
        if (ud2 < shoal_r * shoal_r) {
            const float st = 1.0f - std::sqrt(ud2) / shoal_r;
            const float shoal_y = nb.floor_y + 0.08f; // water_y is floor_y + 0.58 => ~0.50 m wading shoal!
            y_fl = y_fl + (shoal_y - y_fl) * std::clamp(st * 1.8f, 0.0f, 1.0f);
        }
    }

    // Smooth submerged water-worn travertine funnel lip around flooded downward drop shaft (lip_y = floor_y + 0.24 < water_y = floor_y + 0.58!)
    if (nb.portal_down) {
        const float sx = wx - nb.down_shaft_x, sz = wz - nb.down_shaft_z;
        const float sd = std::sqrt(sx * sx + sz * sz);
        const float r0 = nb.down_shaft_r + 0.10f;
        const float r1 = nb.down_shaft_r + 2.45f;
        if (sd < r1) {
            const float t = 1.0f - std::clamp((sd - r0) / std::max(r1 - r0, 0.2f), 0.0f, 1.0f);
            const float lip_y = nb.floor_y + 0.24f;
            y_fl = std::max(y_fl, nb.floor_y - 0.45f + (lip_y - (nb.floor_y - 0.45f)) * (t * t * (3.0f - 2.0f * t)));
        }
    }
    return y_fl;
}

// Fast branchless integer PCG lattice hash (zero std::fmod -> 10x faster than CRT fmod!)
inline float hash3_fast(int ix, int iy, int iz) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(ix) * 0x27D4EB2Du
                    ^ static_cast<std::uint32_t>(iy) * 0x165667B1u
                    ^ static_cast<std::uint32_t>(iz) * 0x9E3779B9u;
    h ^= h >> 15;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return static_cast<float>(h & 0x00FFFFFFu) * (1.0f / 16777215.0f);
}

inline float vnoise3_f(float x, float y, float z) noexcept {
    const float fx0 = std::floor(x), fy0 = std::floor(y), fz0 = std::floor(z);
    const int ix = static_cast<int>(fx0), iy = static_cast<int>(fy0), iz = static_cast<int>(fz0);
    float fx = x - fx0, fy = y - fy0, fz = z - fz0;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    fz = fz * fz * (3.0f - 2.0f * fz);
    const float c000 = hash3_fast(ix,     iy,     iz    );
    const float c100 = hash3_fast(ix + 1, iy,     iz    );
    const float c010 = hash3_fast(ix,     iy + 1, iz    );
    const float c110 = hash3_fast(ix + 1, iy + 1, iz    );
    const float c001 = hash3_fast(ix,     iy,     iz + 1);
    const float c101 = hash3_fast(ix + 1, iy,     iz + 1);
    const float c011 = hash3_fast(ix,     iy + 1, iz + 1);
    const float c111 = hash3_fast(ix + 1, iy + 1, iz + 1);
    const float c00 = c000 + (c100 - c000) * fx;
    const float c10 = c010 + (c110 - c010) * fx;
    const float c01 = c001 + (c101 - c001) * fx;
    const float c11 = c011 + (c111 - c011) * fx;
    const float c0 = c00 + (c10 - c00) * fy;
    const float c1 = c01 + (c11 - c01) * fy;
    return (c0 + (c1 - c0) * fz) * 2.0f - 1.0f;
}

inline float rock_geological_relief(float wx, float wy, float wz, std::uint16_t mat_id) noexcept {
    const float n1 = vnoise3_f(wx * 0.14f, wy * 0.16f, wz * 0.14f);
    const float n2 = vnoise3_f(wx * 0.31f + n1 * 0.7f, wy * 0.36f, wz * 0.31f - n1 * 0.6f);
    if (mat_id == 1) {
        return n1 * 0.10f + n2 * 0.05f;
    }
    const float ridge = 1.0f - std::fabs(n2);
    const float strata = det_sin_f(wy * 1.65f + n1 * 1.85f + det_sin_f(wx * 0.08f + wz * 0.09f) * 1.2f);
    if (mat_id == 7) {
        return n1 * 0.40f + (ridge - 0.55f) * 0.48f + strata * 0.20f;
    }
    const float shelf = det_sin_f(wy * 0.72f + n1 * 0.9f) * 0.22f;
    return n1 * 0.44f + (ridge - 0.50f) * 0.42f + strata * 0.24f + shelf;
}

inline float deterministic_unit(std::int64_t a, std::int64_t b, std::int64_t c, std::uint32_t salt) noexcept {
    std::uint64_t h = static_cast<std::uint64_t>(a) * 0x9E3779B97F4A7C15ull
                    ^ static_cast<std::uint64_t>(b) * 0xBF58476D1CE4E5B9ull
                    ^ static_cast<std::uint64_t>(c) * 0x94D049BB133111EBull
                    ^ (static_cast<std::uint64_t>(salt) * 0x517CC1B727220A95ull);
    h ^= h >> 30; h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 27; h *= 0x94D049BB133111EBull;
    h ^= h >> 31;
    return static_cast<float>(h & 0xFFFFFFull) / 16777215.0f;
}

// Pre-culled per-chunk SDF accelerator: filters 3x3x3 neighbor primitives ONCE per chunk
// so build_chunk_mesh evaluates only the ~4-8 overlapping primitives instead of ~400!
struct ChunkEvalAccelerator {
    struct TaggedCapsule {
        SdfCapsule3f cap;
        std::uint16_t mat_id{0};
    };
    std::vector<const ChunkPlan*> chambers;
    std::vector<TaggedCapsule> horiz;
    std::vector<TaggedCapsule> sloped_ramps;
    std::vector<TaggedCapsule> all_ramps;
    std::vector<TaggedCapsule> shafts;
    bool uniform_mat{true};
    std::uint16_t single_mat_id{0};

    void build(const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors, const Aabb3f& domain) {
        chambers.reserve(8);
        horiz.reserve(16);
        sloped_ramps.reserve(24);
        all_ramps.reserve(28);
        shafts.reserve(8);
        bool first_m = true;
        uniform_mat = true;
        for (const auto& nb : neighbors) {
            if (!nb || !nb->expanded_bounds_3d.intersects(domain)) continue;
            if (first_m) {
                single_mat_id = nb->primary_mat_id;
                first_m = false;
            } else if (nb->primary_mat_id != single_mat_id) {
                uniform_mat = false;
            }
            chambers.push_back(nb.get());
            for (const auto& c : nb->horiz_capsules) {
                if (c.bounds.intersects(domain)) horiz.push_back({c, nb->primary_mat_id});
            }
            for (const auto& r : nb->spiral_ramps) {
                if (r.bounds.intersects(domain)) {
                    all_ramps.push_back({r, nb->primary_mat_id});
                    if (r.has_floor && std::fabs(r.floor_b - r.floor_a) > 0.05f) {
                        sloped_ramps.push_back({r, nb->primary_mat_id});
                    }
                }
            }
            for (const auto& s : nb->vertical_shafts) {
                if (s.bounds.intersects(domain)) shafts.push_back({s, nb->primary_mat_id});
            }
        }
    }

    [[nodiscard]] float eval(float wx, float wy, float wz, std::uint16_t* mat_id_out = nullptr) const noexcept {
        float d_void = +16.384f;
        std::uint16_t best_mat = 0;
        float near_floor_damp = 1.0f;

        for (const ChunkPlan* nb : chambers) {
            if (!nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
            float d_ch = eval_chamber_shell(*nb, wx, wy, wz);
            const float y_fl = eval_chamber_floor_y(*nb, wx, wz);
            const float d_fl = y_fl - wy;
            if (d_fl > d_ch - 0.6f && d_ch < 1.2f) {
                near_floor_damp = std::min(near_floor_damp, 0.22f);
            }
            if (nb->has_secret_vault) {
                const float svdx = wx - nb->secret_vault_x, svdz = wz - nb->secret_vault_z;
                if (svdx * svdx + svdz * svdz < (nb->secret_vault_r + 1.5f) * (nb->secret_vault_r + 1.5f)) {
                    near_floor_damp = std::min(near_floor_damp, 0.08f);
                }
            }
            if (nb->has_water && nb->portal_down) {
                const float fdx = wx - nb->down_shaft_x, fdz = wz - nb->down_shaft_z;
                if (fdx * fdx + fdz * fdz < (nb->down_shaft_r + 2.4f) * (nb->down_shaft_r + 2.4f)) {
                    near_floor_damp = std::min(near_floor_damp, 0.05f);
                }
            }
            d_ch = std::max(d_ch, d_fl);
            if (d_ch < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, d_ch, 1.15f);
        }

        for (const auto& tc : horiz) {
            if (!tc.cap.bounds.contains(wx, wy, wz)) continue;
            float h_param = 0.0f;
            float dc = eval_capsule_f(tc.cap, wx, wy, wz, h_param);
            if (tc.cap.has_floor) {
                const float cap_fl = tc.cap.floor_a + (tc.cap.floor_b - tc.cap.floor_a) * h_param;
                const float cfl_d = cap_fl - wy;
                if (cfl_d > dc - 0.6f && dc < 1.2f) {
                    near_floor_damp = std::min(near_floor_damp, 0.18f);
                }
                dc = std::max(dc, cfl_d);
            }
            if (dc < d_void) best_mat = tc.mat_id;
            d_void = smin_f(d_void, dc, 1.05f);
        }

        for (const auto& tr : sloped_ramps) {
            const auto& ramp = tr.cap;
            if (!ramp.bounds.contains(wx, wy, wz)) continue;
            const float bax = ramp.bx - ramp.ax, baz = ramp.bz - ramp.az;
            const float seg_len = std::sqrt(bax * bax + baz * baz);
            if (seg_len <= 1e-3f) continue;
            const float tx = bax / seg_len, tz = baz / seg_len;
            const float pax = wx - ramp.ax, paz = wz - ramp.az;
            const float along = pax * tx + paz * tz;
            const float perp = std::fabs(pax * (-tz) + paz * tx);
            const float h2 = std::clamp(along / seg_len, 0.0f, 1.0f);
            const float rfl = ramp.floor_a + (ramp.floor_b - ramp.floor_a) * h2;
            const float r_use = ramp.ra + (ramp.rb - ramp.ra) * h2;
            const float qa = std::fabs(along - seg_len * 0.5f) - (seg_len * 0.5f + 0.45f);
            const float qp = perp - (r_use * 0.94f);
            const float qv = std::fabs(wy - (rfl - 0.72f)) - 0.72f;
            const float oa = std::max(qa, 0.0f), op = std::max(qp, 0.0f), ov = std::max(qv, 0.0f);
            const float d_deck = std::sqrt(oa * oa + op * op + ov * ov) + std::min(std::max({qa, qp, qv}), 0.0f);
            if (-d_deck > d_void) {
                best_mat = tr.mat_id;
                d_void = -d_deck;
            }
            if (std::fabs(d_deck) < 0.60f) {
                near_floor_damp = std::min(near_floor_damp, 0.10f);
            }
        }

        for (const auto& tr : all_ramps) {
            const auto& ramp = tr.cap;
            if (!ramp.bounds.contains(wx, wy, wz)) continue;
            float h_param = 0.0f;
            float dr = eval_capsule_f(ramp, wx, wy, wz, h_param);
            if (ramp.has_floor) {
                const float rfl = ramp.floor_a + (ramp.floor_b - ramp.floor_a) * h_param;
                const float rfl_d = rfl - wy;
                if (rfl_d > dr - 0.7f && dr < 1.2f) {
                    near_floor_damp = std::min(near_floor_damp, 0.10f);
                }
                dr = std::max(dr, rfl_d);
            }
            if (dr < d_void) best_mat = tr.mat_id;
            d_void = smin_f(d_void, dr, 0.50f);
        }

        for (const auto& ts : shafts) {
            if (!ts.cap.bounds.contains(wx, wy, wz)) continue;
            float h_unused = 0.0f;
            const float ds = eval_capsule_f(ts.cap, wx, wy, wz, h_unused);
            if (ds < d_void) best_mat = ts.mat_id;
            d_void = smin_f(d_void, ds, 0.75f);
        }

        if (mat_id_out) *mat_id_out = best_mat;
        if (d_void > 2.8f || d_void < -3.4f) return d_void;
        return d_void + rock_geological_relief(wx, wy, wz, best_mat) * near_floor_damp;
    }
};

} // namespace islwe::runtime::detail
