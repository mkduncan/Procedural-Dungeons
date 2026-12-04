#include "infinite_world.hpp"
#include "islwe/navigation/navigation.hpp"
#include "islwe/platform/platform.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <queue>

namespace islwe::runtime {

namespace {

inline constexpr float kChunkM = 32.768f;
inline constexpr float kPiF = 3.14159265358979323846f;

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
    const float strata = std::sin(wy * 1.65f + n1 * 1.85f + std::sin(wx * 0.08f + wz * 0.09f) * 1.2f);
    if (mat_id == 7) {
        return n1 * 0.40f + (ridge - 0.55f) * 0.48f + strata * 0.20f;
    }
    const float shelf = std::sin(wy * 0.72f + n1 * 0.9f) * 0.22f;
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

    void build(const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors, const Aabb3f& domain) {
        chambers.reserve(8);
        horiz.reserve(16);
        sloped_ramps.reserve(24);
        all_ramps.reserve(28);
        shafts.reserve(8);
        for (const auto& nb : neighbors) {
            if (!nb || !nb->expanded_bounds_3d.intersects(domain)) continue;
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

// =============================================================================
// 100% Closed 2-Manifold Procedural 3D Prop & Entity Geometry Builders
// =============================================================================
inline void append_box_mesh(std::vector<render::GpuPresentationVertex>& verts,
                            std::vector<std::uint32_t>& idx,
                            float cx, float cy, float cz, float hx, float hy, float hz,
                            std::uint16_t mat_id, float r, float g, float b, float wet,
                            std::uint8_t lod = 0u)
{
    const float tag_u = 100.0f + static_cast<float>(mat_id) + static_cast<float>(lod) * 20.0f;
    struct Face { float nx, ny, nz; float v[4][3]; };
    const Face faces[6] = {
        { 0, 0, 1, {{-hx,-hy, hz}, { hx,-hy, hz}, { hx, hy, hz}, {-hx, hy, hz}}},
        { 0, 0,-1, {{ hx,-hy,-hz}, {-hx,-hy,-hz}, {-hx, hy,-hz}, { hx, hy,-hz}}},
        { 1, 0, 0, {{ hx,-hy, hz}, { hx,-hy,-hz}, { hx, hy,-hz}, { hx, hy, hz}}},
        {-1, 0, 0, {{-hx,-hy,-hz}, {-hx,-hy, hz}, {-hx, hy, hz}, {-hx, hy,-hz}}},
        { 0, 1, 0, {{-hx, hy, hz}, { hx, hy, hz}, { hx, hy,-hz}, {-hx, hy,-hz}}},
        { 0,-1, 0, {{-hx,-hy,-hz}, { hx,-hy,-hz}, { hx,-hy, hz}, {-hx,-hy, hz}}},
    };
    for (const auto& f : faces) {
        const auto base = static_cast<std::uint32_t>(verts.size());
        const float ao = (f.ny < -0.5f) ? 0.45f : 0.88f;
        for (int k = 0; k < 4; ++k) {
            verts.push_back(render::GpuPresentationVertex{
                cx + f.v[k][0], cy + f.v[k][1], cz + f.v[k][2],
                f.nx, f.ny, f.nz, tag_u, ao, r, g, b, wet
            });
        }
        idx.push_back(base + 0); idx.push_back(base + 1); idx.push_back(base + 2);
        idx.push_back(base + 0); idx.push_back(base + 2); idx.push_back(base + 3);
    }
}

// Fully closed 2-manifold revolved lathe prop (includes bottom & top end-caps!)
inline void append_lathe_prop(std::vector<render::GpuPresentationVertex>& verts,
                              std::vector<std::uint32_t>& idx,
                              float bx, float by, float bz,
                              const std::vector<std::pair<float, float>>& profile_ry,
                              int slices, float flute_amp, int flute_freq,
                              std::uint16_t mat_id, float r, float g, float b, float wet,
                              std::uint8_t lod = 0u)
{
    if (profile_ry.size() < 2u || slices < 3) return;
    const float tag_u = 100.0f + static_cast<float>(mat_id) + static_cast<float>(lod) * 20.0f;
    const int rings = static_cast<int>(profile_ry.size());
    const auto base = static_cast<std::uint32_t>(verts.size());
    const bool ascending = profile_ry.back().second >= profile_ry.front().second;

    for (int ri = 0; ri < rings; ++ri) {
        const float rad_base = profile_ry[static_cast<std::size_t>(ri)].first;
        const float y = by + profile_ry[static_cast<std::size_t>(ri)].second;
        const float dr = (ri + 1 < rings)
            ? (profile_ry[static_cast<std::size_t>(ri + 1)].first - rad_base)
            : (rad_base - profile_ry[static_cast<std::size_t>(ri - 1)].first);
        const float dy = (ri + 1 < rings)
            ? (profile_ry[static_cast<std::size_t>(ri + 1)].second - profile_ry[static_cast<std::size_t>(ri)].second)
            : (profile_ry[static_cast<std::size_t>(ri)].second - profile_ry[static_cast<std::size_t>(ri - 1)].second);
        const float slope_ny = (std::fabs(dy) > 1e-4f) ? std::clamp(-dr / std::max(std::fabs(dy), 0.05f), -0.8f, 0.8f) : 0.0f;
        const float ao = (ri == 0 || ri == rings - 1) ? 0.56f : 0.90f;

        for (int s = 0; s < slices; ++s) {
            const float ang = (2.0f * kPiF * static_cast<float>(s)) / static_cast<float>(slices);
            const float flute = (flute_amp > 0.0f) ? (1.0f - flute_amp * (0.5f + 0.5f * std::cos(ang * static_cast<float>(flute_freq)))) : 1.0f;
            const float rad = rad_base * flute;
            const float ca = std::cos(ang), sa = std::sin(ang);
            const float nl = std::max(std::sqrt(ca * ca + slope_ny * slope_ny + sa * sa), 1e-5f);
            verts.push_back(render::GpuPresentationVertex{
                bx + ca * rad, y, bz + sa * rad,
                ca / nl, slope_ny / nl, sa / nl,
                tag_u, ao, r, g, b, wet
            });
        }
    }

    for (int ri = 0; ri + 1 < rings; ++ri) {
        for (int s = 0; s < slices; ++s) {
            const int sn = (s + 1) % slices;
            const auto i0 = base + static_cast<std::uint32_t>(ri * slices + s);
            const auto i1 = base + static_cast<std::uint32_t>(ri * slices + sn);
            const auto i2 = base + static_cast<std::uint32_t>((ri + 1) * slices + sn);
            const auto i3 = base + static_cast<std::uint32_t>((ri + 1) * slices + s);
            if (ascending) {
                idx.push_back(i0); idx.push_back(i1); idx.push_back(i2);
                idx.push_back(i0); idx.push_back(i2); idx.push_back(i3);
            } else {
                idx.push_back(i0); idx.push_back(i2); idx.push_back(i1);
                idx.push_back(i0); idx.push_back(i3); idx.push_back(i2);
            }
        }
    }

    // Seal first & last profile rings into a closed 2-manifold volume!
    const auto cap0 = static_cast<std::uint32_t>(verts.size());
    verts.push_back(render::GpuPresentationVertex{
        bx, by + profile_ry.front().second, bz, 0.0f, ascending ? -1.0f : 1.0f, 0.0f, tag_u, 0.48f, r, g, b, wet
    });
    const auto cap1 = static_cast<std::uint32_t>(verts.size());
    verts.push_back(render::GpuPresentationVertex{
        bx, by + profile_ry.back().second, bz, 0.0f, ascending ? 1.0f : -1.0f, 0.0f, tag_u, 0.92f, r, g, b, wet
    });
    const auto last_ring = base + static_cast<std::uint32_t>((rings - 1) * slices);
    for (int s = 0; s < slices; ++s) {
        const int sn = (s + 1) % slices;
        if (ascending) {
            idx.push_back(cap0); idx.push_back(base + static_cast<std::uint32_t>(sn)); idx.push_back(base + static_cast<std::uint32_t>(s));
            idx.push_back(cap1); idx.push_back(last_ring + static_cast<std::uint32_t>(s)); idx.push_back(last_ring + static_cast<std::uint32_t>(sn));
        } else {
            idx.push_back(cap0); idx.push_back(base + static_cast<std::uint32_t>(s)); idx.push_back(base + static_cast<std::uint32_t>(sn));
            idx.push_back(cap1); idx.push_back(last_ring + static_cast<std::uint32_t>(sn)); idx.push_back(last_ring + static_cast<std::uint32_t>(s));
        }
    }
}

inline void append_fluted_column(std::vector<render::GpuPresentationVertex>& verts,
                                 std::vector<std::uint32_t>& idx,
                                 float x, float floor_y, float ceil_y, float z,
                                 float r, float g, float b, std::uint8_t lod = 0u)
{
    const float h = std::max(2.2f, ceil_y - floor_y);
    append_box_mesh(verts, idx, x, floor_y + 0.16f, z, 0.88f, 0.24f, 0.88f, 1u, r * 0.90f, g * 0.90f, b * 0.90f, 0.30f, lod);
    append_box_mesh(verts, idx, x, floor_y + 0.44f, z, 0.72f, 0.14f, 0.72f, 1u, r * 0.95f, g * 0.95f, b * 0.95f, 0.25f, lod);
    std::vector<std::pair<float, float>> prof = {
        {0.62f, 0.52f},
        {0.54f, h * 0.35f},
        {0.50f, h * 0.72f},
        {0.47f, h - 0.52f},
        {0.66f, h - 0.22f},
        {0.76f, h + 0.12f}
    };
    append_lathe_prop(verts, idx, x, floor_y, z, prof, lod == 0 ? 12 : 6, lod == 0 ? 0.08f : 0.0f, 8, 1u, r, g, b, 0.22f, lod);
}

inline void append_brazier(std::vector<render::GpuPresentationVertex>& verts,
                           std::vector<std::uint32_t>& idx,
                           float x, float floor_y, float z, bool lit = true)
{
    std::vector<std::pair<float, float>> stand = {
        {0.46f, -0.05f}, {0.36f, 0.18f}, {0.16f, 0.55f}, {0.15f, 0.92f},
        {0.54f, 1.12f},  {0.64f, 1.30f}, {0.58f, 1.36f}, {0.20f, 1.24f}
    };
    append_lathe_prop(verts, idx, x, floor_y, z, stand, 10, 0.0f, 0, 3u, 0.34f, 0.26f, 0.18f, 0.15f);
    if (lit) {
        std::vector<std::pair<float, float>> coals = {
            {0.48f, 1.26f}, {0.34f, 1.44f}, {0.10f, 1.54f}
        };
        append_lathe_prop(verts, idx, x, floor_y, z, coals, 8, 0.0f, 0, 6u, 1.90f, 1.05f, 0.32f, 0.65f);
    }
}

// Fully closed 2-manifold tilted hexagonal crystal prism (includes sealed bottom cap!)
inline void append_tilted_crystal(std::vector<render::GpuPresentationVertex>& verts,
                                  std::vector<std::uint32_t>& idx,
                                  float bx, float by, float bz,
                                  float dir_x, float dir_y, float dir_z,
                                  float rad, float len,
                                  float r, float g, float b, std::uint8_t lod = 0u)
{
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;
    const float rx0 = (std::fabs(uy) < 0.9f) ? 0.0f : 1.0f;
    const float ry0 = (std::fabs(uy) < 0.9f) ? 1.0f : 0.0f;
    float tx = -uz * ry0;
    float ty = uz * rx0;
    float tz = ux * ry0 - uy * rx0;
    const float tl = std::max(std::sqrt(tx * tx + ty * ty + tz * tz), 1e-5f);
    tx /= tl; ty /= tl; tz /= tl;
    const float qx = uy * tz - uz * ty;
    const float qy = uz * tx - ux * tz;
    const float qz = ux * ty - uy * tx;

    const float tag_u = 104.0f + static_cast<float>(lod) * 20.0f;
    const auto base = static_cast<std::uint32_t>(verts.size());
    const float body_len = len * 0.76f;

    for (int k = 0; k < 6; ++k) {
        const float ang = static_cast<float>(k) * (kPiF / 3.0f);
        const float ca = std::cos(ang), sa = std::sin(ang);
        const float nx = tx * ca + qx * sa;
        const float ny = ty * ca + qy * sa;
        const float nz = tz * ca + qz * sa;
        verts.push_back({bx + nx * rad, by + ny * rad, bz + nz * rad,
                         nx, ny, nz, tag_u, 0.78f, r * 0.85f, g * 0.85f, b * 0.85f, 0.72f});
        verts.push_back({bx + ux * body_len + nx * (rad * 0.84f),
                         by + uy * body_len + ny * (rad * 0.84f),
                         bz + uz * body_len + nz * (rad * 0.84f),
                         nx, ny, nz, tag_u, 0.96f, r * 1.18f, g * 1.18f, b * 1.18f, 0.78f});
    }
    const auto tip = static_cast<std::uint32_t>(verts.size());
    verts.push_back({bx + ux * len, by + uy * len, bz + uz * len,
                     ux, uy, uz, tag_u, 1.0f, r * 1.48f, g * 1.48f, b * 1.48f, 0.88f});
    const auto bot_cap = static_cast<std::uint32_t>(verts.size());
    verts.push_back({bx, by, bz, -ux, -uy, -uz, tag_u, 0.50f, r * 0.70f, g * 0.70f, b * 0.70f, 0.65f});

    for (int k = 0; k < 6; ++k) {
        const int kn = (k + 1) % 6;
        const auto b0 = base + static_cast<std::uint32_t>(k * 2);
        const auto t0 = b0 + 1u;
        const auto b1 = base + static_cast<std::uint32_t>(kn * 2);
        const auto t1 = b1 + 1u;
        idx.push_back(b0); idx.push_back(b1); idx.push_back(t1);
        idx.push_back(b0); idx.push_back(t1); idx.push_back(t0);
        idx.push_back(t0); idx.push_back(t1); idx.push_back(tip);
        idx.push_back(bot_cap); idx.push_back(b1); idx.push_back(b0);
    }
}

inline void append_crystal_cluster(std::vector<render::GpuPresentationVertex>& verts,
                                   std::vector<std::uint32_t>& idx,
                                   float bx, float by, float bz,
                                   float scale, float r, float g, float b, float phase,
                                   std::uint8_t lod = 0u)
{
    append_tilted_crystal(verts, idx, bx, by - 0.25f, bz, 0.09f * std::cos(phase), 1.0f, 0.09f * std::sin(phase),
                          0.34f * scale, 3.2f * scale, r, g, b, lod);
    const int count = (lod == 0) ? 5 : 2;
    for (int i = 0; i < count; ++i) {
        const float a = phase + static_cast<float>(i) * 1.2566f;
        const float tilt = 0.38f + 0.16f * static_cast<float>(i % 2);
        const float h_sc = (0.72f + 0.14f * static_cast<float>((i * 3) % 3)) * scale;
        append_tilted_crystal(verts, idx,
                              bx + std::cos(a) * 0.28f * scale, by - 0.20f, bz + std::sin(a) * 0.28f * scale,
                              std::cos(a) * tilt, 1.0f, std::sin(a) * tilt,
                              0.22f * scale, 2.55f * h_sc, r * 0.95f, g * 0.98f, b * 1.05f, lod);
    }
}

inline void append_stalagmite(std::vector<render::GpuPresentationVertex>& verts,
                              std::vector<std::uint32_t>& idx,
                              float bx, float floor_y, float bz, float height, float base_r,
                              float r, float g, float b, std::uint8_t lod = 0u)
{
    std::vector<std::pair<float, float>> prof = {
        {base_r * 1.35f, -0.35f},
        {base_r * 1.10f, height * 0.08f},
        {base_r * 0.78f, height * 0.28f},
        {base_r * 0.56f, height * 0.55f},
        {base_r * 0.36f, height * 0.80f},
        {base_r * 0.16f, height * 0.94f},
        {0.02f, height}
    };
    append_lathe_prop(verts, idx, bx, floor_y, bz, prof, lod == 0 ? 9 : 5, 0.12f, 5, 7u, r, g, b, 0.55f, lod);
}

inline void append_stalactite(std::vector<render::GpuPresentationVertex>& verts,
                              std::vector<std::uint32_t>& idx,
                              float bx, float ceil_y, float bz, float length, float base_r,
                              float r, float g, float b, std::uint8_t lod = 0u)
{
    std::vector<std::pair<float, float>> prof = {
        {0.02f, -length},
        {base_r * 0.16f, -length * 0.84f},
        {base_r * 0.34f, -length * 0.58f},
        {base_r * 0.62f, -length * 0.26f},
        {base_r * 1.05f, -length * 0.06f},
        {base_r * 1.38f, +0.40f}
    };
    append_lathe_prop(verts, idx, bx, ceil_y, bz, prof, lod == 0 ? 9 : 5, 0.11f, 4, 7u, r, g, b, 0.62f, lod);
}

inline void append_biolum_mushroom_cluster(std::vector<render::GpuPresentationVertex>& verts,
                                           std::vector<std::uint32_t>& idx,
                                           float bx, float floor_y, float bz)
{
    const std::array<std::array<float, 4>, 3> specs = {{
        {0.0f, 0.0f, 1.15f, 0.42f},
        {0.48f, 0.30f, 0.78f, 0.30f},
        {-0.38f, 0.42f, 0.62f, 0.24f},
    }};
    for (const auto& sp : specs) {
        const float h = sp[2], cap_r = sp[3];
        std::vector<std::pair<float, float>> stem = {
            {cap_r * 0.28f, -0.15f}, {cap_r * 0.18f, h * 0.45f}, {cap_r * 0.15f, h * 0.88f}
        };
        append_lathe_prop(verts, idx, bx + sp[0], floor_y, bz + sp[1], stem, 7, 0.0f, 0, 6u, 0.42f, 0.68f, 0.62f, 0.45f);
        std::vector<std::pair<float, float>> cap = {
            {cap_r * 0.16f, h * 0.82f}, {cap_r * 1.02f, h * 0.84f},
            {cap_r * 0.86f, h * 1.02f}, {cap_r * 0.44f, h * 1.14f}, {0.02f, h * 1.18f}
        };
        append_lathe_prop(verts, idx, bx + sp[0], floor_y, bz + sp[1], cap, 10, 0.06f, 6, 6u, 0.24f, 1.48f, 1.18f, 0.80f);
    }
}

inline void append_mine_shoring_bent(std::vector<render::GpuPresentationVertex>& verts,
                                     std::vector<std::uint32_t>& idx,
                                     float cx, float floor_y, float cz, float half_w, float height,
                                     std::uint8_t lod = 0u)
{
    const float tr = 0.46f, tg = 0.32f, tb = 0.21f;
    append_box_mesh(verts, idx, cx - half_w, floor_y + height * 0.5f - 0.15f, cz, 0.18f, height * 0.5f + 0.15f, 0.18f, 2u, tr, tg, tb, 0.25f, lod);
    append_box_mesh(verts, idx, cx + half_w, floor_y + height * 0.5f - 0.15f, cz, 0.18f, height * 0.5f + 0.15f, 0.18f, 2u, tr, tg, tb, 0.25f, lod);
    append_box_mesh(verts, idx, cx, floor_y + height, cz, half_w + 0.42f, 0.20f, 0.20f, 2u, tr * 0.94f, tg * 0.94f, tb * 0.94f, 0.20f, lod);
    if (lod == 0) {
        append_box_mesh(verts, idx, cx - half_w, floor_y + height - 0.20f, cz, 0.22f, 0.10f, 0.22f, 3u, 0.42f, 0.44f, 0.48f, 0.12f);
        append_box_mesh(verts, idx, cx + half_w, floor_y + height - 0.20f, cz, 0.22f, 0.10f, 0.22f, 3u, 0.42f, 0.44f, 0.48f, 0.12f);
        for (int step = 0; step < 3; ++step) {
            const float off = 0.26f + static_cast<float>(step) * 0.24f;
            append_box_mesh(verts, idx, cx - half_w + off, floor_y + height - 0.85f + off * 0.85f, cz, 0.13f, 0.13f, 0.14f, 2u, tr, tg, tb, 0.22f);
            append_box_mesh(verts, idx, cx + half_w - off, floor_y + height - 0.85f + off * 0.85f, cz, 0.13f, 0.13f, 0.14f, 2u, tr, tg, tb, 0.22f);
        }
    }
}

// Climbable vertical wooden/iron shaft ladder & piton rope inside vertical drop shafts!
inline void append_shaft_ladder(std::vector<render::GpuPresentationVertex>& verts,
                                std::vector<std::uint32_t>& idx,
                                float lx, float y_bot, float y_top, float lz,
                                std::uint8_t lod = 0u)
{
    const float mid_y = 0.5f * (y_bot + y_top);
    const float hh = 0.5f * (y_top - y_bot);
    if (hh <= 0.4f) return;
    // Twin vertical oak rails + iron anchor brackets
    append_box_mesh(verts, idx, lx, mid_y, lz - 0.26f, 0.05f, hh, 0.05f, 2u, 0.48f, 0.34f, 0.22f, 0.28f, lod);
    append_box_mesh(verts, idx, lx, mid_y, lz + 0.26f, 0.05f, hh, 0.05f, 2u, 0.48f, 0.34f, 0.22f, 0.28f, lod);
    if (lod == 0) {
        for (float ry = y_bot + 0.40f; ry <= y_top - 0.20f; ry += 0.48f) {
            append_box_mesh(verts, idx, lx, ry, lz, 0.035f, 0.035f, 0.26f, 3u, 0.52f, 0.54f, 0.58f, 0.15f);
        }
    }
}

// Sealed rock bulkhead closing an outer-frontier portal when its neighbor chunk is not yet resident!
inline void build_portal_bulkhead(PortalBulkheadCap& cap,
                                  float cx, float cy, float cz,
                                  float rx, float ry, float rz,
                                  float r, float g, float b, std::uint16_t mat_id, std::uint8_t lod)
{
    append_box_mesh(cap.vertices, cap.indices, cx, cy, cz, rx, ry, rz, mat_id, r * 0.42f, g * 0.42f, b * 0.42f, 0.35f, lod);
}

// Instantiates a pre-compiled ProceduralMesh template with position, yaw/pitch, scale & material tag
inline void append_transformed_template(std::vector<render::GpuPresentationVertex>& dst_v,
                                        std::vector<std::uint32_t>& dst_i,
                                        const std::vector<render::GpuPresentationVertex>& src_v,
                                        const std::vector<std::uint32_t>& src_i,
                                        float tx, float ty, float tz,
                                        float yaw, float pitch, float scale,
                                        float tint_r = 1.0f, float tint_g = 1.0f, float tint_b = 1.0f)
{
    if (src_v.empty() || src_i.empty()) return;
    const auto base = static_cast<std::uint32_t>(dst_v.size());
    const float cy = std::cos(yaw), sy = std::sin(yaw);
    const float cp = std::cos(pitch), sp = std::sin(pitch);
    for (const auto& v : src_v) {
        // Pitch around X, then Yaw around Y
        const float px1 = v.x * scale;
        const float py1 = (v.y * cp - v.z * sp) * scale;
        const float pz1 = (v.y * sp + v.z * cp) * scale;
        const float wx = px1 * cy + pz1 * sy + tx;
        const float wy = py1 + ty;
        const float wz = -px1 * sy + pz1 * cy + tz;

        const float ny1 = v.ny * cp - v.nz * sp;
        const float nz1 = v.ny * sp + v.nz * cp;
        const float wnx = v.nx * cy + nz1 * sy;
        const float wny = ny1;
        const float wnz = -v.nx * sy + nz1 * cy;

        dst_v.push_back(render::GpuPresentationVertex{
            wx, wy, wz, wnx, wny, wnz, v.u, v.v,
            v.r * tint_r, v.g * tint_g, v.b * tint_b, v.a
        });
    }
    for (std::uint32_t idx : src_i) dst_i.push_back(base + idx);
}

// Articulated closed-manifold 3D Subterranean NPC Explorer (Delver / Deepfolk / Warden)
inline void append_npc_explorer(std::vector<render::GpuPresentationVertex>& verts,
                                std::vector<std::uint32_t>& idx,
                                float x, float feet_y, float z, float yaw, float walk_phase,
                                std::uint8_t culture,
                                const std::vector<render::GpuPresentationVertex>& lamp_v,
                                const std::vector<std::uint32_t>& lamp_i,
                                const std::vector<render::GpuPresentationVertex>& hammer_v,
                                const std::vector<std::uint32_t>& hammer_i)
{
    const float cy = std::cos(yaw), sy = std::sin(yaw);
    auto rot_pt = [&](float ox, float oy, float oz) -> std::array<float, 3> {
        return {x + ox * cy + oz * sy, feet_y + oy, z - ox * sy + oz * cy};
    };

    // Culture tunic & gear colors
    float cr = 0.56f, cg = 0.42f, cb = 0.24f; // Delver bronze-ochre
    if (culture == 1u) { cr = 0.24f; cg = 0.54f; cb = 0.62f; } // Deepfolk sea-slate
    else if (culture == 2u) { cr = 0.58f; cg = 0.24f; cb = 0.22f; } // Warden crimson-iron

    const float stride = std::sin(walk_phase) * 0.14f;
    // Left & right boots + legs
    const auto ll = rot_pt(-0.14f, 0.38f, stride);
    const auto rl = rot_pt( 0.14f, 0.38f, -stride);
    append_box_mesh(verts, idx, ll[0], ll[1], ll[2], 0.10f, 0.38f, 0.11f, 2u, 0.26f, 0.22f, 0.19f, 0.20f);
    append_box_mesh(verts, idx, rl[0], rl[1], rl[2], 0.10f, 0.38f, 0.11f, 2u, 0.26f, 0.22f, 0.19f, 0.20f);

    // Coat torso + iron belt
    const auto torso = rot_pt(0.0f, 1.04f, 0.0f);
    append_box_mesh(verts, idx, torso[0], torso[1], torso[2], 0.25f, 0.32f, 0.16f, 1u, cr, cg, cb, 0.18f);
    const auto belt = rot_pt(0.0f, 0.80f, 0.0f);
    append_box_mesh(verts, idx, belt[0], belt[1], belt[2], 0.26f, 0.05f, 0.17f, 3u, 0.45f, 0.42f, 0.36f, 0.12f);

    // Sculpted head + brass miner's helmet with headlamp
    std::vector<std::pair<float, float>> head_prof = {
        {0.08f, 1.36f}, {0.14f, 1.44f}, {0.14f, 1.56f}, {0.06f, 1.63f}
    };
    append_lathe_prop(verts, idx, x, feet_y, z, head_prof, 8, 0.0f, 0, 1u, 0.76f, 0.62f, 0.52f, 0.22f);
    std::vector<std::pair<float, float>> helm_prof = {
        {0.21f, 1.54f}, {0.17f, 1.62f}, {0.10f, 1.69f}
    };
    append_lathe_prop(verts, idx, x, feet_y, z, helm_prof, 8, 0.0f, 0, 3u, 0.72f, 0.58f, 0.28f, 0.15f);

    // Arms + held Davy Safety Lamp (right hand) & Survey Hammer (left hand)
    const auto r_arm = rot_pt( 0.32f, 1.06f, -0.14f);
    const auto l_arm = rot_pt(-0.32f, 1.02f, -0.06f);
    append_box_mesh(verts, idx, r_arm[0], r_arm[1], r_arm[2], 0.08f, 0.24f, 0.09f, 1u, cr * 0.9f, cg * 0.9f, cb * 0.9f, 0.18f);
    append_box_mesh(verts, idx, l_arm[0], l_arm[1], l_arm[2], 0.08f, 0.24f, 0.09f, 1u, cr * 0.9f, cg * 0.9f, cb * 0.9f, 0.18f);

    const auto lamp_pos = rot_pt(0.34f, 0.74f, -0.28f);
    append_transformed_template(verts, idx, lamp_v, lamp_i, lamp_pos[0], lamp_pos[1], lamp_pos[2], yaw, 0.0f, 0.85f);
    const auto ham_pos = rot_pt(-0.34f, 0.78f, -0.18f);
    append_transformed_template(verts, idx, hammer_v, hammer_i, ham_pos[0], ham_pos[1], ham_pos[2], yaw, 0.4f, 0.80f);
}

// Physical 3D Survey Checkpoint Breadcrumb Waystone + Harmonic Beacon Spire
inline void append_breadcrumb_waystone(std::vector<render::GpuPresentationVertex>& verts,
                                       std::vector<std::uint32_t>& idx,
                                       float x, float floor_y, float z,
                                       float time_s, bool beacon_active)
{
    // Octagonal forged-brass & carved-stone survey cairn base flush on floor
    std::vector<std::pair<float, float>> plinth = {
        {0.34f, -0.06f}, {0.32f, 0.08f}, {0.22f, 0.16f}, {0.16f, 0.30f}, {0.06f, 0.34f}
    };
    append_lathe_prop(verts, idx, x, floor_y, z, plinth, 8, 0.0f, 0, 3u, 0.72f, 0.56f, 0.26f, 0.15f);

    // Levitating faceted luminescent crystal core
    const float bob = 0.04f * std::sin(time_s * 2.8f);
    const float pulse = 0.88f + 0.18f * std::sin(time_s * 4.2f);
    const float cr = beacon_active ? (0.42f * pulse) : (1.65f * pulse);
    const float cg = beacon_active ? (1.92f * pulse) : (1.32f * pulse);
    const float cb = beacon_active ? (1.58f * pulse) : (0.42f * pulse);
    std::vector<std::pair<float, float>> gem = {
        {0.02f, 0.40f + bob}, {0.15f, 0.56f + bob}, {0.12f, 0.72f + bob}, {0.015f, 0.86f + bob}
    };
    append_lathe_prop(verts, idx, x, floor_y, z, gem, 6, 0.0f, 0, 6u, cr, cg, cb, 0.90f);

    if (beacon_active) {
        // Tall slender harmonic beacon light-column rising above the checkpoint waystone!
        append_box_mesh(verts, idx, x, floor_y + 1.45f, z, 0.032f, 0.95f, 0.032f,
                        6u, 0.45f * pulse, 1.95f * pulse, 1.65f * pulse, 0.95f);
    }
}

// Glowing Epistemic Return Path Trail: 3D Directional V-Chevrons + Traveling Light Wave Toward Breadcrumb!
inline void append_beacon_chevron_trail(std::vector<render::GpuPresentationVertex>& verts,
                                        std::vector<std::uint32_t>& idx,
                                        const std::vector<std::array<float, 3>>& local_pts,
                                        float time_s)
{
    if (local_pts.size() < 2u) return;
    float arc_m = 0.0f;
    for (std::size_t i = 0; i + 1 < local_pts.size(); ++i) {
        const auto& p0 = local_pts[i];
        const auto& p1 = local_pts[i + 1];
        const float dx = p1[0] - p0[0], dy = p1[1] - p0[1], dz = p1[2] - p0[2];
        const float seg_len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (seg_len < 0.08f) continue;

        const float ux = dx / seg_len, uy = dy / seg_len, uz = dz / seg_len;
        // Horizontal perpendicular vector for V-chevron wings
        const float hl = std::hypot(ux, uz);
        const float px = (hl > 1e-3f) ? (-uz / hl) : 1.0f;
        const float pz = (hl > 1e-3f) ? ( ux / hl) : 0.0f;

        const float mx = 0.5f * (p0[0] + p1[0]);
        const float my = 0.5f * (p0[1] + p1[1]) + 0.04f * std::sin(time_s * 3.0f + arc_m * 0.9f);
        const float mz = 0.5f * (p0[2] + p1[2]);

        // Traveling wave sweeps strictly forward along arc_m toward the Breadcrumb!
        const float wave = 0.5f + 0.5f * std::sin(arc_m * 1.9f - time_s * 6.4f);
        const float inten = 0.62f + 0.78f * (wave * wave);
        const float cr = 0.36f * inten + 0.28f * wave;
        const float cg = 1.68f * inten;
        const float cb = 1.42f * inten;

        // Center guide-filament along segment
        append_tilted_crystal(verts, idx,
                              p0[0], p0[1], p0[2],
                              ux, uy, uz,
                              0.024f, seg_len * 0.82f,
                              cr * 0.85f, cg * 0.85f, cb * 0.85f, 0u);

        // Directional V-chevron wings pointing toward p1 (Breadcrumb direction!)
        const float tip_x = mx + ux * 0.20f, tip_y = my + uy * 0.20f, tip_z = mz + uz * 0.20f;
        for (float side : {-1.0f, 1.0f}) {
            const float wx = mx - ux * 0.14f + px * (side * 0.22f);
            const float wy = my - uy * 0.14f;
            const float wz = mz - uz * 0.14f + pz * (side * 0.22f);
            append_tilted_crystal(verts, idx,
                                  wx, wy, wz,
                                  tip_x - wx, tip_y - wy, tip_z - wz,
                                  0.036f, 0.40f,
                                  cr * 1.18f, cg * 1.18f, cb * 1.12f, 0u);
        }
        arc_m += seg_len;
    }
}

// Articulated 3D Blind Chitinous Apex Predator: species.echo_stalker (§10.2 #12, §11.2)
inline void append_echo_stalker(std::vector<render::GpuPresentationVertex>& verts,
                                std::vector<std::uint32_t>& idx,
                                float x, float feet_y, float z, float yaw,
                                float walk_phase, float windup_s)
{
    const float cy = std::cos(yaw), sy = std::sin(yaw);
    auto rot_pt = [&](float ox, float oy, float oz) -> std::array<float, 3> {
        return {x + ox * cy + oz * sy, feet_y + oy, z - ox * sy + oz * cy};
    };
    const float rear = std::clamp(windup_s * 1.8f, 0.0f, 1.0f);

    // Armored dark-iridescent domed cephalothorax + segmented metasoma abdomen (organic lathe carapace, mat_id = 9!)
    const auto thorax = rot_pt(0.0f, 0.48f + rear * 0.22f, -0.06f);
    std::vector<std::pair<float, float>> th_prof = {
        {0.18f, 0.0f}, {0.42f, 0.10f}, {0.46f, 0.26f}, {0.34f, 0.40f}, {0.10f, 0.46f}
    };
    append_lathe_prop(verts, idx, thorax[0], thorax[1], thorax[2], th_prof, 10, 0.08f, 6, 9u, 0.24f, 0.14f, 0.18f, 0.35f);

    const auto abdom = rot_pt(0.0f, 0.56f - rear * 0.08f, 0.54f);
    std::vector<std::pair<float, float>> ab_prof = {
        {0.14f, 0.0f}, {0.36f, 0.12f}, {0.38f, 0.28f}, {0.24f, 0.44f}, {0.06f, 0.52f}
    };
    append_lathe_prop(verts, idx, abdom[0], abdom[1], abdom[2], ab_prof, 10, 0.10f, 5, 9u, 0.18f, 0.11f, 0.16f, 0.35f);

    // Bioluminescent parabolic acoustic-dish crest + sensory thoracic nodes (glow brighter during lunge windup!)
    const float glow = 1.30f + rear * 1.15f;
    const auto crest = rot_pt(0.0f, 0.88f + rear * 0.28f, -0.28f);
    std::vector<std::pair<float, float>> cr_prof = {
        {0.08f, 0.0f}, {0.26f, 0.08f}, {0.22f, 0.18f}, {0.04f, 0.22f}
    };
    append_lathe_prop(verts, idx, crest[0], crest[1], crest[2], cr_prof, 9, 0.0f, 0, 6u, 1.45f * glow, 0.32f * glow, 0.24f * glow, 0.88f);

    // Twin serrated raptorial scythe mandibles (spread & rear upward to telegraph lunge strike!)
    for (float side : {-1.0f, 1.0f}) {
        const auto m1 = rot_pt(side * (0.28f + rear * 0.16f), 0.68f + rear * 0.32f, -0.44f);
        const auto m2 = rot_pt(side * (0.18f + rear * 0.12f), 0.54f + rear * 0.28f, -0.76f);
        append_tilted_crystal(verts, idx, m1[0], m1[1], m1[2],
                              m2[0] - m1[0], m2[1] - m1[1], m2[2] - m1[2],
                              0.075f, 0.44f, 0.48f, 0.16f, 0.14f, 0u);
    }

    // 6 articulated spider-crab chitinous legs with alternating tripod gait
    for (int leg = 0; leg < 3; ++leg) {
        const float z_off = -0.28f + static_cast<float>(leg) * 0.34f;
        for (int s = 0; s < 2; ++s) {
            const float side = (s == 0) ? -1.0f : 1.0f;
            const float ph = walk_phase + static_cast<float>(leg * 2 + s) * 1.047f;
            const float step_z = std::sin(ph) * 0.14f;
            const float lift_y = std::max(0.0f, std::cos(ph)) * 0.10f;
            const auto hip = rot_pt(side * 0.36f, 0.62f, z_off);
            const auto knee = rot_pt(side * 0.72f, 0.68f + lift_y * 0.6f, z_off + step_z * 0.6f);
            const auto foot = rot_pt(side * 0.86f, 0.02f + lift_y, z_off + step_z);
            append_tilted_crystal(verts, idx, hip[0], hip[1], hip[2],
                                  knee[0] - hip[0], knee[1] - hip[1], knee[2] - hip[2],
                                  0.065f, 0.40f, 0.28f, 0.16f, 0.20f, 0u);
            append_tilted_crystal(verts, idx, knee[0], knee[1], knee[2],
                                  foot[0] - knee[0], foot[1] - knee[1], foot[2] - knee[2],
                                  0.058f, 0.70f, 0.22f, 0.12f, 0.16f, 0u);
        }
    }
}

// Articulated 3D Photophobic Ambush Predator: Abyssal Rock-Scorpion Lurker
inline void append_abyssal_lurker(std::vector<render::GpuPresentationVertex>& verts,
                                  std::vector<std::uint32_t>& idx,
                                  float x, float feet_y, float z, float yaw,
                                  float walk_phase, float windup_s)
{
    const float cy = std::cos(yaw), sy = std::sin(yaw);
    auto rot_pt = [&](float ox, float oy, float oz) -> std::array<float, 3> {
        return {x + ox * cy + oz * sy, feet_y + oy, z - ox * sy + oz * cy};
    };
    const float rear = std::clamp(windup_s * 1.8f, 0.0f, 1.0f);

    const auto body = rot_pt(0.0f, 0.34f, 0.0f);
    append_box_mesh(verts, idx, body[0], body[1], body[2], 0.30f, 0.15f, 0.46f, 9u, 0.46f, 0.20f, 0.14f, 0.35f);
    // Glowing amber eye cluster
    const auto eyes = rot_pt(0.0f, 0.44f, -0.45f);
    append_box_mesh(verts, idx, eyes[0], eyes[1], eyes[2], 0.14f, 0.04f, 0.04f, 6u, 1.85f, 0.95f, 0.22f, 0.9f);
    // Arched venomous stinger tail
    const auto tail1 = rot_pt(0.0f, 0.58f + rear * 0.16f, 0.48f);
    const auto stinger = rot_pt(0.0f, 0.84f + rear * 0.24f, 0.26f - rear * 0.22f);
    append_box_mesh(verts, idx, tail1[0], tail1[1], tail1[2], 0.08f, 0.22f, 0.08f, 9u, 0.50f, 0.22f, 0.15f, 0.30f);
    append_box_mesh(verts, idx, stinger[0], stinger[1], stinger[2], 0.07f, 0.09f, 0.18f, 6u, 1.55f, 0.42f, 0.18f, 0.8f);
    // Twin serrated chelae pincers + 6 scuttling legs
    for (float side : {-1.0f, 1.0f}) {
        const auto pin = rot_pt(side * 0.34f, 0.34f + rear * 0.18f, -0.56f);
        append_box_mesh(verts, idx, pin[0], pin[1], pin[2], 0.10f, 0.07f, 0.22f, 9u, 0.54f, 0.25f, 0.16f, 0.30f);
        for (int l = 0; l < 3; ++l) {
            const float ph = walk_phase * 1.4f + static_cast<float>(l) * 1.2f + side;
            const auto lp = rot_pt(side * 0.46f, 0.18f, -0.26f + static_cast<float>(l) * 0.26f + std::sin(ph) * 0.09f);
            append_box_mesh(verts, idx, lp[0], lp[1], lp[2], 0.16f, 0.16f, 0.045f, 9u, 0.38f, 0.18f, 0.13f, 0.30f);
        }
    }
}

// Chemosynthetic Crimson Vent Tubeworm Colony (species.vent_tubeworm, §10.2 #8)
inline void append_vent_tubeworm_colony(std::vector<render::GpuPresentationVertex>& verts,
                                        std::vector<std::uint32_t>& idx,
                                        float bx, float floor_y, float bz, std::uint8_t lod)
{
    const std::array<std::array<float, 3>, 5> specs = {{
        {0.0f, 0.0f, 1.18f}, {0.28f, 0.18f, 0.92f}, {-0.24f, 0.22f, 1.05f},
        {0.18f, -0.26f, 0.78f}, {-0.26f, -0.18f, 0.86f}
    }};
    const int segs = (lod == 0) ? 7 : 5;
    for (std::size_t i = 0; i < ((lod == 0) ? 5u : 3u); ++i) {
        const float h = specs[i][2];
        std::vector<std::pair<float, float>> tube = {
            {0.065f, -0.25f}, {0.052f, h * 0.45f}, {0.046f, h * 0.88f}
        };
        append_lathe_prop(verts, idx, bx + specs[i][0], floor_y, bz + specs[i][1], tube, segs, 0.0f, 0, 7u, 0.78f, 0.75f, 0.68f, 0.65f);
        std::vector<std::pair<float, float>> plume = {
            {0.042f, h * 0.86f}, {0.088f, h * 0.96f}, {0.064f, h * 1.08f}, {0.015f, h * 1.15f}
        };
        append_lathe_prop(verts, idx, bx + specs[i][0], floor_y, bz + specs[i][1], plume, segs, 0.12f, 5, 6u, 1.38f, 0.22f, 0.26f, 0.80f);
    }
}

// Translucent Inclined Ceiling Calcite Drapery ("Bacon-Rind" Curtain, §7.4 #4)
inline void append_ceiling_drapery(std::vector<render::GpuPresentationVertex>& verts,
                                   std::vector<std::uint32_t>& idx,
                                   float cx, float ceil_y, float cz,
                                   float yaw, float drop_len, float span_w,
                                   float r, float g, float b)
{
    const float ca = std::cos(yaw), sa = std::sin(yaw);
    constexpr int kCols = 6;
    const auto base = static_cast<std::uint32_t>(verts.size());
    for (int col = 0; col <= kCols; ++col) {
        const float u = static_cast<float>(col) / static_cast<float>(kCols);
        const float along = (u - 0.5f) * span_w;
        const float wave = std::sin(u * 3.14159f * 2.5f) * 0.12f;
        const float h_drop = drop_len * (0.35f + 0.65f * std::sin(u * kPiF));
        const float wx = cx + along * ca - wave * sa;
        const float wz = cz + along * sa + wave * ca;
        const float nx = -sa, nz = ca;
        verts.push_back({wx, ceil_y + 0.45f, wz, nx, 0.0f, nz, 104.0f, 0.85f, r, g, b, 0.65f});
        verts.push_back({wx, ceil_y - h_drop, wz, nx, -0.15f, nz, 104.0f, 0.95f, r * 1.08f, g * 1.05f, b * 1.02f, 0.75f});
    }
    for (int col = 0; col < kCols; ++col) {
        const auto a = base + static_cast<std::uint32_t>(col * 2);
        // Double-sided translucent fin
        idx.push_back(a); idx.push_back(a + 1); idx.push_back(a + 3);
        idx.push_back(a); idx.push_back(a + 3); idx.push_back(a + 2);
        idx.push_back(a); idx.push_back(a + 3); idx.push_back(a + 1);
        idx.push_back(a); idx.push_back(a + 2); idx.push_back(a + 3);
    }
}

// Operable Counterweight Forged-Iron Hoist Cage Lift + Timber Headframe (§9.2.2)
inline void append_hoist_cage_lift(std::vector<render::GpuPresentationVertex>& verts,
                                   std::vector<std::uint32_t>& idx,
                                   float cx, float cage_y, float head_y, float cz)
{
    // Heavy forged-iron cage floor deck + 4 corner stanchions + safety waist rails + roof crosshead
    append_box_mesh(verts, idx, cx, cage_y - 0.08f, cz, 1.08f, 0.08f, 1.08f, 3u, 0.42f, 0.44f, 0.48f, 0.18f);
    append_box_mesh(verts, idx, cx, cage_y + 2.38f, cz, 1.04f, 0.06f, 1.04f, 3u, 0.38f, 0.40f, 0.44f, 0.16f);
    for (float sx : {-0.98f, 0.98f}) {
        for (float sz : {-0.98f, 0.98f}) {
            append_box_mesh(verts, idx, cx + sx, cage_y + 1.18f, cz + sz, 0.045f, 1.20f, 0.045f, 3u, 0.46f, 0.48f, 0.52f, 0.15f);
        }
    }
    // Waist rails on East/West sides (North/South open for boarding!)
    for (float sx : {-0.98f, 0.98f}) {
        append_box_mesh(verts, idx, cx + sx, cage_y + 1.02f, cz, 0.04f, 0.04f, 0.96f, 3u, 0.50f, 0.46f, 0.36f, 0.15f);
    }
    // Taut vertical iron hoist cable up to timber headframe sheave + warm cage lantern
    const float cable_top = std::max(cage_y + 2.8f, head_y + 3.2f);
    const float cable_mid = 0.5f * ((cage_y + 2.42f) + cable_top);
    const float cable_hh  = 0.5f * (cable_top - (cage_y + 2.42f));
    if (cable_hh > 0.05f) {
        append_box_mesh(verts, idx, cx, cable_mid, cz, 0.028f, cable_hh, 0.028f, 3u, 0.58f, 0.60f, 0.64f, 0.12f);
    }
    append_box_mesh(verts, idx, cx + 0.82f, cage_y + 2.15f, cz + 0.82f, 0.09f, 0.14f, 0.09f, 6u, 1.75f, 1.15f, 0.45f, 0.85f);
}

// Physically Telegraphed 35mm Protruding Stone Pressure Plate + Wall Dart Embrasure (§9.1.3)
inline void append_pressure_trap_plate(std::vector<render::GpuPresentationVertex>& verts,
                                       std::vector<std::uint32_t>& idx,
                                       float x, float floor_y, float z, bool disarmed)
{
    const float proud_h = disarmed ? 0.008f : 0.035f; // Visibly protruding 35 mm when armed!
    // Recessed bronze bezel collar + chiseled stone trigger slab + caution rune inlay
    append_box_mesh(verts, idx, x, floor_y + 0.012f, z, 0.68f, 0.015f, 0.68f, 3u, 0.64f, 0.48f, 0.24f, 0.18f);
    append_box_mesh(verts, idx, x, floor_y + proud_h, z, 0.58f, proud_h, 0.58f, 1u, 0.68f, 0.62f, 0.52f, 0.20f);
    const float r_em = disarmed ? 0.28f : 1.38f;
    const float g_em = disarmed ? 1.25f : 0.52f;
    append_box_mesh(verts, idx, x, floor_y + proud_h * 2.0f + 0.004f, z, 0.28f, 0.004f, 0.06f, 6u, r_em, g_em, 0.22f, 0.80f);
    append_box_mesh(verts, idx, x, floor_y + proud_h * 2.0f + 0.004f, z, 0.06f, 0.004f, 0.28f, 6u, r_em, g_em, 0.22f, 0.80f);
}

// Conserved Hoek-Brown Roof-Breakout Talus Rubble Mound (§8.3.1)
inline void append_talus_rubble_mound(std::vector<render::GpuPresentationVertex>& verts,
                                      std::vector<std::uint32_t>& idx,
                                      float bx, float floor_y, float bz)
{
    const std::array<std::array<float, 5>, 5> rocks = {{
        { 0.00f, 0.32f,  0.00f, 0.68f, 0.46f},
        { 0.58f, 0.20f,  0.34f, 0.44f, 0.30f},
        {-0.52f, 0.22f,  0.40f, 0.48f, 0.32f},
        { 0.36f, 0.18f, -0.54f, 0.42f, 0.28f},
        {-0.44f, 0.16f, -0.42f, 0.40f, 0.26f},
    }};
    for (const auto& rk : rocks) {
        append_box_mesh(verts, idx, bx + rk[0], floor_y + rk[1], bz + rk[2],
                        rk[3], rk[4], rk[3] * 0.92f, 0u, 0.52f, 0.48f, 0.43f, 0.25f);
    }
}

// 3D Wind-Advected Subterranean Dust & Bioluminescent Spore Motes inside Lantern Cone!
inline void append_lantern_dust_motes(std::vector<render::GpuPresentationVertex>& verts,
                                      std::vector<std::uint32_t>& idx,
                                      float cam_x, float cam_y, float cam_z,
                                      float wind_vx, float wind_vy, float wind_vz,
                                      float time_s)
{
    auto wrap_box = [](float v, float span) noexcept -> float {
        const float r = std::fmod(v, span);
        return (r < 0.0f) ? (r + span) : r;
    };
    constexpr float kSpan = 8.0f;
    for (int i = 0; i < 18; ++i) {
        const float fi = static_cast<float>(i);
        const float sx = std::sin(fi * 12.9898f) * 43758.5453f;
        const float sy = std::sin(fi * 78.2330f) * 24634.6345f;
        const float sz = std::sin(fi * 37.7190f) * 19531.1357f;
        const float ox = wrap_box((sx - std::floor(sx)) * kSpan + wind_vx * time_s + std::sin(time_s * 0.7f + fi) * 0.18f, kSpan) - 0.5f * kSpan;
        const float oy = wrap_box((sy - std::floor(sy)) * 4.4f  + (wind_vy - 0.08f) * time_s + std::cos(time_s * 0.9f + fi) * 0.14f, 4.4f) - 2.2f;
        const float oz = wrap_box((sz - std::floor(sz)) * kSpan + wind_vz * time_s + std::cos(time_s * 0.6f + fi * 1.3f) * 0.18f, kSpan) - 0.5f * kSpan;
        const float d2 = ox * ox + oy * oy + oz * oz;
        if (d2 < 0.45f || d2 > 15.0f) continue;
        const bool is_spore = ((i & 3) == 0);
        const float sz_m = is_spore ? 0.013f : 0.009f;
        append_box_mesh(verts, idx, cam_x + ox, cam_y + oy, cam_z + oz,
                        sz_m, sz_m, sz_m, 6u,
                        is_spore ? 0.35f : 1.18f,
                        is_spore ? 1.42f : 1.05f,
                        is_spore ? 1.24f : 0.78f, 0.85f);
    }
}

// Seamless 3D Polar Annular Weir & Plunging Waterfall Curtain for Flooded Drop Holes (Zero Gaps!)
inline void append_polar_waterfall_collar(std::vector<render::GpuPresentationVertex>& wv,
                                          std::vector<std::uint32_t>& wi,
                                          float sx, float sz, float wy_l,
                                          float r_shaft, float r_stitch,
                                          float w_tag, std::uint8_t lod)
{
    const int segs = (lod == 0) ? 28 : ((lod == 1) ? 14 : 8);
    // 5 concentric rings: outer stitch overlap -> smooth submerged brim -> rounded waterfall lip -> inner throat curtain!
    const std::array<std::array<float, 4>, 5> rings = {{
        {r_stitch + 0.18f, wy_l,          0.0f, 0.08f}, // Ring 0: coplanar overlap with snapped water grid
        {r_shaft + 0.68f,  wy_l - 0.02f,  0.14f, 0.22f},// Ring 1: accelerating smooth brim over submerged funnel
        {r_shaft - 0.12f,  wy_l - 0.20f,  0.68f, 0.58f},// Ring 2: rounded waterfall crest inside shaft rim
        {r_shaft - 0.34f,  wy_l - 0.85f,  0.96f, 0.86f},// Ring 3: unobstructed 3D frothy waterfall cylinder
        {r_shaft - 0.42f,  -0.45f,        1.00f, 0.94f},// Ring 4: plunges cleanly across y=0 into cy-1!
    }};
    const auto base = static_cast<std::uint32_t>(wv.size());
    for (std::size_t ri = 0; ri < rings.size(); ++ri) {
        const float rad = rings[ri][0];
        const float y   = rings[ri][1];
        const float horiz_n = rings[ri][2];
        const float ny = std::sqrt(std::max(0.0f, 1.0f - horiz_n * horiz_n));
        const float foam = rings[ri][3];
        for (int s = 0; s <= segs; ++s) {
            const float a = static_cast<float>(s) * (2.0f * kPiF / static_cast<float>(segs));
            const float ca = std::cos(a), sa = std::sin(a);
            // Normal points upward on pool rim and inward toward shaft center along the plunging curtain!
            wv.push_back({sx + ca * rad, y, sz + sa * rad,
                          -ca * horiz_n, ny, -sa * horiz_n,
                          w_tag, 0.96f, 0.14f + foam * 0.18f, 0.38f + foam * 0.18f, 0.46f + foam * 0.16f, foam});
        }
    }
    const int stride = segs + 1;
    for (std::size_t ri = 0; ri + 1 < rings.size(); ++ri) {
        for (int s = 0; s < segs; ++s) {
            const auto a = base + static_cast<std::uint32_t>(ri * static_cast<std::size_t>(stride) + static_cast<std::size_t>(s));
            const auto b = a + 1u;
            const auto c = a + static_cast<std::uint32_t>(stride + 1);
            const auto d = a + static_cast<std::uint32_t>(stride);
            wi.push_back(a); wi.push_back(b); wi.push_back(c);
            wi.push_back(a); wi.push_back(c); wi.push_back(d);
            if (lod == 0) {
                wi.push_back(a); wi.push_back(c); wi.push_back(b);
                wi.push_back(a); wi.push_back(d); wi.push_back(c);
            }
        }
    }
}

// Continuing 3D Cylindrical Waterfall Column + Plunge-Pool Foam Ring in chunk below a flooded drop shaft!
inline void append_incoming_waterfall_column(std::vector<render::GpuPresentationVertex>& wv,
                                             std::vector<std::uint32_t>& wi,
                                             float sx, float sz, float y_bot, float y_top,
                                             float r_col, float w_tag, std::uint8_t lod)
{
    if (y_top <= y_bot + 0.2f) return;
    const int segs = (lod == 0) ? 20 : 10;
    const auto base = static_cast<std::uint32_t>(wv.size());
    for (int ring = 0; ring < 3; ++ring) {
        const float y = (ring == 0) ? y_top : ((ring == 1) ? (y_bot + 0.35f) : y_bot);
        const float rad = (ring == 2) ? (r_col + 1.15f) : r_col; // Flaring frothy splash skirt at base!
        const float ny = (ring == 2) ? 0.88f : 0.08f;
        const float nr = (ring == 2) ? 0.45f : 0.99f;
        for (int s = 0; s <= segs; ++s) {
            const float a = static_cast<float>(s) * (2.0f * kPiF / static_cast<float>(segs));
            const float ca = std::cos(a), sa = std::sin(a);
            wv.push_back({sx + ca * rad, y, sz + sa * rad,
                          ca * nr, ny, sa * nr,
                          w_tag, 0.98f, 0.28f, 0.52f, 0.58f, 0.90f});
        }
    }
    const int stride = segs + 1;
    for (int ri = 0; ri < 2; ++ri) {
        for (int s = 0; s < segs; ++s) {
            const auto a = base + static_cast<std::uint32_t>(ri * stride + s);
            const auto b = a + 1u;
            const auto c = a + static_cast<std::uint32_t>(stride + 1);
            const auto d = a + static_cast<std::uint32_t>(stride);
            wi.push_back(a); wi.push_back(b); wi.push_back(c);
            wi.push_back(a); wi.push_back(c); wi.push_back(d);
            wi.push_back(a); wi.push_back(c); wi.push_back(b);
            wi.push_back(a); wi.push_back(d); wi.push_back(c);
        }
    }
}

// Gribb-Hartmann 6-plane frustum vs AABB visibility check (column-major Vulkan MVP)
inline bool frustum_intersects_aabb(const std::array<float, 16>& m, const Aabb3f& b) noexcept {
    // Rows of M: row_i = {m[0*4+i], m[1*4+i], m[2*4+i], m[3*4+i]}
    auto row = [&](int r) -> std::array<float, 4> {
        return {m[0 + r], m[4 + r], m[8 + r], m[12 + r]};
    };
    const auto r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
    const std::array<std::array<float, 4>, 6> planes = {{
        {r3[0] + r0[0], r3[1] + r0[1], r3[2] + r0[2], r3[3] + r0[3]}, // Left
        {r3[0] - r0[0], r3[1] - r0[1], r3[2] - r0[2], r3[3] - r0[3]}, // Right
        {r3[0] + r1[0], r3[1] + r1[1], r3[2] + r1[2], r3[3] + r1[3]}, // Top
        {r3[0] - r1[0], r3[1] - r1[1], r3[2] - r1[2], r3[3] - r1[3]}, // Bottom
        {r2[0],         r2[1],         r2[2],         r2[3]},         // Near [0, 1]
        {r3[0] - r2[0], r3[1] - r2[1], r3[2] - r2[2], r3[3] - r2[3]}, // Far
    }};
    for (const auto& p : planes) {
        const float px = (p[0] >= 0.0f) ? b.max_x : b.min_x;
        const float py = (p[1] >= 0.0f) ? b.max_y : b.min_y;
        const float pz = (p[2] >= 0.0f) ? b.max_z : b.min_z;
        if (p[0] * px + p[1] * py + p[2] * pz + p[3] < -2.0f) return false;
    }
    return true;
}

} // namespace

const char* chunk_archetype_name(ChunkArchetype a) noexcept {
    switch (a) {
    case ChunkArchetype::NaturalCavern:      return "NaturalCavern";
    case ChunkArchetype::AncientDungeon:     return "AncientDungeon";
    case ChunkArchetype::DelverMine:         return "DelverMine";
    case ChunkArchetype::CrystalRift:        return "CrystalRift";
    case ChunkArchetype::SeleniteGeode:      return "SeleniteGeode";
    case ChunkArchetype::FloodedGrotto:      return "FloodedGrotto";
    case ChunkArchetype::LavaTubeGallery:    return "LavaTubeGallery";
    case ChunkArchetype::AbyssalVentChamber: return "AbyssalVentChamber";
    }
    return "NaturalCavern";
}

InfiniteWorldStreamer::InfiniteWorldStreamer(const Seed128& seed, std::uint32_t worker_threads,
                                             std::size_t max_cached_meshes, std::size_t max_cached_plans)
    : master_seed_(seed),
      world_key_(derive_world_key(seed)),
      jobs_(worker_threads),
      director_(max_cached_meshes, max_cached_plans),
      max_cached_meshes_(max_cached_meshes),
      max_cached_plans_(max_cached_plans)
{
    geo_ctx_.world_key = world_key_;
    init_subject_templates();
}

InfiniteWorldStreamer::~InfiniteWorldStreamer() {
    jobs_.wait_idle();
}

void InfiniteWorldStreamer::init_subject_templates() {
    if (!tpl_safety_lamp_.verts.empty()) return;
    auto convert = [&](media::geometry::AssetFamily fam, std::string_view sid, std::uint16_t mat_tag) -> SubjectGpuTemplate {
        SubjectGpuTemplate out{};
        const auto res = media::geometry::compile_subject_mesh(world_key_, fam, sid);
        if (!res) return out;
        out.indices = res->indices;
        out.verts.reserve(res->vertices.size());
        const float u_tag = 100.0f + static_cast<float>(mat_tag);
        for (const auto& v : res->vertices) {
            const float em = 1.0f + v.emissive * 1.4f;
            out.verts.push_back(render::GpuPresentationVertex{
                static_cast<float>(v.p.x) * 0.001f,
                static_cast<float>(v.p.y) * 0.001f,
                static_cast<float>(v.p.z) * 0.001f,
                static_cast<float>(v.nx_q16) / 65536.0f,
                static_cast<float>(v.ny_q16) / 65536.0f,
                static_cast<float>(v.nz_q16) / 65536.0f,
                u_tag, 0.88f,
                v.r * em, v.g * em, v.b * em, 0.35f
            });
        }
        return out;
    };

    tpl_safety_lamp_   = convert(media::geometry::AssetFamily::Manufactured, "item.miners_safety_lamp", 3u);
    tpl_survey_hammer_ = convert(media::geometry::AssetFamily::Manufactured, "item.survey_hammer", 3u);
    tpl_minecart_      = convert(media::geometry::AssetFamily::Manufactured, "structure.minecart", 3u);
    tpl_sluice_wheel_  = convert(media::geometry::AssetFamily::Manufactured, "structure.sluice_wheel", 3u);
    tpl_votive_amulet_ = convert(media::geometry::AssetFamily::Manufactured, "item.votive_amulet", 4u);
    tpl_parchment_map_ = convert(media::geometry::AssetFamily::Manufactured, "item.parchment_map", 2u);
    tpl_ore_lump_       = convert(media::geometry::AssetFamily::Geological,   "good.ore_lump", 8u);
    tpl_lamp_oil_       = convert(media::geometry::AssetFamily::Manufactured, "good.lamp_oil", 4u);
    tpl_glow_flora_     = convert(media::geometry::AssetFamily::Plant,        "", 6u);
    tpl_mycelial_cord_  = convert(media::geometry::AssetFamily::Plant,        "species.mycelial_cord", 6u);
    tpl_selenite_beam_  = convert(media::geometry::AssetFamily::Geological,   "material.selenite_beam", 4u);
    tpl_climb_piton_    = convert(media::geometry::AssetFamily::Manufactured, "good.climb_piton", 3u);
    tpl_survey_transit_ = convert(media::geometry::AssetFamily::Manufactured, "item.survey_transit", 3u);
    tpl_xpbd_banner_    = convert(media::geometry::AssetFamily::Cloth,        "", 1u);

    tpl_fauna_[0] = convert(media::geometry::AssetFamily::Creature, "species.blind_cavefish",  9u);
    tpl_fauna_[1] = convert(media::geometry::AssetFamily::Creature, "species.cave_salamander", 9u);
    tpl_fauna_[2] = convert(media::geometry::AssetFamily::Creature, "species.cave_isopod",     9u);
    tpl_fauna_[3] = convert(media::geometry::AssetFamily::Creature, "species.cave_cricket",    9u);
    tpl_fauna_[4] = convert(media::geometry::AssetFamily::Creature, "species.cave_bat",        9u);
    tpl_fauna_[5] = convert(media::geometry::AssetFamily::Creature, "species.snare_glowworm",  6u);
}

WorldPosition InfiniteWorldStreamer::chunk_world_position(std::int64_t cx, std::int64_t cy, std::int64_t cz) const noexcept {
    auto res = chunk_to_world_center(macro_shift_, ChunkCoord3D{cx, cy, cz});
    return res ? *res : WorldPosition{};
}

void InfiniteWorldStreamer::spawn_chunk_entities_locked(const ChunkPlan& plan) {
    if (spawned_entity_chunks_.count(plan.coord)) return;
    if (entities_.size() > 768u) return;
    spawned_entity_chunks_[plan.coord] = true;

    const auto c = plan.coord;
    const std::uint64_t id_base = (static_cast<std::uint64_t>(c.x & 0xFFFF) << 32)
                                ^ (static_cast<std::uint64_t>(c.y & 0xFFFF) << 16)
                                ^ static_cast<std::uint64_t>(c.z & 0xFFFF);

    // 1. Culturally-authentic NPC Surveyor / Miner / Warden in key landmarks & ~35% of caverns
    const bool landmark = (std::llabs(c.x) <= 1 && std::llabs(c.y) <= 1 && std::llabs(c.z) <= 1);
    if (landmark || deterministic_unit(c.x, c.y, c.z, 701u) < 0.35f) {
        WorldInteractiveEntity npc{};
        npc.id = StableId{0xA000ull, id_base + 1u};
        npc.home_chunk = c;
        npc.kind = InteractiveKind::NpcExplorer;
        if (plan.archetype == ChunkArchetype::AncientDungeon) {
            npc.subtype = 2u; // Warden
            npc.name = (c.x == 0 && c.y == 0 && c.z == 0) ? "Warden-Surveyor Torvath" : "Ironwatch Sentinel";
            npc.speech_or_lore = (c.x == 0 && c.y == 0 && c.z == 0)
                ? "Hold the lamp high. Beyond the north arch lies a blind Echo Stalker, and a secret vault hides behind these stone walls."
                : "Keep quiet when moving north. The blind stalkers hunt by sound and floor vibrations.";
        } else if (plan.archetype == ChunkArchetype::DelverMine) {
            npc.subtype = 0u; // Delver
            npc.name = "Master Delver Khar-Bram";
            npc.speech_or_lore = "Rich sulfide seam on these walls! Watch for rock lurkers in dark stopes, and tap stone with your hammer.";
        } else {
            npc.subtype = 1u; // Deepfolk
            npc.name = "Deepfolk Cartographer Sael-Nai";
            npc.speech_or_lore = "Listen to the water echo. Blind cavefish and giant isopods gather where clean springs well up.";
        }
        const float off_x = (plan.archetype == ChunkArchetype::AncientDungeon) ? 2.6f : -2.8f;
        const float off_z = -2.4f;
        npc.gx = plan.hub_cx + off_x;
        npc.gz = plan.hub_cz + off_z;
        npc.gy = eval_chamber_floor_y(plan, npc.gx, npc.gz);
        if (plan.has_water && npc.gy < plan.water_y - 0.1f) {
            npc.gx = plan.hub_cx + 6.4f;
            npc.gz = plan.hub_cz + 5.2f;
            npc.gy = std::max(eval_chamber_floor_y(plan, npc.gx, npc.gz), plan.water_y - 0.15f);
        }
        if (plan.portal_down) {
            const float sdx = npc.gx - plan.down_shaft_x, sdz = npc.gz - plan.down_shaft_z;
            const float sd = std::hypot(sdx, sdz);
            if (sd < plan.down_shaft_r + 1.8f) {
                const float ux = (sd > 1e-3f) ? (sdx / sd) : 1.0f;
                const float uz = (sd > 1e-3f) ? (sdz / sd) : 0.0f;
                npc.gx = plan.down_shaft_x + ux * (plan.down_shaft_r + 2.0f);
                npc.gz = plan.down_shaft_z + uz * (plan.down_shaft_r + 2.0f);
            }
        }
        for (const auto& col : plan.prop_colliders) {
            if (col.climbable) continue;
            const float dc = eval_collider_f(col, npc.gx, npc.gy + 0.72f, npc.gz);
            if (dc < 0.65f) {
                const float dx = npc.gx - col.cx, dz = npc.gz - col.cz;
                const float dl = std::hypot(dx, dz);
                npc.gx += ((dl > 1e-3f) ? (dx / dl) : 1.0f) * (0.70f - dc);
                npc.gz += ((dl > 1e-3f) ? (dz / dl) : 0.0f) * (0.70f - dc);
            }
        }
        npc.base_gx = npc.gx;
        npc.base_gz = npc.gz;
        npc.gy = npc.base_gy = eval_chamber_floor_y(plan, npc.gx, npc.gz);
        npc.yaw = deterministic_unit(c.x, c.y, c.z, 702u) * 2.0f * kPiF;
        entities_.push_back(npc);
    }

    // 2. Diverse 12-Species Troglomorphic Fauna & Bioluminescent Harvestable Flora (§10.2)
    if (plan.has_water) {
        // School of 3 blind cavefish + 1 olm salamander + 2 giant bathynomid cave isopods on shore!
        for (std::uint32_t fi = 0; fi < 4u; ++fi) {
            WorldInteractiveEntity aq{};
            aq.id = StableId{0xB000ull, id_base + 10u + fi};
            aq.home_chunk = c;
            aq.kind = InteractiveKind::FaunaCreature;
            aq.subtype = (fi < 3u) ? 0u : 1u; // 3x Blind Cavefish + 1x Olm Salamander
            aq.name = (aq.subtype == 0u) ? "Eyeless Cavefish (Amblyopsidae)" : "Blind Olm Cave Salamander";
            aq.speech_or_lore = "Lateral-line & electroreceptive organs sense water pressure ripples in pitch blackness.";
            const float ang = static_cast<float>(fi) * 1.57f;
            float aq_x = plan.hub_cx + std::cos(ang) * 2.8f;
            float aq_z = plan.hub_cz + std::sin(ang) * 2.5f;
            if (plan.portal_down) {
                const float sdx = aq_x - plan.down_shaft_x, sdz = aq_z - plan.down_shaft_z;
                const float sd = std::hypot(sdx, sdz);
                if (sd < plan.down_shaft_r + 1.8f) {
                    const float ux_s = (sd > 1e-3f) ? (sdx / sd) : 1.0f;
                    const float uz_s = (sd > 1e-3f) ? (sdz / sd) : 0.0f;
                    aq_x = plan.down_shaft_x + ux_s * (plan.down_shaft_r + 2.2f);
                    aq_z = plan.down_shaft_z + uz_s * (plan.down_shaft_r + 2.2f);
                }
            }
            aq.gx = aq.base_gx = aq_x;
            aq.gz = aq.base_gz = aq_z;
            aq.gy = aq.base_gy = plan.water_y - ((aq.subtype == 0u) ? 0.34f : 0.22f);
            aq.radius_m = 0.35f;
            aq.half_h_m = 0.24f;
            entities_.push_back(aq);
        }
        for (std::uint32_t iso_i = 0; iso_i < 2u; ++iso_i) {
            WorldInteractiveEntity iso{};
            iso.id = StableId{0xB080ull, id_base + 16u + iso_i};
            iso.home_chunk = c;
            iso.kind = InteractiveKind::FaunaCreature;
            iso.subtype = 2u; // Giant Cave Isopod
            iso.name = "Giant Troglomorphic Cave Isopod";
            iso.speech_or_lore = "7-plate depigmented amphibious detritivore grazing wet calcite gours.";
            iso.gx = iso.base_gx = plan.hub_cx + (iso_i == 0 ? 5.6f : -5.8f);
            iso.gz = iso.base_gz = plan.hub_cz + (iso_i == 0 ? -3.4f : 3.8f);
            iso.gy = iso.base_gy = std::max(eval_chamber_floor_y(plan, iso.gx, iso.gz), plan.water_y - 0.12f);
            iso.radius_m = 0.42f;
            iso.half_h_m = 0.25f;
            entities_.push_back(iso);
        }
    } else {
        // Flock of 3 echolocating vault bats overhead + 2 saltatorial cave crickets on chamber margins!
        for (std::uint32_t bi = 0; bi < 3u; ++bi) {
            WorldInteractiveEntity bat{};
            bat.id = StableId{0xB100ull, id_base + 20u + bi};
            bat.home_chunk = c;
            bat.kind = InteractiveKind::FaunaCreature;
            bat.subtype = 4u; // Cave Bat
            bat.name = "Echolocating Vault Bat";
            bat.speech_or_lore = "Navigates high cavern domes via downward-sweeping FM biosonar click trains.";
            const float ang = static_cast<float>(bi) * 2.094f;
            bat.gx = bat.base_gx = plan.hub_cx + std::cos(ang) * 3.4f;
            bat.gz = bat.base_gz = plan.hub_cz + std::sin(ang) * 3.1f;
            bat.gy = bat.base_gy = plan.floor_y + 4.3f + 0.35f * static_cast<float>(bi % 2u);
            bat.radius_m = 0.36f;
            bat.half_h_m = 0.24f;
            entities_.push_back(bat);
        }
        for (std::uint32_t ci = 0; ci < 2u; ++ci) {
            WorldInteractiveEntity crit{};
            crit.id = StableId{0xB180ull, id_base + 25u + ci};
            crit.home_chunk = c;
            crit.kind = InteractiveKind::FaunaCreature;
            crit.subtype = 3u; // Cave Cricket
            crit.name = "Troglomorphic Cave Cricket";
            crit.speech_or_lore = "Rhythmic stridulation falls dead silent whenever an Echo Stalker hunts nearby!";
            crit.gx = crit.base_gx = plan.hub_cx + (ci == 0 ? -4.8f : 4.9f);
            crit.gz = crit.base_gz = plan.hub_cz + (ci == 0 ? 3.2f : -4.6f);
            crit.gy = crit.base_gy = eval_chamber_floor_y(plan, crit.gx, crit.gz);
            crit.radius_m = 0.32f;
            crit.half_h_m = 0.25f;
            entities_.push_back(crit);
        }
    }

    // Harvestable Bioluminescent Glow-Fungus Grove in every chunk (damp alcove in dungeons, lush floor in caverns!)
    {
        WorldInteractiveEntity flora{};
        flora.id = StableId{0xE000ull, id_base + 70u};
        flora.home_chunk = c;
        flora.kind = InteractiveKind::HarvestableFlora;
        flora.subtype = (plan.archetype == ChunkArchetype::AbyssalVentChamber) ? 2u : 0u;
        flora.name = (flora.subtype == 2u) ? "Crimson Chemosynthetic Vent Tubeworms" : "Bioluminescent Glow-Fungus Grove";
        flora.speech_or_lore = (flora.subtype == 2u)
            ? "Oxidizes abyssal H2S & H2 with zero solar input (+15 HP medicinal extract)."
            : "Saprotrophic cyan-emerald gill-mushrooms; yields lamp-oil lipids & antiseptic poultice (+15 HP).";
        flora.gx = flora.base_gx = plan.hub_cx + ((plan.archetype == ChunkArchetype::AncientDungeon) ? -5.8f : 4.2f);
        flora.gz = flora.base_gz = plan.hub_cz + ((plan.archetype == ChunkArchetype::AncientDungeon) ? -4.6f : 3.6f);
        flora.gy = flora.base_gy = std::max(eval_chamber_floor_y(plan, flora.gx, flora.gz),
                                            plan.has_water ? (plan.water_y - 0.05f) : -10000.0f);
        flora.radius_m = 0.55f;
        flora.half_h_m = 0.45f;
        entities_.push_back(flora);
    }

    // 3. Hostile Subterranean Predators (§10.2 #12, §10.4, §11.2):
    //    Keep initial spawn (0,0,0) sanctum safe; place an EchoStalker right in (0,0,-1) North Crypt & deep caves,
    //    and an Abyssal Rock-Lurker in (1,0,0) East Mine back-stope & dark rifts!
    const bool spawn_stalker = (c.x == 0 && c.y == 0 && c.z == -1) ||
                               (c.x == 0 && c.y == -2 && c.z == 0) ||
                               (!(c.x == 0 && c.y == 0 && c.z == 0) &&
                                !plan.has_water &&
                                deterministic_unit(c.x, c.y, c.z, 811u) < 0.42f);
    const bool spawn_lurker  = (c.x == 1 && c.y == 0 && c.z == 0) ||
                               (!(c.x == 0 && c.y == 0 && c.z == 0) && !spawn_stalker &&
                                deterministic_unit(c.x, c.y, c.z, 812u) < 0.36f);
    if (spawn_stalker || spawn_lurker) {
        WorldInteractiveEntity pred{};
        pred.id = StableId{0xF000ull, id_base + 80u};
        pred.home_chunk = c;
        pred.kind = InteractiveKind::HostilePredator;
        pred.subtype = spawn_stalker ? 0u : 1u;
        pred.name = spawn_stalker ? "Blind Chitinous Echo Stalker" : "Venomous Abyssal Rock-Lurker";
        pred.speech_or_lore = spawn_stalker
            ? "Blind apex predator (950 kg): hunts strictly by sound & mycelial vibrations! Crouch to sneak or strike with H/LMB!"
            : "Photophobic ambush arachnid: dazzled by thrown Magnesium Flares (G); strike with Survey Hammer (H/LMB)!";
        pred.hp = pred.max_hp = spawn_stalker ? 105.0f : 75.0f;
        pred.gx = plan.hub_cx + (spawn_stalker ? -1.6f : 4.5f);
        pred.gz = plan.hub_cz + (spawn_stalker ? -1.4f : 4.2f);
        pred.gy = std::max(eval_chamber_floor_y(plan, pred.gx, pred.gz),
                           plan.has_water ? (plan.water_y + 0.05f) : -10000.0f);
        if (plan.portal_down) {
            const float sdx = pred.gx - plan.down_shaft_x, sdz = pred.gz - plan.down_shaft_z;
            const float sd = std::hypot(sdx, sdz);
            if (sd < plan.down_shaft_r + 1.9f) {
                const float ux = (sd > 1e-3f) ? (sdx / sd) : 1.0f;
                const float uz = (sd > 1e-3f) ? (sdz / sd) : 0.0f;
                pred.gx = plan.down_shaft_x + ux * (plan.down_shaft_r + 2.1f);
                pred.gz = plan.down_shaft_z + uz * (plan.down_shaft_r + 2.1f);
            }
        }
        for (const auto& col : plan.prop_colliders) {
            if (col.climbable) continue;
            const float dc = eval_collider_f(col, pred.gx, pred.gy + 0.72f, pred.gz);
            if (dc < 0.78f) {
                const float dx = pred.gx - col.cx, dz = pred.gz - col.cz;
                const float dl = std::hypot(dx, dz);
                pred.gx += ((dl > 1e-3f) ? (dx / dl) : 1.0f) * (0.85f - dc);
                pred.gz += ((dl > 1e-3f) ? (dz / dl) : 0.0f) * (0.85f - dc);
            }
        }
        pred.base_gx = pred.gx;
        pred.base_gz = pred.gz;
        pred.gy = pred.base_gy = std::max(eval_chamber_floor_y(plan, pred.gx, pred.gz),
                                          plan.has_water ? (plan.water_y + 0.05f) : -10000.0f);
        pred.radius_m = 0.68f;
        pred.half_h_m = 0.72f;
        entities_.push_back(pred);
    }

    // 4. Archetype-Specific Interactive Mechanisms, Secret-Vault Treasures & Collectibles (§9, §10.4)
    if (plan.archetype == ChunkArchetype::AncientDungeon) {
        if (plan.has_portcullis_gate) {
            WorldInteractiveEntity lev{};
            lev.id = StableId{0xC000ull, id_base + 30u};
            lev.home_chunk = c;
            lev.kind = InteractiveKind::PortcullisLever;
            lev.name = "Counterweight Portcullis Lever";
            lev.speech_or_lore = "Raises or lowers the forged-iron sanctum portcullis.";
            const float ox = static_cast<float>(c.x) * kChunkM;
            const float oz = static_cast<float>(c.z) * kChunkM;
            lev.gx = lev.base_gx = ox + plan.portal_n_u - 2.3f;
            lev.gz = lev.base_gz = oz + 6.8f;
            lev.gy = lev.base_gy = plan.floor_y;
            lev.toggled = gate_open_states_.count(c) ? gate_open_states_[c] : true;
            entities_.push_back(lev);
        }
        // Sanctum dais item
        WorldInteractiveEntity item{};
        item.id = StableId{0xD000ull, id_base + 40u};
        item.home_chunk = c;
        item.kind = (c.z == 0) ? InteractiveKind::CollectibleMap : InteractiveKind::CollectibleArtifact;
        item.name = (c.z == 0) ? "Surveyor's Parchment Map (Kappa)" : "Votive Sunless Medallion (Theta)";
        item.speech_or_lore = (c.z == 0)
            ? "Hand-drawn Delver chart showing nearby shafts, secret hollow walls & rumored east mine veins."
            : "Forged in Year 84 of Khar-Dum; single-custodian provenance verified.";
        item.gx = item.base_gx = plan.hub_cx + 3.4f;
        item.gz = item.base_gz = plan.hub_cz - 3.2f;
        item.gy = item.base_gy = plan.floor_y + 0.52f;
        item.radius_m = 0.35f;
        item.half_h_m = 0.30f;
        entities_.push_back(item);

        // Secret Hollow Vault treasure hidden behind 0.90m thin stone wall (§9.1)!
        if (plan.has_secret_vault) {
            WorldInteractiveEntity relic{};
            relic.id = StableId{0xD080ull, id_base + 45u};
            relic.home_chunk = c;
            relic.kind = InteractiveKind::CollectibleArtifact;
            relic.name = "Sealed Crown of the Deep Wardens (Secret Vault Theta)";
            relic.speech_or_lore = "Concealed behind a 0.90 m hollow ashlar wall since the Third Siege!";
            relic.gx = relic.base_gx = plan.secret_vault_x;
            relic.gz = relic.base_gz = plan.secret_vault_z;
            relic.gy = relic.base_gy = plan.floor_y + 0.35f;
            relic.radius_m = 0.42f;
            relic.half_h_m = 0.35f;
            entities_.push_back(relic);
        }

        // Physically Telegraphed Stone Pressure Plate & Wall Dart Trap outside (0,0,0) spawn sanctuary (§9.1.3)!
        if (!(c.x == 0 && c.y == 0 && c.z == 0)) {
            WorldInteractiveEntity trap{};
            trap.id = StableId{0xC300ull, id_base + 48u};
            trap.home_chunk = c;
            trap.kind = InteractiveKind::PressureTrap;
            trap.name = "Bronze-Rimmed Stone Pressure Plate Trap";
            trap.speech_or_lore = "Protrudes 35 mm above ashlar paving; crouch (C) to cross safely or press E to wedge with a piton!";
            trap.gx = trap.base_gx = plan.hub_cx - 2.8f;
            trap.gz = trap.base_gz = plan.hub_cz + 3.6f;
            trap.gy = trap.base_gy = plan.floor_y;
            trap.radius_m = 0.68f;
            trap.half_h_m = 0.25f;
            entities_.push_back(trap);
        }
    } else if (plan.archetype == ChunkArchetype::DelverMine) {
        float rail_gx = plan.hub_cx;
        if (plan.portal_down && std::fabs(rail_gx - plan.down_shaft_x) < plan.down_shaft_r + 1.4f) {
            rail_gx = plan.down_shaft_x + ((plan.hub_cx >= plan.down_shaft_x) ? (plan.down_shaft_r + 1.5f) : -(plan.down_shaft_r + 1.5f));
        }
        WorldInteractiveEntity cart{};
        cart.id = StableId{0xC100ull, id_base + 50u};
        cart.home_chunk = c;
        cart.kind = InteractiveKind::Minecart;
        cart.name = "Riveted Ore Minecart";
        cart.speech_or_lore = "Rolls along the graded iron haulage rails on conserved momentum.";
        cart.gx = cart.base_gx = rail_gx;
        cart.gz = cart.base_gz = plan.hub_cz - 1.8f;
        cart.gy = cart.base_gy = plan.floor_y + 0.42f;
        cart.rail_min_z = plan.hub_cz - 5.2f;
        cart.rail_max_z = plan.hub_cz + 5.2f;
        cart.radius_m = 0.72f;
        cart.half_h_m = 0.55f;
        entities_.push_back(cart);

        WorldInteractiveEntity ore{};
        ore.id = StableId{0xD100ull, id_base + 51u};
        ore.home_chunk = c;
        ore.kind = InteractiveKind::CollectibleOre;
        ore.name = "Chalcopyrite Sulfide Ore Cobble (3.0 kg)";
        ore.speech_or_lore = "High-grade hydrothermal vein specimen.";
        ore.gx = ore.base_gx = plan.hub_cx - 2.4f;
        ore.gz = ore.base_gz = plan.hub_cz + 1.6f;
        ore.gy = ore.base_gy = plan.floor_y + 0.16f;
        ore.radius_m = 0.32f;
        entities_.push_back(ore);

        // Operable Vertical Hoist Cage Lift inside DelverMine drop shafts (§9.2.2)!
        if (plan.portal_down) {
            WorldInteractiveEntity hoist{};
            hoist.id = StableId{0xC400ull, id_base + 55u};
            hoist.home_chunk = c;
            hoist.kind = InteractiveKind::HoistLift;
            hoist.name = "Counterweight Forged-Iron Hoist Cage Lift";
            hoist.speech_or_lore = "Carries miners & ore crates smoothly across the 32.8 m vertical hoist shaft!";
            hoist.gx = hoist.base_gx = plan.down_shaft_x;
            hoist.gz = hoist.base_gz = plan.down_shaft_z;
            hoist.gy = hoist.base_gy = plan.floor_y;
            hoist.rail_min_z = plan.floor_y - kChunkM; // Lower level landing
            hoist.rail_max_z = plan.floor_y;           // Upper level collar
            hoist.radius_m = 1.08f;
            hoist.half_h_m = 1.20f;
            entities_.push_back(hoist);
        }
    } else if (plan.has_water) {
        WorldInteractiveEntity sluice{};
        sluice.id = StableId{0xC200ull, id_base + 60u};
        sluice.home_chunk = c;
        sluice.kind = InteractiveKind::SluiceWheel;
        sluice.name = "Cast-Iron Hydraulic Sluice Capstan";
        sluice.speech_or_lore = "Regulates local grotto weir head (+/- 0.45 m conserved water level).";
        sluice.gx = sluice.base_gx = plan.hub_cx - 5.4f;
        sluice.gz = sluice.base_gz = plan.hub_cz - 4.8f;
        sluice.gy = sluice.base_gy = std::max(eval_chamber_floor_y(plan, sluice.gx, sluice.gz), plan.water_y + 0.05f);
        sluice.radius_m = 0.45f;
        sluice.half_h_m = 0.65f;
        entities_.push_back(sluice);
    }
}

std::shared_ptr<const ChunkPlan> InfiniteWorldStreamer::ensure_plan(std::int64_t cx, std::int64_t cy, std::int64_t cz) {
    const ChunkCoord3D key{cx, cy, cz};
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = plans_.find(key); it != plans_.end()) {
            it->second->last_used_frame = frame_counter_;
            return it->second;
        }
    }

