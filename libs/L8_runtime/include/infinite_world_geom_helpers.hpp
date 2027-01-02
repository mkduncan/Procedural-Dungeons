#pragma once

#include "infinite_world_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace islwe::runtime::detail {

// =============================================================================
// 100% Closed 2-Manifold Procedural 3D Prop & Entity Geometry Builders
// =============================================================================
inline void append_box_mesh(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                            float cx, float cy, float cz, float hx, float hy, float hz, std::uint16_t mat_id, float r,
                            float g, float b, float wet, std::uint8_t lod = 0u) {
    const float tag_u = 100.0f + static_cast<float>(mat_id) + static_cast<float>(lod) * 20.0f;
    struct Face {
        float nx, ny, nz;
        float v[4][3];
    };
    const Face faces[6] = {
        {0, 0, 1, {{-hx, -hy, hz}, {hx, -hy, hz}, {hx, hy, hz}, {-hx, hy, hz}}},
        {0, 0, -1, {{hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx, hy, -hz}, {hx, hy, -hz}}},
        {1, 0, 0, {{hx, -hy, hz}, {hx, -hy, -hz}, {hx, hy, -hz}, {hx, hy, hz}}},
        {-1, 0, 0, {{-hx, -hy, -hz}, {-hx, -hy, hz}, {-hx, hy, hz}, {-hx, hy, -hz}}},
        {0, 1, 0, {{-hx, hy, hz}, {hx, hy, hz}, {hx, hy, -hz}, {-hx, hy, -hz}}},
        {0, -1, 0, {{-hx, -hy, -hz}, {hx, -hy, -hz}, {hx, -hy, hz}, {-hx, -hy, hz}}},
    };
    for (const auto& f : faces) {
        const auto base = static_cast<std::uint32_t>(verts.size());
        const float ao = (f.ny < -0.5f) ? 0.45f : 0.88f;
        for (int k = 0; k < 4; ++k) {
            verts.push_back(render::GpuPresentationVertex{cx + f.v[k][0], cy + f.v[k][1], cz + f.v[k][2], f.nx, f.ny,
                                                          f.nz, tag_u, ao, r, g, b, wet});
        }
        idx.push_back(base + 0);
        idx.push_back(base + 1);
        idx.push_back(base + 2);
        idx.push_back(base + 0);
        idx.push_back(base + 2);
        idx.push_back(base + 3);
    }
}

// Fully closed 2-manifold oriented box along orthonormal basis U, V, W (6 quads = 12 triangles, 0 boundary edges)
inline void append_oriented_box_mesh(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                     float cx, float cy, float cz, float ux, float uy, float uz, float vx, float vy,
                                     float vz, float wx, float wy, float wz, float hu, float hv, float hw,
                                     std::uint16_t mat_id, float r, float g, float b, float wet,
                                     std::uint8_t lod = 0u) {
    const float tag_u = 100.0f + static_cast<float>(mat_id) + static_cast<float>(lod) * 20.0f;
    struct LocalFace {
        float nu, nv, nw;
        float c[4][3];
    };
    const LocalFace faces[6] = {
        {0, 0, 1, {{-hu, -hv, hw}, {hu, -hv, hw}, {hu, hv, hw}, {-hu, hv, hw}}},
        {0, 0, -1, {{hu, -hv, -hw}, {-hu, -hv, -hw}, {-hu, hv, -hw}, {hu, hv, -hw}}},
        {1, 0, 0, {{hu, -hv, hw}, {hu, -hv, -hw}, {hu, hv, -hw}, {hu, hv, hw}}},
        {-1, 0, 0, {{-hu, -hv, -hw}, {-hu, -hv, hw}, {-hu, hv, hw}, {-hu, hv, -hw}}},
        {0, 1, 0, {{-hu, hv, hw}, {hu, hv, hw}, {hu, hv, -hw}, {-hu, hv, -hw}}},
        {0, -1, 0, {{-hu, -hv, -hw}, {hu, -hv, -hw}, {hu, -hv, hw}, {-hu, -hv, hw}}},
    };
    for (const auto& f : faces) {
        const auto base = static_cast<std::uint32_t>(verts.size());
        const float nx = ux * f.nu + vx * f.nv + wx * f.nw;
        const float ny = uy * f.nu + vy * f.nv + wy * f.nw;
        const float nz = uz * f.nu + vz * f.nv + wz * f.nw;
        const float ao = (ny < -0.5f) ? 0.48f : 0.88f;
        for (int k = 0; k < 4; ++k) {
            const float lu = f.c[k][0], lv = f.c[k][1], lw = f.c[k][2];
            verts.push_back(
                render::GpuPresentationVertex{cx + ux * lu + vx * lv + wx * lw, cy + uy * lu + vy * lv + wy * lw,
                                              cz + uz * lu + vz * lv + wz * lw, nx, ny, nz, tag_u, ao, r, g, b, wet});
        }
        idx.push_back(base + 0);
        idx.push_back(base + 1);
        idx.push_back(base + 2);
        idx.push_back(base + 0);
        idx.push_back(base + 2);
        idx.push_back(base + 3);
    }
}

// Fully closed 2-manifold revolved lathe prop (includes bottom & top end-caps)
inline void append_lathe_prop(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                              float bx, float by, float bz, std::span<const std::pair<float, float>> profile_ry,
                              int slices, float flute_amp, int flute_freq, std::uint16_t mat_id, float r, float g,
                              float b, float wet, std::uint8_t lod = 0u) {
    if (profile_ry.size() < 2u || slices < 3) return;
    const float tag_u = 100.0f + static_cast<float>(mat_id) + static_cast<float>(lod) * 20.0f;
    const int rings = static_cast<int>(profile_ry.size());
    const auto base = static_cast<std::uint32_t>(verts.size());
    const bool ascending = profile_ry.back().second >= profile_ry.front().second;

    for (int ri = 0; ri < rings; ++ri) {
        const float rad_base = profile_ry[static_cast<std::size_t>(ri)].first;
        const float y = by + profile_ry[static_cast<std::size_t>(ri)].second;
        const float dr = (ri + 1 < rings) ? (profile_ry[static_cast<std::size_t>(ri + 1)].first - rad_base)
                                          : (rad_base - profile_ry[static_cast<std::size_t>(ri - 1)].first);
        const float dy = (ri + 1 < rings) ? (profile_ry[static_cast<std::size_t>(ri + 1)].second -
                                             profile_ry[static_cast<std::size_t>(ri)].second)
                                          : (profile_ry[static_cast<std::size_t>(ri)].second -
                                             profile_ry[static_cast<std::size_t>(ri - 1)].second);
        const float slope_ny =
            (std::fabs(dy) > 1e-4f) ? std::clamp(-dr / std::max(std::fabs(dy), 0.05f), -0.8f, 0.8f) : 0.0f;
        const float ao = (ri == 0 || ri == rings - 1) ? 0.56f : 0.90f;

        for (int s = 0; s < slices; ++s) {
            const float ang = (2.0f * kPiF * static_cast<float>(s)) / static_cast<float>(slices);
            const float flute =
                (flute_amp > 0.0f)
                    ? (1.0f - flute_amp * (0.5f + 0.5f * det_cos_f(ang * static_cast<float>(flute_freq))))
                    : 1.0f;
            const float rad = rad_base * flute;
            const float ca = det_cos_f(ang), sa = det_sin_f(ang);
            const float nl = std::max(std::sqrt(ca * ca + slope_ny * slope_ny + sa * sa), 1e-5f);
            verts.push_back(render::GpuPresentationVertex{bx + ca * rad, y, bz + sa * rad, ca / nl, slope_ny / nl,
                                                          sa / nl, tag_u, ao, r, g, b, wet});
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
                idx.push_back(i0);
                idx.push_back(i1);
                idx.push_back(i2);
                idx.push_back(i0);
                idx.push_back(i2);
                idx.push_back(i3);
            } else {
                idx.push_back(i0);
                idx.push_back(i2);
                idx.push_back(i1);
                idx.push_back(i0);
                idx.push_back(i3);
                idx.push_back(i2);
            }
        }
    }

    // Seal first & last profile rings into a closed 2-manifold volume.
    const auto cap0 = static_cast<std::uint32_t>(verts.size());
    verts.push_back(render::GpuPresentationVertex{bx, by + profile_ry.front().second, bz, 0.0f,
                                                  ascending ? -1.0f : 1.0f, 0.0f, tag_u, 0.48f, r, g, b, wet});
    const auto cap1 = static_cast<std::uint32_t>(verts.size());
    verts.push_back(render::GpuPresentationVertex{bx, by + profile_ry.back().second, bz, 0.0f, ascending ? 1.0f : -1.0f,
                                                  0.0f, tag_u, 0.92f, r, g, b, wet});
    const auto last_ring = base + static_cast<std::uint32_t>((rings - 1) * slices);
    for (int s = 0; s < slices; ++s) {
        const int sn = (s + 1) % slices;
        if (ascending) {
            idx.push_back(cap0);
            idx.push_back(base + static_cast<std::uint32_t>(sn));
            idx.push_back(base + static_cast<std::uint32_t>(s));
            idx.push_back(cap1);
            idx.push_back(last_ring + static_cast<std::uint32_t>(s));
            idx.push_back(last_ring + static_cast<std::uint32_t>(sn));
        } else {
            idx.push_back(cap0);
            idx.push_back(base + static_cast<std::uint32_t>(s));
            idx.push_back(base + static_cast<std::uint32_t>(sn));
            idx.push_back(cap1);
            idx.push_back(last_ring + static_cast<std::uint32_t>(sn));
            idx.push_back(last_ring + static_cast<std::uint32_t>(s));
        }
    }
}

inline void append_fluted_column(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                 float x, float floor_y, float ceil_y, float z, float r, float g, float b,
                                 std::uint8_t lod = 0u) {
    const float h = std::max(2.2f, ceil_y - floor_y);
    append_box_mesh(verts, idx, x, floor_y + 0.16f, z, 0.88f, 0.24f, 0.88f, 1u, r * 0.90f, g * 0.90f, b * 0.90f, 0.30f,
                    lod);
    append_box_mesh(verts, idx, x, floor_y + 0.44f, z, 0.72f, 0.14f, 0.72f, 1u, r * 0.95f, g * 0.95f, b * 0.95f, 0.25f,
                    lod);
    const std::array<std::pair<float, float>, 6> prof = {{{0.62f, 0.52f},
                                                          {0.54f, h * 0.35f},
                                                          {0.50f, h * 0.72f},
                                                          {0.47f, h - 0.52f},
                                                          {0.66f, h - 0.22f},
                                                          {0.76f, h + 0.12f}}};
    // Exact 8-sided fluted ashlar pillar on stepped plinth (§10.2, AP3-B11)
    append_lathe_prop(verts, idx, x, floor_y, z, prof, lod == 0 ? 8 : 6, lod == 0 ? 0.08f : 0.0f, 8, 1u, r, g, b, 0.22f,
                      lod);
}

// Stepped Octagonal Sanctum Dais (3 concentric 8-sided tiers, §10.2, AP3-B11)
inline void append_octagonal_stepped_dais(std::vector<render::GpuPresentationVertex>& verts,
                                          std::vector<std::uint32_t>& idx, float cx, float floor_y, float cz,
                                          std::uint8_t lod = 0u) {
    const std::array<std::pair<float, float>, 3> tiers = {{{1.15f, 0.16f}, {0.92f, 0.34f}, {0.70f, 0.52f}}};
    float prev_y = -0.04f;
    for (std::size_t t = 0; t < tiers.size(); ++t) {
        const float rad = tiers[t].first;
        const float top_y = tiers[t].second;
        const float tint = 0.54f + 0.04f * static_cast<float>(t);
        const std::array<std::pair<float, float>, 3> prof = {
            {{rad, prev_y}, {rad, top_y}, {rad * 0.96f, top_y + 0.01f}}};
        append_lathe_prop(verts, idx, cx, floor_y, cz, prof, 8, 0.0f, 0, 1u, tint, tint * 0.94f, tint * 0.84f, 0.20f,
                          lod);
        prev_y = top_y;
    }
}

inline void append_brazier(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx, float x,
                           float floor_y, float z, bool lit = true) {
    static constexpr std::array<std::pair<float, float>, 8> stand = {{{0.46f, -0.05f},
                                                                      {0.36f, 0.18f},
                                                                      {0.16f, 0.55f},
                                                                      {0.15f, 0.92f},
                                                                      {0.54f, 1.12f},
                                                                      {0.64f, 1.30f},
                                                                      {0.58f, 1.36f},
                                                                      {0.20f, 1.24f}}};
    append_lathe_prop(verts, idx, x, floor_y, z, stand, 10, 0.0f, 0, 3u, 0.34f, 0.26f, 0.18f, 0.15f);
    if (lit) {
        static constexpr std::array<std::pair<float, float>, 3> coals = {
            {{0.48f, 1.26f}, {0.34f, 1.44f}, {0.10f, 1.54f}}};
        append_lathe_prop(verts, idx, x, floor_y, z, coals, 8, 0.0f, 0, 6u, 1.90f, 1.05f, 0.32f, 0.65f);
    }
}

// A tongue of fire over coals. It moves, and its light stays as it is.
inline void append_flame(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx, float x,
                         float foot_y, float z, float time_s) {
    const float tall = 1.0f + 0.14f * det_sin_f(time_s * 5.3f), lean = 0.05f * det_sin_f(time_s * 3.1f);
    const std::array<std::pair<float, float>, 4> tongue = {
        {{0.20f, 0.0f}, {0.24f, 0.14f * tall}, {0.11f, 0.40f * tall}, {0.012f, 0.62f * tall}}};
    append_lathe_prop(verts, idx, x + lean, foot_y, z - lean, tongue, 7, 0.0f, 0, 6u, 2.05f, 1.02f, 0.30f, 0.65f);
}

