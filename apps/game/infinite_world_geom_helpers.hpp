#pragma once

#include "infinite_world_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace islwe::runtime::detail {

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

} // namespace islwe::runtime::detail