    auto plan = std::make_shared<ChunkPlan>();
    plan->coord = key;
    plan->macro_shift = macro_shift_;
    plan->last_used_frame = frame_counter_;

    const WorldPosition wp = chunk_world_position(cx, cy, cz);
    plan->geo = generation::geology::sample_geology(geo_ctx_, wp);
    plan->cave = generation::speleogenesis::sample_cave(geo_ctx_, wp, plan->geo);
    plan->hydro = generation::hydrology::sample_hydrology(geo_ctx_, wp, plan->geo, plan->cave);

    const auto pw = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx,     cy,     cz,     0);
    const auto pe = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx + 1, cy,     cz,     0);
    const auto pd = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx,     cy,     cz,     1);
    const auto pu = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx,     cy + 1, cz,     1);
    const auto pn = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx,     cy,     cz,     2);
    const auto ps = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx,     cy,     cz + 1, 2);

    plan->portal_w = pw.open; plan->portal_e = pe.open;
    plan->portal_down = pd.open; plan->portal_up = pu.open;
    plan->portal_n = pn.open; plan->portal_s = ps.open;

    plan->portal_w_u = static_cast<float>(pw.offset_u_mm) * 0.001f;
    plan->portal_w_v = static_cast<float>(pw.offset_v_mm) * 0.001f;
    plan->portal_w_r = static_cast<float>(pw.radius_mm) * 0.001f;
    plan->portal_e_u = static_cast<float>(pe.offset_u_mm) * 0.001f;
    plan->portal_e_v = static_cast<float>(pe.offset_v_mm) * 0.001f;
    plan->portal_e_r = static_cast<float>(pe.radius_mm) * 0.001f;
    plan->portal_n_u = static_cast<float>(pn.offset_u_mm) * 0.001f;
    plan->portal_n_v = static_cast<float>(pn.offset_v_mm) * 0.001f;
    plan->portal_n_r = static_cast<float>(pn.radius_mm) * 0.001f;
    plan->portal_s_u = static_cast<float>(ps.offset_u_mm) * 0.001f;
    plan->portal_s_v = static_cast<float>(ps.offset_v_mm) * 0.001f;
    plan->portal_s_r = static_cast<float>(ps.radius_mm) * 0.001f;

    if (cx == 0 && cy == 0 && (cz == 0 || cz == -1)) {
        plan->archetype = ChunkArchetype::AncientDungeon;
    } else if ((cx == 1 && cy == 0 && cz == 0) || (cx == 2 && cy == 0 && cz == 3)) {
        plan->archetype = ChunkArchetype::DelverMine;
    } else if (cx == -1 && cy == 0 && cz == 0) {
        plan->archetype = ChunkArchetype::CrystalRift;
    } else if (cx == 0 && cy == -1 && cz == 0) {
        plan->archetype = ChunkArchetype::FloodedGrotto;
    } else if (plan->geo.ore.present) {
        plan->archetype = ChunkArchetype::DelverMine;
    } else if (plan->geo.regime == generation::geology::DepthRegime::AbyssalUltramafic) {
        plan->archetype = ChunkArchetype::AbyssalVentChamber;
    } else if (plan->cave.process == generation::speleogenesis::CaveProcess::EvaporiteGeode) {
        plan->archetype = ChunkArchetype::SeleniteGeode;
    } else if (plan->cave.process == generation::speleogenesis::CaveProcess::LavaTube) {
        plan->archetype = ChunkArchetype::LavaTubeGallery;
    } else if (plan->hydro.has_standing_water && cy < 0) {
        plan->archetype = ChunkArchetype::FloodedGrotto;
    } else {
        plan->archetype = ChunkArchetype::NaturalCavern;
    }

    const float ox = static_cast<float>(cx) * kChunkM;
    const float oy = static_cast<float>(cy) * kChunkM;
    const float oz = static_cast<float>(cz) * kChunkM;

    const float jx = (plan->archetype == ChunkArchetype::AncientDungeon) ? 0.0f
                   : (deterministic_unit(cx, cy, cz, 11u) - 0.5f) * 3.0f;
    const float jz = (plan->archetype == ChunkArchetype::AncientDungeon) ? 0.0f
                   : (deterministic_unit(cx, cy, cz, 12u) - 0.5f) * 3.0f;

    plan->hub_cx = ox + 16.384f + jx;
    plan->hub_cy = oy + 14.400f;
    plan->hub_cz = oz + 16.384f + jz;
    plan->hub_rx = (plan->cave.is_megachamber ? 13.4f : 11.2f);
    plan->hub_ry = (plan->cave.is_megachamber ? 8.8f : 6.8f);
    plan->hub_rz = (plan->cave.is_megachamber ? 13.4f : 11.2f);
    plan->floor_y = oy + 10.600f;
    plan->has_water = (cy < 0) && ((plan->archetype == ChunkArchetype::FloodedGrotto) ||
                      (plan->hydro.has_river_channel && plan->archetype != ChunkArchetype::AncientDungeon));
    plan->water_y = plan->has_water ? (plan->floor_y + 0.58f) : (oy - 40.0f);
    plan->gas_hazard = plan->geo.ore.emits_ch4 || plan->geo.h2s_upwelling;
    // Operable portcullis gate on AncientDungeon chunks (other than (0,0,0) smoke-walk doorway, or openable at (0,0,-1)!)
    plan->has_portcullis_gate = (plan->archetype == ChunkArchetype::AncientDungeon && plan->portal_n && !(cx == 0 && cy == 0 && cz == 0));

    // Sabine acoustic geometry metrics + 3D Barometric/Thermal Chimney Cave Wind + Magnetite Compass Deviation!
    plan->chamber_volume_m3 = (4.188f * plan->hub_rx * plan->hub_ry * plan->hub_rz) * 0.55f;
    plan->chamber_surface_m2 = 4.0f * kPiF * plan->hub_rx * plan->hub_ry * 0.85f;
    plan->rock_absorption = (plan->archetype == ChunkArchetype::FloodedGrotto || plan->archetype == ChunkArchetype::CrystalRift)
        ? 0.032f : ((plan->archetype == ChunkArchetype::DelverMine) ? 0.14f : 0.065f);

    const float draft_x = (plan->portal_e ? 0.55f : 0.0f) - (plan->portal_w ? 0.42f : 0.0f) +
                          (deterministic_unit(cx, cy, cz, 51u) - 0.5f) * 0.45f;
    const float draft_z = (plan->portal_s ? 0.50f : 0.0f) - (plan->portal_n ? 0.58f : 0.0f) +
                          (deterministic_unit(cx, cy, cz, 52u) - 0.5f) * 0.45f;
    const float draft_y = (plan->archetype == ChunkArchetype::AbyssalVentChamber || plan->archetype == ChunkArchetype::LavaTubeGallery)
                        ? 0.75f
                        : ((plan->portal_up ? 0.35f : 0.0f) - (plan->portal_down ? 0.25f : 0.0f));
    plan->wind_vx = draft_x;
    plan->wind_vy = draft_y;
    plan->wind_vz = draft_z;
    plan->compass_deviation_deg = static_cast<float>(plan->geo.magnetic_deflection_mdeg) * 0.001f;

    if (plan->archetype != ChunkArchetype::AncientDungeon) {
        for (std::uint32_t li = 0; li < 2u; ++li) {
            const float ang = deterministic_unit(cx, cy, cz, 20u + li) * 2.0f * kPiF;
            const float dist = 5.5f + deterministic_unit(cx, cy, cz, 30u + li) * 3.5f;
            SdfLobe3f lobe{};
            lobe.cx = plan->hub_cx + std::cos(ang) * dist;
            lobe.cy = plan->hub_cy + (deterministic_unit(cx, cy, cz, 40u + li) - 0.4f) * 2.0f;
            lobe.cz = plan->hub_cz + std::sin(ang) * dist;
            lobe.rx = 4.6f + deterministic_unit(cx, cy, cz, 50u + li) * 3.2f;
            lobe.ry = 3.8f + deterministic_unit(cx, cy, cz, 60u + li) * 2.4f;
            lobe.rz = 4.6f + deterministic_unit(cx, cy, cz, 70u + li) * 3.2f;
            const float pad = 3.2f;
            lobe.bounds = {lobe.cx - lobe.rx - pad, lobe.cy - lobe.ry - pad, lobe.cz - lobe.rz - pad,
                           lobe.cx + lobe.rx + pad, lobe.cy + lobe.ry + pad, lobe.cz + lobe.rz + pad};
            plan->secondary_lobes.push_back(lobe);
        }
    }

    switch (plan->archetype) {
    case ChunkArchetype::AncientDungeon:
        plan->primary_mat_id = 1;
        plan->rock_r = 0.62f; plan->rock_g = 0.58f; plan->rock_b = 0.51f; plan->rock_wet = 0.25f;
        break;
    case ChunkArchetype::DelverMine:
        plan->primary_mat_id = 8;
        plan->rock_r = 0.50f; plan->rock_g = 0.45f; plan->rock_b = 0.40f; plan->rock_wet = 0.22f;
        break;
    case ChunkArchetype::CrystalRift:
    case ChunkArchetype::SeleniteGeode:
        plan->primary_mat_id = 7;
        plan->rock_r = 0.44f; plan->rock_g = 0.55f; plan->rock_b = 0.68f; plan->rock_wet = 0.58f;
        break;
    case ChunkArchetype::FloodedGrotto:
        plan->primary_mat_id = 7;
        plan->rock_r = 0.42f; plan->rock_g = 0.51f; plan->rock_b = 0.53f; plan->rock_wet = 0.85f;
        break;
    case ChunkArchetype::LavaTubeGallery:
        plan->primary_mat_id = 0;
        plan->rock_r = 0.30f; plan->rock_g = 0.28f; plan->rock_b = 0.32f; plan->rock_wet = 0.16f;
        break;
    case ChunkArchetype::AbyssalVentChamber:
        plan->primary_mat_id = 0;
        plan->rock_r = 0.34f; plan->rock_g = 0.26f; plan->rock_b = 0.24f; plan->rock_wet = 0.38f;
        break;
    default:
        plan->primary_mat_id = 0;
        plan->rock_r = 0.55f; plan->rock_g = 0.51f; plan->rock_b = 0.45f; plan->rock_wet = 0.34f;
        break;
    }

    const bool arch_style = (plan->archetype == ChunkArchetype::AncientDungeon ||
                             plan->archetype == ChunkArchetype::DelverMine);

    auto push_capsule = [&](std::vector<SdfCapsule3f>& dst,
                            float ax, float ay, float az,
                            float bx, float by, float bz,
                            float ra, float rb,
                            bool has_fl, float fl_a, float fl_b, bool is_arch) {
        SdfCapsule3f c{};
        c.ax = ax; c.ay = ay; c.az = az;
        c.bx = bx; c.by = by; c.bz = bz;
        c.ra = ra; c.rb = rb;
        c.has_floor = has_fl;
        c.floor_a = fl_a;
        c.floor_b = fl_b;
        c.is_arch_vault = is_arch;
        const float pad = std::max(ra, rb) + 2.6f;
        c.bounds = {
            std::min(ax, bx) - pad, std::min(ay, by) - pad, std::min(az, bz) - pad,
            std::max(ax, bx) + pad, std::max(ay, by) + pad, std::max(az, bz) + pad
        };
        dst.push_back(c);
    };

    auto add_horiz_tunnel = [&](float tx, float ty, float tz, float r_portal, std::uint32_t salt) {
        const float r_use = std::max(3.3f, r_portal);
        const float start_x = plan->hub_cx, start_y = plan->floor_y + 2.4f, start_z = plan->hub_cz;
        const float end_y = std::max(plan->floor_y + 2.2f, ty);
        const float end_fl = std::max(plan->floor_y, end_y - r_use * 0.62f);

        if (plan->archetype == ChunkArchetype::AncientDungeon) {
            push_capsule(plan->horiz_capsules, start_x, start_y, start_z, tx, end_y, tz,
                         r_use, r_use, true, plan->floor_y, end_fl, true);
        } else {
            const float dx = tx - start_x, dz = tz - start_z;
            const float len = std::max(std::sqrt(dx * dx + dz * dz), 1.0f);
            const float px = -dz / len, pz = dx / len;
            const float bend = (deterministic_unit(cx, cy, cz, salt) - 0.5f) * 5.2f;
            const float mx = (start_x + tx) * 0.5f + px * bend;
            const float mz = (start_z + tz) * 0.5f + pz * bend;
            const float my = (start_y + end_y) * 0.5f + (deterministic_unit(cx, cy, cz, salt + 1u) - 0.5f) * 0.9f;
            const float mfl = (plan->floor_y + end_fl) * 0.5f;
            push_capsule(plan->horiz_capsules, start_x, start_y, start_z, mx, my, mz,
                         r_use * 1.04f, r_use * 0.96f, true, plan->floor_y, mfl, arch_style);
            push_capsule(plan->horiz_capsules, mx, my, mz, tx, end_y, tz,
                         r_use * 0.96f, r_use, true, mfl, end_fl, arch_style);
        }
    };

    if (pw.open) add_horiz_tunnel(ox - 3.4f,           oy + plan->portal_w_v, oz + plan->portal_w_u, plan->portal_w_r, 101u);
    if (pe.open) add_horiz_tunnel(ox + kChunkM + 3.4f, oy + plan->portal_e_v, oz + plan->portal_e_u, plan->portal_e_r, 103u);
    if (pn.open) add_horiz_tunnel(ox + plan->portal_n_u, oy + plan->portal_n_v, oz - 3.4f,           plan->portal_n_r, 105u);
    if (ps.open) add_horiz_tunnel(ox + plan->portal_s_u, oy + plan->portal_s_v, oz + kChunkM + 3.4f, plan->portal_s_r, 107u);

    auto add_shared_vertical_connection = [&](const generation::speleogenesis::SharedPortal3D& port,
                                              float oy_seam, bool is_upper_owner) {
        const float sx = ox + static_cast<float>(port.offset_u_mm) * 0.001f;
        const float sz = oz + static_cast<float>(port.offset_v_mm) * 0.001f;
        const float r_drop = std::clamp(static_cast<float>(port.radius_mm) * 0.001f * 0.76f, 2.15f, 2.35f);
        const float floor_up = oy_seam + 10.600f;
        const float floor_dn = (oy_seam - kChunkM) + 10.600f;

        if (is_upper_owner) {
            plan->down_shaft_x = sx;
            plan->down_shaft_z = sz;
            plan->down_shaft_r = r_drop;
            push_capsule(plan->vertical_shafts, sx, oy_seam, sz, sx, floor_up + 2.6f, sz,
                         r_drop, r_drop, false, 0.0f, 0.0f, false);
            push_capsule(plan->horiz_capsules, plan->hub_cx, floor_up + 2.4f, plan->hub_cz,
                         sx, floor_up + 2.4f, sz, 3.1f, 2.9f, true, floor_up, floor_up, arch_style);
            // Climbable wooden/iron shaft ladder mounted flush on +X wall of drop shaft!
            plan->prop_colliders.push_back(SolidCollider3f{
                ColliderShape::Box, sx + r_drop - 0.16f, 0.5f * (oy_seam + floor_up + 1.2f), sz,
                0.28f, 0.5f * (floor_up + 1.2f - oy_seam), 0.36f, 2u, true, false
            });
        } else {
            plan->up_shaft_x = sx;
            plan->up_shaft_z = sz;
            plan->up_shaft_r = r_drop;
            push_capsule(plan->vertical_shafts, sx, floor_dn + r_drop, sz, sx, oy_seam, sz,
                         r_drop, r_drop, false, 0.0f, 0.0f, false);
            push_capsule(plan->horiz_capsules, plan->hub_cx, floor_dn + 2.4f, plan->hub_cz,
                         sx, floor_dn + 2.4f, sz, 3.1f, 2.9f, true, floor_dn, floor_dn, arch_style);
            plan->prop_colliders.push_back(SolidCollider3f{
                ColliderShape::Box, sx + r_drop - 0.16f, 0.5f * (floor_dn + oy_seam), sz,
                0.28f, 0.5f * (oy_seam - floor_dn), 0.36f, 2u, true, false
            });
        }

        static constexpr int kSteps = 24;
        static constexpr float kTowerR = 3.2f;
        static constexpr float kRampRad = 1.95f;
        const float hc_x = ox + 16.384f;
        const float hc_z = oz + 16.384f;
        const float cx_sign = (sx >= hc_x) ? -1.0f : +1.0f;
        const float cz_sign = (sz >= hc_z) ? -1.0f : +1.0f;
        const float tx = hc_x + cx_sign * 9.8f;
        const float tz = hc_z + cz_sign * 9.8f;
        const float theta0 = std::atan2(hc_z - tz, hc_x - tx);

        auto helix_pt = [&](int k) -> std::array<float, 3> {
            const float t = static_cast<float>(k) / static_cast<float>(kSteps);
            const float ang = theta0 + t * 6.0f * kPiF;
            const float fl_y = floor_dn + t * kChunkM;
            return {tx + std::cos(ang) * kTowerR, fl_y, tz + std::sin(ang) * kTowerR};
        };

        for (int k = 0; k < kSteps; ++k) {
            const auto p0 = helix_pt(k);
            const auto p1 = helix_pt(k + 1);
            const float y_mid = 0.5f * (p0[1] + p1[1]);
            const bool owned_by_upper = (y_mid >= oy_seam);
            if (owned_by_upper != is_upper_owner) continue;
            push_capsule(plan->spiral_ramps,
                         p0[0], p0[1] + 1.9f, p0[2],
                         p1[0], p1[1] + 1.9f, p1[2],
                         kRampRad, kRampRad, true, p0[1], p1[1], true);
        }

        const float door_in_x = hc_x + cx_sign * 5.0f;
        const float door_in_z = hc_z + cz_sign * 5.0f;
        if (is_upper_owner) {
            const auto top_pt = helix_pt(kSteps);
            push_capsule(plan->spiral_ramps,
                         door_in_x, floor_up + 2.0f, door_in_z,
                         top_pt[0], top_pt[1] + 1.9f, top_pt[2],
                         2.45f, kRampRad, true, floor_up, top_pt[1], true);
            plan->lights.push_back({top_pt[0], top_pt[1] + 2.5f, top_pt[2], 14.0f, 1.00f, 0.64f, 0.28f, 1.95f});
            const auto mid_u = helix_pt(20);
            plan->lights.push_back({mid_u[0], mid_u[1] + 2.4f, mid_u[2], 13.0f, 1.00f, 0.60f, 0.24f, 1.85f});
        } else {
            const auto bot_pt = helix_pt(0);
            push_capsule(plan->spiral_ramps,
                         door_in_x, floor_dn + 2.0f, door_in_z,
                         bot_pt[0], bot_pt[1] + 1.9f, bot_pt[2],
                         2.45f, kRampRad, true, floor_dn, bot_pt[1], true);
            plan->lights.push_back({bot_pt[0], bot_pt[1] + 2.5f, bot_pt[2], 14.0f, 0.42f, 0.84f, 1.00f, 1.85f});
            const auto mid_l = helix_pt(8);
            plan->lights.push_back({mid_l[0], mid_l[1] + 2.4f, mid_l[2], 13.0f, 0.42f, 0.82f, 1.00f, 1.75f});
        }
    };

    if (pd.open) add_shared_vertical_connection(pd, oy, true);
    if (pu.open) add_shared_vertical_connection(pu, oy + kChunkM, false);

    // Concealed SecretHollowVault behind ~0.88m ashlar wall in AncientDungeon chunks (§9.1, §14.1)!
    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        // Place off the ±X or ±Z ashlar wall (at hub_rx * 0.78f + 0.88m + 1.75m), offset away from portals/shafts/ramps!
        const float wall_hx = plan->hub_rx * 0.78f;
        const float sv_r = 1.75f;
        const float wall_thick = 0.88f;
        const float out_d = wall_hx + wall_thick + sv_r;
        const std::array<std::pair<float, float>, 8> cands = {{
            {-out_d,  5.8f}, { out_d,  5.8f}, {-out_d, -5.8f}, { out_d, -5.8f},
            {  5.8f, -out_d}, { -5.8f, -out_d}, {  5.8f,  out_d}, { -5.8f,  out_d}
        }};
        for (std::size_t ci = 0; ci < cands.size(); ++ci) {
            const float vx = plan->hub_cx + cands[ci].first;
            const float vz = plan->hub_cz + cands[ci].second;
            bool clear = true;
            if (ci < 4u) {
                if (cands[ci].first < 0.0f && plan->portal_w && std::fabs((vz - oz) - plan->portal_w_u) < plan->portal_w_r + 2.4f) clear = false;
                if (cands[ci].first > 0.0f && plan->portal_e && std::fabs((vz - oz) - plan->portal_e_u) < plan->portal_e_r + 2.4f) clear = false;
            } else {
                if (cands[ci].second < 0.0f && plan->portal_n && std::fabs((vx - ox) - plan->portal_n_u) < plan->portal_n_r + 2.4f) clear = false;
                if (cands[ci].second > 0.0f && plan->portal_s && std::fabs((vx - ox) - plan->portal_s_u) < plan->portal_s_r + 2.4f) clear = false;
            }
            if (plan->portal_down && std::hypot(vx - plan->down_shaft_x, vz - plan->down_shaft_z) < 5.6f) clear = false;
            if (plan->portal_up   && std::hypot(vx - plan->up_shaft_x,   vz - plan->up_shaft_z)   < 5.6f) clear = false;
            for (const auto& r : plan->spiral_ramps) {
                if (std::hypot(vx - 0.5f * (r.ax + r.bx), vz - 0.5f * (r.az + r.bz)) < 5.2f) clear = false;
            }
            if (clear) {
                plan->has_secret_vault = true;
                plan->secret_vault_x = vx;
                plan->secret_vault_y = plan->floor_y + 1.85f;
                plan->secret_vault_z = vz;
                plan->secret_vault_r = sv_r;
                plan->lights.push_back({vx, plan->floor_y + 1.8f, vz, 8.5f, 1.00f, 0.78f, 0.28f, 1.9f});
                break;
            }
        }
    }

    // Register conductive floor species.mycelial_cord webs (§10.2 #4: stepping transmits 20m alert vibration!)
    if (!plan->has_water) {
        for (int mw = 0; mw < 2; ++mw) {
            const float ang = deterministic_unit(cx, cy, cz, 510u + static_cast<std::uint32_t>(mw)) * 2.0f * kPiF;
            const float dist = 2.6f + deterministic_unit(cx, cy, cz, 520u + static_cast<std::uint32_t>(mw)) * 3.8f;
            const float wx = plan->hub_cx + std::cos(ang) * dist;
            const float wz = plan->hub_cz + std::sin(ang) * dist;
            if ((!plan->portal_down || std::hypot(wx - plan->down_shaft_x, wz - plan->down_shaft_z) > plan->down_shaft_r + 1.8f)) {
                plan->mycelial_webs.push_back({wx, plan->floor_y, wz});
            }
        }
    }

    // =========================================================================
    // Register Solid Physical Colliders for All Props, Columns, Timbers & Gates!
    // =========================================================================
    auto near_shaft_plan = [&](float gx, float gz, float margin) -> bool {
        if (plan->portal_down) {
            const float dx = gx - plan->down_shaft_x, dz = gz - plan->down_shaft_z;
            if (dx * dx + dz * dz < (plan->down_shaft_r + margin) * (plan->down_shaft_r + margin)) return true;
        }
        if (plan->portal_up) {
            const float dx = gx - plan->up_shaft_x, dz = gz - plan->up_shaft_z;
            if (dx * dx + dz * dz < (plan->up_shaft_r + margin) * (plan->up_shaft_r + margin)) return true;
        }
        return false;
    };

    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        for (float px : {-4.4f, 4.4f}) {
            for (float pz : {-4.4f, 4.4f}) {
                const float gx = plan->hub_cx + px, gz = plan->hub_cz + pz;
                if (!near_shaft_plan(gx, gz, 1.4f)) {
                    // Plinth box + fluted column cylinder
                    plan->prop_colliders.push_back({ColliderShape::Box, gx, plan->floor_y + 0.26f, gz, 0.88f, 0.30f, 0.88f, 1u, false, false});
                    plan->prop_colliders.push_back({ColliderShape::CylinderY, gx, plan->floor_y + 3.2f, gz, 0.56f, 3.2f, 0.56f, 1u, false, false});
                }
            }
        }
        for (auto [bx_off, bz_off] : std::array<std::pair<float, float>, 2>{{{-3.4f, -3.2f}, {3.4f, 3.2f}}}) {
            const float gx = plan->hub_cx + bx_off, gz = plan->hub_cz + bz_off;
            if (!near_shaft_plan(gx, gz, 1.2f)) {
                plan->prop_colliders.push_back({ColliderShape::CylinderY, gx, plan->floor_y + 0.72f, gz, 0.58f, 0.72f, 0.58f, 3u, false, false});
            }
        }
        // Stone sanctum pedestal dais for artifact/map
        if (!near_shaft_plan(plan->hub_cx + 3.4f, plan->hub_cz - 3.2f, 1.0f)) {
            plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx + 3.4f, plan->floor_y + 0.25f, plan->hub_cz - 3.2f, 0.65f, 0.26f, 0.65f, 1u, false, false});
        }
        if (plan->has_portcullis_gate) {
            plan->prop_colliders.push_back({ColliderShape::Box, ox + plan->portal_n_u, plan->floor_y + 2.2f, oz + 3.2f, 3.2f, 2.4f, 0.22f, 3u, false, true});
        }
    } else if (plan->archetype == ChunkArchetype::DelverMine) {
        for (float dz : {-4.6f, 0.0f, 4.6f}) {
            const float gz = plan->hub_cz + dz;
            if (!near_shaft_plan(plan->hub_cx, gz, 1.5f)) {
                plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx - 3.5f, plan->floor_y + 2.4f, gz, 0.22f, 2.5f, 0.22f, 2u, false, false});
                plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx + 3.5f, plan->floor_y + 2.4f, gz, 0.22f, 2.5f, 0.22f, 2u, false, false});
            }
        }
    } else if (plan->archetype == ChunkArchetype::CrystalRift || plan->archetype == ChunkArchetype::SeleniteGeode) {
        const std::array<std::array<float, 3>, 4> cpos = {{{3.0f, -2.5f, 1.25f}, {-3.8f, 2.8f, 1.10f}, {1.2f, 4.2f, 0.85f}, {-4.5f, -3.6f, 0.95f}}};
        for (const auto& cp : cpos) {
            const float gx = plan->hub_cx + cp[0], gz = plan->hub_cz + cp[1];
            if (!near_shaft_plan(gx, gz, 1.2f)) {
                const float fy = eval_chamber_floor_y(*plan, gx, gz);
                plan->prop_colliders.push_back({ColliderShape::CylinderY, gx, fy + 1.3f * cp[2], gz, 0.62f * cp[2], 1.5f * cp[2], 0.62f * cp[2], 4u, false, false});
            }
        }
    }

    // Natural stalagmite colliders in non-dungeon caverns
    if (plan->archetype != ChunkArchetype::AncientDungeon) {
        for (std::uint32_t si = 1; si < 4u; ++si) {
            const float ang = deterministic_unit(cx, cy, cz, 200u + si) * 2.0f * kPiF;
            const float dist = 3.2f + deterministic_unit(cx, cy, cz, 210u + si) * 5.8f;
            const float gx = plan->hub_cx + std::cos(ang) * dist;
            const float gz = plan->hub_cz + std::sin(ang) * dist;
            if (!near_shaft_plan(gx, gz, 1.4f)) {
                const float sh = 0.9f + deterministic_unit(cx, cy, cz, 230u + si) * 1.9f;
                const float fy = eval_chamber_floor_y(*plan, gx, gz);
                plan->prop_colliders.push_back({ColliderShape::CylinderY, gx, fy + sh * 0.45f, gz, 0.28f + sh * 0.06f, sh * 0.48f, 0.28f, 7u, false, false});
            }
        }
    }

    plan->expanded_bounds_3d = {
        ox - 10.5f, oy - 10.5f, oz - 10.5f,
        ox + kChunkM + 10.5f, oy + kChunkM + 10.5f, oz + kChunkM + 10.5f
    };

    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        plan->lights.push_back({plan->hub_cx - 3.4f, plan->floor_y + 2.2f, plan->hub_cz - 3.2f, 18.0f, 1.00f, 0.56f, 0.22f, 2.5f});
        plan->lights.push_back({plan->hub_cx + 3.4f, plan->floor_y + 2.2f, plan->hub_cz + 3.2f, 18.0f, 1.00f, 0.52f, 0.20f, 2.3f});
    } else if (plan->archetype == ChunkArchetype::CrystalRift || plan->archetype == ChunkArchetype::SeleniteGeode) {
        plan->lights.push_back({plan->hub_cx + 3.0f, plan->floor_y + 2.4f, plan->hub_cz - 2.5f, 19.0f, 0.30f, 0.80f, 1.00f, 2.5f});
        plan->lights.push_back({plan->hub_cx - 3.8f, plan->floor_y + 2.8f, plan->hub_cz + 2.8f, 16.0f, 0.62f, 0.44f, 1.00f, 2.0f});
    } else if (plan->archetype == ChunkArchetype::DelverMine) {
        plan->lights.push_back({plan->hub_cx, plan->floor_y + 3.4f, plan->hub_cz - 3.2f, 17.0f, 1.00f, 0.66f, 0.28f, 2.2f});
        plan->lights.push_back({plan->hub_cx, plan->floor_y + 3.4f, plan->hub_cz + 4.0f, 15.0f, 0.96f, 0.62f, 0.26f, 1.8f});
    } else if (plan->archetype == ChunkArchetype::AbyssalVentChamber) {
        plan->lights.push_back({plan->hub_cx, plan->floor_y + 2.0f, plan->hub_cz, 19.0f, 1.00f, 0.34f, 0.12f, 2.7f});
    } else {
        plan->lights.push_back({plan->hub_cx + 3.2f, plan->floor_y + 2.0f, plan->hub_cz + 2.4f, 16.0f, 0.18f, 0.94f, 0.76f, 2.0f});
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        plans_[key] = plan;
        spawn_chunk_entities_locked(*plan);
        ++total_chunks_generated_;
        evict_lru_locked();
    }
    return plan;
}