// Fully closed 2-manifold tilted hexagonal crystal prism (includes sealed bottom cap)
inline void append_tilted_crystal(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                  float bx, float by, float bz, float dir_x, float dir_y, float dir_z, float rad,
                                  float len, float r, float g, float b, std::uint8_t lod = 0u) {
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;
    const float rx0 = (std::fabs(uy) < 0.9f) ? 0.0f : 1.0f;
    const float ry0 = (std::fabs(uy) < 0.9f) ? 1.0f : 0.0f;
    float tx = -uz * ry0;
    float ty = uz * rx0;
    float tz = ux * ry0 - uy * rx0;
    const float tl = std::max(std::sqrt(tx * tx + ty * ty + tz * tz), 1e-5f);
    tx /= tl;
    ty /= tl;
    tz /= tl;
    const float qx = uy * tz - uz * ty;
    const float qy = uz * tx - ux * tz;
    const float qz = ux * ty - uy * tx;

    const float tag_u = 104.0f + static_cast<float>(lod) * 20.0f;
    const auto base = static_cast<std::uint32_t>(verts.size());
    const float body_len = len * 0.76f;

    for (int k = 0; k < 6; ++k) {
        const float ang = static_cast<float>(k) * (kPiF / 3.0f);
        const float ca = det_cos_f(ang), sa = det_sin_f(ang);
        const float nx = tx * ca + qx * sa;
        const float ny = ty * ca + qy * sa;
        const float nz = tz * ca + qz * sa;
        verts.push_back({bx + nx * rad, by + ny * rad, bz + nz * rad, nx, ny, nz, tag_u, 0.78f, r * 0.85f, g * 0.85f,
                         b * 0.85f, 0.72f});
        verts.push_back({bx + ux * body_len + nx * (rad * 0.84f), by + uy * body_len + ny * (rad * 0.84f),
                         bz + uz * body_len + nz * (rad * 0.84f), nx, ny, nz, tag_u, 0.96f, r * 1.18f, g * 1.18f,
                         b * 1.18f, 0.78f});
    }
    const auto tip = static_cast<std::uint32_t>(verts.size());
    verts.push_back(
        {bx + ux * len, by + uy * len, bz + uz * len, ux, uy, uz, tag_u, 1.0f, r * 1.48f, g * 1.48f, b * 1.48f, 0.88f});
    const auto bot_cap = static_cast<std::uint32_t>(verts.size());
    verts.push_back({bx, by, bz, -ux, -uy, -uz, tag_u, 0.50f, r * 0.70f, g * 0.70f, b * 0.70f, 0.65f});

    for (int k = 0; k < 6; ++k) {
        const int kn = (k + 1) % 6;
        const auto b0 = base + static_cast<std::uint32_t>(k * 2);
        const auto t0 = b0 + 1u;
        const auto b1 = base + static_cast<std::uint32_t>(kn * 2);
        const auto t1 = b1 + 1u;
        idx.push_back(b0);
        idx.push_back(b1);
        idx.push_back(t1);
        idx.push_back(b0);
        idx.push_back(t1);
        idx.push_back(t0);
        idx.push_back(t0);
        idx.push_back(t1);
        idx.push_back(tip);
        idx.push_back(bot_cap);
        idx.push_back(b1);
        idx.push_back(b0);
    }
}

inline void append_crystal_cluster(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                   float bx, float by, float bz, float scale, float r, float g, float b, float phase,
                                   std::uint8_t lod = 0u) {
    append_tilted_crystal(verts, idx, bx, by - 0.25f, bz, 0.09f * det_cos_f(phase), 1.0f, 0.09f * det_sin_f(phase),
                          0.34f * scale, 3.2f * scale, r, g, b, lod);
    const int count = (lod == 0) ? 5 : 2;
    for (int i = 0; i < count; ++i) {
        const float a = phase + static_cast<float>(i) * 1.2566f;
        const float tilt = 0.38f + 0.16f * static_cast<float>(i % 2);
        const float h_sc = (0.72f + 0.14f * static_cast<float>((i * 3) % 3)) * scale;
        append_tilted_crystal(verts, idx, bx + det_cos_f(a) * 0.28f * scale, by - 0.20f,
                              bz + det_sin_f(a) * 0.28f * scale, det_cos_f(a) * tilt, 1.0f, det_sin_f(a) * tilt,
                              0.22f * scale, 2.55f * h_sc, r * 0.95f, g * 0.98f, b * 1.05f, lod);
    }
}

inline void append_stalagmite(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                              float bx, float floor_y, float bz, float height, float base_r, float r, float g, float b,
                              std::uint8_t lod = 0u) {
    // Flared base buried -0.65 m into verified solid floor rock (§6.3 #2, AP3-D5)
    const std::array<std::pair<float, float>, 7> prof = {{{base_r * 1.42f, -0.65f},
                                                          {base_r * 1.15f, height * 0.08f},
                                                          {base_r * 0.78f, height * 0.28f},
                                                          {base_r * 0.56f, height * 0.55f},
                                                          {base_r * 0.36f, height * 0.80f},
                                                          {base_r * 0.16f, height * 0.94f},
                                                          {0.02f, height}}};
    append_lathe_prop(verts, idx, bx, floor_y, bz, prof, lod == 0 ? 9 : 5, 0.12f, 5, 7u, r, g, b, 0.55f, lod);
}

inline void append_stalactite(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                              float bx, float ceil_y, float bz, float length, float base_r, float r, float g, float b,
                              std::uint8_t lod = 0u) {
    // Root buried +1.45 m into verified solid ceiling rock (§6.3 #1, AP3-D5)
    const std::array<std::pair<float, float>, 6> prof = {{{0.02f, -length},
                                                          {base_r * 0.16f, -length * 0.84f},
                                                          {base_r * 0.34f, -length * 0.58f},
                                                          {base_r * 0.62f, -length * 0.26f},
                                                          {base_r * 1.05f, -length * 0.06f},
                                                          {base_r * 1.45f, +1.45f}}};
    append_lathe_prop(verts, idx, bx, ceil_y, bz, prof, lod == 0 ? 9 : 5, 0.11f, 4, 7u, r, g, b, 0.62f, lod);
}

// 5. Wet Flowstone Cascade (mat_id=7, roughness=0.16, §6.3 #5, AP3-D5)
inline void append_flowstone_cascade(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                     float bx, float floor_y, float bz, float rad, float height, float r, float g,
                                     float b, std::uint8_t lod = 0u) {
    const int tiers = (lod == 0) ? 4 : 2;
    for (int t = 0; t < tiers; ++t) {
        const float f = static_cast<float>(t) / static_cast<float>(tiers);
        const float tr = rad * (1.0f - f * 0.55f);
        const float ty = floor_y - 0.40f + f * height * 0.72f;
        const float th = height * 0.32f;
        append_box_mesh(verts, idx, bx + f * 0.28f, ty + th * 0.5f, bz, tr, th * 0.5f, tr * 0.62f, 7u, r * 1.08f,
                        g * 1.04f, b * 0.98f, 0.90f, lod);
    }
}

// 6. Terraced Rimstone Dam / Gour (mat_id=7, §6.3 #6, AP3-D5)
inline void append_rimstone_dam(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                float bx, float floor_y, float bz, float rad, float r, float g, float b,
                                std::uint8_t lod = 0u) {
    const int segs = (lod == 0) ? 6 : 3;
    for (int s = 0; s < segs; ++s) {
        const float a = -0.85f + static_cast<float>(s) * (1.70f / static_cast<float>(std::max(1, segs - 1)));
        const float ox = det_sin_f(a) * rad;
        const float oz = (det_cos_f(a) - 0.5f) * rad * 0.65f;
        append_box_mesh(verts, idx, bx + ox, floor_y + 0.04f, bz + oz, 0.28f, 0.34f, 0.14f, 7u, r * 1.06f, g * 1.03f,
                        b * 0.96f, 0.85f, lod);
    }
}

// 7. Capillary Helictite & IceCave Hoarfrost Needle (closed 2-manifold, rooted +0.25 m along fracture normal, §6.3
// #7)
inline void append_helictite(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                             float surf_x, float surf_y, float surf_z, float nx, float ny, float nz,
                             std::uint16_t mat_id, float r, float g, float b, std::uint8_t lod = 0u) {
    const float nl = std::max(std::sqrt(nx * nx + ny * ny + nz * nz), 1e-5f);
    const float wx = nx / nl, wy = ny / nl, wz = nz / nl;
    const float rx = (std::fabs(wy) < 0.9f) ? 0.0f : 1.0f;
    const float ry = (std::fabs(wy) < 0.9f) ? 1.0f : 0.0f;
    const float rz = 0.0f;
    float ux = ry * wz - rz * wy, uy = rz * wx - rx * wz, uz = rx * wy - ry * wx;
    const float ul = std::max(std::sqrt(ux * ux + uy * uy + uz * uz), 1e-5f);
    ux /= ul;
    uy /= ul;
    uz /= ul;
    const float vx = wy * uz - wz * uy, vy = wz * ux - wx * uz, vz = wx * uy - wy * ux;

    // Root stalk spans [-0.25 m .. +0.28 m] along host outward normal W (center +0.015 m, half-length 0.265 m)
    const float wet = (mat_id == 12u) ? 0.58f : 0.48f;
    append_oriented_box_mesh(verts, idx, surf_x + wx * 0.015f, surf_y + wy * 0.015f, surf_z + wz * 0.015f, ux, uy, uz,
                             vx, vy, vz, wx, wy, wz, 0.042f, 0.042f, 0.265f, mat_id, r * 1.15f, g * 1.12f, b * 1.05f,
                             wet, lod);

    // Anisotropic lateral crystal twig branching off into void
    float bw_x = wx * 0.48f + ux * 0.82f + vx * 0.31f;
    float bw_y = wy * 0.48f + uy * 0.82f + vy * 0.31f;
    float bw_z = wz * 0.48f + uz * 0.82f + vz * 0.31f;
    const float bwl = std::max(std::sqrt(bw_x * bw_x + bw_y * bw_y + bw_z * bw_z), 1e-5f);
    bw_x /= bwl;
    bw_y /= bwl;
    bw_z /= bwl;
    float bu_x = uy * bw_z - uz * bw_y, bu_y = uz * bw_x - ux * bw_z, bu_z = ux * bw_y - uy * bw_x;
    const float bul = std::max(std::sqrt(bu_x * bu_x + bu_y * bu_y + bu_z * bu_z), 1e-5f);
    if (bul > 1e-4f) {
        bu_x /= bul;
        bu_y /= bul;
        bu_z /= bul;
    } else {
        bu_x = vx;
        bu_y = vy;
        bu_z = vz;
    }
    const float bv_x = bw_y * bu_z - bw_z * bu_y, bv_y = bw_z * bu_x - bw_x * bu_z, bv_z = bw_x * bu_y - bw_y * bu_x;
    const float tx = surf_x + wx * 0.24f + bw_x * 0.16f;
    const float ty = surf_y + wy * 0.24f + bw_y * 0.16f;
    const float tz = surf_z + wz * 0.24f + bw_z * 0.16f;
    append_oriented_box_mesh(verts, idx, tx, ty, tz, bu_x, bu_y, bu_z, bv_x, bv_y, bv_z, bw_x, bw_y, bw_z, 0.030f,
                             0.030f, 0.19f, mat_id, r * 1.18f, g * 1.15f, b * 1.08f, wet, lod);
}