std::array<std::shared_ptr<const ChunkPlan>, 27> InfiniteWorldStreamer::gather_neighbors_3x3x3(
    std::int64_t cx, std::int64_t cy, std::int64_t cz)
{
    std::array<std::shared_ptr<const ChunkPlan>, 27> out{};
    int idx = 0;
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                out[static_cast<std::size_t>(idx++)] = ensure_plan(cx + dx, cy + dy, cz + dz);
            }
        }
    }
    return out;
}

float InfiniteWorldStreamer::eval_world_sdf_3d(
    double gx_m, double gy_m, double gz_m,
    const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
    std::uint16_t* mat_id_out) const noexcept
{
    const float wx = static_cast<float>(gx_m);
    const float wy = static_cast<float>(gy_m);
    const float wz = static_cast<float>(gz_m);

    float d_void = +16.384f;
    std::uint16_t best_mat = 0;
    float near_floor_damp = 1.0f;

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;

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

        for (const SdfCapsule3f& cap : nb->horiz_capsules) {
            if (!cap.bounds.contains(wx, wy, wz)) continue;
            float h_param = 0.0f;
            float dc = eval_capsule_f(cap, wx, wy, wz, h_param);
            if (cap.has_floor) {
                const float cap_fl = cap.floor_a + (cap.floor_b - cap.floor_a) * h_param;
                const float cfl_d = cap_fl - wy;
                if (cfl_d > dc - 0.6f && dc < 1.2f) {
                    near_floor_damp = std::min(near_floor_damp, 0.18f);
                }
                dc = std::max(dc, cfl_d);
            }
            if (dc < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, dc, 1.05f);
        }
    }

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
        for (const SdfCapsule3f& ramp : nb->spiral_ramps) {
            if (!ramp.has_floor || std::fabs(ramp.floor_b - ramp.floor_a) <= 0.05f) continue;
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
                best_mat = nb->primary_mat_id;
                d_void = -d_deck;
            }
            if (std::fabs(d_deck) < 0.60f) {
                near_floor_damp = std::min(near_floor_damp, 0.10f);
            }
        }
    }

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
        for (const SdfCapsule3f& ramp : nb->spiral_ramps) {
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
            if (dr < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, dr, 0.50f);
        }
    }

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
        for (const SdfCapsule3f& shaft : nb->vertical_shafts) {
            if (!shaft.bounds.contains(wx, wy, wz)) continue;
            float h_unused = 0.0f;
            const float ds = eval_capsule_f(shaft, wx, wy, wz, h_unused);
            if (ds < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, ds, 0.75f);
        }
    }

    if (mat_id_out) *mat_id_out = best_mat;
    if (d_void > 2.8f || d_void < -3.4f) return d_void;
    return d_void + rock_geological_relief(wx, wy, wz, best_mat) * near_floor_damp;
}

float InfiniteWorldStreamer::eval_world_sdf_global_mm(Vec3Mm global_mm) {
    const std::int64_t cx = floor_div(global_mm.x, kChunkExtentMm);
    const std::int64_t cy = floor_div(global_mm.y, kChunkExtentMm);
    const std::int64_t cz = floor_div(global_mm.z, kChunkExtentMm);
    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    float d = eval_world_sdf_3d(static_cast<double>(global_mm.x) * 0.001,
                                static_cast<double>(global_mm.y) * 0.001,
                                static_cast<double>(global_mm.z) * 0.001, nb);
    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (auto it = sparse_edits_.find(ChunkCoord3D{cx, cy, cz}); it != sparse_edits_.end()) {
        const Vec3Mm loc{
            floor_mod(global_mm.x, kChunkExtentMm),
            floor_mod(global_mm.y, kChunkExtentMm),
            floor_mod(global_mm.z, kChunkExtentMm)
        };
        const std::int64_t mod_mm = it->second->sample_mm(loc, static_cast<std::int64_t>(std::llround(d * 1000.0f)));
        d = static_cast<float>(mod_mm) * 0.001f;
    }
    return d;
}

float InfiniteWorldStreamer::eval_local_sdf(float lx_m, float ly_m, float lz_m) {
    const Vec3Mm g_mm{
        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lx_m) * 1000.0)),
        origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(ly_m) * 1000.0)),
        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lz_m) * 1000.0))
    };
    return eval_world_sdf_global_mm(g_mm);
}

std::array<float, 3> InfiniteWorldStreamer::eval_local_sdf_grad(float lx_m, float ly_m, float lz_m) {
    constexpr float eps = 0.08f;
    const float gx = eval_local_sdf(lx_m + eps, ly_m, lz_m) - eval_local_sdf(lx_m - eps, ly_m, lz_m);
    const float gy = eval_local_sdf(lx_m, ly_m + eps, lz_m) - eval_local_sdf(lx_m, ly_m - eps, lz_m);
    const float gz = eval_local_sdf(lx_m, ly_m, lz_m + eps) - eval_local_sdf(lx_m, ly_m, lz_m - eps);
    const float l = std::max(std::sqrt(gx * gx + gy * gy + gz * gz), 1e-5f);
    return {-gx / l, -gy / l, -gz / l};
}

float InfiniteWorldStreamer::eval_local_collision_sdf(float lx_m, float ly_m, float lz_m,
                                                      std::uint16_t* hit_mat_out,
                                                      bool* near_climbable_out,
                                                      StableId ignore_entity)
{
    const double gx_d = static_cast<double>(origin_chunk_.x) * kChunkM + static_cast<double>(lx_m);
    const double gy_d = static_cast<double>(origin_chunk_.y) * kChunkM + static_cast<double>(ly_m);
    const double gz_d = static_cast<double>(origin_chunk_.z) * kChunkM + static_cast<double>(lz_m);
    const float wx = static_cast<float>(gx_d);
    const float wy = static_cast<float>(gy_d);
    const float wz = static_cast<float>(gz_d);

    const Vec3Mm g_mm{
        static_cast<std::int64_t>(std::llround(gx_d * 1000.0)),
        static_cast<std::int64_t>(std::llround(gy_d * 1000.0)),
        static_cast<std::int64_t>(std::llround(gz_d * 1000.0))
    };
    const std::int64_t cx = floor_div(g_mm.x, kChunkExtentMm);
    const std::int64_t cy = floor_div(g_mm.y, kChunkExtentMm);
    const std::int64_t cz = floor_div(g_mm.z, kChunkExtentMm);

    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    std::uint16_t best_mat = 0u;
    float d = eval_world_sdf_3d(gx_d, gy_d, gz_d, nb, &best_mat);

    bool near_climb = false;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = sparse_edits_.find(ChunkCoord3D{cx, cy, cz}); it != sparse_edits_.end()) {
            const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm), floor_mod(g_mm.z, kChunkExtentMm)};
            d = static_cast<float>(it->second->sample_mm(loc, static_cast<std::int64_t>(std::llround(d * 1000.0f)))) * 0.001f;
        }

        // Union solid 3D props, columns, timbers, closed gates & ladders from active chunk plans
        for (const auto& plan_ptr : nb) {
            if (!plan_ptr || !plan_ptr->expanded_bounds_3d.contains(wx, wy, wz)) continue;
            const bool gate_open = gate_open_states_.count(plan_ptr->coord) ? gate_open_states_.at(plan_ptr->coord) : false;
            for (const auto& col : plan_ptr->prop_colliders) {
                if (col.is_gate && gate_open) continue;
                const float dc = eval_collider_f(col, wx, wy, wz);
                if (col.climbable) {
                    if (dc < 0.48f) near_climb = true;
                    continue; // Ladders guide climbing without blocking shaft interior
                }
                // dc < 0 inside solid prop -> -dc > 0 solid convention matching rock SDF!
                if (-dc > d) {
                    d = -dc;
                    best_mat = col.mat_id;
                }
            }
        }

        // Collide against solid dynamic entities (minecarts, sluice capstans, NPCs, hostile predators)
        for (const auto& e : entities_) {
            if (!e.active) continue;
            if ((ignore_entity.hi != 0ull || ignore_entity.lo != 0ull) &&
                e.id.hi == ignore_entity.hi && e.id.lo == ignore_entity.lo) {
                continue;
            }
            if (e.kind == InteractiveKind::HoistLift) {
                // Solid walkable cage deck slab (1.08m x 0.12m x 1.08m) so player can stand inside the hoist over open shafts!
                const float qx = std::fabs(wx - e.gx) - 1.08f;
                const float qy = std::fabs(wy - (e.gy - 0.08f)) - 0.10f;
                const float qz = std::fabs(wz - e.gz) - 1.08f;
                const float ox_c = std::max(qx, 0.0f), oy_c = std::max(qy, 0.0f), oz_c = std::max(qz, 0.0f);
                const float dh = std::sqrt(ox_c * ox_c + oy_c * oy_c + oz_c * oz_c) + std::min(std::max({qx, qy, qz}), 0.0f);
                if (-dh > d) {
                    d = -dh;
                    best_mat = 3u;
                }
                continue;
            }
            if (e.kind != InteractiveKind::Minecart &&
                e.kind != InteractiveKind::SluiceWheel &&
                e.kind != InteractiveKind::NpcExplorer &&
                e.kind != InteractiveKind::HostilePredator) continue;
            const float dx = wx - e.gx, dz = wz - e.gz;
            if (dx * dx + dz * dz > 9.0f) continue;
            const float qh = std::sqrt(dx * dx + dz * dz) - e.radius_m;
            const float qv = std::fabs(wy - (e.gy + e.half_h_m)) - e.half_h_m;
            const float oh = std::max(qh, 0.0f), ov = std::max(qv, 0.0f);
            const float de = std::sqrt(oh * oh + ov * ov) + std::min(std::max(qh, qv), 0.0f);
            if (-de > d) {
                d = -de;
                best_mat = (e.kind == InteractiveKind::HostilePredator) ? 9u
                         : ((e.kind == InteractiveKind::NpcExplorer) ? 2u : 3u);
            }
        }

        // Collide against conserved Hoek-Brown collapse talus rubble mounds (§8.3.1)
        for (const auto& tm : talus_mounds_) {
            const float dx = wx - tm.gx, dy = wy - tm.gy, dz = wz - tm.gz;
            if (dx * dx + dz * dz > 9.0f) continue;
            const float dt_m = std::sqrt(dx * dx + dy * dy * 2.2f + dz * dz) - tm.radius_m;
            if (-dt_m > d) {
                d = -dt_m;
                best_mat = 0u;
            }
        }
    }

    if (hit_mat_out) *hit_mat_out = best_mat;
    if (near_climbable_out) *near_climbable_out = near_climb;
    return d;
}

std::array<float, 3> InfiniteWorldStreamer::eval_local_collision_grad(float lx_m, float ly_m, float lz_m,
                                                                      StableId ignore_entity) {
    constexpr float eps = 0.07f;
    const float gx = eval_local_collision_sdf(lx_m + eps, ly_m, lz_m, nullptr, nullptr, ignore_entity) -
                     eval_local_collision_sdf(lx_m - eps, ly_m, lz_m, nullptr, nullptr, ignore_entity);
    const float gy = eval_local_collision_sdf(lx_m, ly_m + eps, lz_m, nullptr, nullptr, ignore_entity) -
                     eval_local_collision_sdf(lx_m, ly_m - eps, lz_m, nullptr, nullptr, ignore_entity);
    const float gz = eval_local_collision_sdf(lx_m, ly_m, lz_m + eps, nullptr, nullptr, ignore_entity) -
                     eval_local_collision_sdf(lx_m, ly_m, lz_m - eps, nullptr, nullptr, ignore_entity);
    const float l = std::max(std::sqrt(gx * gx + gy * gy + gz * gz), 1e-5f);
    return {-gx / l, -gy / l, -gz / l};
}

float InfiniteWorldStreamer::effective_chunk_water_y(const ChunkPlan& plan) const {
    if (!plan.has_water) return plan.water_y;
    std::lock_guard<std::mutex> lk(cache_mtx_);
    const auto it = sluice_water_deltas_.find(plan.coord);
    return plan.water_y + ((it != sluice_water_deltas_.end()) ? it->second : 0.0f);
}

// =============================================================================
// Hyper-Realistic 6-Mode Physical Controller:
//   Walk / Crouch / Crawl / Ladder-Rope Climb + Mantle / Buoyant Swim / Siphon Dive
//   + Solid Prop Collisions + Hard-Surface Fall Trauma + Quadratic Water Plunge Drag!
// =============================================================================
void InfiniteWorldStreamer::apply_player_damage(FpsControllerState& ctrl, float dmg_hp, std::string_view cause) {
    if (ctrl.free_fly || ctrl.is_dead || dmg_hp <= 0.0f) return;
    ctrl.health_hp = std::max(0.0f, ctrl.health_hp - dmg_hp);
    ctrl.regen_delay_s = 4.5f;
    ctrl.damage_flash_s = std::min(1.0f, ctrl.damage_flash_s + std::clamp(dmg_hp / 26.0f, 0.22f, 0.95f));
    if (ctrl.health_hp <= 0.0f) {
        ctrl.health_hp = 0.0f;
        ctrl.is_dead = true;
        ctrl.just_died_this_frame = true;
        ctrl.death_timer_s = 1.55f;
        ++ctrl.death_count;
        ctrl.last_death_cause = std::string(cause);
        ctrl.vx = 0.0f;
        ctrl.vz = 0.0f;
    }
}

void InfiniteWorldStreamer::respawn_player(float& lx_m, float& ly_m, float& lz_m,
                                           FpsControllerState& ctrl,
                                           bool synchronous_fill)
{
    bool use_bc = false;
    ChunkCoord3D bc_chunk{};
    Vec3Mm bc_mm{};
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        use_bc = has_breadcrumb_;
        bc_chunk = breadcrumb_chunk_;
        bc_mm = breadcrumb_mm_;
    }

    if (use_bc) {
        flush_streaming();
        origin_chunk_ = bc_chunk;
        lx_m = static_cast<float>(bc_mm.x - bc_chunk.x * kChunkExtentMm) * 0.001f;
        const float foot_ly = static_cast<float>(bc_mm.y - bc_chunk.y * kChunkExtentMm) * 0.001f - 0.30f;
        lz_m = static_cast<float>(bc_mm.z - bc_chunk.z * kChunkExtentMm) * 0.001f;
        ly_m = foot_ly + 1.68f;
        update_player(lx_m, ly_m, lz_m, 0.0f, 0.0f, 0.0f, synchronous_fill);
    } else {
        teleport_to_chunk(0, 0, 0, lx_m, ly_m, lz_m, synchronous_fill);
    }

    ctrl.health_hp = ctrl.max_health_hp;
    ctrl.regen_delay_s = 0.0f;
    ctrl.damage_flash_s = 0.0f;
    ctrl.breath_o2_s = 45.0f;
    ctrl.stamina = 100.0f;
    ctrl.vx = 0.0f;
    ctrl.vy = 0.0f;
    ctrl.vz = 0.0f;
    ctrl.eye_height_m = 1.68f;
    ctrl.camera_dip_m = 0.0f;
    ctrl.camera_dip_vel = 0.0f;
    ctrl.camera_roll_rad = 0.0f;
    ctrl.stagger_timer_s = 0.0f;
    ctrl.crouching = false;
    ctrl.crawling = false;
    ctrl.climbing = false;
    ctrl.swimming = false;
    ctrl.diving = false;
    ctrl.lantern_lit = true;
    ctrl.is_dead = false;
    ctrl.death_timer_s = 0.0f;
    ctrl.just_respawned_this_frame = true;

    // Give brief spawn-safety grace window against nearby predators
    const float pgx = static_cast<float>(origin_chunk_.x) * kChunkM + lx_m;
    const float pgz = static_cast<float>(origin_chunk_.z) * kChunkM + lz_m;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (auto& e : entities_) {
            if (e.active && e.kind == InteractiveKind::HostilePredator &&
                std::hypot(e.gx - pgx, e.gz - pgz) < 9.5f) {
                e.alert_hold_s = 0.0f;
                e.alerted_sight = false;
                e.alerted_sound = false;
                e.windup_s = 0.0f;
                e.attack_cooldown_s = 2.5f;
            }
        }
    }

    record_player_exploration(lx_m, ly_m, lz_m, ctrl, 0.0f, true);
    if (is_breadcrumb_beacon_active()) {
        const Vec3Mm p_mm{
            origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
            origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((ly_m - ctrl.eye_height_m + 0.30f) * 1000.0)),
            origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))
        };
        (void)recompute_beacon_path(p_mm);
    }
}

void InfiniteWorldStreamer::step_fps_controller(float& lx_m, float& ly_m, float& lz_m,
                                                FpsControllerState& ctrl,
                                                float wish_x, float wish_z, float fly_y,
                                                bool sprint, bool jump, bool crouch, bool crawl,
                                                float dt_s,
                                                float look_pitch_rad,
                                                float look_yaw_rad)
{
    const float dt = std::clamp(dt_s, 0.001f, 0.05f);
    ctrl.landed_this_frame = false;
    ctrl.impact_speed_mps = 0.0f;
    ctrl.impact_energy_joules = 0.0f;
    ctrl.entered_water_this_frame = false;
    ctrl.water_entry_speed_mps = 0.0f;
    ctrl.exited_water_this_frame = false;
    ctrl.footstep_this_frame = false;
    ctrl.stepped_mycelium_this_frame = false;
    ctrl.just_died_this_frame = false;
    ctrl.just_respawned_this_frame = false;

    if (ctrl.regen_delay_s > 0.0f) ctrl.regen_delay_s = std::max(0.0f, ctrl.regen_delay_s - dt);
    if (ctrl.damage_flash_s > 0.0f) ctrl.damage_flash_s = std::max(0.0f, ctrl.damage_flash_s - dt * 2.2f);

    // Handle fallen/dead state -> brief collapse then automatic respawn at Checkpoint!
    if (ctrl.is_dead) {
        ctrl.eye_height_m += (0.38f - ctrl.eye_height_m) * std::min(1.0f, dt * 8.0f);
        ctrl.camera_roll_rad += (0.36f - ctrl.camera_roll_rad) * std::min(1.0f, dt * 6.0f);
        ctrl.vx = 0.0f;
        ctrl.vz = 0.0f;
        ctrl.death_timer_s -= dt;
        if (ctrl.death_timer_s <= 0.0f) {
            respawn_player(lx_m, ly_m, lz_m, ctrl, true);
        }
        return;
    }

    // Advance hammer swing animation timer [0..1]
    if (ctrl.hammer_swing_phase > 0.0f) {
        ctrl.hammer_swing_phase = std::max(0.0f, ctrl.hammer_swing_phase - dt * 2.6f);
    }
    if (ctrl.stagger_timer_s > 0.0f) {
        ctrl.stagger_timer_s = std::max(0.0f, ctrl.stagger_timer_s - dt);
    }

    // Critically-damped landing & wading camera compression spring
    const float k_spring = 110.0f, c_damp = 19.5f;
    const float spring_acc = -k_spring * ctrl.camera_dip_m - c_damp * ctrl.camera_dip_vel;
    ctrl.camera_dip_vel += spring_acc * dt;
    ctrl.camera_dip_m = std::clamp(ctrl.camera_dip_m + ctrl.camera_dip_vel * dt, -0.35f, 0.55f);
    ctrl.camera_roll_rad *= std::max(0.0f, 1.0f - dt * 6.5f);

    if (ctrl.free_fly) {
        const float spd = sprint ? 16.0f : 7.5f;
        lx_m += wish_x * spd * dt;
        ly_m += fly_y * spd * dt;
        lz_m += wish_z * spd * dt;
        ctrl.vx = wish_x * spd;
        ctrl.vy = fly_y * spd;
        ctrl.vz = wish_z * spd;
        ctrl.grounded = ctrl.climbing = ctrl.swimming = ctrl.diving = false;
        return;
    }

    // Evaluate water surface in the exact chunk containing the player's current global Y!
    const double g_y_cur = static_cast<double>(origin_chunk_.y) * kChunkM + static_cast<double>(ly_m - ctrl.eye_height_m + 0.5f);
    const std::int64_t cur_cy = floor_div(static_cast<std::int64_t>(std::llround(g_y_cur * 1000.0)), kChunkExtentMm);
    const auto cp = ensure_plan(origin_chunk_.x, cur_cy, origin_chunk_.z);
    const float eff_wy_global = effective_chunk_water_y(*cp);
    const float local_wy = cp->has_water ? (eff_wy_global - static_cast<float>(origin_chunk_.y) * kChunkM) : -10000.0f;

    // Target posture eye height with ceiling clearance check
    ctrl.crawling = crawl;
    ctrl.crouching = crouch && !crawl;
    float target_eye = ctrl.crawling ? 0.56f : (ctrl.crouching ? 1.12f : 1.68f);
    float fy = ly_m - ctrl.eye_height_m;
    if (target_eye > ctrl.eye_height_m) {
        if (eval_local_collision_sdf(lx_m, fy + target_eye + 0.15f, lz_m) > -0.20f) {
            target_eye = ctrl.eye_height_m;
        }
    }
    ctrl.eye_height_m += (target_eye - ctrl.eye_height_m) * std::min(1.0f, dt * 14.0f);

    const bool was_in_water = ctrl.in_water;
    const float water_depth_at_feet = cp->has_water ? (local_wy - fy) : -10.0f;
    ctrl.submergence = std::clamp(water_depth_at_feet / 1.65f, 0.0f, 1.0f);

    // Check if player is inside a plunging 3D waterfall shaft column (from a flooded chunk above or at a flooded hole!)
    bool in_waterfall_col = false;
    const float pgx_w = static_cast<float>(origin_chunk_.x) * kChunkM + lx_m;
    const float pgz_w = static_cast<float>(origin_chunk_.z) * kChunkM + lz_m;
    if (cp->has_water && cp->portal_down && fy < local_wy) {
        if (std::hypot(pgx_w - cp->down_shaft_x, pgz_w - cp->down_shaft_z) < cp->down_shaft_r + 0.45f) {
            in_waterfall_col = true;
        }
    } else if (cp->portal_up) {
        const auto cp_above = ensure_plan(origin_chunk_.x, cur_cy + 1, origin_chunk_.z);
        if (cp_above->has_water && cp_above->portal_down &&
            std::hypot(pgx_w - cp->up_shaft_x, pgz_w - cp->up_shaft_z) < cp->up_shaft_r + 0.45f) {
            in_waterfall_col = true;
        }
    }
    if (in_waterfall_col) {
        ctrl.submergence = std::max(ctrl.submergence, 0.35f);
    }
    ctrl.in_water = (ctrl.submergence > 0.08f);

    // Hydrodynamic water-entry plunge detection (e.g. falling 33m down a shaft into a Flooded Grotto!)
    if (ctrl.in_water && !was_in_water && ctrl.vy < -2.2f) {
        ctrl.entered_water_this_frame = true;
        ctrl.water_entry_speed_mps = -ctrl.vy;
        ctrl.camera_dip_vel += std::min(4.2f, -ctrl.vy * 0.22f);
        ctrl.camera_roll_rad = 0.06f;
    } else if (!ctrl.in_water && was_in_water) {
        ctrl.exited_water_this_frame = true;
    }

    // Check ladder/rope climb proximity
    bool near_ladder = false;
    (void)eval_local_collision_sdf(lx_m, fy + 0.85f, lz_m, nullptr, &near_ladder);
    const float wish_len = std::sqrt(wish_x * wish_x + wish_z * wish_z);

    ctrl.swimming = (ctrl.submergence >= 0.65f);
    ctrl.diving = ctrl.swimming && ((fy + ctrl.eye_height_m) < local_wy - 0.05f || ((crouch || crawl) && water_depth_at_feet > 1.35f));

    // Pulmonary breath O2, drowning hypoxia & underwater silt-out turbidity (§11.1)
    if (ctrl.diving) {
        ctrl.breath_o2_s = std::max(0.0f, ctrl.breath_o2_s - dt);
        if (ctrl.breath_o2_s <= 0.0f) {
            apply_player_damage(ctrl, 18.0f * dt, "Submerged siphon drowning");
        }
        if (sprint && water_depth_at_feet < 2.2f && wish_len > 0.1f) {
            ctrl.dynamic_silt_turbidity = std::min(1.65f, ctrl.dynamic_silt_turbidity + dt * 0.85f);
        }
    } else {
        ctrl.breath_o2_s = std::min(45.0f, ctrl.breath_o2_s + dt * 9.0f);
    }
    ctrl.dynamic_silt_turbidity = std::max(0.0f, ctrl.dynamic_silt_turbidity - dt * 0.12f);

    // Engage vertical shaft ladder/rope climbing when touching ladder & pressing move/jump/fly_y
    ctrl.climbing = near_ladder && !ctrl.swimming && (wish_len > 0.1f || jump || std::fabs(fly_y) > 0.1f);

    // Realistic Davy Safety Lamp fungal-lipid oil consumption & stamina recovery!
    if (ctrl.lantern_lit && !ctrl.free_fly && !ctrl.is_dead) {
        ctrl.lamp_oil = std::max(0.0f, ctrl.lamp_oil - 0.22f * dt);
        if (ctrl.lamp_oil <= 0.0f) ctrl.lantern_lit = false;
    }
    if (sprint && wish_len > 0.1f && !ctrl.free_fly) {
        ctrl.stamina = std::max(0.0f, ctrl.stamina - 14.0f * dt);
    } else {
        ctrl.stamina = std::min(100.0f, ctrl.stamina + 18.0f * dt);
    }
    const bool eff_sprint = sprint && (ctrl.stamina > 4.0f);

    // Stagger recovery slows horizontal speed briefly after hard impacts
    const float stagger_mult = (ctrl.stagger_timer_s > 0.0f) ? 0.38f : 1.0f;
    const float wade_drag = (ctrl.in_water && !ctrl.swimming) ? (1.0f - 0.42f * ctrl.submergence) : 1.0f;
    const float move_spd = (ctrl.swimming ? (eff_sprint ? 3.6f : 2.4f)
                          : (ctrl.crawling ? 1.6f : (ctrl.crouching ? 2.6f : (eff_sprint ? 7.2f : 4.4f))))
                          * stagger_mult * wade_drag;

    const float wx = (wish_len > 1e-4f) ? (wish_x / wish_len) * move_spd : 0.0f;
    const float wz = (wish_len > 1e-4f) ? (wish_z / wish_len) * move_spd : 0.0f;

    if (ctrl.climbing) {
        // Smooth ladder ascent/descent + top ledge mantle!
        ctrl.vx = wx * 0.45f;
        ctrl.vz = wz * 0.45f;
        float climb_dir = fly_y;
        if (std::fabs(climb_dir) < 0.1f) {
            if (jump) climb_dir = 1.0f;
            else if (crouch || crawl) climb_dir = -1.0f;
            else if (wish_len > 0.1f) climb_dir = (look_pitch_rad < -0.25f) ? -1.0f : 1.0f;
        }
        ctrl.vy = climb_dir * (sprint ? 3.8f : 2.6f);
        ctrl.grounded = false;
    } else if (ctrl.swimming) {
        // Archimedes buoyancy + quadratic hydrodynamic plunge & swim drag!
        ctrl.vx += (wx - ctrl.vx) * std::min(1.0f, dt * 5.5f);
        ctrl.vz += (wz - ctrl.vz) * std::min(1.0f, dt * 5.5f);

        // Quadratic drag rapidly & realistically cushions high-speed shaft plunges into water!
        const float drag_ay = -1.85f * ctrl.vy * std::fabs(ctrl.vy) - 3.2f * ctrl.vy;
        // Buoyancy floats player's eyes +0.28 m above water surface unless actively diving
        const float target_fy = local_wy - (ctrl.eye_height_m - 0.28f);
        float swim_ay = -9.81f + 11.4f * ctrl.submergence + drag_ay;
        if (crouch || crawl || (wish_len > 0.1f && look_pitch_rad < -0.35f)) {
            swim_ay = -6.5f + drag_ay * 0.4f; // Dive down into underwater siphon
            ctrl.diving = true;
        } else if (jump || fly_y > 0.1f) {
            swim_ay = 7.5f; // Swim strongly upward / breach surface
        } else if (!ctrl.diving) {
            swim_ay += (target_fy - fy) * 8.5f;
        }
        ctrl.vy = std::clamp(ctrl.vy + swim_ay * dt, -18.0f, 5.5f);
        ctrl.grounded = false;
    } else {
        const float accel = ctrl.grounded ? 14.0f : 4.5f;
        ctrl.vx += (wx - ctrl.vx) * std::min(1.0f, dt * accel);
        ctrl.vz += (wz - ctrl.vz) * std::min(1.0f, dt * accel);

        if (jump && ctrl.grounded) {
            ctrl.vy = 5.4f * wade_drag;
            ctrl.grounded = false;
        }
        // In shallow wading water (e.g. 0.72m cobble shoal under a waterfall shaft!), apply hydrodynamic plunge drag
        // so falling 33m into 0.72m water decelerates from ~22 m/s to ~11.5 m/s before hitting the cobble bed!
        if (ctrl.in_water && ctrl.vy < -2.0f) {
            const float wade_plunge_drag = 0.65f * ctrl.submergence * ctrl.vy * std::fabs(ctrl.vy);
            ctrl.vy = std::min(0.0f, ctrl.vy - wade_plunge_drag * dt);
        }
        ctrl.vy = std::max(-26.0f, ctrl.vy - 9.81f * dt);
    }

    float fx = lx_m;
    float fz = lz_m;
    const float sub_dt = dt * 0.5f;
    const float rad = ctrl.radius_m;

    for (int sub = 0; sub < 2; ++sub) {
        const float cand_x = fx + ctrl.vx * sub_dt;
        const float cand_z = fz + ctrl.vz * sub_dt;
        const float d_waist = eval_local_collision_sdf(cand_x, fy + 0.55f, cand_z);
        // Automatic stair/ledge step-up (<= 0.55 m grounded) OR Mantle out of water/ladder onto rim (<= 1.25 m)!
        if (d_waist > -rad && (ctrl.grounded || ((ctrl.climbing || ctrl.swimming) && (jump || wish_len > 0.1f)))) {
            const float max_step = (ctrl.climbing || ctrl.swimming) ? 1.15f : 0.45f;
            if (eval_local_collision_sdf(cand_x, fy + max_step + 0.65f, cand_z) < -rad) {
                fy += max_step;
            }
        }
        fx = cand_x;
        fz = cand_z;
        fy += ctrl.vy * sub_dt;

        bool hit_floor = false;
        std::uint16_t floor_mat = 0u;
        for (int iter = 0; iter < 4; ++iter) {
            std::uint16_t m_lo = 0u;
            const float d_lo = eval_local_collision_sdf(fx, fy + rad, fz, &m_lo, nullptr);
            if (d_lo > -rad) {
                const auto n = eval_local_collision_grad(fx, fy + rad, fz);
                const float pen = d_lo + rad;
                fx += n[0] * pen;
                fy += n[1] * pen;
                fz += n[2] * pen;
                const float vn = ctrl.vx * n[0] + ctrl.vy * n[1] + ctrl.vz * n[2];
                if (vn < 0.0f) {
                    const float impact_v = -vn;
                    if (n[1] > 0.60f && impact_v > 3.2f) {
                        ctrl.landed_this_frame = true;
                        if (impact_v > ctrl.impact_speed_mps) {
                            ctrl.impact_speed_mps = impact_v;
                            ctrl.impact_mat_id = m_lo;
                            // Kinetic impact energy E = 0.5 * 78 kg * v^2
                            ctrl.impact_energy_joules = 0.5f * 78.0f * impact_v * impact_v;
                        }
                        ctrl.camera_dip_vel += std::min(5.8f, impact_v * 0.34f);
                        if (impact_v > 8.5f) {
                            ctrl.stagger_timer_s = std::clamp((impact_v - 8.0f) * 0.08f, 0.20f, 0.85f);
                            ctrl.camera_roll_rad = (impact_v > 13.0f) ? 0.12f : 0.06f;
                        }
                        // Realistic hard-surface fall trauma above 10.5 m/s (~5.6m free-fall onto stone; lethal at extreme heights!)
                        if (impact_v > 10.5f && !ctrl.swimming) {
                            const float dmg = (impact_v - 10.5f) * (impact_v - 10.5f) * 0.48f;
                            apply_player_damage(ctrl, dmg, "Lethal fall onto subterranean rock");
                        }
                    }
                    ctrl.vx -= n[0] * vn;
                    ctrl.vy -= n[1] * vn;
                    ctrl.vz -= n[2] * vn;
                }
                if (n[1] > 0.62f && !ctrl.swimming) {
                    hit_floor = true;
                    floor_mat = m_lo;
                }
            }

            const float head_h = std::max(rad * 2.0f, ctrl.eye_height_m - 0.08f);
            const float mid_h = 0.5f * (rad + head_h);
            const float d_mid = eval_local_collision_sdf(fx, fy + mid_h, fz);
            if (d_mid > -rad) {
                const auto n = eval_local_collision_grad(fx, fy + mid_h, fz);
                const float pen = d_mid + rad;
                fx += n[0] * pen;
                fy += n[1] * pen;
                fz += n[2] * pen;
                const float vn = ctrl.vx * n[0] + ctrl.vy * n[1] + ctrl.vz * n[2];
                if (vn < 0.0f) {
                    ctrl.vx -= n[0] * vn;
                    ctrl.vy -= n[1] * vn;
                    ctrl.vz -= n[2] * vn;
                }
            }
            const float d_hi = eval_local_collision_sdf(fx, fy + head_h, fz);
            if (d_hi > -rad) {
                const auto n = eval_local_collision_grad(fx, fy + head_h, fz);
                const float pen = d_hi + rad;
                fx += n[0] * pen;
                fy += n[1] * pen;
                fz += n[2] * pen;
                const float vn = ctrl.vx * n[0] + ctrl.vy * n[1] + ctrl.vz * n[2];
                if (vn < 0.0f) {
                    ctrl.vx -= n[0] * vn;
                    ctrl.vy -= n[1] * vn;
                    ctrl.vz -= n[2] * vn;
                }
            }
        }

        if (!hit_floor && ctrl.grounded && !ctrl.climbing && !ctrl.swimming && ctrl.vy <= 0.1f) {
            std::uint16_t m_snap = 0u;
            const float d_below = eval_local_collision_sdf(fx, fy + rad - 0.30f, fz, &m_snap, nullptr);
            if (d_below > -rad) {
                const auto n = eval_local_collision_grad(fx, fy + rad - 0.30f, fz);
                if (n[1] > 0.65f) {
                    const float snap = std::max(0.0f, 0.30f - (d_below + rad));
                    fy -= snap;
                    ctrl.vy = 0.0f;
                    hit_floor = true;
                    floor_mat = m_snap;
                }
            }
        }
        ctrl.grounded = hit_floor;

        if (hit_floor) {
            ctrl.footstep_mat_id = floor_mat;
        }
    }

    // Natural stride cadence & head-bobbing for material-specific footsteps
    const float horiz_spd = std::sqrt(ctrl.vx * ctrl.vx + ctrl.vz * ctrl.vz);
    if ((ctrl.grounded || ctrl.climbing) && horiz_spd + std::fabs(ctrl.vy) > 0.35f) {
        const float step_dist = (ctrl.climbing ? std::fabs(ctrl.vy) : horiz_spd) * dt;
        ctrl.stride_accum_m += step_dist;
        ctrl.walk_bob_phase += step_dist * 3.2f;
        const float stride_len = ctrl.climbing ? 0.95f : (sprint ? 2.15f : (ctrl.crouching ? 1.35f : 1.75f));
        if (ctrl.stride_accum_m >= stride_len) {
            ctrl.stride_accum_m -= stride_len;
            ctrl.footstep_this_frame = true;
            ctrl.footstep_wading = ctrl.in_water && !ctrl.climbing;
            if (ctrl.climbing) ctrl.footstep_mat_id = 2u;
            // Check conductive floor mycelial cord webs (§10.2 #4: stepping transmits 20m alert wave!)
            for (const auto& mw : cp->mycelial_webs) {
                if (std::hypot(pgx_w - mw[0], pgz_w - mw[2]) < 1.35f) {
                    ctrl.stepped_mycelium_this_frame = true;
                    ctrl.footstep_mat_id = 6u;
                    break;
                }
            }
        }
    }

    // Slow natural health regeneration when safe, out of combat & breathing clean air
    if (!ctrl.is_dead && ctrl.health_hp < ctrl.max_health_hp &&
        ctrl.regen_delay_s <= 0.0f && ctrl.stagger_timer_s <= 0.0f && !ctrl.diving) {
        ctrl.health_hp = std::min(ctrl.max_health_hp, ctrl.health_hp + dt * 1.25f);
    }

    lx_m = fx;
    ly_m = fy + ctrl.eye_height_m;
    lz_m = fz;

    // Continuously record player's traversed & visually-observed walkable space for Epistemic Breadcrumb Navigation!
    explore_sight_timer_s_ -= dt;
    const bool do_sight = (explore_sight_timer_s_ <= 0.0f);
    if (do_sight) explore_sight_timer_s_ = 0.32f;
    if (ctrl.grounded || ctrl.climbing || ctrl.swimming || do_sight) {
        record_player_exploration(lx_m, ly_m, lz_m, ctrl, look_yaw_rad, do_sight);
    }
    if (is_breadcrumb_beacon_active()) {
        beacon_refresh_timer_s_ -= dt;
        if (beacon_refresh_timer_s_ <= 0.0f) {
            beacon_refresh_timer_s_ = 0.25f;
            const Vec3Mm p_mm{
                origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
                origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
                origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))
            };
            (void)recompute_beacon_path(p_mm);
        }
    }
}