// 8. Giant Hydrothermal Selenite Megacrystal Hexagonal Beam (closed 2-manifold 6-sided prism between anchor & far
// socket, mat_id=4, sss=0.65, §6.3 #8)
inline void append_selenite_hex_beam(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                     float ax, float ay, float az, float bx, float by, float bz, float rad_m, float r,
                                     float g, float b, std::uint8_t lod = 0u) {
    float wx = bx - ax, wy = by - ay, wz = bz - az;
    const float len = std::sqrt(wx * wx + wy * wy + wz * wz);
    if (len < 0.05f) return;
    wx /= len;
    wy /= len;
    wz /= len;
    const float rx = (std::fabs(wy) < 0.9f) ? 0.0f : 1.0f;
    const float ry = (std::fabs(wy) < 0.9f) ? 1.0f : 0.0f;
    float ux = ry * wz, uy = -rx * wz, uz = rx * wy - ry * wx;
    const float ul = std::max(std::sqrt(ux * ux + uy * uy + uz * uz), 1e-5f);
    ux /= ul;
    uy /= ul;
    uz /= ul;
    const float vx = wy * uz - wz * uy, vy = wz * ux - wx * uz, vz = wx * uy - wy * ux;

    constexpr int kSides = 6;
    const float tag_u = 100.0f + 4.0f + static_cast<float>(lod) * 20.0f;
    const auto base = static_cast<std::uint32_t>(verts.size());
    const float rb = rad_m * 0.92f;
    for (int s = 0; s < kSides; ++s) {
        const float ang = (2.0f * kPiF * static_cast<float>(s)) / static_cast<float>(kSides);
        const float ca = det_cos_f(ang), sa = det_sin_f(ang);
        const float nx = ux * ca + vx * sa, ny = uy * ca + vy * sa, nz = uz * ca + vz * sa;
        verts.push_back(render::GpuPresentationVertex{ax + nx * rad_m, ay + ny * rad_m, az + nz * rad_m, nx, ny, nz,
                                                      tag_u, 0.72f, r, g, b, 0.28f});
    }
    for (int s = 0; s < kSides; ++s) {
        const float ang = (2.0f * kPiF * static_cast<float>(s)) / static_cast<float>(kSides);
        const float ca = det_cos_f(ang), sa = det_sin_f(ang);
        const float nx = ux * ca + vx * sa, ny = uy * ca + vy * sa, nz = uz * ca + vz * sa;
        verts.push_back(render::GpuPresentationVertex{bx + nx * rb, by + ny * rb, bz + nz * rb, nx, ny, nz, tag_u,
                                                      0.90f, r * 1.04f, g * 1.04f, b * 1.06f, 0.28f});
    }
    for (int s = 0; s < kSides; ++s) {
        const int sn = (s + 1) % kSides;
        const auto a0 = base + static_cast<std::uint32_t>(s);
        const auto a1 = base + static_cast<std::uint32_t>(sn);
        const auto b0 = base + static_cast<std::uint32_t>(kSides + s);
        const auto b1 = base + static_cast<std::uint32_t>(kSides + sn);
        idx.push_back(a0);
        idx.push_back(a1);
        idx.push_back(b1);
        idx.push_back(a0);
        idx.push_back(b1);
        idx.push_back(b0);
    }
    const auto cap_a = static_cast<std::uint32_t>(verts.size());
    verts.push_back(render::GpuPresentationVertex{ax, ay, az, -wx, -wy, -wz, tag_u, 0.55f, r, g, b, 0.28f});
    const auto cap_b = static_cast<std::uint32_t>(verts.size());
    verts.push_back(render::GpuPresentationVertex{bx, by, bz, wx, wy, wz, tag_u, 0.92f, r, g, b, 0.28f});
    for (int s = 0; s < kSides; ++s) {
        const int sn = (s + 1) % kSides;
        idx.push_back(cap_a);
        idx.push_back(base + static_cast<std::uint32_t>(sn));
        idx.push_back(base + static_cast<std::uint32_t>(s));
        idx.push_back(cap_b);
        idx.push_back(base + static_cast<std::uint32_t>(kSides + s));
        idx.push_back(base + static_cast<std::uint32_t>(kSides + sn));
    }
}

inline void append_biolum_mushroom_cluster(std::vector<render::GpuPresentationVertex>& verts,
                                           std::vector<std::uint32_t>& idx, float bx, float floor_y, float bz) {
    const std::array<std::array<float, 4>, 3> specs = {{
        {0.0f, 0.0f, 1.15f, 0.42f},
        {0.48f, 0.30f, 0.78f, 0.30f},
        {-0.38f, 0.42f, 0.62f, 0.24f},
    }};
    for (const auto& sp : specs) {
        const float h = sp[2], cap_r = sp[3];
        const std::array<std::pair<float, float>, 3> stem = {
            {{cap_r * 0.28f, -0.15f}, {cap_r * 0.18f, h * 0.45f}, {cap_r * 0.15f, h * 0.88f}}};
        append_lathe_prop(verts, idx, bx + sp[0], floor_y, bz + sp[1], stem, 7, 0.0f, 0, 6u, 0.42f, 0.68f, 0.62f,
                          0.45f);
        const std::array<std::pair<float, float>, 5> cap = {{{cap_r * 0.16f, h * 0.82f},
                                                             {cap_r * 1.02f, h * 0.84f},
                                                             {cap_r * 0.86f, h * 1.02f},
                                                             {cap_r * 0.44f, h * 1.14f},
                                                             {0.02f, h * 1.18f}}};
        append_lathe_prop(verts, idx, bx + sp[0], floor_y, bz + sp[1], cap, 10, 0.06f, 6, 6u, 0.24f, 1.48f, 1.18f,
                          0.80f);
    }
}

// A vertex with more than 1.05 of a colour shines in the picture. What has no light among the lights of the world must
// not: these have then 1 at most.
inline void without_shine(std::vector<render::GpuPresentationVertex>& verts, std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
        auto& v = verts[i];
        const float most = std::max({v.r, v.g, v.b});
        if (most <= 1.0f) continue;
        v.r /= most;
        v.g /= most;
        v.b /= most;
    }
}

// What is built in settlements and mines goes through the same functions to the eye (DrawnParts) and to the body
// (SolidParts in infinite_world_places.cpp): what is drawn stops a body, and nothing else does (§10.3, §12.1).
struct DrawnParts {
    std::vector<render::GpuPresentationVertex>& verts;
    std::vector<std::uint32_t>& idx;

    void box(float cx, float cy, float cz, float hx, float hy, float hz, std::uint16_t mat_id, float r, float g,
             float b, float wet, std::uint8_t lod = 0u) {
        append_box_mesh(verts, idx, cx, cy, cz, hx, hy, hz, mat_id, r, g, b, wet, lod);
    }
    void oriented_box(float cx, float cy, float cz, float ux, float uy, float uz, float vx, float vy, float vz,
                      float wx, float wy, float wz, float hu, float hv, float hw, std::uint16_t mat_id, float r,
                      float g, float b, float wet, std::uint8_t lod = 0u) {
        append_oriented_box_mesh(verts, idx, cx, cy, cz, ux, uy, uz, vx, vy, vz, wx, wy, wz, hu, hv, hw, mat_id, r, g,
                                 b, wet, lod);
    }
    // Lower than a step: a foot passes over it.
    void underfoot(float cx, float cy, float cz, float hx, float hy, float hz, std::uint16_t mat_id, float r, float g,
                   float b, float wet, std::uint8_t lod = 0u) {
        box(cx, cy, cz, hx, hy, hz, mat_id, r, g, b, wet, lod);
    }
    void brazier(float x, float floor_y, float z) { append_brazier(verts, idx, x, floor_y, z, true); }
    void mushrooms(float x, float floor_y, float z) { append_biolum_mushroom_cluster(verts, idx, x, floor_y, z); }
    void wheel(float, float, float, float) {
    } // It turns: append_undershot_waterwheel_dynamic() draws it in each picture.
    void trip_hammer(float, float, float) {} // So does this.
};

template <class Parts>
void build_mine_shoring_bent(Parts& out, float cx, float floor_y, float cz, float half_w, float height,
                             std::uint8_t lod = 0u) {
    const float tr = 0.46f, tg = 0.32f, tb = 0.21f;
    out.box(cx - half_w, floor_y + height * 0.5f - 0.15f, cz, 0.18f, height * 0.5f + 0.15f, 0.18f, 2u, tr, tg, tb,
            0.25f, lod);
    out.box(cx + half_w, floor_y + height * 0.5f - 0.15f, cz, 0.18f, height * 0.5f + 0.15f, 0.18f, 2u, tr, tg, tb,
            0.25f, lod);
    out.box(cx, floor_y + height, cz, half_w + 0.42f, 0.20f, 0.20f, 2u, tr * 0.94f, tg * 0.94f, tb * 0.94f, 0.20f, lod);
    if (lod == 0) {
        out.box(cx - half_w, floor_y + height - 0.20f, cz, 0.22f, 0.10f, 0.22f, 3u, 0.42f, 0.44f, 0.48f, 0.12f);
        out.box(cx + half_w, floor_y + height - 0.20f, cz, 0.22f, 0.10f, 0.22f, 3u, 0.42f, 0.44f, 0.48f, 0.12f);
        for (int step = 0; step < 3; ++step) {
            const float off = 0.26f + static_cast<float>(step) * 0.24f;
            out.box(cx - half_w + off, floor_y + height - 0.85f + off * 0.85f, cz, 0.13f, 0.13f, 0.14f, 2u, tr, tg, tb,
                    0.22f);
            out.box(cx + half_w - off, floor_y + height - 0.85f + off * 0.85f, cz, 0.13f, 0.13f, 0.14f, 2u, tr, tg, tb,
                    0.22f);
        }
    }
}