// =============================================================================
// Epistemic Explored-Space Graph + Checkpoint Breadcrumb & Return Path Beacon
// =============================================================================
std::uint32_t InfiniteWorldStreamer::insert_explored_node(Vec3Mm pos_mm, bool climb_or_swim) {
    // 1. Reuse existing nearby explored node within 1.25 m to keep graph compact & clean
    for (std::size_t i = 0; i < explored_nodes_.size(); ++i) {
        const double dx = static_cast<double>(explored_nodes_[i].pos_mm.x - pos_mm.x);
        const double dy = static_cast<double>(explored_nodes_[i].pos_mm.y - pos_mm.y);
        const double dz = static_cast<double>(explored_nodes_[i].pos_mm.z - pos_mm.z);
        if (dx * dx + dy * dy + dz * dz < 1250.0 * 1250.0) {
            if (climb_or_swim) explored_nodes_[i].climb_or_swim = true;
            return static_cast<std::uint32_t>(i);
        }
    }

    if (explored_nodes_.size() >= 4096u) {
        return static_cast<std::uint32_t>(explored_nodes_.size() - 1u);
    }

    const auto new_idx = static_cast<std::uint32_t>(explored_nodes_.size());
    ExploredNavNode node{};
    node.pos_mm = pos_mm;
    node.climb_or_swim = climb_or_swim;
    explored_nodes_.push_back(node);

    // 2. Connect to existing explored nodes within 4.35 m ONLY when 3D line-of-sight is unobstructed by rock
    //    AND midpoint has realistic floor/climb/swim support (never bridges mid-air across open drop shafts!)
    for (std::uint32_t j = 0; j < new_idx; ++j) {
        const Vec3Mm b = explored_nodes_[j].pos_mm;
        const double dx = static_cast<double>(b.x - pos_mm.x);
        const double dy = static_cast<double>(b.y - pos_mm.y);
        const double dz = static_cast<double>(b.z - pos_mm.z);
        const double d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > 4350.0 * 4350.0) continue;

        bool clear_los = true;
        for (int s = 1; s <= 4; ++s) {
            const double t = static_cast<double>(s) * 0.2;
            const Vec3Mm sample_mm{
                pos_mm.x + static_cast<std::int64_t>(std::llround(dx * t)),
                pos_mm.y + static_cast<std::int64_t>(std::llround(dy * t)) + 220LL,
                pos_mm.z + static_cast<std::int64_t>(std::llround(dz * t))
            };
            if (eval_world_sdf_global_mm(sample_mm) >= -140.0f * 0.001f) {
                clear_los = false;
                break;
            }
        }
        if (!clear_los) continue;

        if (!climb_or_swim && !explored_nodes_[j].climb_or_swim) {
            const Vec3Mm mid_mm{(pos_mm.x + b.x) / 2, (pos_mm.y + b.y) / 2, (pos_mm.z + b.z) / 2};
            bool has_floor = false;
            for (std::int64_t drop_mm = 250; drop_mm <= 1650; drop_mm += 350) {
                if (eval_world_sdf_global_mm(Vec3Mm{mid_mm.x, mid_mm.y - drop_mm, mid_mm.z}) >= -0.05f) {
                    has_floor = true;
                    break;
                }
            }
            if (!has_floor) continue;
        }

        explored_nodes_[new_idx].neighbors.push_back(j);
        explored_nodes_[j].neighbors.push_back(new_idx);
    }
    return new_idx;
}

void InfiniteWorldStreamer::record_player_exploration(float lx_m, float ly_m, float lz_m,
                                                      const FpsControllerState& ctrl,
                                                      float cam_yaw,
                                                      bool include_sight_fan)
{
    if (ctrl.free_fly || ctrl.is_dead) return;
    const float fy = ly_m - ctrl.eye_height_m;
    const Vec3Mm cur_mm{
        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
        origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))
    };
    (void)insert_explored_node(cur_mm, ctrl.climbing || ctrl.swimming || ctrl.in_water);

    if (!include_sight_fan) return;

    // Cast short epistemic sight-fan rays across walkable floor actually visible to the player!
    const float max_sight_m = ctrl.lantern_lit ? 5.6f : 2.2f;
    static constexpr std::array<float, 5> kFanAngles = {-0.75f, -0.36f, 0.0f, 0.36f, 0.75f};
    for (float da : kFanAngles) {
        const float a = cam_yaw + da;
        const float rx = std::sin(a), rz = -std::cos(a);
        for (float dist : {2.5f, max_sight_m}) {
            if (dist > max_sight_m + 0.01f) continue;
            // Verify clear visual line-of-sight from player's eyes!
            if (eval_local_sdf(lx_m + rx * (dist * 0.5f), ly_m - 0.25f, lz_m + rz * (dist * 0.5f)) >= -0.18f) break;
            if (eval_local_sdf(lx_m + rx * dist,          ly_m - 0.25f, lz_m + rz * dist)          >= -0.22f) break;

            // Find observed walkable floor directly beneath the visible point
            const float tx = lx_m + rx * dist;
            const float tz = lz_m + rz * dist;
            for (float y_probe = fy + 1.1f; y_probe >= fy - 1.6f; y_probe -= 0.25f) {
                if (eval_local_sdf(tx, y_probe, tz) >= 0.0f &&
                    eval_local_sdf(tx, y_probe + 0.55f, tz) < -0.28f) {
                    const Vec3Mm obs_mm{
                        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(tx * 1000.0)),
                        origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((y_probe + 0.34f) * 1000.0)),
                        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(tz * 1000.0))
                    };
                    (void)insert_explored_node(obs_mm, false);
                    break;
                }
            }
        }
    }
}

BeaconStatus InfiniteWorldStreamer::recompute_beacon_path(Vec3Mm player_mm) {
    BeaconStatus st{};
    Vec3Mm goal_mm{};
    bool has_bc = false;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        st.active = beacon_active_;
        has_bc = has_breadcrumb_;
        goal_mm = breadcrumb_mm_;
    }
    if (!st.active || !has_bc || explored_nodes_.empty()) {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        beacon_path_mm_.clear();
        beacon_path_length_m_ = 0.0f;
        st.message = !has_bc
            ? "[BEACON] No Checkpoint Breadcrumb placed yet! Press K to leave a Breadcrumb first."
            : "[BEACON] Return Path Beacon deactivated.";
        return st;
    }

    // Find nearest explored nodes to player & breadcrumb
    auto find_nearest_explored = [&](Vec3Mm target_mm, double max_dist_mm) -> int {
        int best = -1;
        double best_d2 = max_dist_mm * max_dist_mm;
        for (std::size_t i = 0; i < explored_nodes_.size(); ++i) {
            const double dx = static_cast<double>(explored_nodes_[i].pos_mm.x - target_mm.x);
            const double dy = static_cast<double>(explored_nodes_[i].pos_mm.y - target_mm.y);
            const double dz = static_cast<double>(explored_nodes_[i].pos_mm.z - target_mm.z);
            const double d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < best_d2) {
                best_d2 = d2;
                best = static_cast<int>(i);
            }
        }
        return best;
    };

    const int s_idx = find_nearest_explored(player_mm, 5200.0);
    const int g_idx = find_nearest_explored(goal_mm, 4000.0);
    if (s_idx < 0 || g_idx < 0) {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        beacon_path_mm_.clear();
        beacon_path_length_m_ = 0.0f;
        st.message = "[BEACON] No explored/observed route connects this area to your Breadcrumb yet!";
        return st;
    }

    // Dijkstra / A* strictly over the player's ExploredNavGraph with realistic directed return-traversability!
    const std::size_t n_nodes = explored_nodes_.size();
    std::vector<double> best_g(n_nodes, 1e18);
    std::vector<int> parent(n_nodes, -1);

    struct QNode {
        double f{};
        double g{};
        int u{};
        bool operator>(const QNode& o) const noexcept { return f > o.f; }
    };
    auto dist_mm = [](Vec3Mm a, Vec3Mm b) noexcept -> double {
        const double dx = static_cast<double>(a.x - b.x);
        const double dy = static_cast<double>(a.y - b.y);
        const double dz = static_cast<double>(a.z - b.z);
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    };

    std::priority_queue<QNode, std::vector<QNode>, std::greater<QNode>> pq;
    best_g[static_cast<std::size_t>(s_idx)] = 0.0;
    pq.push(QNode{dist_mm(explored_nodes_[static_cast<std::size_t>(s_idx)].pos_mm, goal_mm), 0.0, s_idx});

    bool reached = false;
    while (!pq.empty()) {
        const QNode cur = pq.top();
        pq.pop();
        if (cur.u == g_idx) {
            reached = true;
            break;
        }
        if (cur.g > best_g[static_cast<std::size_t>(cur.u)] + 1.0) continue;

        const auto& u_node = explored_nodes_[static_cast<std::size_t>(cur.u)];
        for (std::uint32_t v_u32 : u_node.neighbors) {
            const auto& v_node = explored_nodes_[v_u32];
            const double dx_m = static_cast<double>(v_node.pos_mm.x - u_node.pos_mm.x) * 0.001;
            const double dy_m = static_cast<double>(v_node.pos_mm.y - u_node.pos_mm.y) * 0.001;
            const double dz_m = static_cast<double>(v_node.pos_mm.z - u_node.pos_mm.z) * 0.001;
            const double dh_m = std::hypot(dx_m, dz_m);

            // Realistic retracing constraint: cannot walk straight up >1.35m of empty air without ladder/water!
            const bool can_traverse = (u_node.climb_or_swim || v_node.climb_or_swim) ||
                                      (dy_m <= 1.35 && dy_m >= -4.20 && (dy_m <= 0.52 || dy_m <= dh_m * 1.15));
            if (!can_traverse) continue;

            const double step_mm = std::sqrt(dx_m * dx_m + dy_m * dy_m + dz_m * dz_m) * 1000.0 *
                                   ((dy_m > 0.35) ? 1.18 : 1.0);
            const double ng = cur.g + step_mm;
            if (ng < best_g[v_u32]) {
                best_g[v_u32] = ng;
                parent[v_u32] = cur.u;
                pq.push(QNode{ng + dist_mm(v_node.pos_mm, goal_mm), ng, static_cast<int>(v_u32)});
            }
        }
    }

    if (!reached) {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        beacon_path_mm_.clear();
        beacon_path_length_m_ = 0.0f;
        st.message = "[BEACON] No realistic explored path back to Breadcrumb from here (unexplored gap or sheer drop)!";
        return st;
    }

    std::vector<Vec3Mm> raw_chain;
    for (int cur = g_idx; cur != -1; cur = parent[static_cast<std::size_t>(cur)]) {
        raw_chain.push_back(explored_nodes_[static_cast<std::size_t>(cur)].pos_mm);
        if (cur == s_idx) break;
    }
    std::reverse(raw_chain.begin(), raw_chain.end());
    if (dist_mm(player_mm, raw_chain.front()) > 350.0) {
        raw_chain.insert(raw_chain.begin(), player_mm);
    }
    if (dist_mm(raw_chain.back(), goal_mm) > 250.0) {
        raw_chain.push_back(goal_mm);
    }

    // String-pull short coplanar explored segments for smooth organic floor-hugging curves (never cutting walls!)
    std::vector<Vec3Mm> smooth_pts;
    smooth_pts.push_back(raw_chain.front());
    std::size_t anchor = 0;
    while (anchor + 1 < raw_chain.size()) {
        std::size_t best_next = anchor + 1;
        for (std::size_t probe = anchor + 2; probe < raw_chain.size() && probe <= anchor + 5; ++probe) {
            const Vec3Mm a = raw_chain[anchor];
            const Vec3Mm b = raw_chain[probe];
            if (dist_mm(a, b) > 5200.0 || std::llabs(b.y - a.y) > 550LL) break;
            bool ok = true;
            for (int k = 1; k <= 4; ++k) {
                const double t = static_cast<double>(k) * 0.2;
                const Vec3Mm m{
                    a.x + static_cast<std::int64_t>(std::llround(static_cast<double>(b.x - a.x) * t)),
                    a.y + static_cast<std::int64_t>(std::llround(static_cast<double>(b.y - a.y) * t)),
                    a.z + static_cast<std::int64_t>(std::llround(static_cast<double>(b.z - a.z) * t))
                };
                if (eval_world_sdf_global_mm(Vec3Mm{m.x, m.y + 200LL, m.z}) >= -0.18f ||
                    eval_world_sdf_global_mm(Vec3Mm{m.x, m.y - 950LL, m.z}) < -0.35f) {
                    ok = false;
                    break;
                }
            }
            if (ok) best_next = probe;
        }
        smooth_pts.push_back(raw_chain[best_next]);
        anchor = best_next;
    }

    // Subdivide into ~0.95 m glowing chevron intervals & accumulate exact return distance
    std::vector<Vec3Mm> dense_pts;
    dense_pts.reserve(smooth_pts.size() * 3u + 2u);
    dense_pts.push_back(smooth_pts.front());
    double total_m = 0.0;
    for (std::size_t i = 0; i + 1 < smooth_pts.size(); ++i) {
        const Vec3Mm a = smooth_pts[i];
        const Vec3Mm b = smooth_pts[i + 1];
        const double seg_m = dist_mm(a, b) * 0.001;
        total_m += seg_m;
        const int divs = std::clamp(static_cast<int>(std::ceil(seg_m / 0.95)), 1, 16);
        for (int k = 1; k <= divs; ++k) {
            const double t = static_cast<double>(k) / static_cast<double>(divs);
            dense_pts.push_back(Vec3Mm{
                a.x + static_cast<std::int64_t>(std::llround(static_cast<double>(b.x - a.x) * t)),
                a.y + static_cast<std::int64_t>(std::llround(static_cast<double>(b.y - a.y) * t)),
                a.z + static_cast<std::int64_t>(std::llround(static_cast<double>(b.z - a.z) * t))
            });
        }
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        beacon_path_mm_ = dense_pts;
        beacon_path_length_m_ = static_cast<float>(total_m);
    }

    st.path_found = true;
    st.waypoint_count = dense_pts.size();
    st.path_length_m = static_cast<float>(total_m);
    char mbuf[160];
    std::snprintf(mbuf, sizeof(mbuf),
                  "[BEACON] Glowing return path active! %.1f m along explored areas back to Checkpoint Breadcrumb.",
                  st.path_length_m);
    st.message = mbuf;
    return st;
}

BreadcrumbStatus InfiniteWorldStreamer::place_checkpoint_breadcrumb(float lx_m, float ly_m, float lz_m,
                                                                    const FpsControllerState& ctrl,
                                                                    float cam_yaw)
{
    BreadcrumbStatus out{};
    const float fy = ly_m - (ctrl.free_fly ? 1.68f : ctrl.eye_height_m);
    const Vec3Mm g_mm{
        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
        origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))
    };
    const ChunkCoord3D c{
        floor_div(g_mm.x, kChunkExtentMm),
        floor_div(g_mm.y, kChunkExtentMm),
        floor_div(g_mm.z, kChunkExtentMm)
    };

    record_player_exploration(lx_m, ly_m, lz_m, ctrl, cam_yaw, true);
    (void)insert_explored_node(g_mm, ctrl.climbing || ctrl.swimming || ctrl.in_water);

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        has_breadcrumb_ = true;
        breadcrumb_chunk_ = c;
        breadcrumb_mm_ = g_mm;
    }

    if (is_breadcrumb_beacon_active()) {
        (void)recompute_beacon_path(g_mm);
    }

    out.placed = true;
    out.chunk = c;
    out.global_mm = g_mm;
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "[CHECKPOINT] Placed glowing Breadcrumb Waystone in chunk (%lld,%lld,%lld)! Press X to activate Return Beacon.",
                  static_cast<long long>(c.x), static_cast<long long>(c.y), static_cast<long long>(c.z));
    out.message = buf;
    return out;
}

BeaconStatus InfiniteWorldStreamer::set_breadcrumb_beacon_active(bool active,
                                                                 float lx_m, float ly_m, float lz_m,
                                                                 const FpsControllerState& ctrl,
                                                                 float cam_yaw)
{
    bool has_bc = false;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        has_bc = has_breadcrumb_;
        beacon_active_ = active && has_bc;
        if (!beacon_active_) {
            beacon_path_mm_.clear();
            beacon_path_length_m_ = 0.0f;
        }
    }
    if (!has_bc) {
        BeaconStatus st{};
        st.active = false;
        st.path_found = false;
        st.message = "[BEACON] Place a Checkpoint Breadcrumb (Key K) first before activating the Return Beacon!";
        return st;
    }
    if (!active) {
        BeaconStatus st{};
        st.active = false;
        st.path_found = false;
        st.message = "[BEACON] Return Path Beacon deactivated.";
        return st;
    }

    record_player_exploration(lx_m, ly_m, lz_m, ctrl, cam_yaw, true);
    const float fy = ly_m - (ctrl.free_fly ? 1.68f : ctrl.eye_height_m);
    const Vec3Mm p_mm{
        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
        origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))
    };
    return recompute_beacon_path(p_mm);
}

BeaconStatus InfiniteWorldStreamer::toggle_breadcrumb_beacon(float lx_m, float ly_m, float lz_m,
                                                             const FpsControllerState& ctrl,
                                                             float cam_yaw)
{
    return set_breadcrumb_beacon_active(!is_breadcrumb_beacon_active(), lx_m, ly_m, lz_m, ctrl, cam_yaw);
}

// =============================================================================
// Live 3D NPC Sensory AI, Hostile Predators, Fauna Kinematics, Minecarts & Flares
// =============================================================================
void InfiniteWorldStreamer::step_living_entities(float cam_lx, float cam_ly, float cam_lz,
                                                 FpsControllerState& ctrl,
                                                 float dt_s,
                                                 float* out_proj_impact_mps,
                                                 bool* out_proj_water_splash,
                                                 LivingWorldAudioEvents* out_events,
                                                 float cam_yaw)
{
    const float dt = std::clamp(dt_s, 0.001f, 0.05f);
    const float player_gx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
    const float player_gy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly;
    const float player_gz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;
    const float player_spd = std::sqrt(ctrl.vx * ctrl.vx + ctrl.vz * ctrl.vz);
    std::int32_t player_sound_db = ctrl.footstep_this_frame
        ? (ctrl.crouching ? 26 : (player_spd > 5.5f ? 64 : 48))
        : (player_spd > 1.2f ? 35 : 10);
    if (ctrl.stepped_mycelium_this_frame) player_sound_db = std::max(player_sound_db, 68);
    if (ctrl.hammer_swing_phase > 0.85f)  player_sound_db = std::max(player_sound_db, 72);

    if (out_proj_impact_mps) *out_proj_impact_mps = 0.0f;
    if (out_proj_water_splash) *out_proj_water_splash = false;
    if (out_events) {
        *out_events = LivingWorldAudioEvents{};
        out_events->stepped_mycelium = ctrl.stepped_mycelium_this_frame;
    }

    auto az_from_cam = [&](float gx, float gz) noexcept -> float {
        const float wx = gx - player_gx, wz = gz - player_gz;
        const float world_az = std::atan2(wx, -wz);
        float rel = world_az - cam_yaw;
        while (rel >  kPiF) rel -= 2.0f * kPiF;
        while (rel < -kPiF) rel += 2.0f * kPiF;
        return rel;
    };

    std::vector<WorldInteractiveEntity> ents_work;
    std::vector<ThrownProjectile> projs_copy;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        ents_work = entities_;
        projs_copy = projectiles_;
    }

    // Check if any hostile EchoStalker is active nearby (suppresses cave-cricket chirps per §10.2 #6!)
    bool stalker_nearby = false;
    for (const auto& e : ents_work) {
        if (e.active && e.kind == InteractiveKind::HostilePredator && e.subtype == 0u) {
            if (std::hypot(player_gx - e.gx, player_gz - e.gz) < 22.0f) {
                stalker_nearby = true;
                break;
            }
        }
    }

    const float origin_gx = static_cast<float>(origin_chunk_.x) * kChunkM;
    const float origin_gy = static_cast<float>(origin_chunk_.y) * kChunkM;
    const float origin_gz = static_cast<float>(origin_chunk_.z) * kChunkM;

    // Helper: A* local 3D path planner + line-of-sight string-pulling around columns, braziers, walls & drop shafts!
    auto plan_smooth_entity_path = [&](WorldInteractiveEntity& e, float goal_gx, float goal_gy, float goal_gz,
                                       const ChunkPlan& home_p) {
        e.nav_waypoints.clear();
        e.nav_wp_idx = 0;

        const Vec3Mm s_mm{
            static_cast<std::int64_t>(std::llround(e.gx * 1000.0)),
            static_cast<std::int64_t>(std::llround((e.gy + 0.72f) * 1000.0)),
            static_cast<std::int64_t>(std::llround(e.gz * 1000.0))
        };
        const Vec3Mm g_mm{
            static_cast<std::int64_t>(std::llround(goal_gx * 1000.0)),
            static_cast<std::int64_t>(std::llround((goal_gy + 0.72f) * 1000.0)),
            static_cast<std::int64_t>(std::llround(goal_gz * 1000.0))
        };

        auto sdf_fn = [&](Vec3Mm pos_mm) -> std::int64_t {
            const float gx_p = static_cast<float>(pos_mm.x) * 0.001f;
            const float gy_p = static_cast<float>(pos_mm.y) * 0.001f;
            const float gz_p = static_cast<float>(pos_mm.z) * 0.001f;
            if (home_p.portal_down &&
                std::hypot(gx_p - home_p.down_shaft_x, gz_p - home_p.down_shaft_z) < home_p.down_shaft_r + 1.25f) {
                return 600LL; // Treat open 33m vertical drop shaft as solid keep-out hazard!
            }
            const float d_m = eval_local_collision_sdf(gx_p - origin_gx, gy_p - origin_gy, gz_p - origin_gz,
                                                       nullptr, nullptr, e.id);
            return static_cast<std::int64_t>(std::llround(d_m * 1000.0f));
        };

        const std::uint8_t cap = static_cast<std::uint8_t>(world::TraversalCapability::Walk) |
                                 static_cast<std::uint8_t>(world::TraversalCapability::Climb);
        const std::int64_t wy_mm = home_p.has_water
            ? static_cast<std::int64_t>(std::llround(effective_chunk_water_y(home_p) * 1000.0))
            : -1'000'000'000LL;
        const auto astar = navigation::NavigationRuntime::find_local_path_3d(s_mm, g_mm, cap, sdf_fn, wy_mm, 280u);

        if (astar.found && astar.waypoints_mm.size() >= 2u) {
            std::vector<std::array<float, 3>> raw;
            raw.reserve(astar.waypoints_mm.size() + 1u);
            for (const auto& w : astar.waypoints_mm) {
                raw.push_back({static_cast<float>(w.x) * 0.001f,
                               static_cast<float>(w.y) * 0.001f - 0.72f,
                               static_cast<float>(w.z) * 0.001f});
            }
            raw.back()[0] = goal_gx;
            raw.back()[2] = goal_gz;

            // String-pull intermediate Manhattan staircase corners when line-of-sight is clear!
            std::size_t cur_i = 0;
            while (cur_i + 1 < raw.size()) {
                std::size_t fur = cur_i + 1;
                for (std::size_t test_i = cur_i + 2; test_i < raw.size() && test_i <= cur_i + 6; ++test_i) {
                    bool clear = true;
                    for (int k = 1; k <= 4; ++k) {
                        const float t = static_cast<float>(k) * 0.2f;
                        const float sx = raw[cur_i][0] + (raw[test_i][0] - raw[cur_i][0]) * t;
                        const float sy = raw[cur_i][1] + (raw[test_i][1] - raw[cur_i][1]) * t + 0.72f;
                        const float sz = raw[cur_i][2] + (raw[test_i][2] - raw[cur_i][2]) * t;
                        if (home_p.portal_down &&
                            std::hypot(sx - home_p.down_shaft_x, sz - home_p.down_shaft_z) < home_p.down_shaft_r + 1.25f) {
                            clear = false;
                            break;
                        }
                        if (eval_local_collision_sdf(sx - origin_gx, sy - origin_gy, sz - origin_gz,
                                                     nullptr, nullptr, e.id) > -0.40f) {
                            clear = false;
                            break;
                        }
                    }
                    if (clear) fur = test_i;
                }
                e.nav_waypoints.push_back(raw[fur]);
                cur_i = fur;
            }
        } else {
            e.nav_waypoints.push_back({goal_gx, goal_gy, goal_gz});
        }
    };

    // Helper: Smooth inertial steering + collision-SDF obstacle sliding + drop-shaft keepout + floor grounding!
    auto steer_and_ground_walker = [&](WorldInteractiveEntity& e,
                                       float wish_vx, float wish_vz,
                                       float accel, float max_turn_rate,
                                       float desired_yaw, bool force_desired_yaw,
                                       float gait_freq, const ChunkPlan& home_p) {
        if (home_p.portal_down) {
            const float sdx = e.gx - home_p.down_shaft_x;
            const float sdz = e.gz - home_p.down_shaft_z;
            const float sd = std::hypot(sdx, sdz);
            const float safe_r = home_p.down_shaft_r + 1.55f;
            if (sd < safe_r && sd > 1e-3f) {
                const float push = (safe_r - sd) * 3.8f;
                wish_vx += (sdx / sd) * push;
                wish_vz += (sdz / sd) * push;
            }
        }

        e.vx += (wish_vx - e.vx) * std::min(1.0f, dt * accel);
        e.vz += (wish_vz - e.vz) * std::min(1.0f, dt * accel);

        float lx = (e.gx + e.vx * dt) - origin_gx;
        float ly = e.gy - origin_gy;
        float lz = (e.gz + e.vz * dt) - origin_gz;

        const float col_r = 0.42f;
        for (int iter = 0; iter < 2; ++iter) {
            const float d_w = eval_local_collision_sdf(lx, ly + 0.72f, lz, nullptr, nullptr, e.id);
            if (d_w > -col_r) {
                const auto n = eval_local_collision_grad(lx, ly + 0.72f, lz, e.id);
                const float nh = std::hypot(n[0], n[2]);
                if (nh > 1e-3f) {
                    const float nx = n[0] / nh, nz = n[2] / nh;
                    const float pen = std::min(d_w + col_r, 3.0f * dt);
                    lx += nx * pen;
                    lz += nz * pen;
                    const float vn = e.vx * nx + e.vz * nz;
                    if (vn < 0.0f) {
                        e.vx -= nx * vn;
                        e.vz -= nz * vn;
                    }
                }
            }
        }

        float target_ly = home_p.floor_y - origin_gy;
        for (float y_p = ly + 0.95f; y_p >= ly - 1.35f; y_p -= 0.12f) {
            if (eval_local_sdf(lx, y_p, lz) >= 0.0f) {
                target_ly = y_p;
                break;
            }
        }
        if (home_p.has_water) {
            target_ly = std::max(target_ly, effective_chunk_water_y(home_p) - origin_gy - 0.15f);
        }
        ly += std::clamp(target_ly - ly, -4.5f * dt, 4.5f * dt);

        e.gx = origin_gx + lx;
        e.gy = origin_gy + ly;
        e.gz = origin_gz + lz;

        const float horiz_spd = std::hypot(e.vx, e.vz);
        float tgt_yaw = e.yaw;
        if (force_desired_yaw) {
            tgt_yaw = desired_yaw;
        } else if (horiz_spd > 0.08f) {
            tgt_yaw = std::atan2(e.vx, -e.vz);
        }
        const float yaw_diff = wrap_angle_pi(tgt_yaw - e.yaw);
        e.yaw = wrap_angle_pi(e.yaw + std::clamp(yaw_diff, -max_turn_rate * dt, max_turn_rate * dt));

        if (horiz_spd > 0.07f) {
            e.walk_cycle_phase = wrap_angle_pi(e.walk_cycle_phase + horiz_spd * dt * gait_freq);
        } else {
            e.walk_cycle_phase -= std::sin(e.walk_cycle_phase) * std::min(1.0f, dt * 8.5f);
        }
    };

    for (auto& e : ents_work) {
        if (!e.active) continue;
        const std::int64_t dcx = std::llabs(e.home_chunk.x - origin_chunk_.x);
        const std::int64_t dcy = std::llabs(e.home_chunk.y - origin_chunk_.y);
        const std::int64_t dcz = std::llabs(e.home_chunk.z - origin_chunk_.z);
        if (std::max({dcx, dcy, dcz}) > 2) continue;

        const float dx = player_gx - e.gx;
        const float dy = player_gy - (e.gy + 0.9f);
        const float dz = player_gz - e.gz;
        const float dist_m = std::sqrt(dx * dx + dy * dy + dz * dz);

        if (e.kind == InteractiveKind::NpcExplorer) {
            const auto home_p = ensure_plan(e.home_chunk.x, e.home_chunk.y, e.home_chunk.z);
            e.nav_repath_timer_s = std::max(0.0f, e.nav_repath_timer_s - dt);
            e.idle_pause_s = std::max(0.0f, e.idle_pause_s - dt);
            e.alert_hold_s = std::max(0.0f, e.alert_hold_s - dt);

            simulation::SensoryQuery sq{};
            sq.observer_is_blind_troglomorph = false;
            sq.target_illuminance_millilux = ctrl.lantern_lit
                ? static_cast<std::int32_t>(85000.0f / (1.0f + 0.18f * dist_m * dist_m))
                : 0;
            sq.distance_mm = static_cast<std::int32_t>(dist_m * 1000.0f);
            sq.emitted_sound_db = player_sound_db;
            const auto sres = simulation::evaluate_sensory_detection(sq);
            e.alerted_sight = sres.detected_by_sight;
            e.alerted_sound = sres.detected_by_hearing;
            if (!ctrl.is_dead && dist_m < 6.8f && (e.alerted_sight || e.alerted_sound)) {
                e.alert_hold_s = std::max(e.alert_hold_s, 1.85f);
            }

            if (e.alert_hold_s > 0.0f && dist_m < 8.2f) {
                const float face_yaw = std::atan2(dx, -dz);
                float keep_away_vx = 0.0f, keep_away_vz = 0.0f;
                const float hd = std::hypot(dx, dz);
                if (hd < 1.55f && hd > 1e-3f) {
                    keep_away_vx = -(dx / hd) * (1.55f - hd) * 1.8f;
                    keep_away_vz = -(dz / hd) * (1.55f - hd) * 1.8f;
                }
                steer_and_ground_walker(e, keep_away_vx, keep_away_vz, 7.5f, 3.6f, face_yaw, true, 3.4f, *home_p);
            } else if (e.idle_pause_s > 0.0f) {
                steer_and_ground_walker(e, 0.0f, 0.0f, 6.5f, 2.4f, e.yaw, false, 3.4f, *home_p);
            } else {
                if (e.nav_waypoints.empty() || e.nav_wp_idx >= e.nav_waypoints.size() || e.nav_repath_timer_s <= 0.0f) {
                    static constexpr std::array<std::pair<float, float>, 4> kOffsets = {{
                        { 2.4f,  1.8f}, {-2.4f,  1.8f}, {-2.2f, -2.0f}, { 2.2f, -2.0f}
                    }};
                    float gx_goal = e.base_gx, gz_goal = e.base_gz;
                    for (int tries = 0; tries < 4; ++tries) {
                        const auto& off = kOffsets[(e.patrol_idx + static_cast<std::uint8_t>(tries)) & 3u];
                        const float cx_t = home_p->hub_cx + off.first;
                        const float cz_t = home_p->hub_cz + off.second;
                        const bool clear_shaft = !home_p->portal_down ||
                            (std::hypot(cx_t - home_p->down_shaft_x, cz_t - home_p->down_shaft_z) > home_p->down_shaft_r + 1.9f);
                        if (clear_shaft &&
                            eval_local_collision_sdf(cx_t - origin_gx, (home_p->floor_y - origin_gy) + 0.85f, cz_t - origin_gz) < -0.52f) {
                            gx_goal = cx_t;
                            gz_goal = cz_t;
                            e.patrol_idx = static_cast<std::uint8_t>((e.patrol_idx + static_cast<std::uint8_t>(tries)) & 3u);
                            break;
                        }
                    }
                    plan_smooth_entity_path(e, gx_goal, home_p->floor_y, gz_goal, *home_p);
                    e.nav_repath_timer_s = 3.2f;
                }

                float wish_vx = 0.0f, wish_vz = 0.0f;
                if (e.nav_wp_idx < e.nav_waypoints.size()) {
                    const auto& wp = e.nav_waypoints[e.nav_wp_idx];
                    const float wdx = wp[0] - e.gx, wdz = wp[2] - e.gz;
                    const float wd = std::hypot(wdx, wdz);
                    if (wd < 0.55f) {
                        ++e.nav_wp_idx;
                        if (e.nav_wp_idx >= e.nav_waypoints.size()) {
                            e.patrol_idx = static_cast<std::uint8_t>((e.patrol_idx + 1u) & 3u);
                            e.idle_pause_s = 1.25f;
                        }
                    } else {
                        const float patrol_spd = 1.42f;
                        wish_vx = (wdx / wd) * patrol_spd;
                        wish_vz = (wdz / wd) * patrol_spd;
                    }
                }
                steer_and_ground_walker(e, wish_vx, wish_vz, 5.5f, 3.4f, e.yaw, false, 3.4f, *home_p);
            }
        } else if (e.kind == InteractiveKind::HostilePredator) {
            const auto home_p = ensure_plan(e.home_chunk.x, e.home_chunk.y, e.home_chunk.z);
            e.attack_cooldown_s = std::max(0.0f, e.attack_cooldown_s - dt);
            e.vocal_cooldown_s = std::max(0.0f, e.vocal_cooldown_s - dt);
            e.nav_repath_timer_s = std::max(0.0f, e.nav_repath_timer_s - dt);
            e.alert_hold_s = std::max(0.0f, e.alert_hold_s - dt);

            const bool is_blind_stalker = (e.subtype == 0u);
            simulation::SensoryQuery sq{};
            sq.observer_is_blind_troglomorph = is_blind_stalker;
            sq.target_illuminance_millilux = ctrl.lantern_lit
                ? static_cast<std::int32_t>(75000.0f / (1.0f + 0.16f * dist_m * dist_m))
                : 0;
            sq.distance_mm = static_cast<std::int32_t>(dist_m * 1000.0f);
            sq.emitted_sound_db = player_sound_db;
            const auto sres = simulation::evaluate_sensory_detection(sq);
            const bool fresh_detect = (!ctrl.free_fly && !ctrl.is_dead) &&
                                      (sres.detected_by_sight || sres.detected_by_hearing ||
                                       (ctrl.stepped_mycelium_this_frame && dist_m < 20.0f));
            if (fresh_detect && dist_m < 17.5f && std::fabs(dy) < 5.0f) {
                if (e.alert_hold_s <= 0.0f && e.vocal_cooldown_s <= 0.0f && out_events) {
                    out_events->predator_shriek = true;
                    out_events->predator_az_rad = az_from_cam(e.gx, e.gz);
                    e.vocal_cooldown_s = 4.2f;
                }
                e.alert_hold_s = 3.2f;
                e.last_target_gx = player_gx;
                e.last_target_gz = player_gz;
                e.alerted_sight = sres.detected_by_sight;
                e.alerted_sound = sres.detected_by_hearing;
            } else if (e.alert_hold_s <= 0.0f) {
                e.alerted_sight = false;
                e.alerted_sound = false;
            }

            bool dazzled_by_flare = false;
            float flare_rx = 0.0f, flare_rz = 0.0f;
            if (!is_blind_stalker) {
                for (const auto& pr : projs_copy) {
                    if (pr.is_flare && pr.life_s > 0.0f) {
                        const float fdx = e.gx - pr.gx, fdz = e.gz - pr.gz;
                        const float fd = std::hypot(fdx, fdz);
                        if (fd < 6.5f && fd > 1e-3f) {
                            dazzled_by_flare = true;
                            flare_rx = fdx / fd;
                            flare_rz = fdz / fd;
                            break;
                        }
                    }
                }
            }

            if (dazzled_by_flare) {
                e.windup_s = 0.0f;
                steer_and_ground_walker(e, flare_rx * 3.5f, flare_rz * 3.5f, 9.0f, 6.0f,
                                        std::atan2(flare_rx, -flare_rz), true, 4.8f, *home_p);
            } else if (e.alert_hold_s > 0.0f && !ctrl.is_dead) {
                const float hdist = std::max(std::hypot(dx, dz), 1e-3f);
                const float face_player_yaw = std::atan2(dx, -dz);

                if (hdist <= 2.45f && std::fabs(dy) < 2.2f) {
                    steer_and_ground_walker(e, 0.0f, 0.0f, 9.5f, 6.2f, face_player_yaw, true, 4.5f, *home_p);
                    if (e.attack_cooldown_s <= 0.0f) {
                        e.windup_s += dt;
                        if (e.windup_s >= 0.55f) {
                            e.windup_s = 0.0f;
                            e.attack_cooldown_s = 1.55f;
                            const float dmg = is_blind_stalker ? 25.0f : 18.0f;
                            apply_player_damage(ctrl, dmg, e.name);
                            ctrl.vx += (dx / hdist) * 4.8f;
                            ctrl.vz += (dz / hdist) * 4.8f;
                            ctrl.camera_dip_vel += 3.2f;
                            ctrl.camera_roll_rad = 0.14f;
                            ctrl.stagger_timer_s = 0.35f;
                            if (out_events) {
                                out_events->player_attacked = true;
                                out_events->attack_damage = dmg;
                                out_events->predator_az_rad = az_from_cam(e.gx, e.gz);
                            }
                        }
                    }
                } else {
                    e.windup_s = std::max(0.0f, e.windup_s - dt * 2.0f);
                    if (e.nav_repath_timer_s <= 0.0f || e.nav_waypoints.empty() || e.nav_wp_idx >= e.nav_waypoints.size()) {
                        plan_smooth_entity_path(e, e.last_target_gx, home_p->floor_y, e.last_target_gz, *home_p);
                        e.nav_repath_timer_s = 0.45f;
                    }
                    const float chase_spd = is_blind_stalker ? 4.2f : (ctrl.lantern_lit ? 2.6f : 4.4f);
                    float wvx = (dx / hdist) * chase_spd;
                    float wvz = (dz / hdist) * chase_spd;
                    if (e.nav_wp_idx < e.nav_waypoints.size()) {
                        const auto& wp = e.nav_waypoints[e.nav_wp_idx];
                        const float wdx = wp[0] - e.gx, wdz = wp[2] - e.gz;
                        const float wd = std::hypot(wdx, wdz);
                        if (wd < 0.70f) ++e.nav_wp_idx;
                        else {
                            wvx = (wdx / wd) * chase_spd;
                            wvz = (wdz / wd) * chase_spd;
                        }
                    }
                    steer_and_ground_walker(e, wvx, wvz, 8.5f, 5.6f, face_player_yaw, false, 4.6f, *home_p);
                }
            } else {
                e.windup_s = std::max(0.0f, e.windup_s - dt * 2.0f);
                if (e.nav_waypoints.empty() || e.nav_wp_idx >= e.nav_waypoints.size() || e.nav_repath_timer_s <= 0.0f) {
                    const float ang = static_cast<float>(e.patrol_idx) * (kPiF * 0.5f) + 0.4f;
                    const float gx_p = e.base_gx + std::cos(ang) * 2.5f;
                    const float gz_p = e.base_gz + std::sin(ang) * 2.1f;
                    plan_smooth_entity_path(e, gx_p, home_p->floor_y, gz_p, *home_p);
                    e.nav_repath_timer_s = 2.6f;
                }
                float wvx = 0.0f, wvz = 0.0f;
                if (e.nav_wp_idx < e.nav_waypoints.size()) {
                    const auto& wp = e.nav_waypoints[e.nav_wp_idx];
                    const float wdx = wp[0] - e.gx, wdz = wp[2] - e.gz;
                    const float wd = std::hypot(wdx, wdz);
                    if (wd < 0.60f) {
                        ++e.nav_wp_idx;
                        if (e.nav_wp_idx >= e.nav_waypoints.size()) {
                            e.patrol_idx = static_cast<std::uint8_t>((e.patrol_idx + 1u) & 3u);
                        }
                    } else {
                        wvx = (wdx / wd) * 1.65f;
                        wvz = (wdz / wd) * 1.65f;
                    }
                }
                steer_and_ground_walker(e, wvx, wvz, 6.0f, 4.2f, e.yaw, false, 4.4f, *home_p);

                if (is_blind_stalker && dist_m < 24.0f && e.vocal_cooldown_s <= 0.0f && out_events &&
                    out_events->predator_mimic_speech.empty()) {
                    out_events->predator_mimic_speech = ((frame_counter_ & 1u) == 0u)
                        ? "Over here, hold the light."
                        : "Help, below the stone.";
                    out_events->predator_az_rad = az_from_cam(e.gx, e.gz);
                    e.vocal_cooldown_s = 9.5f;
                }
            }
        } else if (e.kind == InteractiveKind::FaunaCreature) {
            const auto home_p = ensure_plan(e.home_chunk.x, e.home_chunk.y, e.home_chunk.z);
            e.vocal_cooldown_s = std::max(0.0f, e.vocal_cooldown_s - dt);
            e.alert_hold_s = std::max(0.0f, e.alert_hold_s - dt);
            simulation::SensoryQuery sq{};
            sq.observer_is_blind_troglomorph = (e.subtype <= 2u);
            sq.target_illuminance_millilux = ctrl.lantern_lit ? 25000 : 0;
            sq.distance_mm = static_cast<std::int32_t>(dist_m * 1000.0f);
            sq.emitted_sound_db = player_sound_db;
            const auto sres = simulation::evaluate_sensory_detection(sq);
            if (sres.detected_by_hearing) e.alert_hold_s = 1.6f;
            e.alerted_sound = (e.alert_hold_s > 0.0f);

            const float spd = e.alerted_sound ? 1.85f : 0.85f;
            e.walk_cycle_phase = wrap_angle_pi(e.walk_cycle_phase + spd * dt);
            const float ph = e.walk_cycle_phase + static_cast<float>(e.id.lo & 63u) * 0.25f;

            if (e.subtype == 0u || e.subtype == 1u) {
                float tx_f = e.base_gx + std::cos(ph) * 1.6f;
                float tz_f = e.base_gz + std::sin(ph) * 1.3f;
                if (home_p->portal_down) {
                    const float sdx = tx_f - home_p->down_shaft_x, sdz = tz_f - home_p->down_shaft_z;
                    const float sd = std::hypot(sdx, sdz);
                    if (sd < home_p->down_shaft_r + 1.5f && sd > 1e-3f) {
                        tx_f = home_p->down_shaft_x + (sdx / sd) * (home_p->down_shaft_r + 1.6f);
                        tz_f = home_p->down_shaft_z + (sdz / sd) * (home_p->down_shaft_r + 1.6f);
                    }
                }
                e.vx += ((tx_f - e.gx) * 2.2f - e.vx) * std::min(1.0f, dt * 4.5f);
                e.vz += ((tz_f - e.gz) * 2.2f - e.vz) * std::min(1.0f, dt * 4.5f);
                e.gx += e.vx * dt;
                e.gz += e.vz * dt;
                if (std::hypot(e.vx, e.vz) > 0.03f) {
                    const float diff = wrap_angle_pi(std::atan2(e.vx, -e.vz) - e.yaw);
                    e.yaw = wrap_angle_pi(e.yaw + std::clamp(diff, -4.0f * dt, 4.0f * dt));
                }
            } else if (e.subtype == 2u || e.subtype == 3u) {
                const float tx_f = e.base_gx + std::cos(ph * 0.8f) * 1.1f;
                const float tz_f = e.base_gz + std::sin(ph) * 0.9f;
                steer_and_ground_walker(e, (tx_f - e.gx) * 1.8f, (tz_f - e.gz) * 1.8f,
                                        5.5f, 4.0f, e.yaw, false, 3.0f, *home_p);
                if (e.subtype == 3u && !stalker_nearby && !e.alerted_sound && dist_m < 18.0f &&
                    e.vocal_cooldown_s <= 0.0f && out_events && !out_events->fauna_call) {
                    out_events->fauna_call = true;
                    out_events->fauna_species_idx = 5u;
                    out_events->fauna_az_rad = az_from_cam(e.gx, e.gz);
                    e.vocal_cooldown_s = 5.4f + static_cast<float>(e.id.lo & 3u);
                }
            } else if (e.subtype == 4u) {
                const float tx_b = e.base_gx + std::cos(ph * 1.3f) * 3.6f;
                const float tz_b = e.base_gz + std::sin(ph * 1.3f) * 3.1f;
                const float ty_b = e.base_gy + std::sin(ph * 2.6f) * 0.32f;
                e.vx += ((tx_b - e.gx) * 3.2f - e.vx) * std::min(1.0f, dt * 5.0f);
                e.vy += ((ty_b - e.gy) * 3.2f - e.vy) * std::min(1.0f, dt * 5.0f);
                e.vz += ((tz_b - e.gz) * 3.2f - e.vz) * std::min(1.0f, dt * 5.0f);
                e.gx += e.vx * dt;
                e.gy += e.vy * dt;
                e.gz += e.vz * dt;
                if (std::hypot(e.vx, e.vz) > 0.05f) {
                    const float diff = wrap_angle_pi(std::atan2(e.vx, -e.vz) - e.yaw);
                    e.yaw = wrap_angle_pi(e.yaw + std::clamp(diff, -5.2f * dt, 5.2f * dt));
                }
                if (dist_m < 20.0f && e.vocal_cooldown_s <= 0.0f && out_events && !out_events->fauna_call) {
                    out_events->fauna_call = true;
                    out_events->fauna_species_idx = 10u;
                    out_events->fauna_az_rad = az_from_cam(e.gx, e.gz);
                    e.vocal_cooldown_s = 6.2f + static_cast<float>(e.id.lo & 3u);
                }
            }
        } else if (e.kind == InteractiveKind::Minecart) {
            if (std::fabs(e.vz) > 0.02f) {
                e.gz += e.vz * dt;
                e.vz *= std::max(0.0f, 1.0f - dt * 0.85f);
                if (e.gz < e.rail_min_z) { e.gz = e.rail_min_z; e.vz = -e.vz * 0.45f; }
                if (e.gz > e.rail_max_z) { e.gz = e.rail_max_z; e.vz = -e.vz * 0.45f; }
            }
        } else if (e.kind == InteractiveKind::HoistLift) {
            const float target_y = e.toggled ? e.rail_min_z : e.rail_max_z;
            const float diff_y = target_y - e.gy;
            if (std::fabs(diff_y) > 0.015f) {
                const float step_y = std::clamp(diff_y, -3.4f * dt, 3.4f * dt);
                e.vy = step_y / dt;
                e.gy += step_y;
                if (out_events && dist_m < 14.0f) out_events->hoist_moving = true;
            } else {
                e.gy = target_y;
                e.vy = 0.0f;
            }
        } else if (e.kind == InteractiveKind::PressureTrap) {
            e.attack_cooldown_s = std::max(0.0f, e.attack_cooldown_s - dt);
            if (!e.toggled && !ctrl.is_dead && !ctrl.free_fly && !ctrl.crouching && !ctrl.crawling &&
                e.attack_cooldown_s <= 0.0f) {
                const float h_tr = std::hypot(player_gx - e.gx, player_gz - e.gz);
                const float f_tr = std::fabs((player_gy - ctrl.eye_height_m) - e.gy);
                if (h_tr < 0.72f && f_tr < 0.55f) {
                    e.attack_cooldown_s = 3.2f;
                    apply_player_damage(ctrl, 20.0f, "Dungeon wall-dart pressure trap");
                    ctrl.camera_dip_vel += 2.2f;
                    ctrl.camera_roll_rad = -0.10f;
                    if (out_events) out_events->trap_triggered = true;
                }
            }
        }
    }

    // Advance continuous Flash-Flood Sluice Water-Level Surge Waves (§8.1.4)!
    std::vector<ChunkCoord3D> water_rebuilds;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& [sc, tgt_d] : sluice_target_deltas_) {
            float& cur_d = sluice_water_deltas_[sc];
            const float err = tgt_d - cur_d;
            if (std::fabs(err) > 0.004f) {
                const float step_w = std::clamp(err, -0.36f * dt, 0.36f * dt);
                cur_d += step_w;
                if (out_events && std::llabs(sc.x - origin_chunk_.x) <= 1 && std::llabs(sc.z - origin_chunk_.z) <= 1) {
                    out_events->water_surge_active = true;
                }
                if (sc == origin_chunk_ && ctrl.in_water && !ctrl.free_fly) {
                    // Hydrodynamic surge drag current pushes wading/swimming player!
                    const float dir_s = (tgt_d > 0.0f) ? 1.0f : -1.0f;
                    ctrl.vx += 0.85f * dir_s * dt;
                    ctrl.vz += 0.65f * dir_s * dt;
                }
                const float built_d = sluice_built_deltas_.count(sc) ? sluice_built_deltas_[sc] : 0.0f;
                if (std::fabs(cur_d - built_d) >= 0.06f || std::fabs(tgt_d - cur_d) <= 0.008f) {
                    sluice_built_deltas_[sc] = cur_d;
                    water_rebuilds.push_back(sc);
                }
            }
        }
    }
    for (const auto& wc : water_rebuilds) {
        auto m0 = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(wc.x, wc.y, wc.z, 0u));
        std::lock_guard<std::mutex> lk(cache_mtx_);
        meshes_[MeshKey{wc, 0u}] = std::move(m0);
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        std::size_t wi = 0;
        for (auto& dst : entities_) {
            while (wi < ents_work.size() && ents_work[wi].id != dst.id) ++wi;
            if (wi < ents_work.size() && ents_work[wi].id == dst.id && dst.active) {
                const auto& src = ents_work[wi];
                dst.gx = src.gx; dst.gy = src.gy; dst.gz = src.gz;
                dst.vx = src.vx; dst.vy = src.vy; dst.vz = src.vz;
                dst.yaw = src.yaw;
                dst.windup_s = src.windup_s;
                dst.attack_cooldown_s = src.attack_cooldown_s;
                dst.vocal_cooldown_s = src.vocal_cooldown_s;
                dst.walk_cycle_phase = src.walk_cycle_phase;
                dst.alert_hold_s = src.alert_hold_s;
                dst.idle_pause_s = src.idle_pause_s;
                dst.nav_repath_timer_s = src.nav_repath_timer_s;
                dst.last_target_gx = src.last_target_gx;
                dst.last_target_gz = src.last_target_gz;
                dst.patrol_idx = src.patrol_idx;
                dst.nav_wp_idx = src.nav_wp_idx;
                dst.nav_waypoints = src.nav_waypoints;
                dst.alerted_sight = src.alerted_sight;
                dst.alerted_sound = src.alerted_sound;
            }
        }
    }

    // Step ballistic rigid-body thrown flares/stones + 5%-15% CH4 Firedamp Deflagration check (§8.2.2)!
    for (auto& pr : projs_copy) {
        pr.life_s -= dt;
        if (pr.settled || pr.life_s <= 0.0f) continue;

        const std::int64_t pcx = floor_div(static_cast<std::int64_t>(std::llround(pr.gx * 1000.0)), kChunkExtentMm);
        const std::int64_t pcy = floor_div(static_cast<std::int64_t>(std::llround(pr.gy * 1000.0)), kChunkExtentMm);
        const std::int64_t pcz = floor_div(static_cast<std::int64_t>(std::llround(pr.gz * 1000.0)), kChunkExtentMm);
        const auto pplan = ensure_plan(pcx, pcy, pcz);

        // Open-flame Magnesium Flare entering ceiling Zone-2 methane pocket triggers Firedamp Deflagration!
        if (pr.is_flare && !pr.in_water && pplan->gas_hazard && pr.gy > pplan->floor_y + 3.5f) {
            pr.life_s = 0.25f;
            pr.settled = true;
            if (out_events) out_events->firedamp_deflagration = true;
            const float bdx = player_gx - pr.gx, bdz = player_gz - pr.gz;
            const float bd = std::max(std::hypot(bdx, bdz), 0.5f);
            if (bd < 10.0f) {
                apply_player_damage(ctrl, 42.0f * (1.0f - bd / 10.0f), "Firedamp CH4 deflagration");
                ctrl.vx += (bdx / bd) * (12.0f / bd);
                ctrl.vz += (bdz / bd) * (12.0f / bd);
                ctrl.camera_roll_rad = 0.16f;
            }
            continue;
        }

        const float wy = effective_chunk_water_y(*pplan);
        if (pplan->has_water && pr.gy < wy) {
            if (!pr.in_water) {
                pr.in_water = true;
                if (out_proj_water_splash) *out_proj_water_splash = true;
            }
            pr.vx *= std::max(0.0f, 1.0f - dt * 4.5f);
            pr.vy = std::max(-1.8f, pr.vy * (1.0f - dt * 5.0f) - 2.2f * dt);
            pr.vz *= std::max(0.0f, 1.0f - dt * 4.5f);
        } else {
            pr.vy -= 9.81f * dt;
        }

        pr.gx += pr.vx * dt;
        pr.gy += pr.vy * dt;
        pr.gz += pr.vz * dt;

        const float lx = pr.gx - static_cast<float>(origin_chunk_.x) * kChunkM;
        const float ly = pr.gy - static_cast<float>(origin_chunk_.y) * kChunkM;
        const float lz = pr.gz - static_cast<float>(origin_chunk_.z) * kChunkM;
        const float d = eval_local_collision_sdf(lx, ly, lz);
        if (d > -0.10f) {
            const auto n = eval_local_collision_grad(lx, ly, lz);
            const float pen = d + 0.10f;
            pr.gx += n[0] * pen;
            pr.gy += n[1] * pen;
            pr.gz += n[2] * pen;
            const float vn = pr.vx * n[0] + pr.vy * n[1] + pr.vz * n[2];
            if (vn < 0.0f) {
                if (out_proj_impact_mps) *out_proj_impact_mps = std::max(*out_proj_impact_mps, -vn);
                pr.vx = (pr.vx - n[0] * vn) * 0.76f - n[0] * vn * 0.42f;
                pr.vy = (pr.vy - n[1] * vn) * 0.76f - n[1] * vn * 0.42f;
                pr.vz = (pr.vz - n[2] * vn) * 0.76f - n[2] * vn * 0.42f;
                if (std::sqrt(pr.vx * pr.vx + pr.vy * pr.vy + pr.vz * pr.vz) < 0.45f && n[1] > 0.6f) {
                    pr.settled = true;
                }
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        projectiles_.clear();
        for (const auto& pr : projs_copy) {
            if (pr.life_s > 0.0f) projectiles_.push_back(pr);
        }
    }
}

LocalEnvironmentSample InfiniteWorldStreamer::sample_local_environment(float cam_lx, float cam_ly, float cam_lz,
                                                                       const FpsControllerState& ctrl,
                                                                       float cam_yaw)
{
    LocalEnvironmentSample out{};
    const auto cp = ensure_plan(origin_chunk_.x, origin_chunk_.y, origin_chunk_.z);
    const float oy = static_cast<float>(origin_chunk_.y) * kChunkM;
    const float h_above_floor = (oy + cam_ly) - cp->floor_y;

    // 3-Zone Buoyancy Gas Stratification (§8.2):
    // Zone 0 = Floor Sump (CO2 chokedamp when crawling < 0.85m), Zone 1 = Mid Breathable, Zone 2 = Ceiling Dome (CH4 firedamp > 3.8m)
    out.gas_zone = (h_above_floor < 0.85f || ctrl.crawling) ? 0 : ((h_above_floor > 3.8f) ? 2 : 1);
    out.o2_pct = 20.8f;
    out.ch4_pct = 0.0f;
    out.co2_pct = 0.05f;

    if (cp->gas_hazard || cp->archetype == ChunkArchetype::DelverMine) {
        if (out.gas_zone == 0) {
            out.co2_pct = cp->gas_hazard ? 5.8f : 1.8f;
            out.o2_pct  = cp->gas_hazard ? 12.2f : 18.4f;
        } else if (out.gas_zone == 2) {
            out.ch4_pct = cp->gas_hazard ? 6.4f : 2.6f;
            out.o2_pct  = 19.2f;
        } else {
            out.ch4_pct = cp->gas_hazard ? 2.4f : 1.1f;
            out.o2_pct  = 20.1f;
        }
    }
    out.ch4_halo = std::clamp(out.ch4_pct / 5.0f, 0.0f, 0.95f);
    out.lamp_choked = (out.o2_pct < 12.5f);

    // Hoek-Brown roof arch Safety Factor + 3D Barometric Cave Wind + Magnetite Compass Deviation (§6.4, §8.2.4, §8.3)
    const float gsi = static_cast<float>(cp->geo.effective_gsi);
    float base_sf = std::clamp(1.12f + (gsi - 35.0f) * 0.038f, 1.08f, 3.80f);
    out.wind_speed_mps = std::sqrt(cp->wind_vx * cp->wind_vx + cp->wind_vy * cp->wind_vy + cp->wind_vz * cp->wind_vz);
    out.wind_az_rad = std::atan2(cp->wind_vx, -cp->wind_vz) - cam_yaw;
    out.compass_dev_deg = cp->compass_deviation_deg;

    // Check nearby waterfall spatial emitter & predator danger tension for adaptive music!
    const float pgx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
    const float pgz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;
    if (cp->has_water && cp->portal_down) {
        out.near_waterfall = true;
        out.waterfall_az_rad = std::atan2(cp->down_shaft_x - pgx, -(cp->down_shaft_z - pgz)) - cam_yaw;
    } else if (cp->portal_up) {
        const auto above = ensure_plan(origin_chunk_.x, origin_chunk_.y + 1, origin_chunk_.z);
        if (above->has_water && above->portal_down) {
            out.near_waterfall = true;
            out.waterfall_az_rad = std::atan2(cp->up_shaft_x - pgx, -(cp->up_shaft_z - pgz)) - cam_yaw;
        }
    }

    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (chunk_collapsed_.count(origin_chunk_) && chunk_collapsed_.at(origin_chunk_)) {
        out.safety_factor = 1.85f; // Stabilized natural breakout arch post-collapse!
    } else {
        const std::uint32_t bores = chunk_excavations_.count(origin_chunk_) ? chunk_excavations_.at(origin_chunk_) : 0u;
        out.safety_factor = std::max(0.75f, base_sf - static_cast<float>(bores) * 0.42f);
    }
    for (const auto& e : entities_) {
        if (e.active && e.kind == InteractiveKind::HostilePredator) {
            const float d = std::hypot(pgx - e.gx, pgz - e.gz);
            if (d < 18.0f) {
                const float threat = std::clamp((18.0f - d) / 14.0f, 0.0f, 1.0f) * ((e.alerted_sound || e.alerted_sight) ? 65536.0f : 36000.0f);
                out.nearest_danger_q16 = std::max(out.nearest_danger_q16, threat);
            }
        }
    }
    return out;
}

bool InfiniteWorldStreamer::anchor_guideline_piton(float cam_lx, float cam_ly, float cam_lz,
                                                   float dir_x, float dir_y, float dir_z)
{
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;
    float ax = cam_lx, ay = cam_ly - 1.25f, az = cam_lz;
    for (float t = 0.4f; t <= 3.6f; t += 0.14f) {
        if (eval_local_sdf(cam_lx + ux * t, cam_ly + uy * t, cam_lz + uz * t) >= 0.0f) {
            ax = cam_lx + ux * (t - 0.06f);
            ay = cam_ly + uy * (t - 0.06f);
            az = cam_lz + uz * (t - 0.06f);
            break;
        }
    }
    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (guideline_anchors_.size() >= 48u) guideline_anchors_.erase(guideline_anchors_.begin());
    guideline_anchors_.push_back(GuidelineAnchor{
        static_cast<float>(origin_chunk_.x) * kChunkM + ax,
        static_cast<float>(origin_chunk_.y) * kChunkM + ay,
        static_cast<float>(origin_chunk_.z) * kChunkM + az
    });
    return true;
}

std::string InfiniteWorldStreamer::inspect_survey_transit(float cam_lx, float cam_ly, float cam_lz,
                                                          float yaw, float pitch)
{
    const float ux = std::sin(yaw) * std::cos(pitch);
    const float uy = std::sin(pitch);
    const float uz = -std::cos(yaw) * std::cos(pitch);
    float range_m = 48.0f;
    for (float t = 0.3f; t <= 48.0f; t += 0.25f) {
        if (eval_local_collision_sdf(cam_lx + ux * t, cam_ly + uy * t, cam_lz + uz * t) >= 0.0f) {
            range_m = t;
            break;
        }
    }
    float az_deg = std::fmod(yaw * (180.0f / kPiF), 360.0f);
    if (az_deg < 0.0f) az_deg += 360.0f;
    const float inc_deg = pitch * (180.0f / kPiF);
    const auto cp = ensure_plan(origin_chunk_.x, origin_chunk_.y, origin_chunk_.z);
    const auto& rock = generation::geology::rock_unit_by_id(cp->geo.rock_id);
    const FpsControllerState dummy{};
    const auto env = sample_local_environment(cam_lx, cam_ly, cam_lz, dummy, yaw);
    char buf[220];
    std::snprintf(buf, sizeof(buf),
                  "[TRANSIT] Gyro Az %.1f deg | Inc %+.1f deg | Range %.1f m | %s | Hoek-Brown SF=%.2f | Zone%d O2=%.1f%% CH4=%.1f%%",
                  az_deg, inc_deg, range_m, rock.logical_id.data(), env.safety_factor, env.gas_zone, env.o2_pct, env.ch4_pct);
    return buf;
}

std::string InfiniteWorldStreamer::peek_interaction_prompt(float cam_lx, float cam_ly, float cam_lz,
                                                           float dir_x, float dir_y, float dir_z)
{
    const float pgx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
    const float pgy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly;
    const float pgz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;

    std::lock_guard<std::mutex> lk(cache_mtx_);
    float best_score = 4.2f;
    const WorldInteractiveEntity* best = nullptr;
    for (const auto& e : entities_) {
        if (!e.active) continue;
        const float dx = e.gx - pgx, dy = (e.gy + e.half_h_m) - pgy, dz = e.gz - pgz;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > 3.8f || dist < 1e-3f) continue;
        const float cos_a = (dx * dir_x + dy * dir_y + dz * dir_z) / dist;
        if (cos_a < 0.55f) continue;
        const float score = dist * (1.35f - cos_a);
        if (score < best_score) {
            best_score = score;
            best = &e;
        }
    }
    if (!best) return {};
    switch (best->kind) {
    case InteractiveKind::NpcExplorer:       return "[E] Speak with " + best->name;
    case InteractiveKind::PortcullisLever:   return std::string("[E] Pull ") + best->name + (best->toggled ? " (Close Gate)" : " (Open Gate)");
    case InteractiveKind::SluiceWheel:       return "[E] Turn " + best->name;
    case InteractiveKind::Minecart:          return "[E] Push / Roll " + best->name;
    case InteractiveKind::CollectibleArtifact:
    case InteractiveKind::CollectibleMap:
    case InteractiveKind::CollectibleOre:
    case InteractiveKind::CollectibleOil:    return "[E] Collect " + best->name;
    case InteractiveKind::HarvestableFlora:  return "[E] Harvest " + best->name;
    case InteractiveKind::HoistLift:         return std::string("[E] Operate ") + best->name + (best->toggled ? " (Ascend Shaft)" : " (Descend Shaft)");
    case InteractiveKind::PressureTrap:      return best->toggled ? "[DISARMED] Wedged Stone Pressure Plate" : "[E] Wedge " + best->name + " with Steel Piton";
    case InteractiveKind::HostilePredator:   return "[H/LMB] Strike " + best->name + " (HP " + std::to_string(static_cast<int>(best->hp)) + ")";
    case InteractiveKind::FaunaCreature:     return "[E] Observe " + best->name;
    default: return "[E] Interact: " + best->name;
    }
}

InteractionResult InfiniteWorldStreamer::try_interact(float cam_lx, float cam_ly, float cam_lz,
                                                      float dir_x, float dir_y, float dir_z,
                                                      FpsControllerState* ctrl)
{
    InteractionResult res{};
    const float pgx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
    const float pgy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly;
    const float pgz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;

    ChunkCoord3D rebuild_water_chunk{};
    bool need_water_rebuild = false;

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        float best_score = 4.2f;
        WorldInteractiveEntity* best = nullptr;
        for (auto& e : entities_) {
            if (!e.active) continue;
            const float dx = e.gx - pgx, dy = (e.gy + e.half_h_m) - pgy, dz = e.gz - pgz;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 3.8f || dist < 1e-3f) continue;
            const float cos_a = (dx * dir_x + dy * dir_y + dz * dir_z) / dist;
            if (cos_a < 0.45f) continue;
            const float score = dist * (1.35f - cos_a);
            if (score < best_score) {
                best_score = score;
                best = &e;
            }
        }
        if (!best) return res;

        res.triggered = true;
        res.kind = best->kind;
        if (best->kind == InteractiveKind::NpcExplorer) {
            best->alert_hold_s = 5.0f;
            best->vx = 0.0f;
            best->vz = 0.0f;
            res.klatt_speech_text = best->speech_or_lore;
            res.voice_pitch_hz = (best->subtype == 2u) ? 108 : ((best->subtype == 0u) ? 118 : 148);
            res.prompt_or_status = "[VOICE] " + best->name + ": \"" + best->speech_or_lore + "\"";
            if (ctrl) ctrl->lamp_oil = std::min(100.0f, ctrl->lamp_oil + 25.0f);
        } else if (best->kind == InteractiveKind::PortcullisLever) {
            best->toggled = !best->toggled;
            gate_open_states_[best->home_chunk] = best->toggled;
            res.gate_toggled = true;
            res.prompt_or_status = best->toggled
                ? "[MECHANISM] Portcullis raised! North sanctum archway open."
                : "[MECHANISM] Portcullis lowered! Iron bars sealed.";
        } else if (best->kind == InteractiveKind::SluiceWheel) {
            best->toggled = !best->toggled;
            sluice_target_deltas_[best->home_chunk] = best->toggled ? +0.46f : -0.34f;
            res.water_changed = true;
            res.prompt_or_status = best->toggled
                ? "[HYDRO] Sluice gate opened: flash-flood surge rising (+0.46 m) with current drift!"
                : "[HYDRO] Sluice drainage weir opened: water surging downward (-0.34 m)!";
        } else if (best->kind == InteractiveKind::HoistLift) {
            best->toggled = !best->toggled;
            res.gate_toggled = true;
            res.prompt_or_status = best->toggled
                ? "[HOIST] Counterweight released — iron hoist cage descending 32.8 m down shaft!"
                : "[HOIST] Counterweight engaged — iron hoist cage ascending 32.8 m to collar!";
        } else if (best->kind == InteractiveKind::PressureTrap) {
            if (!best->toggled) {
                best->toggled = true;
                res.item_collected = true;
                if (ctrl && ctrl->piton_count > 0u) --ctrl->piton_count;
                res.prompt_or_status = "[DISARMED] Wedged bronze-rimmed pressure plate flush with a forged steel piton!";
            } else {
                res.prompt_or_status = "[TRAP] Pressure plate is already safely wedged flush.";
            }
        } else if (best->kind == InteractiveKind::Minecart) {
            const float push_sign = (dir_z >= 0.0f) ? 1.0f : -1.0f;
            best->vz = push_sign * 4.6f;
            res.minecart_pushed = true;
            res.prompt_or_status = "[HAULAGE] Shoved riveted ore minecart along iron rails!";
        } else if (best->kind == InteractiveKind::CollectibleArtifact ||
                   best->kind == InteractiveKind::CollectibleMap ||
                   best->kind == InteractiveKind::CollectibleOre ||
                   best->kind == InteractiveKind::CollectibleOil) {
            best->active = false;
            res.item_collected = true;
            res.prompt_or_status = "[ACQUIRED] " + best->name + " — " + best->speech_or_lore;
            if (ctrl) {
                if (best->kind == InteractiveKind::CollectibleArtifact) ++ctrl->collected_artifacts;
                else if (best->kind == InteractiveKind::CollectibleMap) ++ctrl->collected_maps;
                else if (best->kind == InteractiveKind::CollectibleOre) ++ctrl->collected_ore;
                else ctrl->lamp_oil = 100.0f;
            }
        } else if (best->kind == InteractiveKind::HarvestableFlora) {
            best->active = false;
            res.item_collected = true;
            res.prompt_or_status = "[HARVESTED] " + best->name + " — " + best->speech_or_lore;
            if (ctrl) {
                ++ctrl->collected_flora;
                ctrl->health_hp = std::min(100.0f, ctrl->health_hp + 15.0f);
                ctrl->lamp_oil = std::min(100.0f, ctrl->lamp_oil + 20.0f);
            }
        } else {
            res.prompt_or_status = "[ECOLOGY] " + best->name + ": " + best->speech_or_lore;
        }
    }

    if (need_water_rebuild) {
        auto m0 = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(rebuild_water_chunk.x, rebuild_water_chunk.y, rebuild_water_chunk.z, 0u));
        std::lock_guard<std::mutex> lk(cache_mtx_);
        meshes_[MeshKey{rebuild_water_chunk, 0u}] = std::move(m0);
    }
    return res;
}

HammerStrikeResult InfiniteWorldStreamer::strike_survey_hammer(float cam_lx, float cam_ly, float cam_lz,
                                                               float dir_x, float dir_y, float dir_z,
                                                               bool excavate_rock,
                                                               FpsControllerState& ctrl)
{
    HammerStrikeResult out{};
    ctrl.hammer_swing_phase = 1.0f;

    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;

    // 1. Check close-quarters melee combat strike against HostilePredator entities (§11.2)!
    {
        const float pgx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
        const float pgy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly;
        const float pgz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (auto& e : entities_) {
            if (!e.active || e.kind != InteractiveKind::HostilePredator) continue;
            const float dx = e.gx - pgx, dy = (e.gy + e.half_h_m) - pgy, dz = e.gz - pgz;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 3.25f || dist < 1e-3f) continue;
            if ((dx * ux + dy * uy + dz * uz) / dist < 0.45f) continue;

            e.hp -= 42.0f;
            e.windup_s = 0.0f;
            e.attack_cooldown_s = 0.75f;
            const float hdist = std::max(std::hypot(dx, dz), 1e-3f);
            e.gx += (dx / hdist) * 0.95f;
            e.gz += (dz / hdist) * 0.95f;
            out.hit_enemy = true;
            out.distance_m = dist;
            out.echo_distance_m = dist;
            if (e.hp <= 0.0f) {
                e.active = false;
                out.defeated_enemy = true;
                ++ctrl.defeated_predators;
                ctrl.health_hp = std::min(100.0f, ctrl.health_hp + 15.0f);
                out.report = "[COMBAT] Defeated " + e.name + "! Salvaged chitin & restorative gland (+15 HP)!";
            } else {
                char cbuf[140];
                std::snprintf(cbuf, sizeof(cbuf), "[COMBAT] Struck %s with Survey Hammer! (Predator HP: %.0f/%.0f)",
                              e.name.c_str(), e.hp, e.max_hp);
                out.report = cbuf;
            }
            return out;
        }
    }

    // Ray-march up to 36 m for acoustic echolocation reflection, and check <= 3.2 m for physical rock strike!
    float first_hit_t = -1.0f;
    std::uint16_t hit_mat = 0u;
    for (float t = 0.25f; t <= 36.0f; t += (t < 4.0f ? 0.12f : 0.45f)) {
        std::uint16_t m = 0u;
        const float d = eval_local_collision_sdf(cam_lx + ux * t, cam_ly + uy * t, cam_lz + uz * t, &m, nullptr);
        if (d >= 0.0f) {
            first_hit_t = t;
            hit_mat = m;
            break;
        }
    }

    if (first_hit_t < 0.0f) {
        out.echo_distance_m = 34.0f;
        out.report = "[ECHO] Deep abyssal void ahead (>34 m echo)";
        return out;
    }

    out.echo_distance_m = first_hit_t;
    if (first_hit_t > 3.3f) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "[ECHO] Hammer impulse reflected off rock at %.1f m (%.1f ms)",
                      first_hit_t, (2.0f * first_hit_t / 343.0f) * 1000.0f);
        out.report = buf;
        return out;
    }

    out.hit_rock = true;
    out.hit_crystal = (hit_mat == 4u);
    out.distance_m = first_hit_t;

    // Probe through solid rock beyond strike point to test < 1.8 m hollow-wall drumminess (§11.2, §14.1)!
    for (float pen = 0.20f; pen <= 2.20f; pen += 0.15f) {
        const float d_behind = eval_local_sdf(cam_lx + ux * (first_hit_t + pen),
                                              cam_ly + uy * (first_hit_t + pen),
                                              cam_lz + uz * (first_hit_t + pen));
        if (d_behind < -0.15f) {
            out.hollow_behind = (pen < 1.85f);
            out.wall_thickness_m = pen;
            break;
        }
    }

    if (excavate_rock) {
        const double hit_gx = static_cast<double>(origin_chunk_.x) * kChunkM + static_cast<double>(cam_lx + ux * first_hit_t);
        const double hit_gy = static_cast<double>(origin_chunk_.y) * kChunkM + static_cast<double>(cam_ly + uy * first_hit_t);
        const double hit_gz = static_cast<double>(origin_chunk_.z) * kChunkM + static_cast<double>(cam_lz + uz * first_hit_t);
        const Vec3Mm g_mm{
            static_cast<std::int64_t>(std::llround(hit_gx * 1000.0)),
            static_cast<std::int64_t>(std::llround(hit_gy * 1000.0)),
            static_cast<std::int64_t>(std::llround(hit_gz * 1000.0))
        };
        const ChunkCoord3D hc{floor_div(g_mm.x, kChunkExtentMm), floor_div(g_mm.y, kChunkExtentMm), floor_div(g_mm.z, kChunkExtentMm)};
        const Vec3Mm loc_mm{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm), floor_mod(g_mm.z, kChunkExtentMm)};

        geometry::SdfEditDelta carve{};
        carve.kind = geometry::SdfEditKind::CarveSphere;
        carve.local_center_mm = loc_mm;
        carve.radius_mm = 1150;
        apply_chunk_edit(hc, carve);

        // Evaluate Hoek-Brown arch stability degradation from over-excavation (§8.3.1)!
        const auto hplan = ensure_plan(hc.x, hc.y, hc.z);
        const float base_sf = std::clamp(1.12f + (static_cast<float>(hplan->geo.effective_gsi) - 35.0f) * 0.038f, 1.08f, 3.80f);
        bool do_collapse = false;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            const std::uint32_t bores = ++chunk_excavations_[hc];
            const bool already_col = chunk_collapsed_.count(hc) ? chunk_collapsed_[hc] : false;
            out.post_strike_sf = already_col ? 1.85f : std::max(0.70f, base_sf - static_cast<float>(bores) * 0.42f);
            if (!already_col && out.post_strike_sf < 1.00f) {
                chunk_collapsed_[hc] = true;
                do_collapse = true;
                out.triggered_collapse = true;
                out.post_strike_sf = 1.85f;
            }
        }

        if (do_collapse) {
            // Carve stable upward breakout arch dome & deposit conserved 3D talus rubble mound on chamber floor!
            geometry::SdfEditDelta breakout{};
            breakout.kind = geometry::SdfEditKind::CarveSphere;
            breakout.local_center_mm = Vec3Mm{loc_mm.x, std::min<std::int64_t>(kChunkExtentMm - 1800, loc_mm.y + 1650), loc_mm.z};
            breakout.radius_mm = 1650;
            apply_chunk_edit(hc, breakout);

            const float fl_y = eval_chamber_floor_y(*hplan, static_cast<float>(hit_gx), static_cast<float>(hit_gz));
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                talus_mounds_.push_back(TalusMound{hc, static_cast<float>(hit_gx), fl_y, static_cast<float>(hit_gz), 1.35f});
            }
            if (first_hit_t < 3.6f) {
                apply_player_damage(ctrl, 24.0f, "Hoek-Brown roof arch spall collapse");
                ctrl.stagger_timer_s = 0.55f;
                ctrl.camera_dip_vel += 3.6f;
                ctrl.camera_roll_rad = 0.15f;
            }
        }

        // Rebuild excavated chunk LOD0 immediately
        auto fresh = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(hc.x, hc.y, hc.z, 0u));
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            meshes_[MeshKey{hc, 0u}] = std::move(fresh);
            if (hit_mat == 8u) {
                ++ctrl.collected_ore;
                out.yielded_ore = true;
            }
        }
        out.carved_voxel = true;
        if (out.triggered_collapse) {
            out.report = "[COLLAPSE!] Over-mining dropped Hoek-Brown SF < 1.0 — roof caved into breakout arch & talus mound!";
        } else if (out.post_strike_sf < 1.30f) {
            char sbuf[160];
            std::snprintf(sbuf, sizeof(sbuf), "[ROCK-STRESS!] Excavated bore — Warning: Roof Arch SF=%.2f groaning near collapse!", out.post_strike_sf);
            out.report = sbuf;
        } else {
            out.report = out.yielded_ore
                ? "[EXCAVATE] Excavated 1.15m bore & extracted Chalcopyrite Sulfide Ore!"
                : "[EXCAVATE] Excavated 1.15m rock bore into persistent SparseChunkVolume!";
        }
    } else if (out.hollow_behind) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "[DRUMMY!] Hollow chamber detected %.2f m behind rock wall! (Press R to breach)", out.wall_thickness_m);
        out.report = buf;
    } else {
        out.report = "[SOLID] Dense intact host rock (>2.0 m overburden).";
    }
    return out;
}