// Climbable vertical wooden/iron shaft ladder & piton rope inside vertical drop shafts.
inline void append_shaft_ladder(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                float lx, float y_bot, float y_top, float lz, std::uint8_t lod = 0u) {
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

// Sealed rock bulkhead closing an outer-frontier portal when its neighbor chunk is not yet resident.
inline void build_portal_bulkhead(PortalBulkheadCap& cap, float cx, float cy, float cz, float rx, float ry, float rz,
                                  float r, float g, float b, std::uint16_t mat_id, std::uint8_t lod) {
    append_box_mesh(cap.vertices, cap.indices, cx, cy, cz, rx, ry, rz, mat_id, r * 0.42f, g * 0.42f, b * 0.42f, 0.35f,
                    lod);
}

template <typename T> inline void reserve_geometric(std::vector<T>& v, std::size_t extra) {
    const std::size_t need = v.size() + extra;
    if (need > v.capacity()) {
        v.reserve(std::max(need, v.capacity() * 2u));
    }
}

// Instantiates a pre-compiled ProceduralMesh template with position, yaw/pitch, scale, optional anchor alignment & tint
inline void append_transformed_template(std::vector<render::GpuPresentationVertex>& dst_v,
                                        std::vector<std::uint32_t>& dst_i,
                                        const std::vector<render::GpuPresentationVertex>& src_v,
                                        const std::vector<std::uint32_t>& src_i, float tx, float ty, float tz,
                                        float yaw, float pitch, float scale, float tint_r = 1.0f, float tint_g = 1.0f,
                                        float tint_b = 1.0f,
                                        std::array<float, 3> anchor_offset_m = {0.0f, 0.0f, 0.0f}) {
    if (src_v.empty() || src_i.empty()) return;
    reserve_geometric(dst_v, src_v.size());
    reserve_geometric(dst_i, src_i.size());
    const auto base = static_cast<std::uint32_t>(dst_v.size());
    const float cy = det_cos_f(yaw), sy = det_sin_f(yaw);
    const float cp = det_cos_f(pitch), sp = det_sin_f(pitch);
    const float ax = anchor_offset_m[0], ay = anchor_offset_m[1], az = anchor_offset_m[2];
    for (const auto& v : src_v) {
        const float lx = v.x - ax;
        const float ly = v.y - ay;
        const float lz = v.z - az;
        // Pitch around X, then Yaw around Y
        const float px1 = lx * scale;
        const float py1 = (ly * cp - lz * sp) * scale;
        const float pz1 = (ly * sp + lz * cp) * scale;
        const float wx = px1 * cy + pz1 * sy + tx;
        const float wy = py1 + ty;
        const float wz = -px1 * sy + pz1 * cy + tz;

        const float ny1 = v.ny * cp - v.nz * sp;
        const float nz1 = v.ny * sp + v.nz * cp;
        const float wnx = v.nx * cy + nz1 * sy;
        const float wny = ny1;
        const float wnz = -v.nx * sy + nz1 * cy;

        dst_v.push_back(render::GpuPresentationVertex{wx, wy, wz, wnx, wny, wnz, v.u, v.v, v.r * tint_r, v.g * tint_g,
                                                      v.b * tint_b, v.a});
    }
    for (std::uint32_t idx : src_i)
        dst_i.push_back(base + idx);
}

// Draws a body that looks along -Z as all of them are made, so that it looks where its yaw says: 0 is north, a quarter
// turn is east, as for the camera.
template <typename Body>
inline void append_turned_body(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                               float x, float feet_y, float z, float yaw, Body&& body) {
    std::vector<render::GpuPresentationVertex> body_v;
    std::vector<std::uint32_t> body_i;
    body(body_v, body_i);
    append_transformed_template(verts, idx, body_v, body_i, x, feet_y, z, -yaw, 0.0f, 1.0f);
}

// 4-Bone Linear-Blend Skinned Instantiation consuming screened-Poisson bone_idx/bone_w & semantic anchors (§13.1,
// AP6-D30)
// `chain`: each bone begins where the one before it ends, so a turn of one takes along all that follow.
inline void append_skinned_template(
    std::vector<render::GpuPresentationVertex>& dst_v, std::vector<std::uint32_t>& dst_i,
    const std::vector<render::GpuPresentationVertex>& src_v, const std::vector<std::uint32_t>& src_i,
    const std::vector<std::array<std::uint8_t, 4>>& bone_idx, const std::vector<std::array<float, 4>>& bone_w,
    const std::array<std::array<float, 3>, 4>& bone_pivots, const std::array<float, 4>& bone_rot_x,
    const std::array<float, 4>& bone_rot_y, const std::array<float, 4>& bone_rot_z, float tx, float ty, float tz,
    float yaw, float pitch, float scale, float tint_r = 1.0f, float tint_g = 1.0f, float tint_b = 1.0f,
    std::array<float, 3> anchor_offset_m = {0.0f, 0.0f, 0.0f}, bool chain = false) {
    if (src_v.empty() || src_i.empty() || bone_idx.size() != src_v.size() || bone_w.size() != src_v.size()) {
        append_transformed_template(dst_v, dst_i, src_v, src_i, tx, ty, tz, yaw, pitch, scale, tint_r, tint_g, tint_b,
                                    anchor_offset_m);
        return;
    }
    reserve_geometric(dst_v, src_v.size());
    reserve_geometric(dst_i, src_i.size());
    struct BoneMat3x4 {
        float m00, m01, m02, tx;
        float m10, m11, m12, ty;
        float m20, m21, m22, tz;
    };
    std::array<BoneMat3x4, 4> bm{};
    for (std::size_t b = 0; b < 4u; ++b) {
        const float cx = det_cos_f(bone_rot_x[b]), sx = det_sin_f(bone_rot_x[b]);
        const float cy_b = det_cos_f(bone_rot_y[b]), sy_b = det_sin_f(bone_rot_y[b]);
        const float cz = det_cos_f(bone_rot_z[b]), sz = det_sin_f(bone_rot_z[b]);
        // Z-roll -> X-pitch -> Y-yaw around bone pivot
        const float m00 = cy_b * cz + sy_b * sx * sz;
        const float m01 = -cy_b * sz + sy_b * sx * cz;
        const float m02 = sy_b * cx;
        const float m10 = cx * sz;
        const float m11 = cx * cz;
        const float m12 = -sx;
        const float m20 = -sy_b * cz + cy_b * sx * sz;
        const float m21 = sy_b * sz + cy_b * sx * cz;
        const float m22 = cy_b * cx;
        const auto& pv = bone_pivots[b];
        auto at = pv;
        if (chain && b > 0u) {
            const auto& p = bm[b - 1u];
            at = {p.m00 * pv[0] + p.m01 * pv[1] + p.m02 * pv[2] + p.tx,
                  p.m10 * pv[0] + p.m11 * pv[1] + p.m12 * pv[2] + p.ty,
                  p.m20 * pv[0] + p.m21 * pv[1] + p.m22 * pv[2] + p.tz};
        }
        bm[b] = BoneMat3x4{m00, m01, m02, at[0] - (m00 * pv[0] + m01 * pv[1] + m02 * pv[2]),
                           m10, m11, m12, at[1] - (m10 * pv[0] + m11 * pv[1] + m12 * pv[2]),
                           m20, m21, m22, at[2] - (m20 * pv[0] + m21 * pv[1] + m22 * pv[2])};
    }
    const auto base = static_cast<std::uint32_t>(dst_v.size());
    const float cy = det_cos_f(yaw), sy = det_sin_f(yaw);
    const float cp = det_cos_f(pitch), sp = det_sin_f(pitch);
    const float ax = anchor_offset_m[0], ay = anchor_offset_m[1], az = anchor_offset_m[2];
    const float w00 = cy * scale, w01 = sy * sp * scale, w02 = sy * cp * scale;
    const float w11 = cp * scale, w12 = -sp * scale;
    const float w20 = -sy * scale, w21 = cy * sp * scale, w22 = cy * cp * scale;
    const float n00 = cy, n01 = sy * sp, n02 = sy * cp;
    const float n11 = cp, n12 = -sp;
    const float n20 = -sy, n21 = cy * sp, n22 = cy * cp;

    for (std::size_t vi = 0; vi < src_v.size(); ++vi) {
        const auto& v = src_v[vi];
        const auto& bi = bone_idx[vi];
        const auto& bw = bone_w[vi];
        float spx = 0.0f, spy = 0.0f, spz = 0.0f;
        float snx = 0.0f, sny = 0.0f, snz = 0.0f;
        for (std::size_t k = 0; k < 4u; ++k) {
            const float w = bw[k];
            if (w <= 1e-5f) continue;
            const auto& m = bm[std::min<std::size_t>(bi[k], 3u)];
            spx += w * (m.m00 * v.x + m.m01 * v.y + m.m02 * v.z + m.tx);
            spy += w * (m.m10 * v.x + m.m11 * v.y + m.m12 * v.z + m.ty);
            spz += w * (m.m20 * v.x + m.m21 * v.y + m.m22 * v.z + m.tz);
            snx += w * (m.m00 * v.nx + m.m01 * v.ny + m.m02 * v.nz);
            sny += w * (m.m10 * v.nx + m.m11 * v.ny + m.m12 * v.nz);
            snz += w * (m.m20 * v.nx + m.m21 * v.ny + m.m22 * v.nz);
        }

        const float lx = spx - ax;
        const float ly = spy - ay;
        const float lz = spz - az;
        const float inv_nl = 1.0f / std::max(std::sqrt(snx * snx + sny * sny + snz * snz), 1e-5f);
        const float unx = snx * inv_nl, uny = sny * inv_nl, unz = snz * inv_nl;

        dst_v.push_back(render::GpuPresentationVertex{
            w00 * lx + w01 * ly + w02 * lz + tx, w11 * ly + w12 * lz + ty, w20 * lx + w21 * ly + w22 * lz + tz,
            n00 * unx + n01 * uny + n02 * unz, n11 * uny + n12 * unz, n20 * unx + n21 * uny + n22 * unz, v.u, v.v,
            v.r * tint_r, v.g * tint_g, v.b * tint_b, v.a});
    }
    for (std::uint32_t idx : src_i)
        dst_i.push_back(base + idx);
}

// Articulated closed-manifold 3D Subterranean NPC Explorer (Delver / Deepfolk / Warden)
inline void append_npc_explorer(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                float walk_phase, std::uint8_t culture,
                                const std::vector<render::GpuPresentationVertex>& lamp_v,
                                const std::vector<std::uint32_t>& lamp_i,
                                const std::vector<render::GpuPresentationVertex>& hammer_v,
                                const std::vector<std::uint32_t>& hammer_i) {
    // Culture tunic & gear colors
    float cr = 0.56f, cg = 0.42f, cb = 0.24f; // Delver bronze-ochre
    if (culture == 1u) {
        cr = 0.24f;
        cg = 0.54f;
        cb = 0.62f;
    } // Deepfolk sea-slate
    else if (culture == 2u) {
        cr = 0.58f;
        cg = 0.24f;
        cb = 0.22f;
    } // Warden crimson-iron

    const float stride = det_sin_f(walk_phase) * 0.14f;
    // Left & right boots + legs
    const std::array<float, 3> ll = {-0.14f, 0.38f, stride};
    const std::array<float, 3> rl = {0.14f, 0.38f, -stride};
    append_box_mesh(verts, idx, ll[0], ll[1], ll[2], 0.10f, 0.38f, 0.11f, 2u, 0.26f, 0.22f, 0.19f, 0.20f);
    append_box_mesh(verts, idx, rl[0], rl[1], rl[2], 0.10f, 0.38f, 0.11f, 2u, 0.26f, 0.22f, 0.19f, 0.20f);

    // Coat torso + iron belt
    const std::array<float, 3> torso = {0.0f, 1.04f, 0.0f};
    append_box_mesh(verts, idx, torso[0], torso[1], torso[2], 0.25f, 0.32f, 0.16f, 1u, cr, cg, cb, 0.18f);
    const std::array<float, 3> belt = {0.0f, 0.80f, 0.0f};
    append_box_mesh(verts, idx, belt[0], belt[1], belt[2], 0.26f, 0.05f, 0.17f, 3u, 0.45f, 0.42f, 0.36f, 0.12f);

    // Sculpted head + brass miner's helmet with headlamp
    static constexpr std::array<std::pair<float, float>, 4> head_prof = {
        {{0.08f, 1.36f}, {0.14f, 1.44f}, {0.14f, 1.56f}, {0.06f, 1.63f}}};
    append_lathe_prop(verts, idx, 0.0f, 0.0f, 0.0f, head_prof, 8, 0.0f, 0, 1u, 0.76f, 0.62f, 0.52f, 0.22f);
    static constexpr std::array<std::pair<float, float>, 3> helm_prof = {
        {{0.21f, 1.54f}, {0.17f, 1.62f}, {0.10f, 1.69f}}};
    append_lathe_prop(verts, idx, 0.0f, 0.0f, 0.0f, helm_prof, 8, 0.0f, 0, 3u, 0.72f, 0.58f, 0.28f, 0.15f);

    // Arms + held Davy Safety Lamp (right hand) & Survey Hammer (left hand)
    const std::array<float, 3> r_arm = {0.32f, 1.06f, -0.14f};
    const std::array<float, 3> l_arm = {-0.32f, 1.02f, -0.06f};
    append_box_mesh(verts, idx, r_arm[0], r_arm[1], r_arm[2], 0.08f, 0.24f, 0.09f, 1u, cr * 0.9f, cg * 0.9f, cb * 0.9f,
                    0.18f);
    append_box_mesh(verts, idx, l_arm[0], l_arm[1], l_arm[2], 0.08f, 0.24f, 0.09f, 1u, cr * 0.9f, cg * 0.9f, cb * 0.9f,
                    0.18f);

    const std::array<float, 3> lamp_pos = {0.34f, 0.74f, -0.28f};
    append_transformed_template(verts, idx, lamp_v, lamp_i, lamp_pos[0], lamp_pos[1], lamp_pos[2], 0.0f, 0.0f, 0.85f);
    const std::array<float, 3> ham_pos = {-0.34f, 0.78f, -0.18f};
    append_transformed_template(verts, idx, hammer_v, hammer_i, ham_pos[0], ham_pos[1], ham_pos[2], 0.0f, 0.4f, 0.80f);
}

// Physical 3D Survey Checkpoint Breadcrumb Waystone + Harmonic Beacon Spire (flicker-capped, D12)
inline void append_breadcrumb_waystone(std::vector<render::GpuPresentationVertex>& verts,
                                       std::vector<std::uint32_t>& idx, float x, float floor_y, float z, float time_s,
                                       bool beacon_active, float flicker_cap_frac = 0.08f) {
    // Octagonal forged-brass & carved-stone survey cairn base flush on floor
    static constexpr std::array<std::pair<float, float>, 5> plinth = {
        {{0.34f, -0.06f}, {0.32f, 0.08f}, {0.22f, 0.16f}, {0.16f, 0.30f}, {0.06f, 0.34f}}};
    append_lathe_prop(verts, idx, x, floor_y, z, plinth, 8, 0.0f, 0, 3u, 0.72f, 0.56f, 0.26f, 0.15f);

    // Levitating faceted luminescent crystal core
    const float bob = 0.04f * det_sin_f(time_s * 2.8f);
    const float amp = std::clamp(flicker_cap_frac, 0.0f, 0.08f);
    const float pulse = 1.0f + amp * det_sin_f(time_s * 4.2f);
    const float cr = beacon_active ? (0.42f * pulse) : (1.65f * pulse);
    const float cg = beacon_active ? (1.92f * pulse) : (1.32f * pulse);
    const float cb = beacon_active ? (1.58f * pulse) : (0.42f * pulse);
    const std::array<std::pair<float, float>, 4> gem = {
        {{0.02f, 0.40f + bob}, {0.15f, 0.56f + bob}, {0.12f, 0.72f + bob}, {0.015f, 0.86f + bob}}};
    append_lathe_prop(verts, idx, x, floor_y, z, gem, 6, 0.0f, 0, 6u, cr, cg, cb, 0.90f);

    if (beacon_active) {
        // Tall slender harmonic beacon light-column rising above the checkpoint waystone.
        append_box_mesh(verts, idx, x, floor_y + 1.45f, z, 0.032f, 0.95f, 0.032f, 6u, 0.45f * pulse, 1.95f * pulse,
                        1.65f * pulse, 0.95f);
    }
}

// Glowing Epistemic Return Path Trail: 3D Directional V-Chevrons + Flicker-Capped Traveling Wave (D12).
inline void append_beacon_chevron_trail(std::vector<render::GpuPresentationVertex>& verts,
                                        std::vector<std::uint32_t>& idx,
                                        const std::vector<std::array<float, 3>>& local_pts, float time_s,
                                        float flicker_cap_frac = 0.08f) {
    if (local_pts.size() < 2u) return;
    const float amp = std::clamp(flicker_cap_frac, 0.0f, 0.08f);
    float arc_m = 0.0f;
    for (std::size_t i = 0; i + 1 < local_pts.size(); ++i) {
        const auto& p0 = local_pts[i];
        const auto& p1 = local_pts[i + 1];
        const float dx = p1[0] - p0[0], dy = p1[1] - p0[1], dz = p1[2] - p0[2];
        const float seg_len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (seg_len < 0.08f) continue;

        const float ux = dx / seg_len, uy = dy / seg_len, uz = dz / seg_len;
        // Horizontal perpendicular vector for V-chevron wings
        const float hl = det_hypot_f(ux, uz);
        const float px = (hl > 1e-3f) ? (-uz / hl) : 1.0f;
        const float pz = (hl > 1e-3f) ? (ux / hl) : 0.0f;

        const float mx = 0.5f * (p0[0] + p1[0]);
        const float my = 0.5f * (p0[1] + p1[1]) + 0.04f * det_sin_f(time_s * 3.0f + arc_m * 0.9f);
        const float mz = 0.5f * (p0[2] + p1[2]);

        // Traveling wave sweeps strictly forward along arc_m toward the Breadcrumb within <= flicker_cap_frac.
        const float wave = det_sin_f(arc_m * 1.9f - time_s * 6.4f);
        const float inten = 1.0f + amp * wave;
        const float cr = 0.50f * inten;
        const float cg = 1.68f * inten;
        const float cb = 1.42f * inten;

        // Center guide-filament along segment
        append_tilted_crystal(verts, idx, p0[0], p0[1], p0[2], ux, uy, uz, 0.024f, seg_len * 0.82f, cr * 0.85f,
                              cg * 0.85f, cb * 0.85f, 0u);

        // Directional V-chevron wings pointing toward p1 (Breadcrumb direction)
        const float tip_x = mx + ux * 0.20f, tip_y = my + uy * 0.20f, tip_z = mz + uz * 0.20f;
        for (float side : {-1.0f, 1.0f}) {
            const float wx = mx - ux * 0.14f + px * (side * 0.22f);
            const float wy = my - uy * 0.14f;
            const float wz = mz - uz * 0.14f + pz * (side * 0.22f);
            append_tilted_crystal(verts, idx, wx, wy, wz, tip_x - wx, tip_y - wy, tip_z - wz, 0.036f, 0.40f, cr * 1.18f,
                                  cg * 1.18f, cb * 1.12f, 0u);
        }
        arc_m += seg_len;
    }
}

// Articulated 3D Blind Chitinous Apex Predator: species.echo_stalker (§11.2 #12, §12.3)
inline void append_echo_stalker(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                float walk_phase, float windup_s) {
    const float rear = std::clamp(windup_s * 1.8f, 0.0f, 1.0f);

    // Armored dark-iridescent domed cephalothorax + segmented metasoma abdomen (organic lathe carapace, mat_id = 9)
    const std::array<float, 3> thorax = {0.0f, 0.48f + rear * 0.22f, -0.06f};
    static constexpr std::array<std::pair<float, float>, 5> th_prof = {
        {{0.18f, 0.0f}, {0.42f, 0.10f}, {0.46f, 0.26f}, {0.34f, 0.40f}, {0.10f, 0.46f}}};
    append_lathe_prop(verts, idx, thorax[0], thorax[1], thorax[2], th_prof, 10, 0.08f, 6, 9u, 0.24f, 0.14f, 0.18f,
                      0.35f);

    const std::array<float, 3> abdom = {0.0f, 0.56f - rear * 0.08f, 0.54f};
    static constexpr std::array<std::pair<float, float>, 5> ab_prof = {
        {{0.14f, 0.0f}, {0.36f, 0.12f}, {0.38f, 0.28f}, {0.24f, 0.44f}, {0.06f, 0.52f}}};
    append_lathe_prop(verts, idx, abdom[0], abdom[1], abdom[2], ab_prof, 10, 0.10f, 5, 9u, 0.18f, 0.11f, 0.16f, 0.35f);

    // Bioluminescent parabolic acoustic-dish crest + sensory thoracic nodes (glow brighter during lunge windup)
    const float glow = 1.30f + rear * 1.15f;
    const std::array<float, 3> crest = {0.0f, 0.88f + rear * 0.28f, -0.28f};
    static constexpr std::array<std::pair<float, float>, 4> cr_prof = {
        {{0.08f, 0.0f}, {0.26f, 0.08f}, {0.22f, 0.18f}, {0.04f, 0.22f}}};
    append_lathe_prop(verts, idx, crest[0], crest[1], crest[2], cr_prof, 9, 0.0f, 0, 6u, 1.45f * glow, 0.32f * glow,
                      0.24f * glow, 0.88f);

    // Twin serrated raptorial scythe mandibles (spread & rear upward to telegraph lunge strike)
    for (float side : {-1.0f, 1.0f}) {
        const std::array<float, 3> m1 = {side * (0.28f + rear * 0.16f), 0.68f + rear * 0.32f, -0.44f};
        const std::array<float, 3> m2 = {side * (0.18f + rear * 0.12f), 0.54f + rear * 0.28f, -0.76f};
        append_tilted_crystal(verts, idx, m1[0], m1[1], m1[2], m2[0] - m1[0], m2[1] - m1[1], m2[2] - m1[2], 0.075f,
                              0.44f, 0.48f, 0.16f, 0.14f, 0u);
    }

    // 6 articulated spider-crab chitinous legs with alternating tripod gait
    for (int leg = 0; leg < 3; ++leg) {
        const float z_off = -0.28f + static_cast<float>(leg) * 0.34f;
        for (int s = 0; s < 2; ++s) {
            const float side = (s == 0) ? -1.0f : 1.0f;
            const float ph = walk_phase + static_cast<float>(leg * 2 + s) * 1.047f;
            const float step_z = det_sin_f(ph) * 0.14f;
            const float lift_y = std::max(0.0f, det_cos_f(ph)) * 0.10f;
            const std::array<float, 3> hip = {side * 0.36f, 0.62f, z_off};
            const std::array<float, 3> knee = {side * 0.72f, 0.68f + lift_y * 0.6f, z_off + step_z * 0.6f};
            const std::array<float, 3> foot = {side * 0.86f, 0.02f + lift_y, z_off + step_z};
            append_tilted_crystal(verts, idx, hip[0], hip[1], hip[2], knee[0] - hip[0], knee[1] - hip[1],
                                  knee[2] - hip[2], 0.065f, 0.40f, 0.28f, 0.16f, 0.20f, 0u);
            append_tilted_crystal(verts, idx, knee[0], knee[1], knee[2], foot[0] - knee[0], foot[1] - knee[1],
                                  foot[2] - knee[2], 0.058f, 0.70f, 0.22f, 0.12f, 0.16f, 0u);
        }
    }
}

// Articulated 3D Photophobic Ambush Predator: Abyssal Rock-Scorpion Lurker
inline void append_abyssal_lurker(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                  float walk_phase, float windup_s) {
    const float rear = std::clamp(windup_s * 1.8f, 0.0f, 1.0f);

    const std::array<float, 3> body = {0.0f, 0.34f, 0.0f};
    append_box_mesh(verts, idx, body[0], body[1], body[2], 0.30f, 0.15f, 0.46f, 9u, 0.46f, 0.20f, 0.14f, 0.35f);
    // Glowing amber eye cluster
    const std::array<float, 3> eyes = {0.0f, 0.44f, -0.45f};
    append_box_mesh(verts, idx, eyes[0], eyes[1], eyes[2], 0.14f, 0.04f, 0.04f, 6u, 1.85f, 0.95f, 0.22f, 0.9f);
    // Arched venomous stinger tail
    const std::array<float, 3> tail1 = {0.0f, 0.58f + rear * 0.16f, 0.48f};
    const std::array<float, 3> stinger = {0.0f, 0.84f + rear * 0.24f, 0.26f - rear * 0.22f};
    append_box_mesh(verts, idx, tail1[0], tail1[1], tail1[2], 0.08f, 0.22f, 0.08f, 9u, 0.50f, 0.22f, 0.15f, 0.30f);
    append_box_mesh(verts, idx, stinger[0], stinger[1], stinger[2], 0.07f, 0.09f, 0.18f, 6u, 1.55f, 0.42f, 0.18f, 0.8f);
    // Twin serrated chelae pincers + 6 scuttling legs
    for (float side : {-1.0f, 1.0f}) {
        const std::array<float, 3> pin = {side * 0.34f, 0.34f + rear * 0.18f, -0.56f};
        append_box_mesh(verts, idx, pin[0], pin[1], pin[2], 0.10f, 0.07f, 0.22f, 9u, 0.54f, 0.25f, 0.16f, 0.30f);
        for (int l = 0; l < 3; ++l) {
            const float ph = walk_phase * 1.4f + static_cast<float>(l) * 1.2f + side;
            const std::array<float, 3> lp = {side * 0.46f, 0.18f,
                                             -0.26f + static_cast<float>(l) * 0.26f + det_sin_f(ph) * 0.09f};
            append_box_mesh(verts, idx, lp[0], lp[1], lp[2], 0.16f, 0.16f, 0.045f, 9u, 0.38f, 0.18f, 0.13f, 0.30f);
        }
    }
}

// Chemosynthetic Crimson Vent Tubeworm Colony (species.vent_tubeworm, §11.2 #8)
inline void append_vent_tubeworm_colony(std::vector<render::GpuPresentationVertex>& verts,
                                        std::vector<std::uint32_t>& idx, float bx, float floor_y, float bz,
                                        std::uint8_t lod) {
    const std::array<std::array<float, 3>, 5> specs = {{{0.0f, 0.0f, 1.18f},
                                                        {0.28f, 0.18f, 0.92f},
                                                        {-0.24f, 0.22f, 1.05f},
                                                        {0.18f, -0.26f, 0.78f},
                                                        {-0.26f, -0.18f, 0.86f}}};
    const int segs = (lod == 0) ? 7 : 5;
    for (std::size_t i = 0; i < ((lod == 0) ? 5u : 3u); ++i) {
        const float h = specs[i][2];
        const std::array<std::pair<float, float>, 3> tube = {
            {{0.065f, -0.25f}, {0.052f, h * 0.45f}, {0.046f, h * 0.88f}}};
        append_lathe_prop(verts, idx, bx + specs[i][0], floor_y, bz + specs[i][1], tube, segs, 0.0f, 0, 7u, 0.78f,
                          0.75f, 0.68f, 0.65f);
        const std::array<std::pair<float, float>, 4> plume = {
            {{0.042f, h * 0.86f}, {0.088f, h * 0.96f}, {0.064f, h * 1.08f}, {0.015f, h * 1.15f}}};
        append_lathe_prop(verts, idx, bx + specs[i][0], floor_y, bz + specs[i][1], plume, segs, 0.12f, 5, 6u, 1.38f,
                          0.22f, 0.26f, 0.80f);
    }
}

// Closed 2-manifold Translucent Inclined Ceiling Calcite Drapery ("Bacon-Rind" Curtain, +0.45 m upper seam,
// mat_id=10, sss=0.45, §6.3 #4)
inline void append_ceiling_drapery(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                   float cx, float ceil_y, float cz, float yaw, float drop_len, float span_w, float r,
                                   float g, float b, std::uint8_t lod = 0u) {
    const float ca = det_cos_f(yaw), sa = det_sin_f(yaw);
    const float nx = -sa, nz = ca;
    constexpr float kHalfThick = 0.035f;
    const float tag_u = 100.0f + 10.0f + static_cast<float>(lod) * 20.0f;
    const int kCols = (lod == 0u) ? 6 : 3;
    const auto base = static_cast<std::uint32_t>(verts.size());
    for (int col = 0; col <= kCols; ++col) {
        const float u = static_cast<float>(col) / static_cast<float>(kCols);
        const float along = (u - 0.5f) * span_w;
        const float wave = det_sin_f(u * 3.14159f * 2.5f) * 0.12f;
        const float h_drop = drop_len * (0.35f + 0.65f * det_sin_f(u * kPiF));
        const float wx = cx + along * ca - wave * sa;
        const float wz = cz + along * sa + wave * ca;
        const float y_top = ceil_y + 0.45f; // Upper seam buried exact +0.45 m into inclined ceiling rock (§6.3 #4)
        const float y_bot = ceil_y - h_drop;
        verts.push_back(
            {wx + nx * kHalfThick, y_top, wz + nz * kHalfThick, nx, 0.08f, nz, tag_u, 0.72f, r, g, b, 0.65f});
        verts.push_back({wx + nx * kHalfThick, y_bot, wz + nz * kHalfThick, nx, -0.18f, nz, tag_u, 0.92f, r * 1.08f,
                         g * 1.05f, b * 1.02f, 0.75f});
        verts.push_back({wx - nx * kHalfThick, y_bot, wz - nz * kHalfThick, -nx, -0.18f, -nz, tag_u, 0.92f, r * 1.08f,
                         g * 1.05f, b * 1.02f, 0.75f});
        verts.push_back(
            {wx - nx * kHalfThick, y_top, wz - nz * kHalfThick, -nx, 0.08f, -nz, tag_u, 0.72f, r, g, b, 0.65f});
    }
    auto emit_quad = [&](std::uint32_t a, std::uint32_t b_i, std::uint32_t c_i, std::uint32_t d) {
        idx.push_back(a);
        idx.push_back(b_i);
        idx.push_back(c_i);
        idx.push_back(a);
        idx.push_back(c_i);
        idx.push_back(d);
    };
    for (int col = 0; col < kCols; ++col) {
        const auto c0 = base + static_cast<std::uint32_t>(col * 4);
        const auto c1 = c0 + 4u;
        emit_quad(c0 + 0, c0 + 1, c1 + 1, c1 + 0); // Front face
        emit_quad(c0 + 1, c0 + 2, c1 + 2, c1 + 1); // Bottom crest
        emit_quad(c0 + 2, c0 + 3, c1 + 3, c1 + 2); // Back face
        emit_quad(c0 + 3, c0 + 0, c1 + 0, c1 + 3); // Upper ceiling seam (+0.45 m)
    }
    // Seal left and right end caps into a closed 2-manifold volume (0 boundary edges)
    emit_quad(base + 0, base + 3, base + 2, base + 1);
    const auto end = base + static_cast<std::uint32_t>(kCols * 4);
    emit_quad(end + 0, end + 1, end + 2, end + 3);
}

// Operable Counterweight Forged-Iron Hoist Cage Lift + Timber Headframe (§10.3)
inline void append_hoist_cage_lift(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                   float cx, float cage_y, float head_y, float cz) {
    // Heavy forged-iron cage floor deck + 4 corner stanchions + safety waist rails + roof crosshead
    append_box_mesh(verts, idx, cx, cage_y - 0.08f, cz, 1.08f, 0.08f, 1.08f, 3u, 0.42f, 0.44f, 0.48f, 0.18f);
    append_box_mesh(verts, idx, cx, cage_y + 2.38f, cz, 1.04f, 0.06f, 1.04f, 3u, 0.38f, 0.40f, 0.44f, 0.16f);
    for (float sx : {-0.98f, 0.98f}) {
        for (float sz : {-0.98f, 0.98f}) {
            append_box_mesh(verts, idx, cx + sx, cage_y + 1.18f, cz + sz, 0.045f, 1.20f, 0.045f, 3u, 0.46f, 0.48f,
                            0.52f, 0.15f);
        }
    }
    // Waist rails on East/West sides (North/South open for boarding)
    for (float sx : {-0.98f, 0.98f}) {
        append_box_mesh(verts, idx, cx + sx, cage_y + 1.02f, cz, 0.04f, 0.04f, 0.96f, 3u, 0.50f, 0.46f, 0.36f, 0.15f);
    }
    // Taut vertical iron hoist cable up to timber headframe sheave + warm cage lantern
    const float cable_top = std::max(cage_y + 2.8f, head_y + 3.2f);
    const float cable_mid = 0.5f * ((cage_y + 2.42f) + cable_top);
    const float cable_hh = 0.5f * (cable_top - (cage_y + 2.42f));
    if (cable_hh > 0.05f) {
        append_box_mesh(verts, idx, cx, cable_mid, cz, 0.028f, cable_hh, 0.028f, 3u, 0.58f, 0.60f, 0.64f, 0.12f);
    }
    append_box_mesh(verts, idx, cx + 0.82f, cage_y + 2.15f, cz + 0.82f, 0.09f, 0.14f, 0.09f, 6u, 1.75f, 1.15f, 0.45f,
                    0.85f);
}

// Physically Telegraphed 35mm Protruding Stone Pressure Plate + Wear Decal (§10.2, AP2-B15, AP3-A7)
inline void append_pressure_trap_plate(std::vector<render::GpuPresentationVertex>& verts,
                                       std::vector<std::uint32_t>& idx, float x, float floor_y, float z,
                                       bool disarmed) {
    const float proud_h = disarmed ? 0.005f : 0.035f; // Top surface sits at EXACTLY +35 mm proud when armed
    const float half_h = proud_h * 0.5f;
    // Scorch/wear paving apron + recessed 5mm bronze bezel collar + chiseled stone trigger slab + caution rune inlay
    append_box_mesh(verts, idx, x, floor_y + 0.001f, z, 0.92f, 0.001f, 0.92f, 0u, 0.24f, 0.21f, 0.18f, 0.35f);
    append_box_mesh(verts, idx, x, floor_y + 0.0025f, z, 0.68f, 0.0025f, 0.68f, 3u, 0.64f, 0.48f, 0.24f, 0.18f);
    append_box_mesh(verts, idx, x, floor_y + half_h, z, 0.58f, half_h, 0.58f, 1u, 0.68f, 0.62f, 0.52f, 0.20f);
    const float r_em = disarmed ? 0.28f : 1.38f;
    const float g_em = disarmed ? 1.25f : 0.52f;
    append_box_mesh(verts, idx, x, floor_y + proud_h - 0.0005f, z, 0.28f, 0.0005f, 0.06f, 6u, r_em, g_em, 0.22f, 0.80f);
    append_box_mesh(verts, idx, x, floor_y + proud_h - 0.0005f, z, 0.06f, 0.0005f, 0.28f, 6u, r_em, g_em, 0.22f, 0.80f);
}

// Visible Dart Embrasure Plinth + Scorch & Acid Wear Decal (§10.2, AP3-A7)
inline void append_dart_embrasure(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                  float x, float floor_y, float z, bool disarmed) {
    // Floor wear/scorch decal + low ashlar firing block with recessed bronze dart slits
    append_box_mesh(verts, idx, x, floor_y + 0.002f, z, 0.85f, 0.002f, 0.85f, 0u, 0.22f, 0.24f, 0.16f, 0.40f);
    append_box_mesh(verts, idx, x - 0.95f, floor_y + 0.62f, z, 0.26f, 0.64f, 0.44f, 1u, 0.54f, 0.50f, 0.44f, 0.22f);
    for (float dy : {0.46f, 0.76f}) {
        append_box_mesh(verts, idx, x - 0.68f, floor_y + dy, z, 0.04f, 0.055f, 0.26f, 3u, disarmed ? 0.28f : 0.72f,
                        disarmed ? 0.58f : 0.34f, 0.22f, 0.18f);
    }
}

// Audible Taut Tripwire between Bronze Anchor Stakes + Floor Wear Decal (§10.2, AP3-A7)
inline void append_audible_tripwire(std::vector<render::GpuPresentationVertex>& verts, std::vector<std::uint32_t>& idx,
                                    float x, float floor_y, float z, bool disarmed) {
    append_box_mesh(verts, idx, x, floor_y + 0.002f, z, 0.95f, 0.002f, 0.36f, 0u, 0.26f, 0.23f, 0.19f, 0.35f);
    for (float sx : {-0.88f, 0.88f}) {
        append_box_mesh(verts, idx, x + sx, floor_y + 0.16f, z, 0.045f, 0.18f, 0.045f, 3u, 0.66f, 0.52f, 0.26f, 0.18f);
    }
    if (!disarmed) {
        append_box_mesh(verts, idx, x, floor_y + 0.24f, z, 0.86f, 0.012f, 0.012f, 6u, 1.32f, 0.96f, 0.38f, 0.82f);
    }
}

// Conserved Hoek-Brown Roof-Breakout Talus Rubble Mound (§9.3.1)
inline void append_talus_rubble_mound(std::vector<render::GpuPresentationVertex>& verts,
                                      std::vector<std::uint32_t>& idx, float bx, float floor_y, float bz) {
    const std::array<std::array<float, 5>, 5> rocks = {{
        {0.00f, 0.32f, 0.00f, 0.68f, 0.46f},
        {0.58f, 0.20f, 0.34f, 0.44f, 0.30f},
        {-0.52f, 0.22f, 0.40f, 0.48f, 0.32f},
        {0.36f, 0.18f, -0.54f, 0.42f, 0.28f},
        {-0.44f, 0.16f, -0.42f, 0.40f, 0.26f},
    }};
    for (const auto& rk : rocks) {
        append_box_mesh(verts, idx, bx + rk[0], floor_y + rk[1], bz + rk[2], rk[3], rk[4], rk[3] * 0.92f, 0u, 0.52f,
                        0.48f, 0.43f, 0.25f);
    }
}

// =============================================================================
// Subterranean Settlement & Hydraulic Infrastructure 2-Manifold Builders (§10.3)
// =============================================================================

// Parabolic Arched Stone Bridge oriented perpendicular to the river channel along (span_dir_x, span_dir_z)
// (§10.3, 2.12)
template <class Parts>
void build_parabolic_arched_bridge(Parts& out, float cx, float floor_y, float cz, float half_span, float half_width,
                                   float arch_rise, std::uint8_t lod, float span_dir_x = 0.0f,
                                   float span_dir_z = 1.0f) {
    const float dir_len = det_hypot_f(span_dir_x, span_dir_z);
    const float bx = (dir_len > 1e-4f) ? (span_dir_x / dir_len) : 0.0f;
    const float bz = (dir_len > 1e-4f) ? (span_dir_z / dir_len) : 1.0f;
    // Right-handed width axis U = (bz, 0, -bx) so U x (0,1,0) = (bx, 0, bz)
    const float ux = bz;
    const float uz = -bx;

    const int n_segs = (lod == 0) ? 7 : 3;
    const float ds = (2.0f * half_span) / static_cast<float>(n_segs);

    // Stone abutment piers seated firmly into both masonry riverbanks along span direction
    for (float sp : {-half_span + 0.35f, half_span - 0.35f}) {
        out.oriented_box(cx + bx * sp, floor_y - 0.45f, cz + bz * sp, ux, 0.0f, uz, 0.0f, 1.0f, 0.0f, bx, 0.0f, bz,
                         half_width + 0.18f, 0.62f, 0.46f, 1u, 0.60f, 0.56f, 0.49f, 0.38f, lod);
    }

    for (int i = 0; i < n_segs; ++i) {
        const float s0 = -half_span + static_cast<float>(i) * ds;
        const float s1 = s0 + ds;
        const float sm = 0.5f * (s0 + s1);
        auto arch_y = [&](float s_rel) noexcept -> float {
            const float u = s_rel / std::max(half_span, 0.5f);
            return arch_rise * std::max(0.0f, 1.0f - u * u);
        };
        const float y0 = arch_y(s0);
        const float y1 = arch_y(s1);
        const float ym = 0.5f * (y0 + y1);
        const float seg_len = det_hypot_f(ds, y1 - y0);
        const float ws = ds / seg_len;
        const float wy = (y1 - y0) / seg_len;
        const float vx = -bx * wy;
        const float vy = ws;
        const float vz = -bz * wy;
        const float wx = bx * ws;
        const float wz = bz * ws;

        // Parabolic voussoir arch barrel + paved stone roadway slab
        out.oriented_box(cx + bx * sm, floor_y + ym - 0.12f, cz + bz * sm, ux, 0.0f, uz, vx, vy, vz, wx, wy, wz,
                         half_width, 0.22f, seg_len * 0.52f, 1u, 0.66f, 0.62f, 0.54f, 0.24f, lod);

        // Chiseled stone side parapets along bridge roadway
        if (lod <= 1) {
            for (float sx : {-(half_width - 0.15f), (half_width - 0.15f)}) {
                out.oriented_box(cx + bx * sm + ux * sx, floor_y + ym + 0.42f, cz + bz * sm + uz * sx, ux, 0.0f, uz, vx,
                                 vy, vz, wx, wy, wz, 0.15f, 0.34f, seg_len * 0.51f, 1u, 0.62f, 0.58f, 0.50f, 0.20f,
                                 lod);
            }
        }
    }
}

// Rotating Undershot Cavern Waterwheel + Oscillating Hydraulic Forge Trip-Hammer (§10.3)
inline void append_undershot_waterwheel_dynamic(std::vector<render::GpuPresentationVertex>& verts,
                                                std::vector<std::uint32_t>& idx, float wheel_x, float axle_y,
                                                float wheel_z, float forge_x, float forge_fl_y, float forge_z,
                                                float time_s, bool with_hammer = true) {
    const float radius = 1.65f;
    const float half_w = 0.52f;
    const float theta = time_s * 1.45f;

    // Forged-iron main drive shaft coupling river wheel to forge cam
    const float shaft_min_z = std::min(wheel_z - 0.4f, forge_z);
    const float shaft_max_z = std::max(wheel_z + 0.4f, forge_z);
    // Axle runs along X through wheel hub, plus bevel-coupled cam shaft along Z into forge.
    append_box_mesh(verts, idx, wheel_x, axle_y, wheel_z, half_w + 0.38f, 0.11f, 0.11f, 3u, 0.42f, 0.44f, 0.48f, 0.35f);
    append_box_mesh(verts, idx, wheel_x + half_w + 0.24f, axle_y, 0.5f * (shaft_min_z + shaft_max_z), 0.09f, 0.09f,
                    0.5f * (shaft_max_z - shaft_min_z), 3u, 0.46f, 0.48f, 0.52f, 0.28f);

    // 12-segment closed timber wheel rims, radial spokes & wet oak undershot paddles.
    constexpr int kBlades = 12;
    const float chord_half = radius * det_sin_f(kPiF / static_cast<float>(kBlades)) * 1.04f;
    for (int k = 0; k < kBlades; ++k) {
        const float a = theta + static_cast<float>(k) * (2.0f * kPiF / static_cast<float>(kBlades));
        const float ca = det_cos_f(a), sa = det_sin_f(a); // radial in (Y=sa, Z=ca)
        const float ty = ca, tz = -sa;                    // tangent in (Y, Z)

        // Left & right circular wheel shroud rims
        for (float sx : {-(half_w - 0.07f), (half_w - 0.07f)}) {
            append_oriented_box_mesh(verts, idx, wheel_x + sx, axle_y + sa * (radius - 0.14f),
                                     wheel_z + ca * (radius - 0.14f), 1.0f, 0.0f, 0.0f, 0.0f, sa, ca, 0.0f, ty, tz,
                                     0.07f, 0.11f, chord_half, 2u, 0.44f, 0.31f, 0.19f, 0.65f);
        }
        // Alternate radial oak spokes
        if ((k & 1) == 0) {
            for (float sx : {-(half_w - 0.07f), (half_w - 0.07f)}) {
                append_oriented_box_mesh(verts, idx, wheel_x + sx, axle_y + sa * (radius * 0.48f),
                                         wheel_z + ca * (radius * 0.48f), 1.0f, 0.0f, 0.0f, 0.0f, ty, tz, 0.0f, sa, ca,
                                         0.055f, 0.065f, radius * 0.46f, 2u, 0.48f, 0.34f, 0.21f, 0.55f);
            }
        }
        // Undershot oak paddle board (dips directly into flowing river channel)
        const float wet = (sa < -0.25f) ? 0.92f : 0.62f;
        append_oriented_box_mesh(verts, idx, wheel_x, axle_y + sa * radius, wheel_z + ca * radius, 1.0f, 0.0f, 0.0f,
                                 0.0f, ty, tz, 0.0f, sa, ca, half_w, 0.045f, 0.24f, 2u, 0.40f, 0.28f, 0.17f, wet);
    }

    if (!with_hammer) return;
    // Oscillating water-driven trip-hammer helve & heavy iron striker head over the forge anvil.
    const float strike_wave = std::max(0.0f, det_sin_f(theta * 3.0f));
    const float helve_pitch = -0.18f + 0.34f * strike_wave;
    const float cp = det_cos_f(helve_pitch), sp = det_sin_f(helve_pitch);
    const float pivot_y = forge_fl_y + 1.28f;
    const float pivot_z = forge_z - 0.85f;
    append_oriented_box_mesh(verts, idx, forge_x, pivot_y + sp * 0.62f, pivot_z + cp * 0.62f, 1.0f, 0.0f, 0.0f, 0.0f,
                             cp, -sp, 0.0f, sp, cp, 0.09f, 0.09f, 0.68f, 2u, 0.48f, 0.35f, 0.22f, 0.20f);
    append_oriented_box_mesh(verts, idx, forge_x, pivot_y + sp * 1.18f - cp * 0.18f, pivot_z + cp * 1.18f + sp * 0.18f,
                             1.0f, 0.0f, 0.0f, 0.0f, cp, -sp, 0.0f, sp, cp, 0.16f, 0.22f, 0.16f, 3u, 0.50f, 0.52f,
                             0.56f, 0.15f);
}

// Subterranean Settlement Districts: CommonsHall, HydraulicForge, MushroomTerrace, Cistern + Inverted-U Siphon,
// WatchBastion & DeepObservatory (§10.3)
// `which` leaves districts out: bit 0 is the bridge, then each district in the order of this function.
template <class Parts>
void build_settlement_districts(Parts& out, float cx_l, float floor_y, float cz_l, std::uint8_t lod, bool build_siphon,
                                bool build_waterwheel, std::uint32_t which = 0x3Fu) {
    // 1. Central Parabolic Arched Stone Bridge perpendicular across E-W river canal
    if ((which & 0x01u) != 0u) build_parabolic_arched_bridge(out, cx_l, floor_y, cz_l, 3.55f, 1.70f, 0.56f, lod);

    // 2. NW District: CommonsHall (dressed ashlar hall plinth, 4 corner columns, pitched stone vault roof & hearth)
    if ((which & 0x02u) != 0u) {
        const float hx = cx_l - 6.0f, hz = cz_l - 5.8f;
        out.box(hx, floor_y + 0.14f, hz, 2.35f, 0.20f, 2.15f, 1u, 0.64f, 0.60f, 0.52f, 0.22f, lod);
        for (float sx : {-1.95f, 1.95f}) {
            for (float sz : {-1.75f, 1.75f}) {
                out.box(hx + sx, floor_y + 1.55f, hz + sz, 0.26f, 1.35f, 0.26f, 1u, 0.68f, 0.63f, 0.55f, 0.18f, lod);
            }
        }
        // Dual-pitched stone slab roof
        const float ca = det_cos_f(0.42f), sa = det_sin_f(0.42f);
        out.oriented_box(hx - 1.12f, floor_y + 3.28f, hz, ca, sa, 0.0f, -sa, ca, 0.0f, 0.0f, 0.0f, 1.0f, 1.38f, 0.14f,
                         2.28f, 1u, 0.54f, 0.50f, 0.45f, 0.24f, lod);
        out.oriented_box(hx + 1.12f, floor_y + 3.28f, hz, ca, -sa, 0.0f, sa, ca, 0.0f, 0.0f, 0.0f, 1.0f, 1.38f, 0.14f,
                         2.28f, 1u, 0.54f, 0.50f, 0.45f, 0.24f, lod);
        if (lod == 0) {
            out.brazier(hx, floor_y + 0.32f, hz);
        }
    }

    // 3. SE Riverbank: HydraulicForge + Stone Mill-Race Piers + Glowing Coal Forge & Iron Anvil
    if ((which & 0x04u) != 0u) {
        const float fx = cx_l + 5.8f, fz = cz_l + 3.8f;
        const float wz = cz_l + 0.90f;
        // Twin mill-race stone bearing piers flanking the Undershot Waterwheel
        if (build_waterwheel) {
            for (float sx : {-0.76f, 0.76f}) {
                out.box(fx + sx, floor_y - 0.10f, wz, 0.20f, 1.35f, 0.42f, 1u, 0.58f, 0.54f, 0.48f, 0.52f, lod);
            }
        }
        // Forge plinth, glowing coal furnace hood & chimney stack, and anvil block
        out.box(fx, floor_y + 0.12f, fz, 1.95f, 0.18f, 1.75f, 1u, 0.56f, 0.52f, 0.46f, 0.22f, lod);
        out.box(fx + 0.95f, floor_y + 1.05f, fz + 0.85f, 0.68f, 0.85f, 0.62f, 1u, 0.46f, 0.42f, 0.39f, 0.18f, lod);
        out.box(fx + 0.95f, floor_y + 2.55f, fz + 0.85f, 0.36f, 0.95f, 0.36f, 1u, 0.42f, 0.39f, 0.36f, 0.18f, lod);
        out.box(fx + 0.62f, floor_y + 0.98f, fz + 0.62f, 0.34f, 0.14f, 0.34f, 6u, 2.15f, 0.82f, 0.22f, 0.75f, lod);
        // Anvil oak stump + forged steel anvil + trip-hammer fulcrum post
        out.box(fx, floor_y + 0.52f, fz + 0.32f, 0.28f, 0.34f, 0.28f, 2u, 0.42f, 0.29f, 0.18f, 0.20f, lod);
        out.box(fx, floor_y + 0.96f, fz + 0.32f, 0.22f, 0.14f, 0.42f, 3u, 0.52f, 0.54f, 0.58f, 0.12f, lod);
        out.box(fx, floor_y + 0.78f, fz - 0.85f, 0.22f, 0.62f, 0.22f, 2u, 0.44f, 0.31f, 0.19f, 0.22f, lod);
    }

    // 4. SW District: Stepped Agricultural MushroomTerrace (§10.3)
    if ((which & 0x08u) != 0u) {
        const float mx = cx_l - 6.0f, mz = cz_l + 5.8f;
        for (int tier = 0; tier < 3; ++tier) {
            const float ft = static_cast<float>(tier);
            const float ty = floor_y + 0.14f + ft * 0.26f;
            const float tz = mz - 1.15f + ft * 1.15f;
            out.box(mx, ty, tz, 2.15f - ft * 0.16f, 0.16f + ft * 0.13f, 0.56f, 1u, 0.56f, 0.53f, 0.46f, 0.42f, lod);
            if (lod == 0) {
                const float top_y = ty + (0.16f + ft * 0.13f);
                out.mushrooms(mx - 0.95f + ft * 0.25f, top_y, tz);
                out.mushrooms(mx + 0.90f - ft * 0.20f, top_y, tz);
            }
        }
    }

    // 5. NE District: Masonry Cistern + Riveted Cast-Iron Inverted-U Pressurized Siphon Pipe (§10.3, §10.3)
    if ((which & 0x10u) != 0u) {
        const float kx = cx_l + 5.8f, kz = cz_l - 5.6f;
        // 4 dressed-stone cistern curb walls + dark impounded water prism
        out.box(kx, floor_y + 0.45f, kz - 1.45f, 1.65f, 0.52f, 0.20f, 1u, 0.58f, 0.55f, 0.49f, 0.48f, lod);
        out.box(kx, floor_y + 0.45f, kz + 1.45f, 1.65f, 0.52f, 0.20f, 1u, 0.58f, 0.55f, 0.49f, 0.48f, lod);
        out.box(kx - 1.45f, floor_y + 0.45f, kz, 0.20f, 0.52f, 1.25f, 1u, 0.58f, 0.55f, 0.49f, 0.48f, lod);
        out.box(kx + 1.45f, floor_y + 0.45f, kz, 0.20f, 0.52f, 1.25f, 1u, 0.58f, 0.55f, 0.49f, 0.48f, lod);
        out.box(kx, floor_y + 0.34f, kz, 1.26f, 0.36f, 1.26f, 7u, 0.14f, 0.40f, 0.48f, 0.92f, lod);

        // Inverted-U Pressurized Siphon Pipe arching high (3.35 m clearance) — built strictly matching plan (AP3-C3)
        if (build_siphon) {
            const float z_intake = cz_l - 1.55f;
            const float z_out = kz + 0.95f;
            out.box(kx, floor_y + 1.35f, z_intake, 0.16f, 2.05f, 0.16f, 3u, 0.44f, 0.47f, 0.50f, 0.45f, lod);
            out.box(kx, floor_y + 1.90f, z_out, 0.16f, 1.50f, 0.16f, 3u, 0.44f, 0.47f, 0.50f, 0.45f, lod);
            out.box(kx, floor_y + 3.32f, 0.5f * (z_intake + z_out), 0.18f, 0.18f,
                    0.5f * std::fabs(z_intake - z_out) + 0.16f, 3u, 0.48f, 0.50f, 0.54f, 0.32f, lod);
        }
    }

    // 6. Far SE Overlook: WatchBastion & DeepObservatory Survey Plinth (§10.3)
    if (lod <= 1 && (which & 0x20u) != 0u) {
        const float bx = cx_l + 6.3f, bz = cz_l + 7.2f;
        out.box(bx, floor_y + 0.72f, bz, 1.35f, 0.78f, 1.35f, 1u, 0.62f, 0.58f, 0.50f, 0.20f, lod);
        for (float sx : {-1.12f, 1.12f}) {
            for (float sz : {-1.12f, 1.12f}) {
                out.box(bx + sx, floor_y + 1.72f, bz + sz, 0.24f, 0.26f, 0.24f, 1u, 0.66f, 0.61f, 0.53f, 0.18f, lod);
            }
        }
        // DeepObservatory gyroscopic transit pedestal beside the bastion
        out.box(bx - 2.15f, floor_y + 0.52f, bz, 0.42f, 0.56f, 0.42f, 1u, 0.66f, 0.62f, 0.55f, 0.16f, lod);
        out.box(bx - 2.15f, floor_y + 1.16f, bz, 0.24f, 0.10f, 0.24f, 3u, 0.78f, 0.64f, 0.30f, 0.12f, lod);
    }
}

// Grounded 3D Terraced CityDistrictPlot Realization (ALG-SETTLEMENT-GROWTH-v3, §10.3).
template <class Parts>
void build_city_district_structure(Parts& out, generation::constructed::CityDistrictKind kind, float cx, float py,
                                   float base_floor_y, float cz, float hx, float hz, bool build_siphon,
                                   std::uint8_t lod) {
    const float ux = std::clamp(hx * 0.72f, 1.1f, 2.4f);
    const float uz = std::clamp(hz * 0.72f, 1.1f, 2.4f);
    // Retain elevated terrace with solid cut-stone plinth down to local cavern floor so districts never float.
    if (py > base_floor_y + 0.05f) {
        const float plinth_h = (py - base_floor_y) + 0.18f;
        out.box(cx, base_floor_y - 0.18f + plinth_h * 0.5f, cz, ux * 1.14f, plinth_h * 0.5f, uz * 1.14f, 1u, 0.42f,
                0.40f, 0.37f, 0.25f, lod);
    }
    using CK = generation::constructed::CityDistrictKind;
    switch (kind) {
    case CK::ResidentialTerraces:
        // Stepped two-tier ashlar dwelling with parapet & warm ember lintel
        out.box(cx, py + 0.22f, cz, ux, 0.22f, uz, 1u, 0.56f, 0.52f, 0.46f, 0.18f, lod);
        out.box(cx - ux * 0.15f, py + 1.05f, cz, ux * 0.72f, 0.78f, uz * 0.72f, 1u, 0.62f, 0.58f, 0.50f, 0.16f, lod);
        out.box(cx + ux * 0.22f, py + 1.48f, cz + uz * 0.12f, ux * 0.48f, 0.92f, uz * 0.50f, 1u, 0.64f, 0.59f, 0.51f,
                0.14f, lod);
        out.box(cx, py + 2.45f, cz, ux * 0.80f, 0.12f, uz * 0.78f, 1u, 0.44f, 0.40f, 0.36f, 0.22f, lod);
        if (lod == 0) {
            out.box(cx - ux * 0.88f, py + 1.05f, cz, 0.06f, 0.18f, 0.34f, 5u, 1.85f, 1.16f, 0.46f, 0.0f, lod);
        }
        break;
    case CK::MarketQuay:
        // Stone quay apron, twin timber/cloth canopy stalls, cargo crates & quay lantern
        out.box(cx, py + 0.12f, cz, ux * 1.04f, 0.14f, uz * 1.04f, 1u, 0.52f, 0.49f, 0.45f, 0.28f, lod);
        for (float sx : {-ux * 0.46f, ux * 0.46f}) {
            out.box(cx + sx, py + 0.95f, cz - uz * 0.36f, 0.11f, 0.85f, 0.11f, 2u, 0.44f, 0.31f, 0.19f, 0.20f, lod);
            out.box(cx + sx, py + 0.95f, cz + uz * 0.36f, 0.11f, 0.85f, 0.11f, 2u, 0.44f, 0.31f, 0.19f, 0.20f, lod);
            out.box(cx + sx, py + 1.82f, cz, ux * 0.38f, 0.09f, uz * 0.54f, 3u, 0.74f, 0.48f, 0.24f, 0.15f, lod);
        }
        out.box(cx, py + 0.44f, cz + uz * 0.25f, 0.34f, 0.22f, 0.28f, 2u, 0.48f, 0.34f, 0.21f, 0.20f, lod);
        if (lod == 0) out.brazier(cx, py + 0.26f, cz - uz * 0.20f);
        break;
    case CK::CommonsHall:
        out.box(cx, py + 0.14f, cz, ux, 0.18f, uz, 1u, 0.64f, 0.60f, 0.52f, 0.22f, lod);
        for (float sx : {-ux * 0.78f, ux * 0.78f}) {
            for (float sz : {-uz * 0.78f, uz * 0.78f}) {
                out.box(cx + sx, py + 1.45f, cz + sz, 0.24f, 1.30f, 0.24f, 1u, 0.66f, 0.62f, 0.54f, 0.18f, lod);
            }
        }
        out.box(cx, py + 2.85f, cz, ux * 1.05f, 0.16f, uz * 1.05f, 1u, 0.54f, 0.50f, 0.45f, 0.24f, lod);
        if (lod == 0) out.brazier(cx, py + 0.32f, cz);
        break;
    case CK::HydraulicForge:
        out.box(cx, py + 0.12f, cz, ux, 0.16f, uz, 1u, 0.56f, 0.52f, 0.46f, 0.22f, lod);
        out.box(cx + ux * 0.42f, py + 1.15f, cz, 0.60f, 1.05f, 0.55f, 1u, 0.46f, 0.42f, 0.38f, 0.18f, lod);
        out.box(cx + ux * 0.22f, py + 0.92f, cz, 0.32f, 0.14f, 0.32f, 6u, 2.10f, 0.80f, 0.22f, 0.75f, lod);
        out.box(cx - ux * 0.25f, py + 0.65f, cz, 0.24f, 0.26f, 0.38f, 3u, 0.52f, 0.54f, 0.58f, 0.12f, lod);
        break;
    case CK::MushroomFarms:
        for (int tier = 0; tier < 3; ++tier) {
            const float ft = static_cast<float>(tier);
            out.box(cx, py + 0.14f + ft * 0.24f, cz - uz * 0.5f + ft * (uz * 0.5f), ux * (1.0f - ft * 0.1f),
                    0.16f + ft * 0.10f, uz * 0.28f, 1u, 0.56f, 0.53f, 0.46f, 0.42f, lod);
            if (lod == 0) out.mushrooms(cx, py + 0.30f + ft * 0.34f, cz - uz * 0.5f + ft * (uz * 0.5f));
        }
        break;
    case CK::CisternWaterworks:
        out.box(cx, py + 0.42f, cz - uz * 0.8f, ux, 0.48f, 0.18f, 1u, 0.58f, 0.55f, 0.49f, 0.48f, lod);
        out.box(cx, py + 0.42f, cz + uz * 0.8f, ux, 0.48f, 0.18f, 1u, 0.58f, 0.55f, 0.49f, 0.48f, lod);
        out.box(cx, py + 0.30f, cz, ux * 0.80f, 0.32f, uz * 0.68f, 7u, 0.14f, 0.40f, 0.48f, 0.92f, lod);
        if (build_siphon) {
            out.box(cx, py + 2.65f, cz, 0.16f, 0.16f, uz * 0.90f, 3u, 0.48f, 0.50f, 0.54f, 0.32f, lod);
        }
        break;
    case CK::WatchBastion:
        out.box(cx, py + 0.72f, cz, ux * 0.82f, 0.76f, uz * 0.82f, 1u, 0.62f, 0.58f, 0.50f, 0.20f, lod);
        for (float sx : {-ux * 0.66f, ux * 0.66f}) {
            for (float sz : {-uz * 0.66f, uz * 0.66f}) {
                out.box(cx + sx, py + 1.70f, cz + sz, 0.22f, 0.26f, 0.22f, 1u, 0.66f, 0.61f, 0.53f, 0.18f, lod);
            }
        }
        break;
    case CK::LiftHeadframe:
        for (float sx : {-ux * 0.55f, ux * 0.55f}) {
            out.box(cx + sx, py + 1.85f, cz, 0.18f, 1.90f, 0.18f, 2u, 0.46f, 0.32f, 0.21f, 0.25f, lod);
        }
        out.box(cx, py + 3.65f, cz, ux * 0.75f, 0.18f, 0.22f, 3u, 0.48f, 0.50f, 0.54f, 0.18f, lod);
        break;
    }
}

// 3D Wind-Advected Subterranean Dust & Bioluminescent Spore Motes inside Lantern Cone.
inline void append_lantern_dust_motes(std::vector<render::GpuPresentationVertex>& verts,
                                      std::vector<std::uint32_t>& idx, float cam_x, float cam_y, float cam_z,
                                      float wind_vx, float wind_vy, float wind_vz, float time_s) {
    auto wrap_box = [](float v, float span) noexcept -> float {
        const float r = std::fmod(v, span);
        return (r < 0.0f) ? (r + span) : r;
    };
    constexpr float kSpan = 8.0f;
    for (int i = 0; i < 18; ++i) {
        const float fi = static_cast<float>(i);
        const float sx = det_sin_f(fi * 12.9898f) * 43758.5453f;
        const float sy = det_sin_f(fi * 78.2330f) * 24634.6345f;
        const float sz = det_sin_f(fi * 37.7190f) * 19531.1357f;
        const float ox =
            wrap_box((sx - std::floor(sx)) * kSpan + wind_vx * time_s + det_sin_f(time_s * 0.7f + fi) * 0.18f, kSpan) -
            0.5f * kSpan;
        const float oy =
            wrap_box((sy - std::floor(sy)) * 4.4f + (wind_vy - 0.08f) * time_s + det_cos_f(time_s * 0.9f + fi) * 0.14f,
                     4.4f) -
            2.2f;
        const float oz =
            wrap_box((sz - std::floor(sz)) * kSpan + wind_vz * time_s + det_cos_f(time_s * 0.6f + fi * 1.3f) * 0.18f,
                     kSpan) -
            0.5f * kSpan;
        const float d2 = ox * ox + oy * oy + oz * oz;
        if (d2 < 0.45f || d2 > 15.0f) continue;
        const bool is_spore = ((i & 3) == 0);
        const float sz_m = is_spore ? 0.013f : 0.009f;
        append_box_mesh(verts, idx, cam_x + ox, cam_y + oy, cam_z + oz, sz_m, sz_m, sz_m, 6u, is_spore ? 0.35f : 1.18f,
                        is_spore ? 1.42f : 1.05f, is_spore ? 1.24f : 0.78f, 0.85f);
    }
}

// Seamless 3D Polar Annular Weir & Plunging Waterfall Curtain for Flooded Drop Holes (Zero Gaps)
inline void append_polar_waterfall_collar(std::vector<render::GpuPresentationVertex>& wv,
                                          std::vector<std::uint32_t>& wi, float sx, float sz, float wy_l, float r_shaft,
                                          float r_stitch, float w_tag, std::uint8_t lod) {
    const int segs = (lod == 0) ? 28 : ((lod == 1) ? 14 : 8);
    // 5 concentric rings: outer stitch overlap -> smooth submerged brim -> rounded waterfall lip -> inner throat
    // curtain.
    const std::array<std::array<float, 4>, 5> rings = {{
        {r_stitch + 0.18f, wy_l, 0.0f, 0.08f},         // Ring 0: coplanar overlap with snapped water grid
        {r_shaft + 0.68f, wy_l - 0.02f, 0.14f, 0.22f}, // Ring 1: accelerating smooth brim over submerged funnel
        {r_shaft - 0.12f, wy_l - 0.20f, 0.68f, 0.58f}, // Ring 2: rounded waterfall crest inside shaft rim
        {r_shaft - 0.34f, wy_l - 0.85f, 0.96f, 0.86f}, // Ring 3: unobstructed 3D frothy waterfall cylinder
        {r_shaft - 0.42f, -0.45f, 1.00f, 0.94f},       // Ring 4: plunges cleanly across y=0 into cy-1.
    }};
    const auto base = static_cast<std::uint32_t>(wv.size());
    for (std::size_t ri = 0; ri < rings.size(); ++ri) {
        const float rad = rings[ri][0];
        const float y = rings[ri][1];
        const float horiz_n = rings[ri][2];
        const float ny = std::sqrt(std::max(0.0f, 1.0f - horiz_n * horiz_n));
        const float foam = rings[ri][3];
        for (int s = 0; s <= segs; ++s) {
            const float a = static_cast<float>(s) * (2.0f * kPiF / static_cast<float>(segs));
            const float ca = det_cos_f(a), sa = det_sin_f(a);
            // Normal points upward on pool rim and inward toward shaft center along the plunging curtain.
            wv.push_back({sx + ca * rad, y, sz + sa * rad, -ca * horiz_n, ny, -sa * horiz_n, w_tag, 0.96f,
                          0.14f + foam * 0.18f, 0.38f + foam * 0.18f, 0.46f + foam * 0.16f, foam});
        }
    }
    const int stride = segs + 1;
    for (std::size_t ri = 0; ri + 1 < rings.size(); ++ri) {
        for (int s = 0; s < segs; ++s) {
            const auto a =
                base + static_cast<std::uint32_t>(ri * static_cast<std::size_t>(stride) + static_cast<std::size_t>(s));
            const auto b = a + 1u;
            const auto c = a + static_cast<std::uint32_t>(stride + 1);
            const auto d = a + static_cast<std::uint32_t>(stride);
            wi.push_back(a);
            wi.push_back(b);
            wi.push_back(c);
            wi.push_back(a);
            wi.push_back(c);
            wi.push_back(d);
            if (lod == 0) {
                wi.push_back(a);
                wi.push_back(c);
                wi.push_back(b);
                wi.push_back(a);
                wi.push_back(d);
                wi.push_back(c);
            }
        }
    }
}

// Continuing 3D Cylindrical Waterfall Column + Plunge-Pool Foam Ring in chunk below a flooded drop shaft.
inline void append_incoming_waterfall_column(std::vector<render::GpuPresentationVertex>& wv,
                                             std::vector<std::uint32_t>& wi, float sx, float sz, float y_bot,
                                             float y_top, float r_col, float w_tag, std::uint8_t lod) {
    if (y_top <= y_bot + 0.2f) return;
    const int segs = (lod == 0) ? 20 : 10;
    const auto base = static_cast<std::uint32_t>(wv.size());
    for (int ring = 0; ring < 3; ++ring) {
        const float y = (ring == 0) ? y_top : ((ring == 1) ? (y_bot + 0.35f) : y_bot);
        const float rad = (ring == 2) ? (r_col + 1.15f) : r_col; // Flaring frothy splash skirt at base.
        const float ny = (ring == 2) ? 0.88f : 0.08f;
        const float nr = (ring == 2) ? 0.45f : 0.99f;
        for (int s = 0; s <= segs; ++s) {
            const float a = static_cast<float>(s) * (2.0f * kPiF / static_cast<float>(segs));
            const float ca = det_cos_f(a), sa = det_sin_f(a);
            wv.push_back(
                {sx + ca * rad, y, sz + sa * rad, ca * nr, ny, sa * nr, w_tag, 0.98f, 0.28f, 0.52f, 0.58f, 0.90f});
        }
    }
    const int stride = segs + 1;
    for (int ri = 0; ri < 2; ++ri) {
        for (int s = 0; s < segs; ++s) {
            const auto a = base + static_cast<std::uint32_t>(ri * stride + s);
            const auto b = a + 1u;
            const auto c = a + static_cast<std::uint32_t>(stride + 1);
            const auto d = a + static_cast<std::uint32_t>(stride);
            wi.push_back(a);
            wi.push_back(b);
            wi.push_back(c);
            wi.push_back(a);
            wi.push_back(c);
            wi.push_back(d);
            wi.push_back(a);
            wi.push_back(c);
            wi.push_back(b);
            wi.push_back(a);
            wi.push_back(d);
            wi.push_back(c);
        }
    }
}

// Gribb-Hartmann 6-plane frustum vs AABB / sphere visibility check (column-major Vulkan MVP)
struct FrustumPlanes {
    std::array<std::array<float, 4>, 6> planes{};

    [[nodiscard]] bool intersects_sphere(float cx, float cy, float cz, float r) const noexcept {
        for (const auto& p : planes) {
            if (p[0] * cx + p[1] * cy + p[2] * cz + p[3] < -r) return false;
        }
        return true;
    }
};

inline FrustumPlanes make_frustum_planes(const std::array<float, 16>& m) noexcept {
    auto row = [&](std::size_t r) noexcept -> std::array<float, 4> {
        return {m[0u + r], m[4u + r], m[8u + r], m[12u + r]};
    };
    const auto r0 = row(0u), r1 = row(1u), r2 = row(2u), r3 = row(3u);
    FrustumPlanes fp{};
    fp.planes = {{
        {r3[0] + r0[0], r3[1] + r0[1], r3[2] + r0[2], r3[3] + r0[3]}, // Left
        {r3[0] - r0[0], r3[1] - r0[1], r3[2] - r0[2], r3[3] - r0[3]}, // Right
        {r3[0] + r1[0], r3[1] + r1[1], r3[2] + r1[2], r3[3] + r1[3]}, // Top
        {r3[0] - r1[0], r3[1] - r1[1], r3[2] - r1[2], r3[3] - r1[3]}, // Bottom
        {r2[0], r2[1], r2[2], r2[3]},                                 // Near [0, 1]
        {r3[0] - r2[0], r3[1] - r2[1], r3[2] - r2[2], r3[3] - r2[3]}, // Far
    }};
    for (auto& p : fp.planes) {
        const float len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        if (len > 1e-6f) {
            const float inv = 1.0f / len;
            p[0] *= inv;
            p[1] *= inv;
            p[2] *= inv;
            p[3] *= inv;
        }
    }
    return fp;
}

inline bool frustum_intersects_aabb(const std::array<float, 16>& m, const Aabb3f& b) noexcept {
    // Rows of M: row_i = {m[0*4+i], m[1*4+i], m[2*4+i], m[3*4+i]}
    auto row = [&](std::size_t r) -> std::array<float, 4> { return {m[0u + r], m[4u + r], m[8u + r], m[12u + r]}; };
    const auto r0 = row(0u), r1 = row(1u), r2 = row(2u), r3 = row(3u);
    const std::array<std::array<float, 4>, 6> planes = {{
        {r3[0] + r0[0], r3[1] + r0[1], r3[2] + r0[2], r3[3] + r0[3]}, // Left
        {r3[0] - r0[0], r3[1] - r0[1], r3[2] - r0[2], r3[3] - r0[3]}, // Right
        {r3[0] + r1[0], r3[1] + r1[1], r3[2] + r1[2], r3[3] + r1[3]}, // Top
        {r3[0] - r1[0], r3[1] - r1[1], r3[2] - r1[2], r3[3] - r1[3]}, // Bottom
        {r2[0], r2[1], r2[2], r2[3]},                                 // Near [0, 1]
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

} // namespace islwe::runtime::detail