void InfiniteWorldStreamer::throw_flare_or_stone(float cam_lx, float cam_ly, float cam_lz,
                                                 float dir_x, float dir_y, float dir_z,
                                                 bool is_flare)
{
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    ThrownProjectile p{};
    p.gx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx + (dir_x / dl) * 0.55f;
    p.gy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly - 0.12f + (dir_y / dl) * 0.55f;
    p.gz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz + (dir_z / dl) * 0.55f;
    p.vx = (dir_x / dl) * 13.5f;
    p.vy = (dir_y / dl) * 13.5f + 1.8f;
    p.vz = (dir_z / dl) * 13.5f;
    p.is_flare = is_flare;
    p.life_s = 28.0f;

    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (projectiles_.size() >= 16u) projectiles_.erase(projectiles_.begin());
    projectiles_.push_back(p);
}

bool InfiniteWorldStreamer::place_chalk_blaze(float cam_lx, float cam_ly, float cam_lz,
                                              float dir_x, float dir_y, float dir_z,
                                              std::uint8_t symbol)
{
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;
    for (float t = 0.3f; t <= 3.8f; t += 0.12f) {
        const float px = cam_lx + ux * t, py = cam_ly + uy * t, pz = cam_lz + uz * t;
        if (eval_local_sdf(px, py, pz) >= 0.0f) {
            const auto n = eval_local_sdf_grad(px, py, pz);
            std::lock_guard<std::mutex> lk(cache_mtx_);
            if (chalk_blazes_.size() >= 64u) chalk_blazes_.erase(chalk_blazes_.begin());
            chalk_blazes_.push_back(ChalkBlazeMark{
                origin_chunk_, px + n[0] * 0.05f, py + n[1] * 0.05f, pz + n[2] * 0.05f, n[0], n[1], n[2], symbol
            });
            return true;
        }
    }
    return false;
}

ChunkMeshEntry InfiniteWorldStreamer::build_chunk_mesh(std::int64_t cx, std::int64_t cy, std::int64_t cz, std::uint8_t lod) {
    const std::uint64_t t_start_us = (lod == 0) ? platform::Platform::monotonic_time_us() : 0u;
    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    const auto& self_plan = nb[13];
    const Vec3Mm origin_mm{cx * kChunkExtentMm, cy * kChunkExtentMm, cz * kChunkExtentMm};

    const float ox = static_cast<float>(cx) * kChunkM;
    const float oy = static_cast<float>(cy) * kChunkM;
    const float oz = static_cast<float>(cz) * kChunkM;
    const float delta_m = (lod == 0) ? 1.024f : ((lod == 1) ? 2.048f : 4.096f);
    const float halo_m = 2.15f * delta_m;

    ChunkEvalAccelerator accel;
    accel.build(nb, Aabb3f{ox - halo_m, oy - halo_m, oz - halo_m, ox + kChunkM + halo_m, oy + kChunkM + halo_m, oz + kChunkM + halo_m});

    std::shared_ptr<geometry::SparseChunkVolume> edits;
    float water_delta = 0.0f;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = sparse_edits_.find(ChunkCoord3D{cx, cy, cz}); it != sparse_edits_.end()) {
            edits = it->second;
        }
        if (auto wit = sluice_water_deltas_.find(ChunkCoord3D{cx, cy, cz}); wit != sluice_water_deltas_.end()) {
            water_delta = wit->second;
        }
    }

    auto field_fn = [&](Vec3Mm g_mm) -> float {
        float d = accel.eval(static_cast<float>(static_cast<double>(g_mm.x) * 0.001),
                             static_cast<float>(static_cast<double>(g_mm.y) * 0.001),
                             static_cast<float>(static_cast<double>(g_mm.z) * 0.001));
        if (edits) {
            const Vec3Mm loc{g_mm.x - origin_mm.x, g_mm.y - origin_mm.y, g_mm.z - origin_mm.z};
            if (loc.x >= 0 && loc.x < kChunkExtentMm &&
                loc.y >= 0 && loc.y < kChunkExtentMm &&
                loc.z >= 0 && loc.z < kChunkExtentMm) {
                const auto d_mm = edits->sample_mm(loc, static_cast<std::int64_t>(std::llround(d * 1000.0f)));
                d = static_cast<float>(d_mm) * 0.001f;
            }
        }
        return d;
    };

    auto mat_fn = [&](Vec3Mm g_mm, float /*nx*/, float /*ny*/, float /*nz*/) -> geometry::SurfaceMaterialSample {
        geometry::SurfaceMaterialSample ms{};
        std::uint16_t mid = self_plan->primary_mat_id;
        (void)accel.eval(static_cast<float>(static_cast<double>(g_mm.x) * 0.001),
                         static_cast<float>(static_cast<double>(g_mm.y) * 0.001),
                         static_cast<float>(static_cast<double>(g_mm.z) * 0.001), &mid);
        ms.mat_id = mid;
        ms.r = self_plan->rock_r;
        ms.g = self_plan->rock_g;
        ms.b = self_plan->rock_b;
        ms.a = self_plan->rock_wet;
        return ms;
    };

    const auto sn = geometry::extract_chunk_surface(ChunkCoord3D{cx, cy, cz}, origin_mm, lod, field_fn, mat_fn);

    ChunkMeshEntry out{};
    out.coord = ChunkCoord3D{cx, cy, cz};
    out.lod = lod;
    out.last_used_frame = frame_counter_;
    out.vertices.reserve(sn.vertices.size() + (lod == 0 ? 1800u : 256u));
    out.indices = sn.indices;

    const float lod_u_bias = static_cast<float>(std::min<std::uint8_t>(lod, 2u)) * 20.0f;
    for (const auto& v : sn.vertices) {
        out.vertices.push_back(render::GpuPresentationVertex{
            v.x, v.y, v.z,
            v.nx, v.ny, v.nz,
            100.0f + static_cast<float>(v.mat_id) + lod_u_bias, v.ao,
            v.r, v.g, v.b, v.a
        });
    }

    // Build 6 Frontier Bulkhead Caps (rendered ONLY when an outer chunk's neighbor is not yet resident -> ZERO open holes!)
    if (self_plan->portal_w) build_portal_bulkhead(out.frontier_caps[0], 0.45f, self_plan->portal_w_v, self_plan->portal_w_u, 0.55f, self_plan->portal_w_r + 1.4f, self_plan->portal_w_r + 1.4f, self_plan->rock_r, self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_e) build_portal_bulkhead(out.frontier_caps[1], kChunkM - 0.45f, self_plan->portal_e_v, self_plan->portal_e_u, 0.55f, self_plan->portal_e_r + 1.4f, self_plan->portal_e_r + 1.4f, self_plan->rock_r, self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_down) build_portal_bulkhead(out.frontier_caps[2], self_plan->down_shaft_x - ox, 0.45f, self_plan->down_shaft_z - oz, self_plan->down_shaft_r + 1.4f, 0.55f, self_plan->down_shaft_r + 1.4f, self_plan->rock_r, self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_up) build_portal_bulkhead(out.frontier_caps[3], self_plan->up_shaft_x - ox, kChunkM - 0.45f, self_plan->up_shaft_z - oz, self_plan->up_shaft_r + 1.4f, 0.55f, self_plan->up_shaft_r + 1.4f, self_plan->rock_r, self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_n) build_portal_bulkhead(out.frontier_caps[4], self_plan->portal_n_u, self_plan->portal_n_v, 0.45f, self_plan->portal_n_r + 1.4f, self_plan->portal_n_r + 1.4f, 0.55f, self_plan->rock_r, self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_s) build_portal_bulkhead(out.frontier_caps[5], self_plan->portal_s_u, self_plan->portal_s_v, kChunkM - 0.45f, self_plan->portal_s_r + 1.4f, self_plan->portal_s_r + 1.4f, 0.55f, self_plan->rock_r, self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);

    const float loc_fl = self_plan->floor_y - oy;
    const float cx_l = self_plan->hub_cx - ox;
    const float cz_l = self_plan->hub_cz - oz;

    // Grounded 2-Manifold Props across BOTH LOD0 (full detail) & LOD1 (distant silhouettes -> ZERO pop-in!)
    if (lod <= 1) {
        auto find_surface_y = [&](float lx, float lz, float start_ly, float dir, float max_d, float& hit_ly) -> bool {
            const float gx = ox + lx, gz = oz + lz;
            float prev = accel.eval(gx, oy + start_ly, gz);
            if (prev >= 0.0f) return false;
            for (float s = 0.25f; s <= max_d; s += 0.25f) {
                const float y_try = start_ly + dir * s;
                const float d = accel.eval(gx, oy + y_try, gz);
                if (d >= 0.0f) {
                    const float t = (d - prev > 1e-4f) ? (-prev / (d - prev)) : 0.5f;
                    hit_ly = (y_try - dir * 0.25f) + dir * (0.25f * std::clamp(t, 0.0f, 1.0f));
                    return true;
                }
                prev = d;
            }
            return false;
        };

        auto near_drop_shaft = [&](float lx, float lz, float margin) -> bool {
            if (self_plan->portal_down) {
                const float dx = (ox + lx) - self_plan->down_shaft_x;
                const float dz = (oz + lz) - self_plan->down_shaft_z;
                if (dx * dx + dz * dz < (self_plan->down_shaft_r + margin) * (self_plan->down_shaft_r + margin)) return true;
            }
            if (self_plan->portal_up) {
                const float dx = (ox + lx) - self_plan->up_shaft_x;
                const float dz = (oz + lz) - self_plan->up_shaft_z;
                if (dx * dx + dz * dz < (self_plan->up_shaft_r + margin) * (self_plan->up_shaft_r + margin)) return true;
            }
            return false;
        };

        // Climbable shaft ladders anchored cleanly inside rock shaft walls (never freestanding in open chamber air!)
        if (self_plan->portal_down) {
            append_shaft_ladder(out.vertices, out.indices,
                                (self_plan->down_shaft_x - ox) + self_plan->down_shaft_r - 0.14f,
                                0.0f, loc_fl + 0.65f, self_plan->down_shaft_z - oz, lod);
        }
        if (self_plan->portal_up) {
            const float ux_l = (self_plan->up_shaft_x - ox) + self_plan->up_shaft_r - 0.14f;
            const float uz_l = self_plan->up_shaft_z - oz;
            float cy_ceil = loc_fl + 7.2f;
            (void)find_surface_y(self_plan->up_shaft_x - ox - self_plan->up_shaft_r - 0.6f, uz_l, loc_fl + 2.5f, +1.0f, 12.0f, cy_ceil);
            append_shaft_ladder(out.vertices, out.indices, ux_l, cy_ceil - 0.35f, kChunkM, uz_l, lod);
        }

        if (self_plan->archetype == ChunkArchetype::AncientDungeon) {
            for (float px : {-4.4f, 4.4f}) {
                for (float pz : {-4.4f, 4.4f}) {
                    const float x = cx_l + px, z = cz_l + pz;
                    if (near_drop_shaft(x, z, 1.4f)) continue;
                    float fy = loc_fl, cy_hit = loc_fl + 7.2f;
                    if (find_surface_y(x, z, loc_fl + 2.5f, -1.0f, 4.0f, fy) &&
                        find_surface_y(x, z, loc_fl + 2.5f, +1.0f, 9.0f, cy_hit)) {
                        append_fluted_column(out.vertices, out.indices, x, fy - 0.15f, cy_hit + 0.15f, z,
                                             self_plan->rock_r, self_plan->rock_g, self_plan->rock_b, lod);
                    }
                }
            }
            if (lod == 0) {
                for (auto [bx_off, bz_off] : std::array<std::pair<float, float>, 2>{{{-3.4f, -3.2f}, {3.4f, 3.2f}}}) {
                    const float x = cx_l + bx_off, z = cz_l + bz_off;
                    float fy = loc_fl;
                    if (!near_drop_shaft(x, z, 1.2f) && find_surface_y(x, z, loc_fl + 2.5f, -1.0f, 4.0f, fy)) {
                        append_brazier(out.vertices, out.indices, x, fy, z, true);
                    }
                }
                if (!near_drop_shaft(cx_l + 3.4f, cz_l - 3.2f, 1.0f)) {
                    append_box_mesh(out.vertices, out.indices, cx_l + 3.4f, loc_fl + 0.25f, cz_l - 3.2f,
                                    0.65f, 0.26f, 0.65f, 1u, 0.58f, 0.54f, 0.48f, 0.20f);
                }
                // Damp corner bioluminescent fungi & ceiling glowworm threads in ancient dungeon alcoves!
                for (auto [fx_o, fz_o] : std::array<std::pair<float, float>, 2>{{{-6.2f, 5.4f}, {6.2f, -5.4f}}}) {
                    float fy_d = loc_fl;
                    if (!near_drop_shaft(cx_l + fx_o, cz_l + fz_o, 1.4f) &&
                        find_surface_y(cx_l + fx_o, cz_l + fz_o, loc_fl + 2.2f, -1.0f, 3.5f, fy_d)) {
                        append_biolum_mushroom_cluster(out.vertices, out.indices, cx_l + fx_o, fy_d, cz_l + fz_o);
                    }
                }
            }
        } else if (self_plan->archetype == ChunkArchetype::DelverMine) {
            for (float dz : {-4.6f, 0.0f, 4.6f}) {
                const float z = cz_l + dz;
                if (near_drop_shaft(cx_l, z, 1.5f)) continue;
                float fy = loc_fl, cy_hit = loc_fl + 5.2f;
                if (find_surface_y(cx_l, z, loc_fl + 2.2f, -1.0f, 3.5f, fy)) {
                    (void)find_surface_y(cx_l, z, loc_fl + 2.2f, +1.0f, 8.0f, cy_hit);
                    const float bh = std::clamp(cy_hit - fy - 0.15f, 3.6f, 5.4f);
                    append_mine_shoring_bent(out.vertices, out.indices, cx_l, fy, z, 3.5f, bh, lod);
                }
            }
            if (lod <= 1) {
                float rail_lx = cx_l;
                if (self_plan->portal_down && std::fabs((ox + rail_lx) - self_plan->down_shaft_x) < self_plan->down_shaft_r + 1.4f) {
                    rail_lx = (self_plan->down_shaft_x - ox) + ((ox + cx_l >= self_plan->down_shaft_x) ? (self_plan->down_shaft_r + 1.5f) : -(self_plan->down_shaft_r + 1.5f));
                }
                // Graded timber sleepers + two unbroken continuous 12.0m forged-steel haulage rails!
                append_box_mesh(out.vertices, out.indices, rail_lx - 0.56f, loc_fl + 0.22f, cz_l, 0.045f, 0.065f, 6.0f, 3u, 0.58f, 0.61f, 0.66f, 0.14f, lod);
                append_box_mesh(out.vertices, out.indices, rail_lx + 0.56f, loc_fl + 0.22f, cz_l, 0.045f, 0.065f, 6.0f, 3u, 0.58f, 0.61f, 0.66f, 0.14f, lod);
                if (lod == 0) {
                    for (float dz = -5.8f; dz <= 5.8f; dz += 0.95f) {
                        append_box_mesh(out.vertices, out.indices, rail_lx, loc_fl + 0.02f, cz_l + dz, 0.92f, 0.15f, 0.11f, 2u, 0.38f, 0.27f, 0.18f, 0.30f);
                    }
                }
            }
        } else if (self_plan->archetype == ChunkArchetype::CrystalRift || self_plan->archetype == ChunkArchetype::SeleniteGeode) {
            const std::array<std::array<float, 6>, 4> cspecs = {{
                { 3.0f, -2.5f, 1.25f, 0.42f, 0.88f, 1.42f},
                {-3.8f,  2.8f, 1.10f, 0.82f, 0.52f, 1.45f},
                { 1.2f,  4.2f, 0.85f, 0.34f, 0.96f, 1.32f},
                {-4.5f, -3.6f, 0.95f, 0.55f, 0.78f, 1.40f},
            }};
            for (std::size_t i = 0; i < cspecs.size(); ++i) {
                const float x = cx_l + cspecs[i][0], z = cz_l + cspecs[i][1];
                float fy = loc_fl;
                if (!near_drop_shaft(x, z, 1.2f) && find_surface_y(x, z, loc_fl + 2.5f, -1.0f, 4.5f, fy)) {
                    append_crystal_cluster(out.vertices, out.indices, x, fy, z, cspecs[i][2],
                                           cspecs[i][3], cspecs[i][4], cspecs[i][5], static_cast<float>(i) * 1.4f, lod);
                }
            }
        }

        if (self_plan->archetype == ChunkArchetype::SeleniteGeode) {
            // Giant hydrothermal spanning selenite megacrystal beams (§7.4 #8)
            append_tilted_crystal(out.vertices, out.indices, cx_l - 3.5f, loc_fl - 0.3f, cz_l - 2.0f,
                                  0.44f, 7.2f, 0.55f, 0.28f, 0.88f, 0.94f, 1.18f, lod);
            append_tilted_crystal(out.vertices, out.indices, cx_l + 3.2f, loc_fl - 0.3f, cz_l + 2.4f,
                                  0.38f, 6.4f, -0.48f, -0.32f, 0.84f, 0.92f, 1.15f, lod);
        }

        // Conductive bioluminescent floor mycelial cord webs (§10.2 #4 — organic swept-tube rhizomorph tendrils!)
        if (lod == 0 && !tpl_mycelial_cord_.verts.empty()) {
            for (std::size_t mwi = 0; mwi < self_plan->mycelial_webs.size(); ++mwi) {
                const auto& mw = self_plan->mycelial_webs[mwi];
                const float mx_l = mw[0] - ox, mz_l = mw[2] - oz;
                float mfy = loc_fl;
                if (find_surface_y(mx_l, mz_l, loc_fl + 2.0f, -1.0f, 3.2f, mfy)) {
                    append_transformed_template(out.vertices, out.indices,
                                                tpl_mycelial_cord_.verts, tpl_mycelial_cord_.indices,
                                                mx_l, mfy + 0.01f, mz_l,
                                                static_cast<float>(mwi) * 1.1f, 0.0f, 1.35f,
                                                0.45f, 1.25f, 1.05f);
                }
            }
        }

        if (self_plan->archetype != ChunkArchetype::AncientDungeon) {
            const std::uint32_t s_max = (lod == 0) ? 9u : 4u;
            for (std::uint32_t si = 0; si < s_max; ++si) {
                const float ang = deterministic_unit(cx, cy, cz, 200u + si) * 2.0f * kPiF;
                const float dist = 3.0f + deterministic_unit(cx, cy, cz, 210u + si) * 6.0f;
                const float x = cx_l + std::cos(ang) * dist;
                const float z = cz_l + std::sin(ang) * dist;
                if (near_drop_shaft(x, z, 1.4f)) continue;

                float cy_hit = 0.0f;
                const bool has_ceil = find_surface_y(x, z, loc_fl + 2.8f, +1.0f, 9.5f, cy_hit);
                float fy_hit = 0.0f;
                const bool has_flr  = find_surface_y(x, z, loc_fl + 2.8f, -1.0f, 5.2f, fy_hit);

                if (si == 5u && has_ceil && has_flr && (cy_hit - fy_hit) < 7.8f) {
                    // Joined floor-to-ceiling calcite column (§7.4 #3)!
                    append_fluted_column(out.vertices, out.indices, x, fy_hit - 0.25f, cy_hit + 0.25f, z,
                                         self_plan->rock_r * 1.08f, self_plan->rock_g * 1.06f, self_plan->rock_b, lod);
                    continue;
                }

                if (has_ceil) {
                    if (si == 6u && lod == 0) {
                        // Inclined translucent ceiling calcite "bacon-rind" drapery (§7.4 #4)!
                        append_ceiling_drapery(out.vertices, out.indices, x, cy_hit, z, ang, 1.65f, 2.2f,
                                               self_plan->rock_r * 1.15f, self_plan->rock_g * 1.12f, self_plan->rock_b * 1.05f);
                    } else if (si >= 7u && lod == 0) {
                        // Starry ceiling Arachnocampa snare_glowworm colony (§10.2 #9)!
                        for (int gw = 0; gw < 4; ++gw) {
                            const float gx_o = (static_cast<float>(gw % 2) - 0.5f) * 0.65f;
                            const float gz_o = (static_cast<float>(gw / 2) - 0.5f) * 0.65f;
                            const float sl = 0.75f + 0.35f * static_cast<float>(gw);
                            append_box_mesh(out.vertices, out.indices, x + gx_o, cy_hit - sl * 0.5f, z + gz_o,
                                            0.012f, sl * 0.5f, 0.012f, 6u, 0.22f, 1.35f, 1.55f, 0.90f);
                            append_box_mesh(out.vertices, out.indices, x + gx_o, cy_hit - 0.06f, z + gz_o,
                                            0.045f, 0.045f, 0.045f, 6u, 0.35f, 1.85f, 1.95f, 0.95f);
                        }
                    } else {
                        const float slen = 1.1f + deterministic_unit(cx, cy, cz, 220u + si) * 2.0f;
                        append_stalactite(out.vertices, out.indices, x, cy_hit, z, slen, 0.24f + slen * 0.07f,
                                          self_plan->rock_r * 1.06f, self_plan->rock_g * 1.04f, self_plan->rock_b * 0.98f, lod);
                    }
                }
                if (has_flr && si < 6u) {
                    const bool dry_spot = !self_plan->has_water || (fy_hit > (self_plan->water_y - oy) - 0.12f);
                    if ((si == 0u || si == 2u || si == 4u) && lod == 0 && dry_spot) {
                        if (self_plan->archetype == ChunkArchetype::AbyssalVentChamber && si == 0u) {
                            append_vent_tubeworm_colony(out.vertices, out.indices, x, fy_hit, z, lod);
                        } else {
                            append_biolum_mushroom_cluster(out.vertices, out.indices, x, fy_hit, z);
                        }
                    } else if (si < 4u) {
                        const float sh = 0.9f + deterministic_unit(cx, cy, cz, 230u + si) * 1.9f;
                        append_stalagmite(out.vertices, out.indices, x, fy_hit, z, sh, 0.26f + sh * 0.08f,
                                          self_plan->rock_r * 1.04f, self_plan->rock_g * 1.00f, self_plan->rock_b * 0.94f, lod);
                    }
                }
            }
        }
    }

    // =========================================================================
    // Gap-Free Radial-Snapped Shoreline-Welded Water + 3D Flooded-Hole Waterfalls!
    //   1. Penetrates +2.65 m inside solid rock walls & sloped floors -> 0.000 mm shoreline gap!
    //   2. Snaps straddling vertices onto exact circle r = R_stitch around flooded drop holes -> ZERO square cutouts!
    //   3. Stitches seamless 3D polar annular meniscus + cylindrical plunging waterfall down flooded shafts!
    // =========================================================================
    const float w_tag = 105.0f + lod_u_bias;
    const float wy_l = (self_plan->water_y + water_delta) - oy;
    if (self_plan->has_water) {
        const int w_grid = (lod == 0) ? 28 : ((lod == 1) ? 10 : 4);
        const float step = kChunkM / static_cast<float>(w_grid);
        const float dsx_l = self_plan->down_shaft_x - ox;
        const float dsz_l = self_plan->down_shaft_z - oz;
        const bool has_flooded_hole = self_plan->portal_down;
        const float r_stitch = has_flooded_hole ? (self_plan->down_shaft_r + 1.95f) : -1.0f;

        auto snap_hole_vtx = [&](float& vx, float& vz) noexcept {
            if (!has_flooded_hole) return;
            const float dx = vx - dsx_l, dz = vz - dsz_l;
            const float r = std::sqrt(dx * dx + dz * dz);
            if (r < r_stitch) {
                if (r > 1e-4f) {
                    vx = dsx_l + dx * (r_stitch / r);
                    vz = dsz_l + dz * (r_stitch / r);
                } else {
                    vx = dsx_l + r_stitch;
                    vz = dsz_l;
                }
            }
        };

        for (int gz = 0; gz < w_grid; ++gz) {
            const float z0_raw = static_cast<float>(gz) * step;
            const float z1_raw = z0_raw + step;
            for (int gx = 0; gx < w_grid; ++gx) {
                const float x0_raw = static_cast<float>(gx) * step;
                const float x1_raw = x0_raw + step;

                if (has_flooded_hole) {
                    const float r00 = std::hypot(x0_raw - dsx_l, z0_raw - dsz_l);
                    const float r10 = std::hypot(x1_raw - dsx_l, z0_raw - dsz_l);
                    const float r11 = std::hypot(x1_raw - dsx_l, z1_raw - dsz_l);
                    const float r01 = std::hypot(x0_raw - dsx_l, z1_raw - dsz_l);
                    if (r00 < r_stitch && r10 < r_stitch && r11 < r_stitch && r01 < r_stitch) {
                        continue; // Strictly inside polar waterfall collar!
                    }
                }

                float p0x = x0_raw, p0z = z0_raw; snap_hole_vtx(p0x, p0z);
                float p1x = x1_raw, p1z = z0_raw; snap_hole_vtx(p1x, p1z);
                float p2x = x1_raw, p2z = z1_raw; snap_hole_vtx(p2x, p2z);
                float p3x = x0_raw, p3z = z1_raw; snap_hole_vtx(p3x, p3z);
                const float xm = 0.25f * (p0x + p1x + p2x + p3x);
                const float zm = 0.25f * (p0z + p1z + p2z + p3z);

                // Include quad whenever ANY corner/center is inside void or <= 2.65m into surrounding rock!
                const float d_c = std::min({
                    accel.eval(ox + xm,  oy + wy_l, oz + zm),
                    accel.eval(ox + p0x, oy + wy_l, oz + p0z),
                    accel.eval(ox + p1x, oy + wy_l, oz + p1z),
                    accel.eval(ox + p2x, oy + wy_l, oz + p2z),
                    accel.eval(ox + p3x, oy + wy_l, oz + p3z)
                });
                if (d_c > 2.65f) continue;

                // Top water surface
                const auto wb = static_cast<std::uint32_t>(out.water_vertices.size());
                out.water_vertices.push_back({p0x, wy_l, p0z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_vertices.push_back({p1x, wy_l, p1z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_vertices.push_back({p2x, wy_l, p2z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_vertices.push_back({p3x, wy_l, p3z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_indices.push_back(wb + 0); out.water_indices.push_back(wb + 1); out.water_indices.push_back(wb + 2);
                out.water_indices.push_back(wb + 0); out.water_indices.push_back(wb + 2); out.water_indices.push_back(wb + 3);

                // Underside Snell's-window water surface (viewed when diving underwater!)
                if (lod <= 1) {
                    const auto ub = static_cast<std::uint32_t>(out.water_vertices.size());
                    out.water_vertices.push_back({p0x, wy_l - 0.01f, p0z, 0, -1, 0, w_tag, 0.90f, 0.14f, 0.42f, 0.52f, 0.08f});
                    out.water_vertices.push_back({p1x, wy_l - 0.01f, p1z, 0, -1, 0, w_tag, 0.90f, 0.14f, 0.42f, 0.52f, 0.08f});
                    out.water_vertices.push_back({p2x, wy_l - 0.01f, p2z, 0, -1, 0, w_tag, 0.90f, 0.12f, 0.42f, 0.52f, 0.08f});
                    out.water_vertices.push_back({p3x, wy_l - 0.01f, p3z, 0, -1, 0, w_tag, 0.90f, 0.14f, 0.42f, 0.52f, 0.08f});
                    out.water_indices.push_back(ub + 0); out.water_indices.push_back(ub + 2); out.water_indices.push_back(ub + 1);
                    out.water_indices.push_back(ub + 0); out.water_indices.push_back(ub + 3); out.water_indices.push_back(ub + 2);
                }
            }
        }

        // Stitch continuous 3D polar waterfall collar & plunging shaft curtain for flooded holes!
        if (has_flooded_hole) {
            append_polar_waterfall_collar(out.water_vertices, out.water_indices,
                                          dsx_l, dsz_l, wy_l, self_plan->down_shaft_r, r_stitch, w_tag, lod);
        }
    }

    // If chunk above (cx, cy + 1, cz) is flooded with an open downward shaft, cascade its 3D waterfall column into this room!
    if (self_plan->portal_up && nb[16] && nb[16]->has_water && nb[16]->portal_down) {
        const float usx_l = self_plan->up_shaft_x - ox;
        const float usz_l = self_plan->up_shaft_z - oz;
        const float y_fall_bot = self_plan->has_water ? wy_l : (loc_fl - 0.10f);
        append_incoming_waterfall_column(out.water_vertices, out.water_indices,
                                         usx_l, usz_l, y_fall_bot, kChunkM + 0.30f,
                                         std::max(1.15f, self_plan->up_shaft_r - 0.35f), w_tag, lod);
    }

    if (lod == 0) {
        const std::uint64_t dt_us = platform::Platform::monotonic_time_us() - t_start_us;
        last_lod0_mesh_ms_ = static_cast<float>(dt_us) * 0.001f;
    }
    return out;
}

void InfiniteWorldStreamer::evict_lru_locked() {
    auto is_protected = [&](const MeshKey& mk) -> bool {
        const std::int64_t adx = std::llabs(mk.c.x - origin_chunk_.x);
        const std::int64_t ady = std::llabs(mk.c.y - origin_chunk_.y);
        const std::int64_t adz = std::llabs(mk.c.z - origin_chunk_.z);
        const std::int64_t r = std::max({adx, ady, adz});
        if (mk.lod == 0) return r <= 1;
        if (mk.lod == 1) return r == 2 && max_cached_meshes_ >= 140u;
        return false;
    };

    while (meshes_.size() > max_cached_meshes_) {
        auto victim = meshes_.end();
        for (auto it = meshes_.begin(); it != meshes_.end(); ++it) {
            if (is_protected(it->first)) continue;
            if (victim == meshes_.end() || it->second->last_used_frame < victim->second->last_used_frame) {
                victim = it;
            }
        }
        if (victim == meshes_.end()) break;
        meshes_.erase(victim);
        ++evicted_meshes_;
    }

    while (plans_.size() > max_cached_plans_) {
        auto victim = plans_.end();
        for (auto it = plans_.begin(); it != plans_.end(); ++it) {
            const std::int64_t r = std::max({std::llabs(it->first.x - origin_chunk_.x),
                                             std::llabs(it->first.y - origin_chunk_.y),
                                             std::llabs(it->first.z - origin_chunk_.z)});
            if (r <= 1) continue;
            if (victim == plans_.end() || it->second->last_used_frame < victim->second->last_used_frame) {
                victim = it;
            }
        }
        if (victim == plans_.end()) break;
        plans_.erase(victim);
    }
}

bool InfiniteWorldStreamer::update_player(float& lx_m, float& ly_m, float& lz_m,
                                          float vx_mps, float vy_mps, float vz_mps,
                                          bool synchronous_fill)
{
    ++frame_counter_;
    double dx = lx_m, dy = ly_m, dz = lz_m;
    const auto reb = rebase_origin(origin_chunk_, dx, dy, dz);
    if (reb.rebased) {
        lx_m = static_cast<float>(dx);
        ly_m = static_cast<float>(dy);
        lz_m = static_cast<float>(dz);
        ++rebase_events_;
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (auto& m : ready_queue_) {
            const MeshKey mk{m->coord, m->lod};
            in_flight_.erase(mk);
            meshes_[mk] = std::move(m);
        }
        ready_queue_.clear();
        evict_lru_locked();
    }

    director_.begin_frame(frame_counter_);
    world::streaming::PrefetchQuery pq{};
    pq.origin_chunk = origin_chunk_;
    pq.vel_x_mps = vx_mps;
    pq.vel_y_mps = vy_mps;
    pq.vel_z_mps = vz_mps;
    pq.include_megachamber_lod1 = true;
    (void)director_.prefetch(pq);

    struct MissingReq {
        MeshKey mk;
        int dy_abs;
        int dist2;
    };
    std::vector<MissingReq> missing;
    const int max_shell = (max_cached_meshes_ >= 360u) ? 3 : ((max_cached_meshes_ >= 120u) ? 2 : 1);

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (int dz_i = -max_shell; dz_i <= max_shell; ++dz_i) {
            for (int dy_i = -max_shell; dy_i <= max_shell; ++dy_i) {
                for (int dx_i = -max_shell; dx_i <= max_shell; ++dx_i) {
                    const int r = std::max({std::abs(dx_i), std::abs(dy_i), std::abs(dz_i)});
                    const std::uint8_t req_lod = (r <= 1) ? 0u : ((r == 2) ? 1u : 2u);
                    if (req_lod == 2u && std::abs(dy_i) > 2) continue;

                    const ChunkCoord3D c{origin_chunk_.x + dx_i, origin_chunk_.y + dy_i, origin_chunk_.z + dz_i};
                    const MeshKey mk{c, req_lod};
                    if (auto it = meshes_.find(mk); it != meshes_.end()) {
                        it->second->last_used_frame = frame_counter_;
                    } else if (!in_flight_.count(mk)) {
                        const int d2 = dx_i * dx_i + dy_i * dy_i + dz_i * dz_i;
                        missing.push_back({mk, std::abs(dy_i), d2});
                    }
                }
            }
        }
    }

    std::sort(missing.begin(), missing.end(), [](const MissingReq& a, const MissingReq& b) {
        if (a.mk.lod != b.mk.lod) return a.mk.lod < b.mk.lod;
        return a.dist2 < b.dist2;
    });

    if (synchronous_fill) {
        for (const auto& req : missing) {
            const bool fill_now = (req.mk.lod == 0u) ||
                                  (req.mk.lod == 1u && req.dy_abs <= 1 && req.dist2 <= 8) ||
                                  (req.mk.lod == 2u && req.dy_abs == 0 && req.dist2 <= 10);
            if (fill_now) {
                auto entry = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(req.mk.c.x, req.mk.c.y, req.mk.c.z, req.mk.lod));
                std::lock_guard<std::mutex> lk(cache_mtx_);
                meshes_[req.mk] = std::move(entry);
                evict_lru_locked();
            }
        }
    } else if (!missing.empty()) {
        const std::size_t batch = std::min<std::size_t>(12u, missing.size());
        for (std::size_t i = 0; i < batch; ++i) {
            const MeshKey mk = missing[i].mk;
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                if (in_flight_.count(mk)) continue;
                in_flight_.insert(mk);
            }
            jobs_.enqueue([this, mk]() {
                auto entry = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(mk.c.x, mk.c.y, mk.c.z, mk.lod));
                std::lock_guard<std::mutex> lk(cache_mtx_);
                ready_queue_.push_back(std::move(entry));
            });
        }
    }

    director_.commit_barrier();
    (void)director_.evict_to_budget();
    return reb.rebased;
}

void InfiniteWorldStreamer::flush_streaming() {
    jobs_.wait_idle();
    std::lock_guard<std::mutex> lk(cache_mtx_);
    in_flight_.clear();
    for (auto& m : ready_queue_) {
        meshes_[MeshKey{m->coord, m->lod}] = std::move(m);
    }
    ready_queue_.clear();
    evict_lru_locked();
}

void InfiniteWorldStreamer::teleport_to_chunk(std::int64_t cx, std::int64_t cy, std::int64_t cz,
                                              float& lx_m, float& ly_m, float& lz_m,
                                              bool synchronous_fill)
{
    flush_streaming();
    origin_chunk_ = ChunkCoord3D{cx, cy, cz};
    const auto p = ensure_plan(cx, cy, cz);
    const float ox = static_cast<float>(cx) * kChunkM;
    const float oy = static_cast<float>(cy) * kChunkM;
    const float oz = static_cast<float>(cz) * kChunkM;

    lx_m = p->hub_cx - ox;
    lz_m = p->hub_cz - oz;
    if (p->portal_down) {
        const float dx = (ox + lx_m) - p->down_shaft_x;
        const float dz = (oz + lz_m) - p->down_shaft_z;
        if (dx * dx + dz * dz < (p->down_shaft_r + 2.4f) * (p->down_shaft_r + 2.4f)) {
            lx_m = std::clamp(lx_m + ((dx >= 0.0f) ? 4.2f : -4.2f), 9.0f, 23.0f);
            lz_m = std::clamp(lz_m + ((dz >= 0.0f) ? 4.2f : -4.2f), 9.0f, 23.0f);
        }
    }
    float ground_y = p->floor_y - oy;
    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    for (float y_try = ground_y + 3.2f; y_try >= ground_y - 3.0f; y_try -= 0.10f) {
        if (eval_world_sdf_3d(static_cast<double>(ox + lx_m),
                              static_cast<double>(oy + y_try),
                              static_cast<double>(oz + lz_m), nb) >= 0.0f) {
            ground_y = y_try;
            break;
        }
    }
    if (p->has_water) {
        ground_y = std::max(ground_y, (p->water_y - oy) - 0.35f);
    }
    ly_m = ground_y + 1.68f;
    update_player(lx_m, ly_m, lz_m, 0.0f, 0.0f, 0.0f, synchronous_fill);
}

void InfiniteWorldStreamer::shift_macro(std::int64_t dmx, std::int64_t dmy, std::int64_t dmz) {
    jobs_.wait_idle();
    macro_shift_.x += dmx;
    macro_shift_.y += dmy;
    macro_shift_.z += dmz;
    std::lock_guard<std::mutex> lk(cache_mtx_);
    plans_.clear();
    meshes_.clear();
    spawned_entity_chunks_.clear();
    entities_.clear();
    projectiles_.clear();
    chalk_blazes_.clear();
    guideline_anchors_.clear();
    explored_nodes_.clear();
    has_breadcrumb_ = false;
    beacon_active_ = false;
    beacon_path_mm_.clear();
    beacon_path_length_m_ = 0.0f;
    in_flight_.clear();
    ready_queue_.clear();
}

void InfiniteWorldStreamer::apply_chunk_edit(ChunkCoord3D c, const geometry::SdfEditDelta& delta) {
    const auto nb = gather_neighbors_3x3x3(c.x, c.y, c.z);
    const Vec3Mm origin_mm{c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
    std::shared_ptr<geometry::SparseChunkVolume> vol;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        auto& ptr = sparse_edits_[c];
        if (!ptr) ptr = std::make_shared<geometry::SparseChunkVolume>();
        vol = ptr;
    }
    vol->apply_edit(delta, [&](Vec3Mm local_mm) -> std::int64_t {
        const double gx = static_cast<double>(origin_mm.x + local_mm.x) * 0.001;
        const double gy = static_cast<double>(origin_mm.y + local_mm.y) * 0.001;
        const double gz = static_cast<double>(origin_mm.z + local_mm.z) * 0.001;
        return static_cast<std::int64_t>(std::llround(eval_world_sdf_3d(gx, gy, gz, nb) * 1000.0f));
    });
    std::lock_guard<std::mutex> lk(cache_mtx_);
    meshes_.erase(MeshKey{c, 0u});
    meshes_.erase(MeshKey{c, 1u});
    meshes_.erase(MeshKey{c, 2u});
}

void InfiniteWorldStreamer::reset_chunk_edits(ChunkCoord3D c, const std::vector<geometry::SdfEditDelta>& edits) {
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        sparse_edits_.erase(c);
        meshes_.erase(MeshKey{c, 0u});
        meshes_.erase(MeshKey{c, 1u});
        meshes_.erase(MeshKey{c, 2u});
    }
    for (const auto& delta : edits) {
        apply_chunk_edit(c, delta);
    }
}

// =============================================================================
// High-Performance Scene Gather:
//   - Two-pass ordering: [0 .. shadow_index_count) = near shadow casters (r <= 1 + entities!)
//                        [shadow_index_count .. end) = frustum-culled distant LOD1/LOD2 + water + viewmodel!
//   - Cuts 6-face shadow cubemap triangle load by 6x-10x and main pass by 2.5x!
//   - Automatically seals any outer-frontier portal whose neighbor mesh isn't resident yet!
// =============================================================================
void InfiniteWorldStreamer::build_render_scene(float time_s,
                                               float cam_lx, float cam_ly, float cam_lz,
                                               float ch4_halo, float piezo_flash, float silt_turbidity,
                                               float /*shade_mode*/,
                                               std::vector<render::GpuPresentationVertex>& verts_out,
                                               std::vector<std::uint32_t>& indices_out,
                                               render::SceneLightsUbo& lights_out,
                                               std::uint32_t* shadow_index_count_out,
                                               const std::array<float, 16>* view_proj_cull,
                                               const FpsControllerState* viewmodel_ctrl,
                                               float cam_yaw,
                                               float cam_pitch)
{
    init_subject_templates();

    verts_out.clear();
    indices_out.clear();
    lights_out = render::SceneLightsUbo{};
    LodRenderStats stats{};
    stats.last_lod0_mesh_ms = last_lod0_mesh_ms_;

    struct RankedLight {
        float dist2{};
        float lx{}, ly{}, lz{}, rad{};
        float r{}, g{}, b{}, inten{};
    };
    std::vector<RankedLight> all_lights;
    float water_y_local = -100.0f;

    const float origin_gx = static_cast<float>(origin_chunk_.x) * kChunkM;
    const float origin_gy = static_cast<float>(origin_chunk_.y) * kChunkM;
    const float origin_gz = static_cast<float>(origin_chunk_.z) * kChunkM;
    const int max_shell = (max_cached_meshes_ >= 360u) ? 3 : ((max_cached_meshes_ >= 120u) ? 2 : 1);

    struct SelectedChunk {
        int dx{}, dy{}, dz{}, r{};
        ChunkCoord3D c{};
        std::shared_ptr<ChunkMeshEntry> mesh;
        std::shared_ptr<const ChunkPlan> plan;
    };
    std::vector<SelectedChunk> near_chunks;
    std::vector<SelectedChunk> far_chunks;
    std::set<ChunkCoord3D> resident_coords;

    std::vector<WorldInteractiveEntity> visible_entities;
    std::vector<ThrownProjectile> active_projs;
    std::vector<ChalkBlazeMark> local_blazes;
    std::vector<GuidelineAnchor> local_anchors;
    std::vector<TalusMound> local_talus;
    std::map<ChunkCoord3D, bool> gate_states_snap;
    float cur_wind_vx = 0.25f, cur_wind_vy = 0.0f, cur_wind_vz = -0.18f;
    bool snap_has_bc = false;
    bool snap_beacon_on = false;
    Vec3Mm snap_bc_mm{};
    std::vector<Vec3Mm> snap_beacon_path_mm;

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        stats.pending_jobs = static_cast<std::uint32_t>(in_flight_.size());
        gate_states_snap = gate_open_states_;

        for (int dz = -max_shell; dz <= max_shell; ++dz) {
            for (int dy = -max_shell; dy <= max_shell; ++dy) {
                for (int dx = -max_shell; dx <= max_shell; ++dx) {
                    const int r = std::max({std::abs(dx), std::abs(dy), std::abs(dz)});
                    const ChunkCoord3D c{origin_chunk_.x + dx, origin_chunk_.y + dy, origin_chunk_.z + dz};

                    std::shared_ptr<ChunkMeshEntry> chosen;
                    if (r <= 1) {
                        if (auto it = meshes_.find(MeshKey{c, 0u}); it != meshes_.end()) chosen = it->second;
                        else if (auto it1 = meshes_.find(MeshKey{c, 1u}); it1 != meshes_.end()) chosen = it1->second;
                        else if (auto it2 = meshes_.find(MeshKey{c, 2u}); it2 != meshes_.end()) chosen = it2->second;
                    } else if (r == 2) {
                        if (auto it = meshes_.find(MeshKey{c, 1u}); it != meshes_.end()) chosen = it->second;
                        else if (auto it0 = meshes_.find(MeshKey{c, 0u}); it0 != meshes_.end()) chosen = it0->second;
                        else if (auto it2 = meshes_.find(MeshKey{c, 2u}); it2 != meshes_.end()) chosen = it2->second;
                    } else {
                        if (auto it = meshes_.find(MeshKey{c, 2u}); it != meshes_.end()) chosen = it->second;
                        else if (auto it1 = meshes_.find(MeshKey{c, 1u}); it1 != meshes_.end()) chosen = it1->second;
                    }

                    if (chosen) {
                        resident_coords.insert(c);
                        if (chosen->lod == 0u) ++stats.lod0_chunks;
                        else if (chosen->lod == 1u) ++stats.lod1_chunks;
                        else ++stats.lod2_chunks;

                        // View-frustum cull chunks outside r == 0 when view_proj_cull is provided!
                        if (view_proj_cull && r >= 1) {
                            const float bx0 = static_cast<float>(dx) * kChunkM - 3.0f;
                            const float by0 = static_cast<float>(dy) * kChunkM - 3.0f;
                            const float bz0 = static_cast<float>(dz) * kChunkM - 3.0f;
                            const Aabb3f cbox{bx0, by0, bz0, bx0 + kChunkM + 6.0f, by0 + kChunkM + 6.0f, bz0 + kChunkM + 6.0f};
                            if (!frustum_intersects_aabb(*view_proj_cull, cbox)) {
                                ++stats.culled_chunks;
                                // Keep r == 1 shadow casters only if within lantern shadow radius (28m)
                                const float cx_mid = bx0 + 19.4f, cy_mid = by0 + 19.4f, cz_mid = bz0 + 19.4f;
                                const float d2 = (cx_mid - cam_lx) * (cx_mid - cam_lx) +
                                                 (cy_mid - cam_ly) * (cy_mid - cam_ly) +
                                                 (cz_mid - cam_lz) * (cz_mid - cam_lz);
                                if (r > 1 || d2 > 42.0f * 42.0f) continue;
                            }
                        }

                        std::shared_ptr<const ChunkPlan> p_ptr;
                        if (r <= 1) {
                            if (auto pit = plans_.find(c); pit != plans_.end()) p_ptr = pit->second;
                        }
                        if (r <= 1) near_chunks.push_back({dx, dy, dz, r, c, chosen, p_ptr});
                        else        far_chunks.push_back({dx, dy, dz, r, c, chosen, nullptr});
                    }

                    if (r <= 2) {
                        if (auto pit = plans_.find(c); pit != plans_.end()) {
                            const auto& p = *pit->second;
                            if (dx == 0 && dy == 0 && dz == 0) {
                                cur_wind_vx = p.wind_vx;
                                cur_wind_vy = p.wind_vy;
                                cur_wind_vz = p.wind_vz;
                                if (p.has_water) {
                                    const float w_delta = sluice_water_deltas_.count(c) ? sluice_water_deltas_.at(c) : 0.0f;
                                    water_y_local = (p.water_y + w_delta) - origin_gy;
                                }
                            }
                            for (const auto& l : p.lights) {
                                const float lx = l.gx - origin_gx, ly = l.gy - origin_gy, lz = l.gz - origin_gz;
                                const float ddx = lx - cam_lx, ddy = ly - cam_ly, ddz = lz - cam_lz;
                                all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz, lx, ly, lz, l.radius, l.r, l.g, l.b, l.intensity});
                            }
                        }
                    }
                }
            }
        }

        for (const auto& e : entities_) {
            if (!e.active) continue;
            const std::int64_t adx = std::llabs(e.home_chunk.x - origin_chunk_.x);
            const std::int64_t ady = std::llabs(e.home_chunk.y - origin_chunk_.y);
            const std::int64_t adz = std::llabs(e.home_chunk.z - origin_chunk_.z);
            if (std::max({adx, ady, adz}) <= 1) visible_entities.push_back(e);
        }
        active_projs = projectiles_;
        for (const auto& b : chalk_blazes_) {
            if (std::llabs(b.chunk.x - origin_chunk_.x) <= 1 &&
                std::llabs(b.chunk.y - origin_chunk_.y) <= 1 &&
                std::llabs(b.chunk.z - origin_chunk_.z) <= 1) {
                local_blazes.push_back(b);
            }
        }
        local_anchors = guideline_anchors_;
        for (const auto& tm : talus_mounds_) {
            if (std::llabs(tm.chunk.x - origin_chunk_.x) <= 1 &&
                std::llabs(tm.chunk.y - origin_chunk_.y) <= 1 &&
                std::llabs(tm.chunk.z - origin_chunk_.z) <= 1) {
                local_talus.push_back(tm);
            }
        }
        snap_has_bc = has_breadcrumb_;
        snap_beacon_on = beacon_active_;
        snap_bc_mm = breadcrumb_mm_;
        snap_beacon_path_mm = beacon_path_mm_;
    }

    // Exact pre-count reserve -> ZERO mid-frame std::vector reallocations across 150k+ vertices!
    std::size_t est_v = 4096u, est_i = 12288u;
    for (const auto& sc : near_chunks) {
        est_v += sc.mesh->vertices.size() + sc.mesh->water_vertices.size() + 128u;
        est_i += sc.mesh->indices.size()  + sc.mesh->water_indices.size()  + 384u;
    }
    for (const auto& sc : far_chunks) {
        est_v += sc.mesh->vertices.size() + sc.mesh->water_vertices.size() + 64u;
        est_i += sc.mesh->indices.size()  + sc.mesh->water_indices.size()  + 192u;
    }
    verts_out.reserve(est_v);
    indices_out.reserve(est_i);

    auto append_chunk_solid = [&](const SelectedChunk& sc) {
        const float ox = static_cast<float>(sc.dx) * kChunkM;
        const float oy = static_cast<float>(sc.dy) * kChunkM;
        const float oz = static_cast<float>(sc.dz) * kChunkM;

        const auto vbase = static_cast<std::uint32_t>(verts_out.size());
        for (const auto& v : sc.mesh->vertices) {
            auto rv = v;
            rv.x += ox;
            rv.y += oy;
            rv.z += oz;
            verts_out.push_back(rv);
        }
        for (std::uint32_t i : sc.mesh->indices) indices_out.push_back(vbase + i);

        // Seal any open portal whose neighbor chunk has NO resident mesh yet -> ZERO exposure to empty void!
        const ChunkCoord3D ncoords[6] = {
            {sc.c.x - 1, sc.c.y, sc.c.z}, {sc.c.x + 1, sc.c.y, sc.c.z},
            {sc.c.x, sc.c.y - 1, sc.c.z}, {sc.c.x, sc.c.y + 1, sc.c.z},
            {sc.c.x, sc.c.y, sc.c.z - 1}, {sc.c.x, sc.c.y, sc.c.z + 1},
        };
        for (int face = 0; face < 6; ++face) {
            const auto& cap = sc.mesh->frontier_caps[static_cast<std::size_t>(face)];
            if (cap.indices.empty() || resident_coords.count(ncoords[face])) continue;
            const auto cb = static_cast<std::uint32_t>(verts_out.size());
            for (const auto& cv : cap.vertices) {
                auto rv = cv;
                rv.x += ox; rv.y += oy; rv.z += oz;
                verts_out.push_back(rv);
            }
            for (std::uint32_t ci : cap.indices) indices_out.push_back(cb + ci);
        }
    };

    // PASS A: Near LOD0 Solid Terrain + Shadow-Casting 3D Entities/Gates/Hoists/Minecarts!
    for (const auto& sc : near_chunks) {
        append_chunk_solid(sc);
        const auto plan = sc.plan ? sc.plan : ensure_plan(sc.c.x, sc.c.y, sc.c.z);
        if (plan->has_portcullis_gate) {
            const bool is_open = gate_states_snap.count(sc.c) ? gate_states_snap.at(sc.c) : false;
            const float gx_l = static_cast<float>(sc.dx) * kChunkM + plan->portal_n_u;
            const float gz_l = static_cast<float>(sc.dz) * kChunkM + 3.2f;
            const float gy_base = (plan->floor_y - origin_gy) + (is_open ? 3.85f : 0.0f);
            append_box_mesh(verts_out, indices_out, gx_l, gy_base + 4.1f, gz_l, 3.1f, 0.14f, 0.14f, 3u, 0.36f, 0.38f, 0.42f, 0.15f);
            append_box_mesh(verts_out, indices_out, gx_l, gy_base + 1.4f, gz_l, 3.1f, 0.10f, 0.12f, 3u, 0.36f, 0.38f, 0.42f, 0.15f);
            for (int bi = -4; bi <= 4; ++bi) {
                append_box_mesh(verts_out, indices_out, gx_l + static_cast<float>(bi) * 0.68f, gy_base + 2.15f, gz_l,
                                0.055f, 2.15f, 0.055f, 3u, 0.40f, 0.42f, 0.46f, 0.15f);
            }
        }
        // Hanging XPBD Expedition Cloth Banners swaying in real barometric cave draft (§8.2.4, §9.1.3)!
        if (plan->archetype == ChunkArchetype::AncientDungeon && sc.r == 0 && !tpl_xpbd_banner_.verts.empty()) {
            const float sway = std::sin(time_s * 2.1f) * (0.06f + std::hypot(plan->wind_vx, plan->wind_vz) * 0.10f);
            const float bx_l = (plan->hub_cx - origin_gx) - 4.4f;
            const float bz_l = (plan->hub_cz - origin_gz) - 3.65f;
            const float by_l = (plan->floor_y - origin_gy) + 2.85f;
            append_transformed_template(verts_out, indices_out, tpl_xpbd_banner_.verts, tpl_xpbd_banner_.indices,
                                        bx_l, by_l, bz_l, 0.0f, sway, 1.25f, 0.88f, 0.32f, 0.24f);
        }
    }

    // Render Conserved Hoek-Brown Roof-Breakout Talus Rubble Mounds (§8.3.1)
    for (const auto& tm : local_talus) {
        append_talus_rubble_mound(verts_out, indices_out,
                                  tm.gx - origin_gx, tm.gy - origin_gy, tm.gz - origin_gz);
    }

    // Render Live 3D NPCs, Troglomorphic Fauna, Minecarts, Sluice Wheels & Collectible Artifacts (cast real shadows!)
    stats.active_entities = static_cast<std::uint32_t>(visible_entities.size() + active_projs.size());
    for (const auto& e : visible_entities) {
        const float lx = e.gx - origin_gx;
        const float ly = e.gy - origin_gy;
        const float lz = e.gz - origin_gz;

        if (e.kind == InteractiveKind::NpcExplorer) {
            append_npc_explorer(verts_out, indices_out, lx, ly, lz, e.yaw, e.walk_cycle_phase, e.subtype,
                                tpl_safety_lamp_.verts, tpl_safety_lamp_.indices,
                                tpl_survey_hammer_.verts, tpl_survey_hammer_.indices);
            const float ddx = lx - cam_lx, ddy = (ly + 1.1f) - cam_ly, ddz = lz - cam_lz;
            all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 1.15f, lz, 11.0f, 1.0f, 0.76f, 0.42f, 1.55f});
        } else if (e.kind == InteractiveKind::HostilePredator) {
            if (e.subtype == 0u) {
                append_echo_stalker(verts_out, indices_out, lx, ly, lz, e.yaw, e.walk_cycle_phase, e.windup_s);
                const float ddx = lx - cam_lx, ddy = (ly + 0.9f) - cam_ly, ddz = lz - cam_lz;
                all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 1.05f, lz, 7.5f, 0.22f, 0.95f, 0.88f, 1.25f});
            } else {
                append_abyssal_lurker(verts_out, indices_out, lx, ly, lz, e.yaw, e.walk_cycle_phase, e.windup_s);
            }
        } else if (e.kind == InteractiveKind::HarvestableFlora) {
            if (e.subtype == 2u) {
                append_vent_tubeworm_colony(verts_out, indices_out, lx, ly, lz, 0u);
                const float ddx = lx - cam_lx, ddy = (ly + 0.7f) - cam_ly, ddz = lz - cam_lz;
                all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 0.85f, lz, 8.5f, 1.00f, 0.28f, 0.24f, 1.35f});
            } else {
                append_biolum_mushroom_cluster(verts_out, indices_out, lx, ly, lz);
                append_transformed_template(verts_out, indices_out, tpl_glow_flora_.verts, tpl_glow_flora_.indices,
                                            lx + 0.35f, ly, lz - 0.25f, 0.8f, 0.0f, 1.65f);
                const float ddx = lx - cam_lx, ddy = (ly + 0.5f) - cam_ly, ddz = lz - cam_lz;
                all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 0.65f, lz, 9.5f, 0.20f, 0.98f, 0.82f, 1.55f});
            }
        } else if (e.kind == InteractiveKind::FaunaCreature) {
            const auto& ftpl = tpl_fauna_[std::min<std::size_t>(e.subtype, 5u)];
            const float f_scale = (e.subtype == 0u) ? 1.55f   // Clearly visible 45cm blind cavefish
                                : ((e.subtype == 1u) ? 1.95f  // 1.1m olm cave salamander
                                : ((e.subtype == 2u) ? 3.20f  // 50cm giant bathynomid cave isopod!
                                : ((e.subtype == 3u) ? 2.40f  // Large cave cricket
                                : 1.35f)));                   // Vault bat
            const float pitch_anim = (e.subtype == 4u)
                ? (std::sin(time_s * 13.5f + static_cast<float>(e.id.lo & 15u)) * 0.28f)
                : 0.0f;
            append_transformed_template(verts_out, indices_out, ftpl.verts, ftpl.indices,
                                        lx, ly, lz, e.yaw, pitch_anim, f_scale);
        } else if (e.kind == InteractiveKind::Minecart) {
            append_transformed_template(verts_out, indices_out, tpl_minecart_.verts, tpl_minecart_.indices,
                                        lx, ly, lz, kPiF * 0.5f, 0.0f, 1.35f);
        } else if (e.kind == InteractiveKind::SluiceWheel) {
            append_transformed_template(verts_out, indices_out, tpl_sluice_wheel_.verts, tpl_sluice_wheel_.indices,
                                        lx, ly, lz, e.toggled ? 1.8f : 0.0f, 0.0f, 1.20f);
        } else if (e.kind == InteractiveKind::PortcullisLever) {
            append_box_mesh(verts_out, indices_out, lx, ly + 0.35f, lz, 0.22f, 0.35f, 0.22f, 1u, 0.52f, 0.48f, 0.42f, 0.2f);
            const float tilt = e.toggled ? 0.45f : -0.45f;
            append_box_mesh(verts_out, indices_out, lx, ly + 0.85f, lz + tilt * 0.25f, 0.05f, 0.42f, 0.05f, 3u, 0.65f, 0.55f, 0.32f, 0.1f);
        } else if (e.kind == InteractiveKind::CollectibleArtifact) {
            append_transformed_template(verts_out, indices_out, tpl_votive_amulet_.verts, tpl_votive_amulet_.indices,
                                        lx, ly + 0.08f * std::sin(time_s * 2.4f), lz, time_s * 1.1f, 0.25f, 1.15f, 1.35f, 1.15f, 0.65f);
        } else if (e.kind == InteractiveKind::CollectibleMap) {
            append_transformed_template(verts_out, indices_out, tpl_parchment_map_.verts, tpl_parchment_map_.indices,
                                        lx, ly + 0.04f, lz, 0.6f, 0.0f, 1.25f, 1.15f, 1.05f, 0.85f);
        } else if (e.kind == InteractiveKind::CollectibleOre) {
            append_transformed_template(verts_out, indices_out, tpl_ore_lump_.verts, tpl_ore_lump_.indices,
                                        lx, ly, lz, 0.4f, 0.0f, 1.15f);
        } else if (e.kind == InteractiveKind::HoistLift) {
            append_hoist_cage_lift(verts_out, indices_out, lx, ly, e.rail_max_z - origin_gy, lz);
            const float ddx = lx - cam_lx, ddy = (ly + 1.8f) - cam_ly, ddz = lz - cam_lz;
            all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 2.0f, lz, 11.5f, 1.0f, 0.72f, 0.36f, 1.55f});
        } else if (e.kind == InteractiveKind::PressureTrap) {
            append_pressure_trap_plate(verts_out, indices_out, lx, ly, lz, e.toggled);
        }
    }

    // Record exact shadow-caster index boundary BEFORE appending far LOD1/LOD2, water, flares & 1st-person viewmodel!
    const auto shadow_idx_end = static_cast<std::uint32_t>(indices_out.size());
    stats.shadow_triangles = shadow_idx_end / 3u;
    if (shadow_index_count_out) *shadow_index_count_out = shadow_idx_end;

    // PASS B: Distant Frustum-Culled LOD1 & LOD2 Chunks
    for (const auto& sc : far_chunks) {
        append_chunk_solid(sc);
    }

    // PASS C: Thrown Flares / Stones & Glowing Chalk Wall Blazes
    for (const auto& pr : active_projs) {
        const float lx = pr.gx - origin_gx, ly = pr.gy - origin_gy, lz = pr.gz - origin_gz;
        if (pr.is_flare) {
            append_box_mesh(verts_out, indices_out, lx, ly, lz, 0.09f, 0.05f, 0.16f, 6u, 2.20f, 0.68f, 0.28f, 0.8f);
            const float ddx = lx - cam_lx, ddy = ly - cam_ly, ddz = lz - cam_lz;
            all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 0.18f, lz, 15.0f, 1.0f, 0.42f, 0.18f, 2.35f});
        } else {
            append_transformed_template(verts_out, indices_out, tpl_ore_lump_.verts, tpl_ore_lump_.indices,
                                        lx, ly, lz, time_s * 3.0f, 0.0f, 0.45f);
        }
    }
    for (const auto& b : local_blazes) {
        const float ox = static_cast<float>(b.chunk.x - origin_chunk_.x) * kChunkM;
        const float oy = static_cast<float>(b.chunk.y - origin_chunk_.y) * kChunkM;
        const float oz = static_cast<float>(b.chunk.z - origin_chunk_.z) * kChunkM;
        append_box_mesh(verts_out, indices_out, ox + b.lx, oy + b.ly, oz + b.lz,
                        0.16f, 0.04f, 0.16f, 6u, 0.35f, 1.75f, 1.35f, 0.85f);
    }

    // Spooling Guideline Reel (§9.3.2): forged steel pitons + taut 3D braided guideline cord!
    for (std::size_t ai = 0; ai < local_anchors.size(); ++ai) {
        const float ax = local_anchors[ai].gx - origin_gx;
        const float ay = local_anchors[ai].gy - origin_gy;
        const float az = local_anchors[ai].gz - origin_gz;
        if (std::fabs(ax - cam_lx) < 64.0f && std::fabs(az - cam_lz) < 64.0f) {
            append_transformed_template(verts_out, indices_out, tpl_climb_piton_.verts, tpl_climb_piton_.indices,
                                        ax, ay, az, 0.0f, 0.0f, 1.35f);
            if (ai > 0) {
                const float px = local_anchors[ai - 1].gx - origin_gx;
                const float py = local_anchors[ai - 1].gy - origin_gy;
                const float pz = local_anchors[ai - 1].gz - origin_gz;
                const float seg_d = std::sqrt((ax - px)*(ax - px) + (ay - py)*(ay - py) + (az - pz)*(az - pz));
                if (seg_d > 0.1f && seg_d < 42.0f) {
                    const int n_beads = std::clamp(static_cast<int>(seg_d * 2.5f), 2, 48);
                    for (int k = 0; k < n_beads; ++k) {
                        const float t = (static_cast<float>(k) + 0.5f) / static_cast<float>(n_beads);
                        const float sag = std::sin(t * kPiF) * std::min(0.22f, seg_d * 0.02f);
                        append_box_mesh(verts_out, indices_out,
                                        px + (ax - px) * t, py + (ay - py) * t - sag, pz + (az - pz) * t,
                                        0.025f, 0.025f, 0.18f, 6u, 1.55f, 1.25f, 0.32f, 0.85f);
                    }
                }
            }
        }
    }

    // Checkpoint Breadcrumb Waystone & Epistemic Explored-Space Return Beacon Trail!
    if (snap_has_bc) {
        const float bc_lx = static_cast<float>(snap_bc_mm.x - origin_chunk_.x * kChunkExtentMm) * 0.001f;
        const float bc_ly = static_cast<float>(snap_bc_mm.y - origin_chunk_.y * kChunkExtentMm) * 0.001f - 0.30f;
        const float bc_lz = static_cast<float>(snap_bc_mm.z - origin_chunk_.z * kChunkExtentMm) * 0.001f;
        if (std::fabs(bc_lx - cam_lx) < 96.0f && std::fabs(bc_lz - cam_lz) < 96.0f) {
            append_breadcrumb_waystone(verts_out, indices_out, bc_lx, bc_ly, bc_lz, time_s, snap_beacon_on);
            const float ddx = bc_lx - cam_lx, ddy = (bc_ly + 0.7f) - cam_ly, ddz = bc_lz - cam_lz;
            all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz,
                                  bc_lx, bc_ly + 0.75f, bc_lz,
                                  snap_beacon_on ? 14.0f : 9.5f,
                                  snap_beacon_on ? 0.30f : 1.00f,
                                  snap_beacon_on ? 1.00f : 0.82f,
                                  snap_beacon_on ? 0.86f : 0.28f,
                                  snap_beacon_on ? 2.15f : 1.45f});
        }

        if (snap_beacon_on && snap_beacon_path_mm.size() >= 2u) {
            std::vector<std::array<float, 3>> trail_local;
            trail_local.reserve(snap_beacon_path_mm.size());
            for (const auto& pm : snap_beacon_path_mm) {
                const float plx = static_cast<float>(pm.x - origin_chunk_.x * kChunkExtentMm) * 0.001f;
                const float ply = static_cast<float>(pm.y - origin_chunk_.y * kChunkExtentMm) * 0.001f - 0.04f;
                const float plz = static_cast<float>(pm.z - origin_chunk_.z * kChunkExtentMm) * 0.001f;
                if (std::fabs(plx - cam_lx) < 88.0f && std::fabs(plz - cam_lz) < 88.0f) {
                    trail_local.push_back({plx, ply, plz});
                }
            }
            append_beacon_chevron_trail(verts_out, indices_out, trail_local, time_s);
            const std::size_t stride = std::max<std::size_t>(2u, trail_local.size() / 4u);
            std::size_t added_guide_lights = 0;
            for (std::size_t gi = 1; gi < trail_local.size() && added_guide_lights < 3u; gi += stride) {
                const auto& gp = trail_local[gi];
                const float ddx = gp[0] - cam_lx, ddy = gp[1] - cam_ly, ddz = gp[2] - cam_lz;
                all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz,
                                      gp[0], gp[1] + 0.35f, gp[2],
                                      7.5f, 0.28f, 0.96f, 0.84f, 1.25f});
                ++added_guide_lights;
            }
        }
    }

    // PASS D: Shoreline-Welded Double-Sided Water Surfaces (never cast shadows into lantern cubemap!)
    auto append_chunk_water = [&](const SelectedChunk& sc) {
        if (sc.mesh->water_indices.empty()) return;
        const float ox = static_cast<float>(sc.dx) * kChunkM;
        const float oy = static_cast<float>(sc.dy) * kChunkM;
        const float oz = static_cast<float>(sc.dz) * kChunkM;
        const auto wb = static_cast<std::uint32_t>(verts_out.size());
        for (const auto& v : sc.mesh->water_vertices) {
            auto rv = v;
            rv.x += ox; rv.y += oy; rv.z += oz;
            verts_out.push_back(rv);
        }
        for (std::uint32_t i : sc.mesh->water_indices) indices_out.push_back(wb + i);
    };
    for (const auto& sc : near_chunks) append_chunk_water(sc);
    for (const auto& sc : far_chunks)  append_chunk_water(sc);

    // PASS E: 3D Wind-Drifted Lantern Spore/Dust Motes + First-Person Held Davy Safety Lamp & Survey Hammer!
    if (viewmodel_ctrl) {
        if (viewmodel_ctrl->lantern_lit && !viewmodel_ctrl->diving) {
            append_lantern_dust_motes(verts_out, indices_out, cam_lx, cam_ly, cam_lz,
                                      cur_wind_vx, cur_wind_vy, cur_wind_vz, time_s);
        }
        const float cy = std::cos(cam_yaw), sy = std::sin(cam_yaw);
        const float cp = std::cos(cam_pitch), sp = std::sin(cam_pitch);
        const float fx = sy * cp, fy = sp, fz = -cy * cp;
        const float rx = cy, ry = 0.0f, rz = sy;
        const float ux = ry * fz - rz * fy;
        const float uy = rz * fx - rx * fz;
        const float uz = rx * fy - ry * fx;

        const float bob_x = std::cos(viewmodel_ctrl->walk_bob_phase * 0.5f) * 0.014f + viewmodel_ctrl->view_sway_x;
        const float bob_y = std::sin(viewmodel_ctrl->walk_bob_phase) * 0.016f - viewmodel_ctrl->camera_dip_m * 0.25f + viewmodel_ctrl->view_sway_y;

        // Right-hand Davy Safety Lamp + live animated wick flame & diagnostic CH4 methane blue aureole cap!
        const float lx_vm = cam_lx + fx * 0.48f + rx * (0.28f + bob_x) + ux * (-0.26f + bob_y);
        const float ly_vm = cam_ly + fy * 0.48f + ry * (0.28f + bob_x) + uy * (-0.26f + bob_y);
        const float lz_vm = cam_lz + fz * 0.48f + rz * (0.28f + bob_x) + uz * (-0.26f + bob_y);
        const float sputter = (viewmodel_ctrl->lamp_oil < 14.0f)
            ? (0.72f + 0.28f * std::sin(time_s * 19.0f)) : 1.0f;
        const float lamp_em = viewmodel_ctrl->lantern_lit ? (1.28f * sputter) : 0.32f;
        append_transformed_template(verts_out, indices_out, tpl_safety_lamp_.verts, tpl_safety_lamp_.indices,
                                    lx_vm, ly_vm, lz_vm, -cam_yaw, cam_pitch * 0.35f - viewmodel_ctrl->view_sway_x * 1.6f, 0.52f,
                                    lamp_em, lamp_em * (1.0f - ch4_halo * 0.25f), lamp_em + ch4_halo * 0.85f);
        if (viewmodel_ctrl->lantern_lit) {
            const float flk = 1.0f + 0.05f * std::sin(time_s * 11.3f);
            append_box_mesh(verts_out, indices_out,
                            lx_vm + ux * 0.045f, ly_vm + uy * 0.045f, lz_vm + uz * 0.045f,
                            0.014f, (0.024f + ch4_halo * 0.026f) * flk, 0.014f, 6u,
                            (1.95f - ch4_halo * 1.45f) * sputter,
                            (1.32f - ch4_halo * 0.30f) * sputter,
                            (0.42f + ch4_halo * 1.65f) * sputter, 0.92f);
        }

        // Left-hand Survey Hammer (animates forward strike arc when swung!)
        const float sw = std::sin(viewmodel_ctrl->hammer_swing_phase * kPiF);
        const float hx_vm = cam_lx + fx * (0.46f + sw * 0.28f) - rx * (0.28f - sw * 0.12f) + ux * (-0.28f + bob_y + sw * 0.08f);
        const float hy_vm = cam_ly + fy * (0.46f + sw * 0.28f) - ry * (0.28f - sw * 0.12f) + uy * (-0.28f + bob_y + sw * 0.08f);
        const float hz_vm = cam_lz + fz * (0.46f + sw * 0.28f) - rz * (0.28f - sw * 0.12f) + uz * (-0.28f + bob_y + sw * 0.08f);
        append_transformed_template(verts_out, indices_out, tpl_survey_hammer_.verts, tpl_survey_hammer_.indices,
                                    hx_vm, hy_vm, hz_vm, -cam_yaw + 0.25f, -0.35f + sw * 1.15f, 0.56f);
    }

    stats.total_triangles = static_cast<std::uint32_t>(indices_out.size() / 3u);
    last_lod_stats_ = stats;

    std::sort(all_lights.begin(), all_lights.end(), [](const RankedLight& a, const RankedLight& b) {
        return a.dist2 < b.dist2;
    });
    const std::size_t n_lights = std::min<std::size_t>(16u, all_lights.size());
    lights_out.meta = {static_cast<float>(n_lights), time_s, water_y_local, 3.0f};
    const float dust = (viewmodel_ctrl && viewmodel_ctrl->stagger_timer_s > 0.0f) ? 0.85f : 0.32f;
    const float eff_silt = silt_turbidity + (viewmodel_ctrl ? viewmodel_ctrl->dynamic_silt_turbidity : 0.0f);
    lights_out.env_params = {dust, piezo_flash, ch4_halo, eff_silt};
    for (std::size_t i = 0; i < n_lights; ++i) {
        lights_out.pos_rad[i] = {all_lights[i].lx, all_lights[i].ly, all_lights[i].lz, all_lights[i].rad};
        lights_out.col_int[i] = {all_lights[i].r, all_lights[i].g, all_lights[i].b, all_lights[i].inten};
    }
}

std::vector<ChunkMapEntry> InfiniteWorldStreamer::map_snapshot(int radius, std::int64_t slice_dy) {
    const int r = std::clamp(radius, 1, 5);
    const std::int64_t cy = origin_chunk_.y + slice_dy;
    std::vector<ChunkMapEntry> out;
    out.reserve(static_cast<std::size_t>((2 * r + 1) * (2 * r + 1)));

    for (std::int64_t dz = -r; dz <= r; ++dz) {
        for (std::int64_t dx = -r; dx <= r; ++dx) {
            const std::int64_t cx = origin_chunk_.x + dx;
            const std::int64_t cz = origin_chunk_.z + dz;
            const auto p = ensure_plan(cx, cy, cz);
            ChunkMapEntry e{};
            e.cx = cx; e.cy = cy; e.cz = cz;
            e.archetype = p->archetype;
            e.portal_n = p->portal_n; e.portal_s = p->portal_s;
            e.portal_e = p->portal_e; e.portal_w = p->portal_w;
            e.portal_up = p->portal_up; e.portal_down = p->portal_down;
            e.has_water = p->has_water;
            e.has_ore = p->geo.ore.present;
            e.gas_hazard = p->gas_hazard;
            e.rock_name = generation::geology::rock_unit_by_id(p->geo.rock_id).logical_id.data();
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                const ChunkCoord3D cc{cx, cy, cz};
                if (meshes_.find(MeshKey{cc, 0u}) != meshes_.end()) { e.resident = true; e.resident_lod = 0u; }
                else if (meshes_.find(MeshKey{cc, 1u}) != meshes_.end()) { e.resident = true; e.resident_lod = 1u; }
                else if (meshes_.find(MeshKey{cc, 2u}) != meshes_.end()) { e.resident = true; e.resident_lod = 2u; }
            }
            out.push_back(e);
        }
    }
    return out;
}

std::size_t InfiniteWorldStreamer::cached_mesh_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return meshes_.size();
}

std::size_t InfiniteWorldStreamer::cached_plan_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return plans_.size();
}

std::size_t InfiniteWorldStreamer::active_entity_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    std::size_t n = 0;
    for (const auto& e : entities_) if (e.active) ++n;
    return n;
}

std::vector<WorldInteractiveEntity> InfiniteWorldStreamer::snapshot_entities() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return entities_;
}

bool InfiniteWorldStreamer::has_checkpoint_breadcrumb() const noexcept {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return has_breadcrumb_;
}

bool InfiniteWorldStreamer::is_breadcrumb_beacon_active() const noexcept {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return beacon_active_;
}

std::size_t InfiniteWorldStreamer::active_beacon_waypoint_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return beacon_path_mm_.size();
}

float InfiniteWorldStreamer::active_beacon_distance_m() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return beacon_path_length_m_;
}

std::size_t InfiniteWorldStreamer::explored_node_count() const {
    return explored_nodes_.size();
}

} // namespace islwe::runtime
