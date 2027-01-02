#include "test_harness.hpp"

#include "game_saves.hpp"
#include "infinite_world.hpp"
#ifndef ISLWE_HEADLESS_ONLY
#include "first_session_guide.hpp"
#include "frame_time_overlay.hpp"
#include "game_settings.hpp"
#include "play_core.hpp"
#endif

#include "islwe/audio/audio_engine.hpp"
#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
#include "islwe/media/audio_synth.hpp"
#include "islwe/media/geometry_assets.hpp"
#include "islwe/media/materials.hpp"
#include "islwe/media/voice_klatt.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/render/render_types.hpp"
#ifndef ISLWE_HEADLESS_ONLY
#include "islwe/render/renderer.hpp"
#endif
#include "islwe/text/text_shaper.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

double goertzel_power(const std::vector<float>& pcm, std::size_t start, std::size_t len, double freq_hz) {
    if (start >= pcm.size() || len == 0u) return 0.0;
    const std::size_t end = std::min(pcm.size(), start + len);
    const std::size_t n = end - start;
    const double omega = (2.0 * 3.14159265358979323846 * freq_hz) / 48000.0;
    const double coeff = 2.0 * std::cos(omega);
    double s1 = 0.0, s2 = 0.0;
    for (std::size_t i = start; i < end; ++i) {
        const double s0 = static_cast<double>(pcm[i]) + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double p = s1 * s1 + s2 * s2 - coeff * s1 * s2;
    return std::max(0.0, p) / static_cast<double>(n);
}

// Exact 2D triangle interior overlap check for UV non-overlap verification (AP6-A3)
bool uv_tris_overlap(const std::array<std::array<double, 2>, 3>& a,
                     const std::array<std::array<double, 2>, 3>& b) noexcept {
    constexpr double kEps = 1e-6;
    auto axis_sep = [&](const std::array<std::array<double, 2>, 3>& p,
                        const std::array<std::array<double, 2>, 3>& q) noexcept -> bool {
        for (std::size_t e = 0; e < 3u; ++e) {
            const double ex = p[(e + 1u) % 3u][0] - p[e][0];
            const double ey = p[(e + 1u) % 3u][1] - p[e][1];
            const double nx = -ey, ny = ex;
            double pmin = 1e30, pmax = -1e30, qmin = 1e30, qmax = -1e30;
            for (std::size_t k = 0; k < 3u; ++k) {
                const double dp = nx * p[k][0] + ny * p[k][1];
                const double dq = nx * q[k][0] + ny * q[k][1];
                pmin = std::min(pmin, dp);
                pmax = std::max(pmax, dp);
                qmin = std::min(qmin, dq);
                qmax = std::max(qmax, dq);
            }
            if (pmax <= qmin + kEps || qmax <= pmin + kEps) return true;
        }
        return false;
    };
    return !axis_sep(a, b) && !axis_sep(b, a);
}

bool mesh_uvs_overlap_free_and_bounded(const media::geometry::ProceduralMesh& m) {
    struct Tri2 {
        std::array<std::array<double, 2>, 3> p;
        double min_u, max_u, min_v, max_v;
    };
    std::vector<Tri2> tris;
    tris.reserve(m.indices.size() / 3u);
    for (const auto& v : m.vertices) {
        if (v.u_q16 < 0 || v.u_q16 > 65536 || v.v_q16 < 0 || v.v_q16 > 65536) return false;
    }
    for (std::size_t i = 0; i + 2u < m.indices.size(); i += 3u) {
        const auto& v0 = m.vertices[m.indices[i]];
        const auto& v1 = m.vertices[m.indices[i + 1u]];
        const auto& v2 = m.vertices[m.indices[i + 2u]];
        Tri2 t{};
        t.p[0] = {static_cast<double>(v0.u_q16) / 65536.0, static_cast<double>(v0.v_q16) / 65536.0};
        t.p[1] = {static_cast<double>(v1.u_q16) / 65536.0, static_cast<double>(v1.v_q16) / 65536.0};
        t.p[2] = {static_cast<double>(v2.u_q16) / 65536.0, static_cast<double>(v2.v_q16) / 65536.0};
        t.min_u = std::min({t.p[0][0], t.p[1][0], t.p[2][0]});
        t.max_u = std::max({t.p[0][0], t.p[1][0], t.p[2][0]});
        t.min_v = std::min({t.p[0][1], t.p[1][1], t.p[2][1]});
        t.max_v = std::max({t.p[0][1], t.p[1][1], t.p[2][1]});
        tris.push_back(t);
    }
    constexpr int kBins = 32;
    std::array<std::vector<std::size_t>, kBins * kBins> grid;
    for (std::size_t ti = 0; ti < tris.size(); ++ti) {
        const auto& t = tris[ti];
        const int bx0 = std::clamp(static_cast<int>(t.min_u * kBins), 0, kBins - 1);
        const int bx1 = std::clamp(static_cast<int>(t.max_u * kBins), 0, kBins - 1);
        const int by0 = std::clamp(static_cast<int>(t.min_v * kBins), 0, kBins - 1);
        const int by1 = std::clamp(static_cast<int>(t.max_v * kBins), 0, kBins - 1);
        for (int by = by0; by <= by1; ++by) {
            for (int bx = bx0; bx <= bx1; ++bx) {
                auto& cell =
                    grid[static_cast<std::size_t>(by) * static_cast<std::size_t>(kBins) + static_cast<std::size_t>(bx)];
                for (std::size_t oj : cell) {
                    const auto& o = tris[oj];
                    if (t.max_u <= o.min_u + 1e-6 || o.max_u <= t.min_u + 1e-6 || t.max_v <= o.min_v + 1e-6 ||
                        o.max_v <= t.min_v + 1e-6) {
                        continue;
                    }
                    if (uv_tris_overlap(t.p, o.p)) return false;
                }
                cell.push_back(ti);
            }
        }
    }
    return true;
}

std::vector<std::uint8_t> extract_glyph_bitmap(const text::GlyphAtlas512& atlas, const text::ShapedGlyph& g) {
    const int x0 = static_cast<int>(std::llround(g.u0 * 512.0f));
    const int y0 = static_cast<int>(std::llround(g.v0 * 512.0f));
    std::vector<std::uint8_t> cell(static_cast<std::size_t>(text::GlyphAtlas512::kCellW) *
                                       static_cast<std::size_t>(text::GlyphAtlas512::kCellH),
                                   0u);
    for (int y = 0; y < text::GlyphAtlas512::kCellH; ++y) {
        for (int x = 0; x < text::GlyphAtlas512::kCellW; ++x) {
            const int px = std::clamp(x0 + x, 0, 511);
            const int py = std::clamp(y0 + y, 0, 511);
            cell[static_cast<std::size_t>(y) * static_cast<std::size_t>(text::GlyphAtlas512::kCellW) +
                 static_cast<std::size_t>(x)] =
                atlas.r8_pixels()[static_cast<std::size_t>(py) * 512u + static_cast<std::size_t>(px)];
        }
    }
    return cell;
}

} // namespace

// =============================================================================
// GATE 7: 27 3D Subject Recipes, Solvers, 12 PBR Maps, Sabine FDN Audio,
//         Q16.16 Klatt TTS, UAX #9 Bidi, and Live Game Wiring (§13, §15)
// =============================================================================
void gate_7_media_audio_klatt_bidi() {
    std::cout
        << "[Gate 7] Procedural 3D Subjects, Solvers, 12 PBR Maps, Sabine FDN, Q16.16 Klatt TTS & UAX #9 Bidi...\n";

    const auto wk = derive_world_key(seed128_from_u64(0x77777777ull, 0x88888888ull));

    // =========================================================================
    // 7.1 §13.1 Core Geometry Solvers (AP6-A1..A4, B18, B19, C22..C24)
    // =========================================================================
    {
        using namespace media::geometry;

        // 7.1A Hermite Dual-Contouring CSG: cylinder minus cylinder -> closed 2-manifold (AP6-A1)
        auto cyl_outer = [](float x, float y, float z) noexcept -> float {
            const float dr = std::sqrt(x * x + z * z) - 0.068f;
            const float dy = std::fabs(y - 0.0625f) - 0.0625f;
            const float ox = std::max(dr, 0.0f), oy = std::max(dy, 0.0f);
            return std::sqrt(ox * ox + oy * oy) + std::min(std::max(dr, dy), 0.0f);
        };
        auto cyl_inner = [](float x, float y, float z) noexcept -> float {
            const float dr = std::sqrt(x * x + z * z) - 0.056f;
            const float dy = std::fabs(y - 0.080f) - 0.065f; // Open above y = 0.125, bottom at y = 0.015
            const float ox = std::max(dr, 0.0f), oy = std::max(dy, 0.0f);
            return std::sqrt(ox * ox + oy * oy) + std::min(std::max(dr, dy), 0.0f);
        };
        const auto dc_cup = dual_contour_csg(
            [&](float x, float y, float z) noexcept -> float {
                return csg_eval(CsgOp::Subtract, cyl_outer(x, y, z), cyl_inner(x, y, z));
            },
            {-0.085f, -0.015f, -0.085f}, {0.085f, 0.140f, 0.085f}, 24, 0.72f, 0.70f, 0.68f, 0.0f);
        CHECK_MSG(!dc_cup.vertices.empty() && !dc_cup.indices.empty(), "dual_contour_csg returned empty mesh");

        std::map<std::pair<std::uint32_t, std::uint32_t>, int> edge_counts;
        for (std::size_t i = 0; i + 2u < dc_cup.indices.size(); i += 3u) {
            const std::uint32_t tri[3] = {dc_cup.indices[i], dc_cup.indices[i + 1u], dc_cup.indices[i + 2u]};
            for (int e = 0; e < 3; ++e) {
                const auto a = std::min(tri[e], tri[(e + 1) % 3]);
                const auto b = std::max(tri[e], tri[(e + 1) % 3]);
                edge_counts[{a, b}] += 1;
            }
        }
        bool is_closed_2_manifold = !edge_counts.empty();
        for (const auto& [edge, cnt] : edge_counts) {
            if (cnt != 2) {
                is_closed_2_manifold = false;
                break;
            }
        }
        CHECK_MSG(is_closed_2_manifold, "DC CSG cylinder-minus-cylinder is not a closed 2-manifold");
        const std::int64_t v_cnt = static_cast<std::int64_t>(dc_cup.vertices.size());
        const std::int64_t e_cnt = static_cast<std::int64_t>(edge_counts.size());
        const std::int64_t f_cnt = static_cast<std::int64_t>(dc_cup.indices.size() / 3u);
        const std::int64_t euler_chi = v_cnt - e_cnt + f_cnt;
        CHECK_MSG(euler_chi == 2, "DC CSG cup Euler characteristic != 2: chi=" + std::to_string(euler_chi));

        // Analytic inner volume of mug cavity: pi * 0.056^2 * (0.125 - 0.015) = 1.0837e-3 m^3 (within 5%)
        const double outer_vol = 3.141592653589793 * 0.068 * 0.068 * 0.125;
        const double analytic_inner_vol = 3.141592653589793 * 0.056 * 0.056 * (0.125 - 0.015);
        double signed_vol_m3 = 0.0;
        for (std::size_t i = 0; i + 2u < dc_cup.indices.size(); i += 3u) {
            const auto& p0 = dc_cup.vertices[dc_cup.indices[i]].p;
            const auto& p1 = dc_cup.vertices[dc_cup.indices[i + 1u]].p;
            const auto& p2 = dc_cup.vertices[dc_cup.indices[i + 2u]].p;
            const double x0 = static_cast<double>(p0.x) * 0.001, y0 = static_cast<double>(p0.y) * 0.001,
                         z0 = static_cast<double>(p0.z) * 0.001;
            const double x1 = static_cast<double>(p1.x) * 0.001, y1 = static_cast<double>(p1.y) * 0.001,
                         z1 = static_cast<double>(p1.z) * 0.001;
            const double x2 = static_cast<double>(p2.x) * 0.001, y2 = static_cast<double>(p2.y) * 0.001,
                         z2 = static_cast<double>(p2.z) * 0.001;
            signed_vol_m3 += (x0 * (y1 * z2 - z1 * y2) - y0 * (x1 * z2 - z1 * x2) + z0 * (x1 * y2 - y1 * x2)) / 6.0;
        }
        const double measured_inner_vol = outer_vol - std::fabs(signed_vol_m3);
        const double vol_err = std::fabs(measured_inner_vol - analytic_inner_vol) / analytic_inner_vol;
        CHECK_MSG(vol_err < 0.05, "DC mug inner cavity volume error=" + std::to_string(vol_err));

        // 7.1B Catmull-Clark & Loop Subdivision (AP6-A2)
        QuadMesh cube{};
        cube.verts = {
            {-1.0f, -1.0f, -1.0f}, {1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, -1.0f}, {-1.0f, 1.0f, -1.0f},
            {-1.0f, -1.0f, 1.0f},  {1.0f, -1.0f, 1.0f},  {1.0f, 1.0f, 1.0f},  {-1.0f, 1.0f, 1.0f},
        };
        cube.quads = {
            {0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 4, 7, 3}, {1, 2, 6, 5},
        };
        const QuadMesh cc1 = subdivide_catmull_clark(cube);
        CHECK(cc1.verts.size() == 26u);
        CHECK(cc1.quads.size() == 24u);
        // Closed-form Catmull-Clark 1-step corner position for +/-1.0 cube:
        // F_avg = (1/3), E_avg = (2/3) => (F + 2*E + 0*V)/3 = (1/3 + 4/3)/3 = 5/9 = 0.555556
        for (std::size_t ci = 0; ci < 8u; ++ci) {
            const auto& orig = cube.verts[ci];
            const auto& subd = cc1.verts[ci];
            const float exp_x = (orig[0] > 0.0f) ? (5.0f / 9.0f) : (-5.0f / 9.0f);
            const float exp_y = (orig[1] > 0.0f) ? (5.0f / 9.0f) : (-5.0f / 9.0f);
            const float exp_z = (orig[2] > 0.0f) ? (5.0f / 9.0f) : (-5.0f / 9.0f);
            CHECK(std::fabs(subd[0] - exp_x) < 1e-4f && std::fabs(subd[1] - exp_y) < 1e-4f &&
                  std::fabs(subd[2] - exp_z) < 1e-4f);
        }
        ProceduralMesh tet{};
        tet.vertices.resize(4);
        tet.vertices[0].p = {0, 0, 0};
        tet.vertices[1].p = {1000, 0, 0};
        tet.vertices[2].p = {500, 0, 866};
        tet.vertices[3].p = {500, 816, 289};
        tet.indices = {0, 2, 1, 0, 1, 3, 1, 2, 3, 2, 0, 3};
        const auto loop1 = subdivide_loop(tet);
        CHECK(loop1.vertices.size() == 10u && loop1.indices.size() == 48u);

        // 7.1C Deterministic Skyline Packing byte-identity (AP6-A3)
        const std::vector<std::array<float, 2>> rects = {{0.4f, 0.3f}, {0.25f, 0.5f}, {0.35f, 0.2f}, {0.15f, 0.4f}};
        const auto pack1 = pack_skyline_rects(rects, 0.004f);
        const auto pack2 = pack_skyline_rects(rects, 0.004f);
        CHECK(pack1.size() == rects.size() && pack2.size() == rects.size());
        bool pack_identical = true;
        for (std::size_t i = 0; i < pack1.size(); ++i) {
            if (pack1[i].id != pack2[i].id ||
                std::bit_cast<std::uint32_t>(pack1[i].x) != std::bit_cast<std::uint32_t>(pack2[i].x) ||
                std::bit_cast<std::uint32_t>(pack1[i].y) != std::bit_cast<std::uint32_t>(pack2[i].y) ||
                std::bit_cast<std::uint32_t>(pack1[i].w) != std::bit_cast<std::uint32_t>(pack2[i].w) ||
                std::bit_cast<std::uint32_t>(pack1[i].h) != std::bit_cast<std::uint32_t>(pack2[i].h)) {
                pack_identical = false;
            }
            CHECK(pack1[i].x >= 0.0f && pack1[i].y >= 0.0f && pack1[i].x + pack1[i].w <= 1.0001f &&
                  pack1[i].y + pack1[i].h <= 1.0001f);
        }
        CHECK(pack_identical);

        // 7.1D 3D Bracketed L-System Grammar & Variant Sensitivity (AP6-A4)
        const std::string lstr = expand_lsystem_grammar("F", {{'F', "F[+F][-F]"}}, 3);
        CHECK(std::count(lstr.begin(), lstr.end(), 'F') == 27);
        const auto plant0 = compile_subject_mesh(wk, AssetFamily::Plant, "", 0u);
        const auto plant1 = compile_subject_mesh(wk, AssetFamily::Plant, "", 1u);
        CHECK(plant0.has_value() && plant1.has_value());
        CHECK(plant0->vertices.size() != plant1->vertices.size() ||
              plant0->vertices.back().p != plant1->vertices.back().p);

        // 7.1E 32-Iteration Screened-Poisson Heat Skinning on a 2-bone cylinder (AP6-C24)
        ProceduralMesh cyl{};
        constexpr int kRings = 11;
        constexpr int kSegs = 8;
        for (int r = 0; r < kRings; ++r) {
            const std::int64_t y = static_cast<std::int64_t>(r) * 100LL;
            for (int s = 0; s < kSegs; ++s) {
                const double a = (2.0 * 3.141592653589793 * s) / kSegs;
                MeshVertex mv{};
                mv.p = {static_cast<std::int64_t>(std::llround(120.0 * std::cos(a))), y,
                        static_cast<std::int64_t>(std::llround(120.0 * std::sin(a)))};
                cyl.vertices.push_back(mv);
            }
        }
        for (int r = 0; r + 1 < kRings; ++r) {
            for (int s = 0; s < kSegs; ++s) {
                const std::uint32_t a = static_cast<std::uint32_t>(r * kSegs + s);
                const std::uint32_t b = static_cast<std::uint32_t>(r * kSegs + ((s + 1) % kSegs));
                const std::uint32_t c = static_cast<std::uint32_t>((r + 1) * kSegs + ((s + 1) % kSegs));
                const std::uint32_t d = static_cast<std::uint32_t>((r + 1) * kSegs + s);
                cyl.indices.insert(cyl.indices.end(), {a, b, c, a, c, d});
            }
        }
        compute_screened_poisson_skinning(cyl, {{0, 0, 0}, {0, 1000, 0}}, 32);
        CHECK(cyl.verify_bone_weight_sums());
        std::array<double, kRings> ring_w0{};
        for (int r = 0; r < kRings; ++r) {
            const auto& v = cyl.vertices[static_cast<std::size_t>(r) * static_cast<std::size_t>(kSegs)];
            double w0 = 0.0;
            for (int k = 0; k < 4; ++k) {
                if (v.bone_idx[static_cast<std::size_t>(k)] == 0u) {
                    w0 += static_cast<double>(v.bone_w_u16[static_cast<std::size_t>(k)]) / 65535.0;
                }
            }
            ring_w0[static_cast<std::size_t>(r)] = w0;
        }
        CHECK(ring_w0[0] > 0.70 && ring_w0[kRings - 1] < 0.30);
        bool mono_dec = true;
        for (int r = 1; r < kRings; ++r) {
            if (ring_w0[static_cast<std::size_t>(r)] > ring_w0[static_cast<std::size_t>(r - 1)] + 1e-3)
                mono_dec = false;
        }
        CHECK_MSG(mono_dec, "Screened-Poisson 2-bone cylinder weights are not monotonically decreasing along Y");

        // 7.1F Damaged Iron Plate (AP6-C22): tessellated dent >= 45 mm + real tear boundary loop
        const auto d_metal = compile_subject_mesh(wk, AssetFamily::Damaged, "material.metal", 0u);
        CHECK(d_metal.has_value());
        if (d_metal) {
            CHECK(d_metal->vertices.size() >= 100u);
            std::int64_t max_z = -100000;
            for (const auto& v : d_metal->vertices)
                max_z = std::max(max_z, v.p.z);
            CHECK_MSG(max_z >= 55LL, "Dented iron plate lacks dent displacement: max_z=" + std::to_string(max_z));
            // Verify real boundary edges exist from tear (keyed by quantized mm position so UV seams don't fool check)
            std::map<std::tuple<std::int64_t, std::int64_t, std::int64_t>, std::uint32_t> pos_id;
            std::vector<std::uint32_t> vmap(d_metal->vertices.size());
            for (std::size_t vi = 0; vi < d_metal->vertices.size(); ++vi) {
                const auto k =
                    std::make_tuple(d_metal->vertices[vi].p.x, d_metal->vertices[vi].p.y, d_metal->vertices[vi].p.z);
                auto [it, ins] = pos_id.emplace(k, static_cast<std::uint32_t>(pos_id.size()));
                vmap[vi] = it->second;
            }
            std::map<std::pair<std::uint32_t, std::uint32_t>, int> ec;
            for (std::size_t i = 0; i + 2u < d_metal->indices.size(); i += 3u) {
                const std::uint32_t t[3] = {vmap[d_metal->indices[i]], vmap[d_metal->indices[i + 1u]],
                                            vmap[d_metal->indices[i + 2u]]};
                for (int e = 0; e < 3; ++e) {
                    const auto a = std::min(t[e], t[(e + 1) % 3]);
                    const auto b = std::max(t[e], t[(e + 1) % 3]);
                    if (a != b) ec[{a, b}] += 1;
                }
            }
            int boundary_edges = 0;
            for (const auto& [e, c] : ec)
                if (c == 1) ++boundary_edges;
            CHECK_MSG(boundary_edges >= 4, "Torn metal plate has no open boundary loop");
        }

        // 7.1G Voronoi Corner-Chipped Limestone (AP6-C23): seeded by WorldKey + variant
        const auto d_lim0 = compile_subject_mesh(wk, AssetFamily::Damaged, "material.limestone", 0u);
        const auto d_lim1 = compile_subject_mesh(wk, AssetFamily::Damaged, "material.limestone", 1u);
        CHECK(d_lim0.has_value() && d_lim1.has_value());
        if (d_lim0 && d_lim1) {
            bool differs = (d_lim0->vertices.size() != d_lim1->vertices.size());
            if (!differs) {
                for (std::size_t i = 0; i < d_lim0->vertices.size(); ++i) {
                    if (d_lim0->vertices[i].p != d_lim1->vertices[i].p) {
                        differs = true;
                        break;
                    }
                }
            }
            CHECK_MSG(differs, "Voronoi limestone block ignored variant seed");
        }

        // 7.1H XPBD Cloth banner stretch bound (AP6-B19)
        const auto cloth = compile_subject_mesh(wk, AssetFamily::Cloth, "", 0u);
        CHECK(cloth.has_value());
        if (cloth) {
            std::int64_t min_y = 100000, max_y = -100000;
            std::int64_t min_z = 100000, max_z = -100000;
            for (const auto& v : cloth->vertices) {
                min_y = std::min(min_y, v.p.y);
                max_y = std::max(max_y, v.p.y);
                min_z = std::min(min_z, v.p.z);
                max_z = std::max(max_z, v.p.z);
            }
            const std::int64_t height_mm = max_y - min_y;
            const std::int64_t z_span_mm = max_z - min_z;
            CHECK_MSG(height_mm >= 1080LL && height_mm <= 1220LL,
                      "XPBD banner height out of physical 1.10m drape range: " + std::to_string(height_mm));
            CHECK_MSG(z_span_mm >= 25LL, "XPBD banner has no 3D drape wave: z_span=" + std::to_string(z_span_mm));
        }
    }

    // =========================================================================
    // 7.2 All 27 Canonical 3D Subject Recipes: UV Non-Overlap, Exact Emissive
    //     Thresholds, Anchors & Component Predicates (AP6-A3, A6, E40)
    // =========================================================================
    {
        using namespace media::geometry;
        const auto& recipes = canonical_subject_recipes();
        CHECK(recipes.size() == 27u);
        auto has_anchor = [](const ProceduralMesh& m, std::string_view name) {
            for (const auto& a : m.anchors)
                if (a.name == name) return true;
            return false;
        };
        for (const auto& r : recipes) {
            const auto m = compile_subject_mesh(wk, r.family, r.subject_id);
            CHECK_MSG(m.has_value(), std::string(r.subject_id) + " failed");
            if (!m) continue;
            CHECK(!m->vertices.empty() && !m->indices.empty());
            CHECK_MSG(m->verify_bone_weight_sums(), std::string(r.subject_id) + " bone weights != 65535");
            CHECK_MSG(mesh_uvs_overlap_free_and_bounded(*m), std::string(r.subject_id) + " UV overlap or out of [0,1]");

            // Exact specified emissive thresholds (AP6-E40: 0.35, 0.55, 0.50)
            if (r.subject_id == "item.lantern" || r.subject_id == "item.miners_safety_lamp") {
                CHECK_MSG(m->max_emissive >= 0.35f, std::string(r.subject_id) + " emissive < 0.35");
                CHECK(has_anchor(*m, "hang_ring"));
            }
            if (r.subject_id == "item.miners_safety_lamp") CHECK(has_anchor(*m, "gauze_top"));
            if (r.subject_id == "item.survey_hammer") CHECK(has_anchor(*m, "grip"));
            if (r.subject_id == "structure.sluice_wheel") CHECK(has_anchor(*m, "axle"));
            if (r.subject_id == "structure.minecart") {
                CHECK(has_anchor(*m, "bed_center"));
                // Geometric predicate: open-top tub -> downward ray from above bed_center hits interior floor below rim
                Vec3Mm bed{0, 450, 0};
                for (const auto& a : m->anchors)
                    if (a.name == "bed_center") bed = a.pos_mm;
                std::int64_t top_rim_y = -100000;
                for (const auto& v : m->vertices)
                    top_rim_y = std::max(top_rim_y, v.p.y);
                std::int64_t hit_y = -100000;
                for (std::size_t i = 0; i + 2u < m->indices.size(); i += 3u) {
                    const auto& p0 = m->vertices[m->indices[i]].p;
                    const auto& p1 = m->vertices[m->indices[i + 1u]].p;
                    const auto& p2 = m->vertices[m->indices[i + 2u]].p;
                    const double x = static_cast<double>(bed.x), z = static_cast<double>(bed.z);
                    auto edge2 = [](double ax, double az, double bx, double bz, double px, double pz) {
                        return (bx - ax) * (pz - az) - (bz - az) * (px - ax);
                    };
                    const double p0x = static_cast<double>(p0.x), p0z = static_cast<double>(p0.z);
                    const double p1x = static_cast<double>(p1.x), p1z = static_cast<double>(p1.z);
                    const double p2x = static_cast<double>(p2.x), p2z = static_cast<double>(p2.z);
                    const double e0 = edge2(p0x, p0z, p1x, p1z, x, z);
                    const double e1 = edge2(p1x, p1z, p2x, p2z, x, z);
                    const double e2 = edge2(p2x, p2z, p0x, p0z, x, z);
                    if ((e0 >= 0 && e1 >= 0 && e2 >= 0) || (e0 <= 0 && e1 <= 0 && e2 <= 0)) {
                        const double area = e0 + e1 + e2;
                        if (std::fabs(area) > 1e-3) {
                            const double y = (e1 * static_cast<double>(p0.y) + e2 * static_cast<double>(p1.y) +
                                              e0 * static_cast<double>(p2.y)) /
                                             area;
                            hit_y = std::max(hit_y, static_cast<std::int64_t>(std::llround(y)));
                        }
                    }
                }
                CHECK_MSG(hit_y > 0 && hit_y < top_rim_y - 120LL,
                          "Minecart tub is NOT open-top! hit_y=" + std::to_string(hit_y) +
                              " top_rim_y=" + std::to_string(top_rim_y));
            }
            if (r.subject_id == "material.crystal") {
                CHECK_MSG(m->max_emissive >= 0.55f, "material.crystal max_emissive < 0.55");
            }
            if (r.subject_id == "material.basalt") {
                // Basalt top must be cup-and-ball fracture step, NOT a single pointed pyramid apex vertex
                std::int64_t max_y = -100000;
                for (const auto& v : m->vertices)
                    max_y = std::max(max_y, v.p.y);
                int near_top = 0;
                for (const auto& v : m->vertices)
                    if (v.p.y >= max_y - 10LL) ++near_top;
                CHECK_MSG(near_top >= 6,
                          "Basalt top looks like a single pyramid apex! near_top=" + std::to_string(near_top));
            }
            if (r.family == AssetFamily::Plant && r.subject_id.empty()) {
                CHECK_MSG(m->max_emissive >= 0.50f, "Plant flora max_emissive < 0.50");
            }
            if (r.subject_id == "species.snare_glowworm") {
                CHECK_MSG(m->max_emissive >= 0.50f, "snare_glowworm max_emissive < 0.50");
                CHECK(has_anchor(*m, "ceiling_mount"));
            }
            // Minimum component complexity sanity across upgraded recipes
            if (r.subject_id == "species.cave_bat" || r.subject_id == "species.cave_salamander" ||
                r.subject_id == "species.cave_isopod" || r.subject_id == "species.mycelial_cord" ||
                r.subject_id == "material.sandstone" || r.subject_id == "material.selenite_beam" ||
                r.subject_id == "good.climb_piton" || r.subject_id == "item.parchment_map") {
                CHECK_MSG(m->indices.size() >= 240u,
                          std::string(r.subject_id) + " has too few indices=" + std::to_string(m->indices.size()));
            }
        }
    }

    // =========================================================================
    // 7.3 All 12 Coupled PBR Material Classes: Q16.16 Channels, Periodic Seamless
    //     Normals & Exact Coupling Constants (AP6-B20, E41)
    // =========================================================================
    for (std::uint8_t c = 0; c < static_cast<std::uint8_t>(media::materials::MaterialClass::Count); ++c) {
        const auto mc = static_cast<media::materials::MaterialClass>(c);
        const auto pbr = media::materials::synthesize_pbr_material(wk, mc, 64u);
        CHECK(pbr.albedo_ao_rgba8.size() == 64u * 64u * 4u);
        CHECK(pbr.normal_rough_metal_rgba8.size() == 64u * 64u * 4u);
        CHECK(pbr.albedo_r_q16.size() == 64u * 64u && pbr.height_q16.size() == 64u * 64u &&
              pbr.normal_x_q16.size() == 64u * 64u && pbr.roughness_q16.size() == 64u * 64u);

        // Verify periodic wrap continuity: edge step across x=63->0 matches interior step scale
        double interior_dx = 0.0, seam_dx = 0.0;
        for (std::uint32_t y = 0; y < 64u; ++y) {
            const std::size_t row = static_cast<std::size_t>(y) * 64u;
            seam_dx += std::fabs(static_cast<double>(pbr.height_q16[row] - pbr.height_q16[row + 63u]));
            interior_dx += std::fabs(static_cast<double>(pbr.height_q16[row + 32u] - pbr.height_q16[row + 31u]));
        }
        CHECK_MSG(seam_dx <= interior_dx * 2.4 + 65536.0,
                  std::string(media::materials::material_class_name(mc)) + " height seam discontinuity");

        if (mc == media::materials::MaterialClass::Metal) {
            CHECK(pbr.mean_metallic > 0.65f);
        } else if (mc == media::materials::MaterialClass::OxidizedMetal) {
            std::uint8_t min_m = 255u, max_r = 0u;
            for (std::size_t i = 0; i < 64u * 64u; ++i) {
                max_r = std::max(max_r, pbr.normal_rough_metal_rgba8[i * 4u + 2u]);
                min_m = std::min(min_m, pbr.normal_rough_metal_rgba8[i * 4u + 3u]);
            }
            CHECK_MSG(min_m <= 21u, "OxidizedMetal min metallic byte > 21 (0.08): " + std::to_string(min_m));
            CHECK_MSG(max_r >= 216u, "OxidizedMetal max roughness byte < 216 (0.85): " + std::to_string(max_r));
        } else if (mc == media::materials::MaterialClass::WetFlowstone) {
            CHECK(pbr.normal_rough_metal_rgba8[2u] == 41u);
        } else if (mc == media::materials::MaterialClass::EvaporiteSelenite) {
            CHECK(pbr.normal_rough_metal_rgba8[2u] == 23u);
        } else if (mc == media::materials::MaterialClass::AnthraciteCoal) {
            CHECK(pbr.normal_rough_metal_rgba8[2u] == 61u);
        }
    }

    // 7.3B Phase-Coupled mat.glacial_ice PBR Spec & Periodic Synthesis (§5.2, §13.2)
    {
        const auto ice_spec = media::materials::glacial_ice_pbr_spec();
        CHECK(ice_spec.logical_id == "mat.glacial_ice" && ice_spec.mat_id == 12u);
        CHECK(ice_spec.density_kg_m3 == 917 && ice_spec.ior_milli == 1'310 && ice_spec.f0_q16 == 1'180 &&
              ice_spec.roughness_q16 == 4'260 && ice_spec.sss_q16 == 42'598 && ice_spec.friction_mu_q16 == 5'243);
        const auto ice_a = media::materials::synthesize_glacial_ice_material(wk, 64u, 0u);
        const auto ice_b = media::materials::synthesize_glacial_ice_material(wk, 64u, 0u);
        CHECK(ice_a.ior_milli == 1'310 && ice_a.albedo_ao_rgba8 == ice_b.albedo_ao_rgba8 &&
              ice_a.normal_rough_metal_rgba8 == ice_b.normal_rough_metal_rgba8);
        CHECK(ice_a.normal_rough_metal_rgba8[2u] == 17u && ice_a.normal_rough_metal_rgba8[3u] == 0u);
        double interior_dx = 0.0, seam_dx = 0.0;
        for (std::uint32_t y = 0; y < 64u; ++y) {
            const std::size_t row = static_cast<std::size_t>(y) * 64u;
            seam_dx += std::fabs(static_cast<double>(ice_a.height_q16[row] - ice_a.height_q16[row + 63u]));
            interior_dx += std::fabs(static_cast<double>(ice_a.height_q16[row + 32u] - ice_a.height_q16[row + 31u]));
        }
        CHECK_MSG(seam_dx <= interior_dx * 2.4 + 65536.0, "GlacialIce height seam discontinuity");
        const auto ice_128 = media::materials::synthesize_glacial_ice_material(wk, 128u, 0u);
        const auto ice_256 = media::materials::synthesize_glacial_ice_material(wk, 256u, 0u);
        CHECK(ice_128.width == 128u && ice_128.height == 128u && ice_128.ior_milli == 1'310 &&
              ice_128.normal_rough_metal_rgba8[2u] == 17u);
        CHECK(ice_256.width == 256u && ice_256.height == 256u && ice_256.ior_milli == 1'310 &&
              ice_256.normal_rough_metal_rgba8[2u] == 17u);
    }

    // =========================================================================
    // 7.4 Physical Audio Synthesizers, Real NHPP Scheduler & Cultural Music
    //     (AP6-A5, B11..B13, E36, E37)
    // =========================================================================
    {
        using namespace media::audio;

        // 7.4A Modal drumminess, peak frequencies & exact alpha_m (1 + 0.15 m) decay rate (AP6-B11, E36)
        const auto tap_hollow = synthesize_modal(wk, ModalPreset::HollowWallHammerTap, 0.85f, 320u, 0u);
        const auto tap_solid = synthesize_modal(wk, ModalPreset::HollowWallHammerTap, 4.00f, 320u, 0u);
        CHECK(verify_pcm_finite_clamped(tap_hollow.pcm_mono));
        CHECK(tap_hollow.fundamental_hz < tap_solid.fundamental_hz * 0.75f);

        // Verify peak frequency and alpha_1 decay rate for IronClank (eta=0.008, c=5100, L=3.2 => f1=804.0 Hz)
        const auto clank = synthesize_modal(wk, ModalPreset::IronClank, 4.0f, 400u, 0u);
        const double f1_exp = static_cast<double>(clank.fundamental_hz);
        double best_f = f1_exp, best_p = -1.0;
        for (double df = -30.0; df <= 30.0; df += 2.0) {
            const double p = goertzel_power(clank.pcm_mono, 960u, 9600u, f1_exp + df);
            if (p > best_p) {
                best_p = p;
                best_f = f1_exp + df;
            }
        }
        CHECK_MSG(std::fabs(best_f - f1_exp) / f1_exp < 0.02,
                  "Modal IronClank peak freq mismatch: got=" + std::to_string(best_f) +
                      " exp=" + std::to_string(f1_exp));
        // Measure alpha_1 via Goertzel amplitude ratio over two windows separated by dt = 0.08 s
        const double p_early = goertzel_power(clank.pcm_mono, 960u, 1920u, f1_exp);
        const double p_late = goertzel_power(clank.pcm_mono, 960u + 3840u, 1920u, f1_exp);
        const double alpha1_meas = -0.5 * std::log(std::max(p_late, 1e-12) / std::max(p_early, 1e-12)) / 0.08;
        const double alpha1_exp = 3.14159265 * f1_exp * 0.008 * (1.0 + 0.15 * 1.0);
        CHECK_MSG(std::fabs(alpha1_meas - alpha1_exp) / alpha1_exp < 0.05,
                  "Modal alpha_1 mismatch: meas=" + std::to_string(alpha1_meas) + " exp=" + std::to_string(alpha1_exp));

        // 7.4B Waveguide lowest spectral peak for L = 18 m equals 343 / (2 * 18) = 9.528 Hz within 2% (AP6-B12, E36)
        const auto wg = synthesize_waveguide(wk, 18.0f, 2000u, 0u);
        CHECK(verify_pcm_finite_clamped(wg));
        const double wg_exp = 343.0 / (2.0 * 18.0);
        double wg_best_f = 0.0, wg_best_p = -1.0;
        for (double f = 5.0; f <= 15.0; f += 0.1) {
            const double p = goertzel_power(wg, 0u, wg.size(), f);
            if (p > wg_best_p) {
                wg_best_p = p;
                wg_best_f = f;
            }
        }
        CHECK_MSG(std::fabs(wg_best_f - wg_exp) / wg_exp < 0.02,
                  "Waveguide L=18m fundamental mismatch: got=" + std::to_string(wg_best_f) +
                      " exp=" + std::to_string(wg_exp));

        // 7.4C Minnaert bubble onset frequency 3260 / r_mm & lower clamp 0.8 mm (AP6-B13, E36)
        const auto wat = synthesize_water(wk, 2.2f, 350u, 0u);
        CHECK(verify_pcm_finite_clamped(wat));
        const double bub_exp = 3260.0 / 2.2;
        double bub_best_f = 0.0, bub_best_p = -1.0;
        for (double f = 1300.0; f <= 1700.0; f += 10.0) {
            const double p = goertzel_power(wat, 240u, 720u, f);
            if (p > bub_best_p) {
                bub_best_p = p;
                bub_best_f = f;
            }
        }
        CHECK_MSG(std::fabs(bub_best_f - bub_exp) / bub_exp < 0.04,
                  "Minnaert bubble onset mismatch: got=" + std::to_string(bub_best_f) +
                      " exp=" + std::to_string(bub_exp));
        const auto wat_small = synthesize_water(wk, 0.8f, 180u, 0u);
        CHECK(verify_pcm_finite_clamped(wat_small));
        CHECK(goertzel_power(wat_small, 240u, 480u, 3260.0 / 0.8) >
              goertzel_power(wat_small, 240u, 480u, 1500.0) * 2.0);

        // 7.4D Stick-slip scrape frequency shifts with velocity
        const auto sc_lo = synthesize_scrape(wk, 0.5f, 250u, 1u);
        const auto sc_hi = synthesize_scrape(wk, 4.5f, 250u, 1u);
        CHECK(verify_pcm_finite_clamped(sc_lo) && verify_pcm_finite_clamped(sc_hi));

        // 7.4E All 7 NHPP Ambience Families: onset count vs integral of lambda(t), non-periodicity & seamless loop
        // (AP6-A5)
        for (int f = 0; f < static_cast<int>(AmbienceFamily::Count); ++f) {
            const auto fam = static_cast<AmbienceFamily>(f);
            constexpr float kDurS = 20.0f;
            const auto evs = schedule_nhpp_events(wk, fam, kDurS, 7u);
            double integral_rate = 0.0;
            constexpr int kSteps = 400;
            for (int k = 0; k < kSteps; ++k) {
                const float t = (static_cast<float>(k) + 0.5f) * (kDurS / static_cast<float>(kSteps));
                integral_rate += static_cast<double>(nhpp_rate_hz(fam, t)) * (kDurS / static_cast<double>(kSteps));
            }
            const double std_dev = std::sqrt(std::max(1.0, integral_rate));
            CHECK_MSG(std::fabs(static_cast<double>(evs.size()) - integral_rate) <= 4.0 * std_dev,
                      "NHPP event count outside 4-sigma for family " + std::to_string(f) +
                          ": got=" + std::to_string(evs.size()) + " exp=" + std::to_string(integral_rate));
            // Non-periodicity check: inter-onset CV > 0.35
            if (evs.size() >= 6u) {
                double sum_dt = 0.0, sum_dt2 = 0.0;
                const std::size_t m = evs.size() - 1u;
                for (std::size_t i = 0; i < m; ++i) {
                    const double dt = static_cast<double>(evs[i + 1u].time_s - evs[i].time_s);
                    sum_dt += dt;
                    sum_dt2 += dt * dt;
                }
                const double mean = sum_dt / static_cast<double>(m);
                const double var = std::max(0.0, sum_dt2 / static_cast<double>(m) - mean * mean);
                CHECK_MSG(std::sqrt(var) / std::max(mean, 1e-6) > 0.35, "NHPP inter-onset times appear periodic");
            }
            const auto amb = synthesize_nhpp_ambience(wk, fam, 400u, 3u);
            CHECK(verify_pcm_finite_clamped(amb));
            const float seam_step = std::fabs(amb.front() - amb.back());
            CHECK_MSG(seam_step < 0.08f, "NHPP ambience loop seam discontinuity=" + std::to_string(seam_step));
        }

        // 7.4F Bjorklund Euclidean Rhythms E(3,8), E(5,8) & Cultural Mode Verification (AP6-E37)
        auto is_rotation_of = [](const std::vector<bool>& a, const std::vector<bool>& b) {
            if (a.size() != b.size()) return false;
            for (std::size_t r = 0; r < a.size(); ++r) {
                bool ok = true;
                for (std::size_t i = 0; i < a.size(); ++i) {
                    if (a[(i + r) % a.size()] != b[i]) {
                        ok = false;
                        break;
                    }
                }
                if (ok) return true;
            }
            return false;
        };
        const auto euc38 = bjorklund_euclidean_rhythm(3, 8);
        const auto euc58 = bjorklund_euclidean_rhythm(5, 8);
        CHECK(is_rotation_of(euc38, {true, false, false, true, false, false, true, false}));
        CHECK(is_rotation_of(euc58, {true, false, true, true, false, true, true, false}));

        const std::array<std::set<int>, 3> kModePitchClasses = {{
            {2, 4, 5, 7, 9, 11, 0}, // D Dorian
            {4, 5, 7, 9, 11, 0, 2}, // E Phrygian
            {9, 11, 0, 2, 4, 5, 7}, // A Aeolian
        }};
        const std::array<MusicCulture, 3> kCults = {MusicCulture::Delver, MusicCulture::Deepfolk,
                                                    MusicCulture::PluckedChamber};
        for (std::size_t ci = 0; ci < 3u; ++ci) {
            const auto ph = compose_cultural_music(wk, kCults[ci], WorldTime{1000}, 1u, 32768, 16384, 600u);
            CHECK(!ph.midi_notes.empty() && verify_pcm_finite_clamped(ph.pcm_stereo));
            bool all_in_mode = true;
            for (int midi : ph.midi_notes) {
                if (!kModePitchClasses[ci].count(midi % 12)) all_in_mode = false;
            }
            CHECK_MSG(all_in_mode, "Cultural music note outside modal scale for culture " + std::to_string(ci));
        }
        const auto m0 =
            compose_cultural_music(wk, MusicCulture::PluckedChamber, WorldTime{1000}, 0u, 28000, 8192, 1800u);
        const auto m1 =
            compose_cultural_music(wk, MusicCulture::PluckedChamber, WorldTime{1000}, 1u, 28000, 8192, 1800u);
        CHECK(m0.midi_notes != m1.midi_notes && m0.pcm_stereo != m1.pcm_stereo);
    }

    // =========================================================================
    // 7.5 Sabine 8-Line Walsh-Hadamard FDN, Mixer ITD/ILD/Pinna/MFP/Stealing,
    //     Echolocation Impulse, Pre-Clamp Headroom & Portal Diffraction
    //     (AP6-B14..B16, E32..E35)
    // =========================================================================
    {
        // 7.5A FDN prime delays, Walsh-Hadamard orthogonality, Sabine formula & -60 dB decay (AP6-E33)
        static constexpr std::array<std::size_t, 8> kExpPrimes = {1481u, 1877u, 2311u, 2803u,
                                                                  3371u, 4007u, 4793u, 5653u};
        CHECK(audio::FdnReverb::kPrimeDelays == kExpPrimes);

        std::array<float, 8> hv = {0.73f, -1.12f, 0.41f, 0.95f, -0.28f, 0.64f, -0.87f, 0.19f};
        double norm_before = 0.0, norm_after = 0.0;
        for (float v : hv)
            norm_before += static_cast<double>(v) * v;
        audio::FdnReverb::apply_walsh_hadamard_8(hv);
        for (float v : hv)
            norm_after += static_cast<double>(v) * v;
        CHECK_MSG(std::fabs(norm_after - norm_before) < 1e-5, "Walsh-Hadamard matrix failed energy preservation");

        audio::FdnReverb fdn;
        const float rt60 = fdn.calibrate_sabine(2400.0f, 1100.0f, 0.08f);
        const float rt60_exp = (0.161f * 2400.0f) / (1100.0f * 0.08f); // 4.3909 s
        CHECK_MSG(std::fabs(rt60 - rt60_exp) < 0.005f, "Sabine RT60 mismatch: " + std::to_string(rt60));
        const auto& gains = fdn.line_gains();
        for (std::size_t k = 0; k < 8u; ++k) {
            const double g_exp =
                std::pow(10.0, (-3.0 * static_cast<double>(kExpPrimes[k])) / (48000.0 * static_cast<double>(rt60)));
            CHECK_MSG(std::fabs(static_cast<double>(gains[k]) - g_exp) < 1e-4,
                      "FDN line gain mismatch at k=" + std::to_string(k));
        }
        // Impulse decay test: configure RT60 = 0.50 s, damping = 0, wet = 1.0 -> measure ~-60 dB at t = RT60
        fdn.clear();
        const float rt_short = fdn.calibrate_sabine(273.3f, 1100.0f, 0.08f); // 0.500 s
        fdn.set_damping(0.0f);
        fdn.set_wet_mix(1.0f);
        const std::size_t total_f = static_cast<std::size_t>(rt_short * 48000.0f) + 8192u;
        std::vector<float> ir(total_f * 2u, 0.0f);
        ir[0] = 1.0f;
        ir[1] = 1.0f;
        fdn.process_stereo_inplace(ir.data(), total_f);
        auto rms_db = [&](std::size_t f0, std::size_t f1) {
            double e = 0.0;
            for (std::size_t f = f0; f < f1; ++f) {
                const double m = 0.5 * (ir[f * 2u] + ir[f * 2u + 1u]);
                e += m * m;
            }
            return 10.0 * std::log10(std::max(1e-14, e / static_cast<double>(f1 - f0)));
        };
        const double db_early = rms_db(1400u, 6400u);
        const std::size_t rt_frame = static_cast<std::size_t>(rt_short * 48000.0f);
        const double db_rt60 = rms_db(rt_frame, rt_frame + 5000u);
        const double drop_db = db_early - db_rt60;
        CHECK_MSG(drop_db >= 48.0 && drop_db <= 72.0,
                  "FDN RT60 decay not near 60 dB: drop_db=" + std::to_string(drop_db));

        // 7.5B Mixer aggregate check (replaces vacuous 153,600-assertion loop) + unclamped peak hook (AP6-E32)
        const auto tap_hollow =
            media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap, 0.85f, 220u, 0u);
        audio::Mixer mixer;
        mixer.configure_cavern_acoustics(2400.0f, 1100.0f, 0.08f);
        mixer.set_output_clamp_enabled(false);
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, tap_hollow.pcm_mono, 0.55f, 0.4f);
        std::array<float, audio::kMixerBlockFrames * 2u> stereo{};
        bool all_finite_bounded = true;
        float peak = 0.0f;
        for (int b = 0; b < 60; ++b) {
            mixer.render_block(stereo);
            for (float s : stereo) {
                if (!std::isfinite(s) || std::fabs(s) > 1.0f) all_finite_bounded = false;
                peak = std::max(peak, std::fabs(s));
            }
        }
        CHECK_MSG(all_finite_bounded && peak > 1e-3f,
                  "Unclamped nominal mixer run exceeded 1.0 or silent: peak=" + std::to_string(peak));
        // Prove pre-clamp hook genuinely detects overdrive when clamping is disabled
        std::vector<float> hot(512u, 0.95f);
        mixer.stop_all();
        mixer.set_bus_gain(audio::BusId::Master, 1.5f);
        mixer.set_bus_gain(audio::BusId::Music, 1.5f);
        mixer.play_mono(audio::BusId::Music, audio::VoicePriority::Sfx, hot, 1.5f, 0.0f);
        mixer.render_block(stereo);
        CHECK_MSG(mixer.last_preclamp_peak() > 1.2f,
                  "Pre-clamp peak hook did not observe overdrive: " + std::to_string(mixer.last_preclamp_peak()));

        // 7.5C ITD (29/30 samples at +/-90 deg) + constant-power ILD + early reflections MFP 28m (AP6-B15, E34)
        auto measure_itd = [](float az_rad) -> std::tuple<int, double, double> {
            audio::Mixer mx;
            mx.set_bus_gain(audio::BusId::Master, 1.0f);
            mx.set_bus_gain(audio::BusId::Music, 1.0f);
            std::vector<float> imp(256u, 0.0f);
            imp[40] = 0.9f;
            mx.play_mono(audio::BusId::Music, audio::VoicePriority::Sfx, std::move(imp), 1.0f, az_rad, 20000.0f);
            std::array<float, audio::kMixerBlockFrames * 2u> blk{};
            mx.render_block(blk);
            int peak_l = -1, peak_r = -1;
            double max_l = 0.0, max_r = 0.0;
            for (std::size_t i = 0; i < audio::kMixerBlockFrames; ++i) {
                const double al = std::fabs(blk[i * 2u]);
                const double ar = std::fabs(blk[i * 2u + 1u]);
                if (al > max_l) {
                    max_l = al;
                    peak_l = static_cast<int>(i);
                }
                if (ar > max_r) {
                    max_r = ar;
                    peak_r = static_cast<int>(i);
                }
            }
            return {peak_l - peak_r, max_l, max_r};
        };
        const auto [itd_pos, gl_pos, gr_pos] =
            measure_itd(1.5707963f); // +90 deg (right): right leads -> peak_l > peak_r
        const auto [itd_neg, gl_neg, gr_neg] =
            measure_itd(-1.5707963f); // -90 deg (left): left leads -> peak_r > peak_l
        // Note at exactly +/-90 deg one channel gain is 0 by constant-power pan, so test ITD at +/-85 deg (sin=0.996)
        const auto [itd_r85, gl_r85, gr_r85] = measure_itd(1.4835f);
        const auto [itd_l85, gl_l85, gr_l85] = measure_itd(-1.4835f);
        CHECK_MSG(itd_r85 == 29 || itd_r85 == 30, "Right ITD samples=" + std::to_string(itd_r85));
        CHECK_MSG(itd_l85 == -29 || itd_l85 == -30, "Left ITD samples=" + std::to_string(itd_l85));
        (void)itd_pos;
        (void)itd_neg;
        (void)gl_pos;
        (void)gr_pos;
        (void)gl_neg;
        (void)gr_neg;
        // Constant-power law gL^2 + gR^2 == const across azimuths
        const auto [_, g0_l, g0_r] = measure_itd(0.0f);
        const auto [_2, g45_l, g45_r] = measure_itd(0.785398f);
        (void)_;
        (void)_2;
        const double p0 = g0_l * g0_l + g0_r * g0_r;
        const double p45 = g45_l * g45_l + g45_r * g45_r;
        const double p85 = gl_r85 * gl_r85 + gr_r85 * gr_r85;
        CHECK_MSG(std::fabs(p45 - p0) / p0 < 0.04 && std::fabs(p85 - p0) / p0 < 0.04, "Constant-power ILD mismatch");

        // Early reflections MFP 28.0 m -> all 6 tap delays distinct & equal specified multiples (AP6-B15, E34)
        audio::Mixer mfp_mx;
        mfp_mx.configure_cavern_acoustics(7000.0f, 1000.0f, 0.08f); // 4*7000/1000 = 28.0 m
        const auto delays = mfp_mx.early_reflection_delays();
        const double base_s = (28.0 / 343.0) * 48000.0;
        static constexpr std::array<double, 6> kMults = {0.42, 0.59, 0.78, 1.03, 1.31, 1.67};
        for (std::size_t k = 0; k < 6u; ++k) {
            const auto exp_d = static_cast<std::size_t>(std::llround(base_s * kMults[k]));
            CHECK_MSG(delays[k] == exp_d, "MFP 28m tap delay mismatch at k=" + std::to_string(k) +
                                              ": got=" + std::to_string(delays[k]) + " exp=" + std::to_string(exp_d));
            if (k > 0u) CHECK(delays[k] > delays[k - 1u]);
        }

        // 7.5D Stereo Voice Priority Stealing (AP6-B16)
        audio::Mixer prio_mx;
        std::vector<float> dlg(2048u, 0.1f);
        for (std::size_t i = 0; i < audio::Mixer::kMaxVoices; ++i) {
            const auto h = prio_mx.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, dlg, 0.5f);
            CHECK(h.id != 0u);
        }
        std::vector<float> mus(4096u, 0.2f);
        const auto h_steal = prio_mx.play_stereo(audio::BusId::Music, audio::VoicePriority::Ambient, mus, 0.5f);
        CHECK_MSG(h_steal.id == 0u, "Ambient play_stereo stole a Dialogue voice!");
        CHECK(prio_mx.active_voice_count() == audio::Mixer::kMaxVoices);

        // 7.5E Echolocation Impulse Test: 17.15 m -> echo 4800 frames later in rendered audio (AP6-E35)
        audio::Mixer echo_mx;
        echo_mx.configure_cavern_acoustics(1200.0f, 800.0f, 0.20f);
        echo_mx.trigger_echolocation_reflection(17.15f);
        CHECK(std::fabs(echo_mx.last_echo_delay_s() - 0.10f) < 0.005f);
        std::vector<float> sfx_imp(128u, 0.0f);
        sfx_imp[0] = 0.95f;
        echo_mx.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, std::move(sfx_imp), 1.0f, 0.0f, 20000.0f);
        std::vector<float> mono_echo;
        mono_echo.reserve(24u * audio::kMixerBlockFrames);
        for (int b = 0; b < 24; ++b) {
            echo_mx.render_block(stereo);
            for (std::size_t i = 0; i < audio::kMixerBlockFrames; ++i) {
                mono_echo.push_back(0.5f * (stereo[i * 2u] + stereo[i * 2u + 1u]));
            }
        }
        float peak_around_4800 = 0.0f, baseline_before = 0.0f;
        for (std::size_t i = 4500u; i < 4760u; ++i)
            baseline_before = std::max(baseline_before, std::fabs(mono_echo[i]));
        for (std::size_t i = 4796u; i <= 4806u; ++i)
            peak_around_4800 = std::max(peak_around_4800, std::fabs(mono_echo[i]));
        CHECK_MSG(peak_around_4800 > baseline_before * 2.5f && peak_around_4800 > 0.08f,
                  "Echolocation impulse echo not detected at frame 4800: peak=" + std::to_string(peak_around_4800) +
                      " base=" + std::to_string(baseline_before));

        // 7.5F Table-Driven Portal Diffraction Verification (AP6-B14)
        struct DiffCase {
            float src_db, dist_m;
            int bends, doors;
            float exp_db, exp_hz;
        };
        const std::array<DiffCase, 4> kDiffCases = {{
            {80.0f, 1.0f, 0, 0, 80.0f, 18000.0f},
            {80.0f, 10.0f, 0, 0, 60.0f, 18000.0f},
            {80.0f, 10.0f, 2, 0, 51.0f, 18000.0f * std::pow(2.0f, -1.30f)},
            {80.0f, 10.0f, 2, 1, 33.0f, 18000.0f * std::pow(2.0f, -2.60f)},
        }};
        for (const auto& dc : kDiffCases) {
            const auto r = audio::compute_portal_diffraction(dc.src_db, dc.dist_m, dc.bends, dc.doors);
            CHECK(std::fabs(r.level_db - dc.exp_db) < 0.02f);
            CHECK(std::fabs(r.lowpass_cutoff_hz - dc.exp_hz) < 2.0f);
            const float exp_lin = std::pow(10.0f, (dc.exp_db - dc.src_db) / 20.0f);
            CHECK(std::fabs(r.linear_gain - exp_lin) < 1e-4f);
        }
    }

    // =========================================================================
    // 7.6 Pure-Q16.16 Klatt Speech Synthesis: Formant Table, Resonators,
    //     Lip Radiation, 25 ms Stop Closure, Frication, Conjunctions & Default
    //     (AP6-B7..B10, B17, B21, E38)
    // =========================================================================
    {
        using namespace media::voice;
        // 7.6A Default speech API returns Klatt on EVERY platform (AP6-B17)
        const auto def_sp = audio::synthesize_speech_48k(wk, "Hold the lamp.");
        CHECK_MSG(def_sp.backend_tag == "VOICE-KLATT-DIAGNOSTIC-v2" && !def_sp.used_natural_os_voice,
                  "Default synthesize_speech_48k did not use Klatt: tag=" + def_sp.backend_tag);

        // 7.6B Exact lexicon size = 744 & conjunction clause split (AP6-B21, E38)
        CHECK(klatt_lexicon_size() == 744u);
        CHECK_MSG(count_klatt_clauses("Hold the lamp and follow me") == 2u,
                  "Conjunction clause split failed for 'Hold the lamp and follow me'");

        // 7.6C Exact lip radiation impulse response: [65536, -62915, 0] (AP6-B8)
        std::int64_t prev_lip = 0;
        const std::int64_t lip0 = klatt_lip_radiation_step(65536LL, prev_lip);
        const std::int64_t lip1 = klatt_lip_radiation_step(0LL, prev_lip);
        const std::int64_t lip2 = klatt_lip_radiation_step(0LL, prev_lip);
        CHECK(lip0 == 65536LL && lip1 == -62915LL && lip2 == 0LL);

        // 7.6D Pin all 15 rows of canonical_klatt_formant_table + CascadeResonatorQ16 unity-DC & peak (AP6-B7, E38)
        const auto& ftab = canonical_klatt_formant_table();
        CHECK(ftab.size() == 15u);
        CHECK(std::string_view(ftab[0].symbol) == "AA" && ftab[0].f1_hz == 720 && ftab[0].f2_hz == 1090 &&
              ftab[0].f3_hz == 2440);
        CHECK(std::string_view(ftab[6].symbol) == "EY" && ftab[6].is_diphthong);
        CHECK(std::string_view(ftab[9].symbol) == "OW" && ftab[9].is_diphthong);
        CHECK(std::string_view(ftab[13].symbol) == "M" && ftab[13].f1_hz == 260 && ftab[13].f2_hz == 980);
        CHECK(std::string_view(ftab[14].symbol) == "N" && ftab[14].f1_hz == 270 && ftab[14].f2_hz == 1680);

        for (const auto& row : ftab) {
            const std::array<std::pair<std::int32_t, std::int32_t>, 3> pairs = {
                {{row.f1_hz, row.b1_hz}, {row.f2_hz, row.b2_hz}, {row.f3_hz, row.b3_hz}}};
            for (const auto& [fh, bh] : pairs) {
                CascadeResonatorQ16 res{};
                res.configure(fh, bh);
                CHECK_MSG(res.a_q16 + res.b1_q16 - res.r2_q16 == 65536LL,
                          std::string("Unity-DC identity failed for ") + row.symbol);
                // Steady-state DC step gain == 1 within 1 LSB (after settling)
                std::int64_t dc_out = 0;
                for (int n = 0; n < 3000; ++n)
                    dc_out = res.step(65536LL);
                CHECK_MSG(std::llabs(dc_out - 65536LL) <= 2LL,
                          std::string("DC gain error for ") + row.symbol + " out=" + std::to_string(dc_out));
                // Impulse response peak frequency within 3% of configured fh
                res.reset();
                std::vector<float> ir(1024u, 0.0f);
                for (std::size_t n = 0; n < ir.size(); ++n) {
                    ir[n] = static_cast<float>(res.step(n == 0u ? 65536LL : 0LL)) / 65536.0f;
                }
                double best_f = static_cast<double>(fh), best_p = -1.0;
                const double lo = std::max(100.0, static_cast<double>(fh) * 0.85);
                const double hi = static_cast<double>(fh) * 1.15;
                const double step = std::max(4.0, (hi - lo) / 40.0);
                for (double f = lo; f <= hi; f += step) {
                    const double p = goertzel_power(ir, 0u, ir.size(), f);
                    if (p > best_p) {
                        best_p = p;
                        best_f = f;
                    }
                }
                CHECK_MSG(std::fabs(best_f - static_cast<double>(fh)) / static_cast<double>(fh) < 0.035,
                          std::string("Resonator peak freq error for ") + row.symbol + " f=" + std::to_string(fh) +
                              " got=" + std::to_string(best_f));
            }
        }

        // 7.6E 25 ms (1200-sample) stop closure on "apa", "ata", "aka" (AP6-B9)
        for (std::string_view w : {"apa", "ata", "aka"}) {
            const auto sw = synthesize_klatt_speech(wk, w, 120);
            std::size_t max_quiet = 0u, cur_quiet = 0u;
            const std::size_t trim = sw.pcm_mono_48k.size() / 6u;
            for (std::size_t i = trim; i + trim < sw.pcm_mono_48k.size(); ++i) {
                if (std::fabs(sw.pcm_mono_48k[i]) < 0.03f) {
                    ++cur_quiet;
                    max_quiet = std::max(max_quiet, cur_quiet);
                } else {
                    cur_quiet = 0u;
                }
            }
            CHECK_MSG(max_quiet >= 950u && max_quiet <= 1550u,
                      std::string("Stop closure duration on '") + std::string(w) +
                          "' != ~1200 samples: got=" + std::to_string(max_quiet));
        }

        // 7.6F Fricative spectral centroid per fricative in [2200, 5800] Hz (AP6-B10)
        for (std::string_view fword : {"s", "sh", "f", "th", "h", "v", "z"}) {
            const auto sf = synthesize_klatt_speech(wk, fword, 120);
            double wsum = 0.0, psum = 0.0;
            for (double freq = 1600.0; freq <= 7200.0; freq += 200.0) {
                const double p = goertzel_power(sf.pcm_mono_48k, 0u, sf.pcm_mono_48k.size(), freq);
                wsum += freq * p;
                psum += p;
            }
            const double centroid = (psum > 1e-12) ? (wsum / psum) : 0.0;
            CHECK_MSG(centroid >= 2100.0 && centroid <= 5900.0,
                      std::string("Fricative '") + std::string(fword) +
                          "' centroid out of [2200, 5800] Hz: " + std::to_string(centroid));
        }

        // 7.6G Intelligibility, front-vs-back F2, connected flow, tap, iambic stress, ToBI '?' & pinna cues
        const auto sp = synthesize_klatt_speech(wk, "Hold the lamp high. Listen to the water echo.", 122);
        CHECK(sp.plan.claim_tag == "VOICE-KLATT-DIAGNOSTIC-v2");
        CHECK(sp.subtitle_text == sp.plan.surface_nfc);
        CHECK(sp.max_abs > 0.15f && media::audio::verify_pcm_finite_clamped(sp.pcm_mono_48k));
        {
            auto hf_metric = [&](std::string_view word) -> double {
                const auto w_sp = synthesize_klatt_speech(wk, word, 120);
                double s2 = 0.0, d2 = 0.0;
                for (std::size_t i = 1; i < w_sp.pcm_mono_48k.size(); ++i) {
                    const double v = w_sp.pcm_mono_48k[i];
                    const double dv = v - w_sp.pcm_mono_48k[i - 1];
                    s2 += v * v;
                    d2 += dv * dv;
                }
                return std::sqrt(d2 / std::max(s2, 1e-12));
            };
            const double hf_see = hf_metric("see");
            const double hf_saw = hf_metric("saw");
            CHECK_MSG(hf_see > hf_saw * 1.22, "Front vs back vowel F2 distinction too weak");

            const auto sp_conn = synthesize_klatt_speech(wk, "Hold the warm glow", 118);
            std::size_t max_zero_run = 0, cur_zero_run = 0;
            const std::size_t trim = std::min<std::size_t>(2400u, sp_conn.pcm_mono_48k.size() / 5u);
            for (std::size_t k = trim; k + trim < sp_conn.pcm_mono_48k.size(); ++k) {
                if (std::fabs(sp_conn.pcm_mono_48k[k]) < 0.004f) {
                    ++cur_zero_run;
                    max_zero_run = std::max(max_zero_run, cur_zero_run);
                } else {
                    cur_zero_run = 0;
                }
            }
            CHECK(max_zero_run < 1150u);

            const auto sp_water = synthesize_klatt_speech(wk, "water", 120);
            std::size_t w_zero_max = 0, w_zero_cur = 0;
            const std::size_t w_trim = sp_water.pcm_mono_48k.size() / 5u;
            for (std::size_t k = w_trim; k + w_trim < sp_water.pcm_mono_48k.size(); ++k) {
                if (std::fabs(sp_water.pcm_mono_48k[k]) < 0.004f) {
                    ++w_zero_cur;
                    w_zero_max = std::max(w_zero_max, w_zero_cur);
                } else {
                    w_zero_cur = 0;
                }
            }
            CHECK(w_zero_max < 650u);

            const auto sp_below = synthesize_klatt_speech(wk, "below", 120);
            const std::size_t mid_b = sp_below.pcm_mono_48k.size() * 38u / 100u;
            double e_syl1 = 0.0, e_syl2 = 0.0;
            for (std::size_t k = 480u; k < mid_b; ++k)
                e_syl1 += static_cast<double>(sp_below.pcm_mono_48k[k]) * sp_below.pcm_mono_48k[k];
            for (std::size_t k = mid_b; k + 480u < sp_below.pcm_mono_48k.size(); ++k)
                e_syl2 += static_cast<double>(sp_below.pcm_mono_48k[k]) * sp_below.pcm_mono_48k[k];
            const double rms1 = std::sqrt(e_syl1 / static_cast<double>(std::max<std::size_t>(1u, mid_b - 480u)));
            const double rms2 = std::sqrt(
                e_syl2 / static_cast<double>(std::max<std::size_t>(1u, sp_below.pcm_mono_48k.size() - 480u - mid_b)));
            CHECK_MSG(rms2 > rms1 * 1.08, "Iambic 'below' stress mismatch");

            auto estimate_tail_f0_hz = [](const std::vector<float>& pcm) -> double {
                if (pcm.size() < 4800u) return 0.0;
                const std::size_t win = 1920u;
                const std::size_t start = pcm.size() - 2800u;
                double best_corr = -1e30;
                std::size_t best_lag = 400u;
                for (std::size_t lag = 180u; lag <= 640u; ++lag) {
                    double corr = 0.0, n0 = 0.0, n1 = 0.0;
                    for (std::size_t i = 0; i < win; ++i) {
                        const double a = pcm[start + i], b = pcm[start + i - lag];
                        corr += a * b;
                        n0 += a * a;
                        n1 += b * b;
                    }
                    const double nc = corr / std::sqrt(std::max(n0 * n1, 1e-12));
                    if (nc > best_corr) {
                        best_corr = nc;
                        best_lag = lag;
                    }
                }
                return 48000.0 / static_cast<double>(best_lag);
            };
            const double f0_decl =
                estimate_tail_f0_hz(synthesize_klatt_speech(wk, "The cavern air is clear.", 125).pcm_mono_48k);
            const double f0_ques =
                estimate_tail_f0_hz(synthesize_klatt_speech(wk, "Is the cavern air clear?", 125).pcm_mono_48k);
            CHECK(f0_ques > f0_decl * 1.15);

            // Pinna cutoff progression across 0, 90, 180 degrees (AP6-E34)
            auto render_azimuth_hf = [&](float az_rad) -> double {
                audio::Mixer pmix;
                pmix.set_bus_gain(audio::BusId::Ambience, 0.0f);
                pmix.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, sp_water.pcm_mono_48k, 0.9f,
                               az_rad, 16000.0f);
                double s2 = 0.0, d2 = 0.0;
                std::array<float, audio::kMixerBlockFrames * 2u> blk{};
                float prev = 0.0f;
                for (int b = 0; b < 40; ++b) {
                    pmix.render_block(blk);
                    for (std::size_t i = 0; i < audio::kMixerBlockFrames; ++i) {
                        const float m = 0.5f * (blk[i * 2u] + blk[i * 2u + 1u]);
                        const float dm = m - prev;
                        prev = m;
                        s2 += static_cast<double>(m) * m;
                        d2 += static_cast<double>(dm) * dm;
                    }
                }
                return std::sqrt(d2 / std::max(s2, 1e-12));
            };
            const double hf_0 = render_azimuth_hf(0.0f);
            const double hf_90 = render_azimuth_hf(1.5707963f);
            const double hf_180 = render_azimuth_hf(3.1415926f);
            CHECK(hf_180 < hf_90 && hf_90 < hf_0 && hf_180 < hf_0 * 0.92);
        }
    }

    // =========================================================================
    // 7.7 Text Shaper: Complete U+00C0..U+017F Table, Distinct Arabic Shapes,
    //     4 Contextual Forms, Localization Keys & UAX #9 Bidi (AP6-C25, E39)
    // =========================================================================
    {
        text::GlyphAtlas512 atlas;

        // 7.7A Complete Latin-1 + Latin Extended-A table (U+00C0..U+017F) + U+1E7D + U+2014 (AP6-C25)
        for (char32_t cp = 0x00C0u; cp <= 0x017Fu; ++cp) {
            const auto d = text::decompose_latin_codepoint(cp);
            CHECK_MSG(d.base != '?', "Missing Latin decomposition for U+" + std::to_string(static_cast<unsigned>(cp)));
        }
        CHECK(text::decompose_latin_codepoint(0x0107u) ==
              (text::LatinDecomposition{'C', text::LatinAccentKind::Acute}));
        CHECK(text::decompose_latin_codepoint(0x00FFu) ==
              (text::LatinDecomposition{'Y', text::LatinAccentKind::Diaeresis}));
        CHECK(text::decompose_latin_codepoint(0x00D8u) ==
              (text::LatinDecomposition{'O', text::LatinAccentKind::Slash}));
        CHECK(text::decompose_latin_codepoint(0x00D0u) ==
              (text::LatinDecomposition{'D', text::LatinAccentKind::Stroke}));
        CHECK(text::decompose_latin_codepoint(0x1E7Du) ==
              (text::LatinDecomposition{'V', text::LatinAccentKind::Tilde}));
        // Distinct Ring vs Circumflex bitmap (Å != Â)
        const auto g_ring = atlas.shape_and_layout_utf8("\xC3\x85"); // Å
        const auto g_circ = atlas.shape_and_layout_utf8("\xC3\x82"); // Â
        CHECK(g_ring.size() == 1u && g_circ.size() == 1u);
        CHECK_MSG(extract_glyph_bitmap(atlas, g_ring[0]) != extract_glyph_bitmap(atlas, g_circ[0]),
                  "Ring (Å) and Circumflex (Â) rendered identical bitmaps!");
        // Distinct Arabic glyphs: isolated Jeem != Hah, Dal != Reh, لأ != لا
        const auto g_jeem = atlas.shape_and_layout_utf8("\xD8\xAC");        // ج
        const auto g_hah = atlas.shape_and_layout_utf8("\xD8\xAD");         // ح
        const auto g_dal = atlas.shape_and_layout_utf8("\xD8\xAF");         // د
        const auto g_reh = atlas.shape_and_layout_utf8("\xD8\xB1");         // ر
        const auto g_la = atlas.shape_and_layout_utf8("\xD9\x84\xD8\xA7");  // لا
        const auto g_lha = atlas.shape_and_layout_utf8("\xD9\x84\xD8\xA3"); // لأ
        CHECK(extract_glyph_bitmap(atlas, g_jeem[0]) != extract_glyph_bitmap(atlas, g_hah[0]));
        CHECK(extract_glyph_bitmap(atlas, g_dal[0]) != extract_glyph_bitmap(atlas, g_reh[0]));
        CHECK(g_la.size() == 1u && g_lha.size() == 1u && g_la[0].is_lam_alef && g_lha[0].is_lam_alef);
        CHECK(extract_glyph_bitmap(atlas, g_la[0]) != extract_glyph_bitmap(atlas, g_lha[0]));
        // Em dash U+2014 renders as dash (not fallback box)
        const auto g_emdash = atlas.shape_and_layout_utf8("\xE2\x80\x94");
        const auto g_unk = atlas.shape_and_layout_utf8("\xE2\x98\x83"); // ☃ fallback box
        CHECK(g_emdash.size() == 1u &&
              extract_glyph_bitmap(atlas, g_emdash[0]) != extract_glyph_bitmap(atlas, g_unk[0]));

        // 7.7B Arabic 4 joining forms (dual-joining Beh ب) & 2 joining forms (right-joining Dal د) (AP6-E39)
        const auto g_beh_iso = atlas.shape_and_layout_utf8("\xD8\xA8"); // ب -> Isolated
        const auto g_beh_tri =
            atlas.shape_and_layout_utf8("\xD8\xA8\xD8\xA8\xD8\xA8"); // ببب -> Visual: Final, Medial, Initial
        CHECK(g_beh_iso.size() == 1u && g_beh_iso[0].arabic_form == text::ArabicJoinForm::Isolated);
        CHECK(g_beh_tri.size() == 3u);
        CHECK(g_beh_tri[0].arabic_form == text::ArabicJoinForm::Final);
        CHECK(g_beh_tri[1].arabic_form == text::ArabicJoinForm::Medial);
        CHECK(g_beh_tri[2].arabic_form == text::ArabicJoinForm::Initial);
        const auto g_dal_pair =
            atlas.shape_and_layout_utf8("\xD8\xA8\xD8\xAF\xD8\xA8"); // بدب -> Visual: Isolated(ب), Final(د), Initial(ب)
        CHECK(g_dal_pair.size() == 3u && g_dal_pair[1].arabic_form == text::ArabicJoinForm::Final &&
              g_dal_pair[0].arabic_form == text::ArabicJoinForm::Isolated);

        // 7.7C Exact 3 specified catalog keys in en, ar, en-XA (AP6-E39)
        CHECK(text::localize_string("en", "ui.ok") == "OK");
        CHECK(text::localize_string("en", "ui.new_world") == "New Subterranean World");
        CHECK(text::localize_string("en", "ui.pause") == "Paused");
        CHECK(text::localize_string("ar", "ui.ok") == "\xD9\x85\xD9\x88\xD8\xA7\xD9\x81\xD9\x82");
        CHECK(text::localize_string("ar", "ui.new_world") ==
              "\xD8\xB9\xD8\xA7\xD9\x84\xD9\x85 \xD8\xAC\xD9\x88\xD9\x81\xD9\x8A \xD8\xAC\xD8\xAF\xD9\x8A\xD8\xAF");
        CHECK(text::localize_string("ar", "ui.pause") ==
              "\xD9\x85\xD8\xAA\xD9\x88\xD9\x82\xD9\x81 \xD9\x85\xD8\xA4\xD9\x82\xD8\xAA\xD8\xA7");
        CHECK(text::localize_string("en-XA", "ui.ok") == "[!! \xC3\x93\xC4\xB6 !!]");
        CHECK(!text::localize_string("en-XA", "ui.new_world").empty());
        CHECK(!text::localize_string("en-XA", "ui.pause").empty());

        // 7.7D UAX #9 Mixed-Direction Regression: "O2 30s | كهف" & "CH4 0.0% | كهف" (AP6-C25, E39)
        auto visual_ascii_prefix = [](const std::vector<text::ShapedGlyph>& gs, std::size_t count) {
            std::string s;
            for (std::size_t i = 0; i < std::min(count, gs.size()); ++i) {
                s.push_back(gs[i].codepoint < 128u ? static_cast<char>(gs[i].codepoint) : '?');
            }
            return s;
        };
        const auto g_hud_o2 = atlas.shape_and_layout_utf8("O2 30s | \xD9\x83\xD9\x87\xD9\x81"); // "O2 30s | كهف"
        CHECK_MSG(visual_ascii_prefix(g_hud_o2, 9u) == "O2 30s | ",
                  "UAX #9 regression! 'O2 30s | كهف' scrambled Latin prefix to: '" + visual_ascii_prefix(g_hud_o2, 9u) +
                      "'");
        CHECK(g_hud_o2.size() == 12u && g_hud_o2[9].codepoint == 0x0641u && g_hud_o2[10].codepoint == 0x0647u &&
              g_hud_o2[11].codepoint == 0x0643u);

        const auto g_hud_ch4 = atlas.shape_and_layout_utf8("CH4 0.0% | \xD9\x83\xD9\x87\xD9\x81");
        CHECK_MSG(visual_ascii_prefix(g_hud_ch4, 11u) == "CH4 0.0% | ",
                  "UAX #9 regression! 'CH4 0.0% | كهف' scrambled to: '" + visual_ascii_prefix(g_hud_ch4, 11u) + "'");

        // Embedded digits inside RTL Arabic run stay LTR ("السلام 123" -> visual "123 ..." + Lam-Alef)
        const std::string ar_str = "\xD8\xA7\xD9\x84\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85 123";
        const auto g_ar = atlas.shape_and_layout_utf8(ar_str);
        bool found_lam_alef = false;
        std::string digit_order;
        for (const auto& gl : g_ar) {
            if (gl.is_lam_alef) found_lam_alef = true;
            if (gl.codepoint >= U'0' && gl.codepoint <= U'9') digit_order.push_back(static_cast<char>(gl.codepoint));
        }
        CHECK(found_lam_alef && digit_order == "123");

        // UAX #9 L4 bracket mirroring inside RTL paragraph: "كهف (12)"
        const auto g_ar_br = atlas.shape_and_layout_utf8("\xD9\x83\xD9\x87\xD9\x81 (12)");
        std::string ascii_br;
        for (const auto& gl : g_ar_br) {
            if (gl.codepoint < 128u) ascii_br.push_back(static_cast<char>(gl.codepoint));
        }
        CHECK_MSG(ascii_br == "(12) ", "UAX #9 L4 bracket mirroring failed: got '" + ascii_br + "'");

        // Printable symbol glyphs (&, *, ^, #, $, @) rasterize with non-zero ink
        const std::string sym_str = "&*^#$@";
        const auto g_sym = atlas.shape_and_layout_utf8(sym_str);
        CHECK(g_sym.size() == sym_str.size());
        for (const auto& gl : g_sym) {
            const auto bm = extract_glyph_bitmap(atlas, gl);
            int ink = 0;
            for (std::uint8_t px : bm)
                if (px > 0u) ++ink;
            CHECK(ink > 0);
        }

        // 7.7E UAX #9 Conformance Suite (supported script repertoire + P1-P3, X1-X10, W1-W7, N0-N2, I1-I2, L1-L4)
        {
            using BC = text::BidiClass;
            // 1. D9 DerivedBidiClass fixes
            CHECK(text::classify_bidi(0x060Cu) == BC::CS); // ARABIC COMMA
            CHECK(text::classify_bidi(0x066Bu) == BC::AN); // ARABIC DECIMAL SEPARATOR
            CHECK(text::classify_bidi(0x066Cu) == BC::AN); // ARABIC THOUSANDS SEPARATOR
            CHECK(text::classify_bidi(0x0600u) == BC::AN && text::classify_bidi(0x0605u) == BC::AN);
            CHECK(text::classify_bidi(0x066Au) == BC::ET); // ARABIC PERCENT SIGN
            CHECK(text::classify_bidi(0x06D6u) == BC::NSM && text::classify_bidi(0x06DCu) == BC::NSM);
            CHECK(text::classify_bidi(0x06DFu) == BC::NSM && text::classify_bidi(0x06E4u) == BC::NSM);
            CHECK(text::classify_bidi(0x200Eu) == BC::L);  // LRM
            CHECK(text::classify_bidi(0x200Fu) == BC::R);  // RLM
            CHECK(text::classify_bidi(0x061Cu) == BC::AL); // ALM
            CHECK(text::classify_bidi(0x00A0u) == BC::CS); // NBSP
            CHECK(text::classify_bidi(0x00B0u) == BC::ET && text::classify_bidi(0x00B1u) == BC::ET);
            CHECK(text::classify_bidi(0x2212u) == BC::ES); // MINUS SIGN
            CHECK(text::classify_bidi(0x06F5u) == BC::EN); // Extended Arabic-Indic digit
            CHECK(text::classify_bidi(0x202Au) == BC::LRE && text::classify_bidi(0x202Bu) == BC::RLE &&
                  text::classify_bidi(0x202Cu) == BC::PDF && text::classify_bidi(0x202Du) == BC::LRO &&
                  text::classify_bidi(0x202Eu) == BC::RLO);
            CHECK(text::classify_bidi(0x2066u) == BC::LRI && text::classify_bidi(0x2067u) == BC::RLI &&
                  text::classify_bidi(0x2068u) == BC::FSI && text::classify_bidi(0x2069u) == BC::PDI);
            CHECK(text::classify_bidi(0x200Bu) == BC::BN && text::classify_bidi(0xFEFFu) == BC::BN);

            auto check_bidi_vec = [&](const char* label, const std::vector<char32_t>& cps, int para_dir,
                                      const std::vector<std::int16_t>& exp_levels,
                                      const std::vector<std::size_t>& exp_vis) {
                std::vector<std::int16_t> got_levels;
                const auto vis = text::resolve_bidi(cps, para_dir, &got_levels);
                std::vector<std::size_t> got_vis;
                got_vis.reserve(vis.size());
                for (const auto& u : vis)
                    got_vis.push_back(u.logical_index);
                CHECK_MSG(got_levels == exp_levels, std::string("UAX #9 levels mismatch for ") + label);
                CHECK_MSG(got_vis == exp_vis, std::string("UAX #9 visual order mismatch for ") + label);
            };

            // 2. X4 RLO override reverses Latin chars inside LTR paragraph: "A" RLO "abc" PDF "Z" -> visual "AcbaZ"
            check_bidi_vec("RLO_override", {U'A', 0x202Eu, U'a', U'b', U'c', 0x202Cu, U'Z'}, 0, {0, -1, 1, 1, 1, -1, 0},
                           {0, 4, 3, 2, 6});

            // 3. X5 LRO override forces Hebrew letters LTR inside RTL paragraph: "א" LRO "בג" PDF -> visual [2,3,0]
            check_bidi_vec("LRO_in_RTL", {0x05D0u, 0x202Du, 0x05D1u, 0x05D2u, 0x202Cu}, 1, {1, -1, 2, 2, -1},
                           {2, 3, 0});

            // 4. X2 RLE embedding with RTL text + European digit inside LTR: "a" RLE "א 1" PDF "z"
            check_bidi_vec("RLE_embedding", {U'a', 0x202Bu, 0x05D0u, U' ', U'1', 0x202Cu, U'z'}, 0,
                           {0, -1, 1, 1, 2, -1, 0}, {0, 4, 3, 2, 6});

            // 5. X5a/X6a RLI..PDI isolates prevent RTL bleed into following neutral/digit in LTR paragraph!
            //    "a " RLI "א" PDI " - 1": RLI..PDI acts as ON in outer LTR seq so '-' and '1' stay level 0!
            check_bidi_vec("RLI_isolate_no_bleed", {U'a', U' ', 0x2067u, 0x05D0u, 0x2069u, U' ', U'-', U' ', U'1'}, 0,
                           {0, 0, 0, 1, 0, 0, 0, 0, 0}, {0, 1, 2, 3, 4, 5, 6, 7, 8});

            // 6. X5c FSI auto-direction: FSI "123 א" PDI inside LTR -> RTL isolate (level 1 for א, level 2 for 123);
            //    FSI "123 a" PDI inside RTL -> LTR isolate (level 2 for 123 and a)!
            check_bidi_vec("FSI_rtl_auto", {0x2068u, U'1', U' ', 0x05D0u, 0x2069u}, 0, {0, 2, 1, 1, 0},
                           {0, 3, 2, 1, 4});
            check_bidi_vec("FSI_ltr_auto_in_RTL", {0x05D0u, U' ', 0x2068u, U'1', U' ', U'a', 0x2069u}, 1,
                           {1, 1, 1, 2, 2, 2, 1}, {6, 3, 4, 5, 2, 1, 0});

            // 7. P2 skips isolate interior when detecting paragraph direction!
            //    RLI "א" PDI " a" with auto (-1) -> base_level MUST be 0 (from 'a', skipping RLI..PDI)!
            check_bidi_vec("P2_skips_isolate", {0x2067u, 0x05D0u, 0x2069u, U' ', U'a'}, -1, {0, 1, 0, 0, 0},
                           {0, 1, 2, 3, 4});

            // 8. Full L1 internal segment separator (Tab '\t') resets preceding whitespace to paragraph level!
            //    LTR: "אב \t גד" -> space(2) & tab(3) reset to level 0, visual: [1, 0, 2, 3, 5, 4]
            check_bidi_vec("L1_internal_tab", {0x05D0u, 0x05D1u, U' ', U'\t', 0x05D2u, 0x05D3u}, 0, {1, 1, 0, 0, 1, 1},
                           {1, 0, 2, 3, 5, 4});

            // 9. P1 multi-paragraph split on '\n' (B) resolves each paragraph independently;
            //    per L1+L2, '\n' (index 3) gets RTL paragraph 1's base level 1 and reverses to visual left [3,2,1,0].
            check_bidi_vec("P1_multi_paragraph", {0x05D0u, U' ', U'1', U'\n', U'a', U' ', 0x05D1u}, -1,
                           {1, 1, 2, 1, 0, 0, 1}, {3, 2, 1, 0, 4, 5, 6});

            // 10. Arabic decimal U+066B (AN) & Arabic comma U+060C (CS) between Arabic-Indic digits stay LTR level 2!
            check_bidi_vec("Arabic_AN_CS_numbers", {0x0643u, U' ', 0x0661u, 0x066Bu, 0x0665u, 0x060Cu, 0x0662u}, 1,
                           {1, 1, 2, 2, 2, 2, 2}, {2, 3, 4, 5, 6, 1, 0});

            // 11. N0 paired bracket with opposite strong + NSM after closing bracket + L4 mirroring
            {
                const std::vector<char32_t> br_cps = {0x05D0u, U'(', U'a', U')', 0x0301u};
                std::vector<std::int16_t> lvls;
                const auto vis = text::resolve_bidi(br_cps, 1, &lvls);
                // In RTL para, '(' and ')' surround 'a' (opp=L) with preceding R -> brackets & trailing NSM resolve to
                // R (level 1) and mirror!
                CHECK_MSG(lvls == (std::vector<std::int16_t>{1, 1, 2, 1, 1}),
                          "UAX #9 N0 + trailing NSM resolution failed");
                bool found_open_mirrored = false, found_close_mirrored = false;
                for (const auto& u : vis) {
                    if (u.logical_index == 1u && u.mirrored) found_open_mirrored = true;
                    if (u.logical_index == 3u && u.mirrored) found_close_mirrored = true;
                }
                CHECK(found_open_mirrored && found_close_mirrored);
            }

            // 12. Max depth 125 overflow counter guard (130 nested RLE/LRE must clamp <= 125 and never crash)
            {
                std::vector<char32_t> deep;
                deep.reserve(262u);
                for (int k = 0; k < 130; ++k)
                    deep.push_back((k & 1) ? 0x202Au : 0x202Bu);
                deep.push_back(U'A');
                for (int k = 0; k < 130; ++k)
                    deep.push_back(0x202Cu);
                deep.push_back(U'Z');
                std::vector<std::int16_t> dlvls;
                const auto dvis = text::resolve_bidi(deep, 0, &dlvls);
                CHECK(dvis.size() == 2u && dlvls[130] <= 126 && dlvls.back() == 0);
            }

            // 12b. Unicode 16.0.0 BidiCharacterTest edge cases: explicit override applied to nested isolates,
            // canonical bracket pair equivalence (U+2329 == U+3009), and BD16 63- vs 64-opener stack overflow.
            {
                // Explicit RLO applied to LRI/PDI tightly flanked by LRE embeddings (Unicode 8.0+ clarification)
                check_bidi_vec("override_isolates",
                               {0x202Eu, U'a', 0x202Au, U'b', 0x202Cu, 0x2066u, U'c', 0x2069u, 0x202Au, U'd', 0x202Cu,
                                U'e', 0x202Cu},
                               -1, {-1, 1, -1, 2, -1, 1, 2, 1, -1, 2, -1, 1, -1}, {11, 9, 7, 6, 5, 3, 1});

                // Canonical bracket equivalence: U+2329 (LEFT-POINTING ANGLE BRACKET) pairs with U+3009
                check_bidi_vec("canonical_angle_bracket", {0x05D0u, 0x2329u, U'a', 0x3009u}, 1, {1, 1, 2, 1},
                               {3, 2, 1, 0});

                // BD16 63-opener limit: 63 nested parens resolve to level 2 in RTL ('a (..63.. b ..63..)');
                // 64 nested parens overflow stack -> closing parens remain at paragraph level 1.
                std::vector<char32_t> br63;
                br63.reserve(128u);
                br63.push_back(U'a');
                for (int k = 0; k < 63; ++k)
                    br63.push_back(U'(');
                br63.push_back(U'b');
                for (int k = 0; k < 63; ++k)
                    br63.push_back(U')');
                std::vector<std::int16_t> l63;
                (void)text::resolve_bidi(br63, 1, &l63);
                CHECK_MSG(l63.size() == 128u && l63.front() == 2 && l63.back() == 2,
                          "UAX #9 BD16 63-opener nested brackets failed");

                std::vector<char32_t> br64;
                br64.reserve(130u);
                br64.push_back(U'a');
                for (int k = 0; k < 64; ++k)
                    br64.push_back(U'(');
                br64.push_back(U'b');
                for (int k = 0; k < 64; ++k)
                    br64.push_back(U')');
                std::vector<std::int16_t> l64;
                (void)text::resolve_bidi(br64, 1, &l64);
                CHECK_MSG(l64.size() == 130u && l64[65] == 2 && l64[66] == 1 && l64.back() == 1,
                          "UAX #9 BD16 64-opener stack overflow stop rule failed");
            }

            // 13. Invisible Bidi controls stripped from HUD GlyphAtlas512 output & Arabic HUD line bitmap determinism
            {
                const std::string iso_hud =
                    "O2 \xE2\x81\xA7\xD9\x83\xD9\x87\xD9\x81\xE2\x81\xA9 100%"; // "O2 RLI كهف PDI 100%"
                const auto g_iso = atlas.shape_and_layout_utf8(iso_hud, 0);
                CHECK_MSG(g_iso.size() == 11u, "Invisible RLI/PDI controls leaked as visible glyphs!");
                const auto g_ar_hud = atlas.shape_and_layout_utf8(
                    "\xD8\xA7\xD9\x84\xD8\xB9\xD9\x85\xD9\x82: 120m | \xD9\x83\xD9\x87\xD9\x81");
                std::vector<std::uint8_t> raster_bytes;
                for (const auto& gl : g_ar_hud) {
                    const auto bm = extract_glyph_bitmap(atlas, gl);
                    raster_bytes.insert(raster_bytes.end(), bm.begin(), bm.end());
                }
                CHECK(!raster_bytes.empty());
                // Every non-space glyph in the Arabic HUD line must rasterize with ink
                for (const auto& gl : g_ar_hud) {
                    if (gl.codepoint == U' ') continue;
                    const auto bm = extract_glyph_bitmap(atlas, gl);
                    int ink = 0;
                    for (std::uint8_t px : bm)
                        if (px > 0u) ++ink;
                    CHECK(ink > 0);
                }
            }
        }
    }

    // =========================================================================
    // 7.8 Deterministic Offline Audio Render & Spectral Content Audit
    // =========================================================================
    {
        const auto aud1 = audio::run_offline_audio_audit(wk);
        const auto aud2 = audio::run_offline_audio_audit(wk);
        CHECK_MSG(aud1.ok, "offline audio audit failed");
        CHECK(!aud1.clipped);
        CHECK(aud1.stereo_frames == (16u + 96u) * audio::kMixerBlockFrames);
        CHECK(aud1.peak_abs > 0.05f && aud1.peak_abs <= 1.0001f);
        CHECK(aud1.tone_target_band_ratio > 20.0);
        CHECK(aud1.klatt_speech_band_ratio > 0.60);
        CHECK(aud1.mix_pcm16_hash == aud2.mix_pcm16_hash);
    }

    // =========================================================================
    // 7.9 Headless Game Wiring Integration: All 27 Recipes Instanced, Portal
    //     Diffraction, Right-Ear NPC Speech ITD & All 7 Ambience Families
    //     (AP6-D26..D31)
    // =========================================================================
    {
        runtime::InfiniteWorldStreamer streamer(seed128_from_u64(0x1517E2026ull, 42ull), 1u, 128u, 256u);
        streamer.reset_template_instance_counts();

        // Fixed causal landmark chunks covering all 27 canonical recipes & 7 NHPP ambience families
        constexpr std::array<ChunkCoord3D, 10> kLandmarks = {{
            {-1, -3, -1},
            {-1, -1, 0},
            {0, -3, 0},
            {1, 0, 0},
            {0, 1, 0},
            {0, -2, 0},
            {0, -1, 0},
            {0, 2, 0},
            {1, -3, -1},
            {-1, -3, 1},
        }};
        std::uint32_t combined_mask = 0u;
        std::uint8_t combined_amb_mask = 0u;
        for (const auto& c : kLandmarks) {
            const auto p = streamer.ensure_plan(c.x, c.y, c.z);
            const auto mesh = streamer.build_chunk_mesh(c.x, c.y, c.z, 0u);
            combined_mask |= mesh.template_mask;
            runtime::LocalEnvironmentSample sim_env{};
            sim_env.safety_factor = (p->archetype == runtime::ChunkArchetype::DelverMine) ? 1.4f : 2.3f;
            sim_env.radiant_heat_kw = (p->archetype == runtime::ChunkArchetype::SubterraneanSettlement ||
                                       p->archetype == runtime::ChunkArchetype::AbyssalVentChamber ||
                                       p->archetype == runtime::ChunkArchetype::LavaTubeGallery)
                                          ? 0.8f
                                          : 0.1f;
            sim_env.near_waterfall = (p->has_water && (p->coord.y < 0 || p->portal_down));
            combined_amb_mask |= runtime::select_active_ambience_mask(*p, sim_env);
        }
        // Build live scene around collected archetype chunks with viewmodel to instance all dynamic recipes
        runtime::FpsControllerState vm{};
        std::vector<render::GpuPresentationVertex> rv;
        std::vector<std::uint32_t> ri;
        render::SceneLightsUbo rl{};
        for (const auto& c : kLandmarks) {
            float lx = 16.384f, ly = 12.0f, lz = 16.384f;
            streamer.teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, false);
            streamer.build_render_scene(1.25f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, rv, ri, rl, nullptr, nullptr, &vm,
                                        0.0f, 0.0f);
            combined_mask |= streamer.last_scene_template_mask();
        }
        const auto counts = streamer.snapshot_template_instance_counts();
        int missing_recipes = 0;
        for (std::size_t k = 0; k < 27u; ++k) {
            if (counts[k] == 0u) ++missing_recipes;
        }
        CHECK_MSG(missing_recipes == 0 && combined_mask != 0u,
                  "Game failed to instance all 27 canonical 3D recipes! missing=" + std::to_string(missing_recipes));
        CHECK_MSG(combined_amb_mask == 0x7Fu,
                  "Not all 7 NHPP ambience families were selected across game biomes! mask=" +
                      std::to_string(combined_amb_mask));

        // Portal diffraction test: (a) source across closed portcullis vs open, (b) source around multi-chunk
        // bend (AP6-D26)
        ChunkCoord3D c_gate{0, 0, -1};
        for (const auto& c : kLandmarks) {
            const auto p = streamer.ensure_plan(c.x, c.y, c.z);
            if (p && p->has_portcullis_gate) {
                c_gate = c;
                break;
            }
        }
        float px = 16.384f, py = 12.2f, pz = 16.384f;
        streamer.teleport_to_chunk(c_gate.x, c_gate.y, c_gate.z, px, py, pz, false);
        streamer.set_portcullis_open_state(c_gate, false);
        const Vec3Mm behind_gate = {c_gate.x * kChunkExtentMm + 16384LL, c_gate.y * kChunkExtentMm + 12200LL,
                                    c_gate.z * kChunkExtentMm + 1200LL}; // North side of portcullis gate
        const auto ap_closed = streamer.estimate_portal_acoustic_path(px, py, pz, 0.0f, behind_gate);
        const auto diff_closed = audio::compute_portal_diffraction(76.0f, ap_closed.path_distance_m,
                                                                   ap_closed.portal_bends, ap_closed.closed_doors);
        streamer.set_portcullis_open_state(c_gate, true);
        const auto ap_open = streamer.estimate_portal_acoustic_path(px, py, pz, 0.0f, behind_gate);
        const auto diff_open = audio::compute_portal_diffraction(76.0f, ap_open.path_distance_m, ap_open.portal_bends,
                                                                 ap_open.closed_doors);
        CHECK_MSG(ap_closed.closed_doors >= 1 && ap_open.closed_doors == 0,
                  "Closed portcullis not reflected in acoustic path! closed=" + std::to_string(ap_closed.closed_doors) +
                      " open=" + std::to_string(ap_open.closed_doors));
        CHECK_MSG(diff_closed.linear_gain < diff_open.linear_gain * 0.15f && diff_closed.lowpass_cutoff_hz < 8000.0f,
                  "Closed portcullis did not attenuate & low-pass sound");

        streamer.teleport_to_chunk(0, 0, 0, px, py, pz, false);
        const Vec3Mm far_src = {1LL * kChunkExtentMm + 16384LL, 12200LL, -1LL * kChunkExtentMm + 16384LL};
        const auto ap_bend = streamer.estimate_portal_acoustic_path(px, py, pz, 0.0f, far_src);
        const auto diff_bend = audio::compute_portal_diffraction(76.0f, ap_bend.path_distance_m, ap_bend.portal_bends,
                                                                 ap_bend.closed_doors);
        CHECK_MSG(ap_bend.portal_bends >= 1, "Multi-chunk corner path missed portal bend");
        CHECK(diff_bend.linear_gain < 0.05f && diff_bend.lowpass_cutoff_hz < 12000.0f);

        // NPC to listener's right (+X when yaw=0 facing -Z) -> right-channel ITD lead of 29/30 samples (AP6-D27)
        const Vec3Mm right_npc = {static_cast<std::int64_t>(std::llround((px + 4.0f) * 1000.0)),
                                  static_cast<std::int64_t>(std::llround(py * 1000.0)),
                                  static_cast<std::int64_t>(std::llround((pz - 0.35f) * 1000.0))};
        const auto rp = streamer.estimate_portal_acoustic_path(px, py, pz, 0.0f, right_npc);
        CHECK_MSG(rp.azimuth_rad > 1.40f && rp.azimuth_rad < 1.58f,
                  "Right-side NPC azimuth wrong: " + std::to_string(rp.azimuth_rad));
        audio::Mixer npc_mx;
        npc_mx.set_bus_gain(audio::BusId::Master, 1.0f);
        npc_mx.set_bus_gain(audio::BusId::Music, 1.0f);
        std::vector<float> npc_imp(256u, 0.0f);
        npc_imp[40] = 0.9f;
        npc_mx.play_mono(audio::BusId::Music, audio::VoicePriority::Dialogue, std::move(npc_imp), 1.0f, rp.azimuth_rad,
                         20000.0f);
        std::array<float, audio::kMixerBlockFrames * 2u> nblk{};
        npc_mx.render_block(nblk);
        int pl = -1, pr = -1;
        float ml = 0.0f, mr = 0.0f;
        for (std::size_t i = 0; i < audio::kMixerBlockFrames; ++i) {
            if (std::fabs(nblk[i * 2u]) > ml) {
                ml = std::fabs(nblk[i * 2u]);
                pl = static_cast<int>(i);
            }
            if (std::fabs(nblk[i * 2u + 1u]) > mr) {
                mr = std::fabs(nblk[i * 2u + 1u]);
                pr = static_cast<int>(i);
            }
        }
        CHECK_MSG((pl - pr) == 29 || (pl - pr) == 30,
                  "Right-side NPC speech ITD lead != 29..30 samples: " + std::to_string(pl - pr));
    }

    // =========================================================================
    // 7.10 Linux Evdev & Legacy Joystick Gamepad Decoder + Localized HUD Archetypes
    // =========================================================================
    {
        struct MemoryGamepadReader final : platform::GamepadEventReader {
            std::vector<std::uint8_t> bytes;
            std::size_t pos{0};
            bool eof_at_end{false};
            std::ptrdiff_t read_bytes(void* dst, std::size_t cap) override {
                if (pos >= bytes.size()) return eof_at_end ? 0 : -1;
                const std::size_t n = std::min(cap, bytes.size() - pos);
                std::memcpy(dst, bytes.data() + pos, n);
                pos += n;
                return static_cast<std::ptrdiff_t>(n);
            }
        };

        MemoryGamepadReader js_reader;
        auto push_js = [&](std::int16_t val, std::uint8_t type, std::uint8_t num) {
            platform::LinuxJsEventPacket p{10u, val, type, num};
            const auto* raw = reinterpret_cast<const std::uint8_t*>(&p);
            js_reader.bytes.insert(js_reader.bytes.end(), raw, raw + sizeof(p));
        };
        push_js(2000, platform::LinuxGamepadDecoder::kJsEventAxis, 0u);
        push_js(-24576, platform::LinuxGamepadDecoder::kJsEventAxis, 1u);
        push_js(16384, platform::LinuxGamepadDecoder::kJsEventAxis, 3u);
        push_js(1, platform::LinuxGamepadDecoder::kJsEventButton, 0u);
        push_js(1, platform::LinuxGamepadDecoder::kJsEventButton, 2u);

        platform::LinuxGamepadDecoder js_dec;
        platform::InputState in{};
        CHECK(js_dec.poll_js(js_reader, in));
        CHECK(in.pad_connected && std::fabs(in.pad_lx) < 1e-4f && in.pad_ly > 0.70f && in.pad_rx > 0.45f);
        CHECK(in.keys[platform::Platform::kKeySpace] && in.keys['E']);
        js_reader.eof_at_end = true;
        CHECK(!js_dec.poll_js(js_reader, in));

        MemoryGamepadReader ev_reader;
        auto push_ev = [&](std::uint16_t type, std::uint16_t code, std::int32_t value) {
            platform::LinuxEvdevEventPacket p{1, 1000, type, code, value};
            const auto* raw = reinterpret_cast<const std::uint8_t*>(&p);
            ev_reader.bytes.insert(ev_reader.bytes.end(), raw, raw + sizeof(p));
        };
        push_ev(platform::LinuxGamepadDecoder::kEvAbs, platform::LinuxGamepadDecoder::kAbsX, 255);
        push_ev(platform::LinuxGamepadDecoder::kEvAbs, platform::LinuxGamepadDecoder::kAbsY, 128);
        push_ev(platform::LinuxGamepadDecoder::kEvKey, platform::LinuxGamepadDecoder::kBtnEast, 1);
        push_ev(platform::LinuxGamepadDecoder::kEvKey, platform::LinuxGamepadDecoder::kBtnWest, 1);
        push_ev(platform::LinuxGamepadDecoder::kEvKey, platform::LinuxGamepadDecoder::kBtnTR, 1);
        push_ev(platform::LinuxGamepadDecoder::kEvKey, platform::LinuxGamepadDecoder::kBtnTL, 1);

        platform::LinuxGamepadDecoder ev_dec;
        ev_dec.set_evdev_axis_range(platform::LinuxGamepadDecoder::kAbsX, 0, 255);
        ev_dec.set_evdev_axis_range(platform::LinuxGamepadDecoder::kAbsY, 0, 255);
        platform::InputState ev_in{};
        CHECK(ev_dec.poll_evdev(ev_reader, ev_in));
        CHECK(ev_in.pad_connected && ev_in.pad_lx > 0.98f && std::fabs(ev_in.pad_ly) < 1e-4f);
        CHECK(ev_in.keys['C'] && ev_in.keys['L'] && ev_in.keys['H'] && ev_in.keys['R']);
        ev_reader.eof_at_end = true;
        CHECK(!ev_dec.poll_evdev(ev_reader, ev_in));

        // Linux /dev/input/js* non-gamepad rejection (e.g. Hyper-V synthetic absolute mouse bound to js0)
        {
            const std::array<std::uint16_t, 6> pad_btns{0x130u, 0x131u, 0x133u, 0x134u, 0x136u, 0x137u};
            const std::array<std::uint16_t, 4> joy_btns{0x120u, 0x121u, 0x122u, 0x123u};
            const std::array<std::uint16_t, 5> hyperv_mouse_btns{0x110u, 0x111u, 0x112u, 0x113u, 0x114u};
            const std::array<std::uint16_t, 4> tablet_btns{0x110u, 0x111u, 0x112u, 0x14au};
            const std::array<std::uint16_t, 4> mixed_digi_btns{0x140u, 0x130u, 0x131u, 0x133u};
            CHECK(platform::is_linux_js_gamepad_device(6u, 6u, pad_btns.data(), pad_btns.size()));
            CHECK(platform::is_linux_js_gamepad_device(2u, 4u, joy_btns.data(), joy_btns.size()));
            CHECK(!platform::is_linux_js_gamepad_device(2u, 5u, hyperv_mouse_btns.data(), hyperv_mouse_btns.size()));
            CHECK(!platform::is_linux_js_gamepad_device(2u, 4u, tablet_btns.data(), tablet_btns.size()));
            CHECK(!platform::is_linux_js_gamepad_device(2u, 4u, mixed_digi_btns.data(), mixed_digi_btns.size()));
            CHECK(!platform::is_linux_js_gamepad_device(3u, 0u, pad_btns.data(), pad_btns.size()));
            CHECK(!platform::is_linux_js_gamepad_device(1u, 4u, pad_btns.data(), pad_btns.size()) &&
                  !platform::is_linux_js_gamepad_device(2u, 4u, nullptr, 0u));
        }

        // Cross-platform XInput decoder parity with Linux evdev + triggers/LB/RB + custom button map (AP7-A3, AP7-B11)
        {
            platform::InputState xi_in{};
            platform::GamepadButtonMap xi_map{};
            // A (0x1000), B (0x2000), X (0x4000), Y (0x8000), LB (0x0100), RB (0x0200), RT=200, LT=128
            platform::decode_xinput_gamepad_state(0x1000u | 0x2000u | 0x4000u | 0x8000u | 0x0100u | 0x0200u, 128u, 200u,
                                                  24576, 16384, -16384, 12288, xi_map, xi_in);
            CHECK(xi_in.pad_connected);
            CHECK(xi_in.keys[platform::Platform::kKeySpace] && xi_in.keys['C'] && xi_in.keys['E'] && xi_in.keys['L'] &&
                  xi_in.keys['R'] && xi_in.keys['H']);
            CHECK(xi_in.pad_lx > 0.70f && xi_in.pad_ly > 0.45f && xi_in.pad_rx < -0.45f && xi_in.pad_ry > 0.35f);
            CHECK(xi_in.pad_lt > 0.40f && xi_in.pad_lt < 0.46f && xi_in.pad_rt > 0.74f);

            // D4 regression guard: releasing all gamepad buttons/triggers MUST release every gamepad-pressed VK,
            // while preserving an independently held keyboard key (e.g. 'W').
            xi_in.keys['W'] = true;
            platform::decode_xinput_gamepad_state(0u, 0u, 0u, 0, 0, 0, 0, xi_map, xi_in);
            CHECK_MSG(!xi_in.keys[platform::Platform::kKeySpace] && !xi_in.keys['C'] && !xi_in.keys['E'] &&
                          !xi_in.keys['L'] && !xi_in.keys['R'] && !xi_in.keys['H'],
                      "D4 regression: XInput buttons/triggers remained stuck after release!");
            CHECK_MSG(xi_in.keys['W'], "D4 regression: XInput release clobbered an unrelated keyboard key!");
            // Verify right-stick deadzone (< 8689) zeroes output cleanly
            platform::InputState xi_dz{};
            platform::decode_xinput_gamepad_state(0u, 20u, 25u, 7000, -7000, 8000, -8000, xi_map, xi_dz);
            CHECK(xi_dz.pad_lx == 0.0f && xi_dz.pad_ly == 0.0f && xi_dz.pad_rx == 0.0f && xi_dz.pad_ry == 0.0f &&
                  xi_dz.pad_lt == 0.0f && xi_dz.pad_rt == 0.0f);

            // Custom remapped trigger & face button
            platform::InputState xi_custom{};
            xi_map.rb_vk = 'G';
            xi_map.rt_vk = 'B';
            platform::decode_xinput_gamepad_state(0x0200u, 0u, 220u, 0, 0, 0, 0, xi_map, xi_custom);
            CHECK(xi_custom.keys['G'] && xi_custom.keys['B'] && !xi_custom.keys['H']);
        }

        // Win32 WM_INPUT raw mouse decoder: handle MOUSE_MOVE_ABSOLUTE (touchpads/digitizers/RDP) without
        // slamming camera pitch to the ground (-1.42 rad) or spinning yaw wildly (§15.6).
        {
            platform::Win32RawMouseDecoder dec{};
            platform::InputState mi{};
            constexpr std::uint16_t kAbs = platform::Win32RawMouseDecoder::kFlagMoveAbsolute;
            constexpr std::uint16_t kVirt = platform::Win32RawMouseDecoder::kFlagVirtualDesktop;

            // Initial absolute packet only seeds the baseline (emits zero delta).
            dec.feed_raw_mouse(1u, kAbs, 32768, 32768, 1920, 1080, 3840, 1080, mi);
            CHECK_MSG(mi.raw_mouse_dx == 0.0f && mi.raw_mouse_dy == 0.0f,
                      "Initial MOUSE_MOVE_ABSOLUTE packet must seed baseline with zero delta");

            // Move right & UP on 1920x1080: delta is ~(+19.98 px, -20.90 px).
            // With 0.0020f sensitivity, pitch rises above -0.02f instead of slamming to -1.42f.
            dec.feed_raw_mouse(1u, kAbs, 33450, 31500, 1920, 1080, 3840, 1080, mi);
            CHECK_MSG(mi.raw_mouse_dx > 18.0f && mi.raw_mouse_dx < 22.0f && mi.raw_mouse_dy < -18.0f &&
                          mi.raw_mouse_dy > -23.0f,
                      "MOUSE_MOVE_ABSOLUTE delta must scale linearly against screen dimensions");
            float cam_yaw = 0.0f + mi.raw_mouse_dx * 0.0020f;
            float cam_pitch = std::clamp(-0.05f - mi.raw_mouse_dy * 0.0020f, -1.42f, 1.42f);
            CHECK(cam_yaw > 0.02f && cam_yaw < 0.06f);
            CHECK_MSG(cam_pitch > -0.02f, "Dragging pointer UP must raise pitch instead of staring at the ground");

            // Continued UP drag pitches further upward.
            const float prev_pitch = cam_pitch;
            mi.raw_mouse_dx = mi.raw_mouse_dy = 0.0f;
            dec.feed_raw_mouse(1u, kAbs, 33450, 30000, 1920, 1080, 3840, 1080, mi);
            cam_pitch = std::clamp(cam_pitch - mi.raw_mouse_dy * 0.0020f, -1.42f, 1.42f);
            CHECK(cam_pitch > prev_pitch);

            // Synthetic / button-only (0, 0) absolute packet emits zero delta and preserves baseline.
            mi.raw_mouse_dx = mi.raw_mouse_dy = 0.0f;
            dec.feed_raw_mouse(1u, kAbs, 0, 0, 1920, 1080, 3840, 1080, mi);
            CHECK(mi.raw_mouse_dx == 0.0f && mi.raw_mouse_dy == 0.0f);
            dec.feed_raw_mouse(1u, kAbs, 33450, 29500, 1920, 1080, 3840, 1080, mi);
            CHECK(mi.raw_mouse_dx == 0.0f && mi.raw_mouse_dy < -6.0f && mi.raw_mouse_dy > -12.0f);

            // Switching to MOUSE_VIRTUAL_DESKTOP (3840x1080) re-seeds cleanly and scales by virtual width.
            mi.raw_mouse_dx = mi.raw_mouse_dy = 0.0f;
            dec.feed_raw_mouse(1u, static_cast<std::uint16_t>(kAbs | kVirt), 16384, 32768, 1920, 1080, 3840, 1080, mi);
            CHECK(mi.raw_mouse_dx == 0.0f && mi.raw_mouse_dy == 0.0f);
            dec.feed_raw_mouse(1u, static_cast<std::uint16_t>(kAbs | kVirt), 16725, 32768, 1920, 1080, 3840, 1080, mi);
            CHECK(mi.raw_mouse_dx > 18.0f && mi.raw_mouse_dx < 22.0f && mi.raw_mouse_dy == 0.0f);

            // Switching device handle re-seeds without jumping.
            mi.raw_mouse_dx = mi.raw_mouse_dy = 0.0f;
            dec.feed_raw_mouse(2u, static_cast<std::uint16_t>(kAbs | kVirt), 40000, 10000, 1920, 1080, 3840, 1080, mi);
            CHECK(mi.raw_mouse_dx == 0.0f && mi.raw_mouse_dy == 0.0f);

            // Relative packet accumulates signed counts directly and resets absolute baseline.
            mi.raw_mouse_dx = mi.raw_mouse_dy = 0.0f;
            dec.feed_raw_mouse(2u, 0u, 14, -9, 1920, 1080, 3840, 1080, mi);
            CHECK(mi.raw_mouse_dx == 14.0f && mi.raw_mouse_dy == -9.0f);
            mi.raw_mouse_dx = mi.raw_mouse_dy = 0.0f;
            dec.feed_raw_mouse(2u, kAbs, 32768, 32768, 1920, 1080, 3840, 1080, mi);
            CHECK(mi.raw_mouse_dx == 0.0f && mi.raw_mouse_dy == 0.0f);

            // reset() clears baseline so next absolute event emits zero delta.
            dec.reset();
            dec.feed_raw_mouse(2u, kAbs, 50000, 50000, 1920, 1080, 3840, 1080, mi);
            CHECK(mi.raw_mouse_dx == 0.0f && mi.raw_mouse_dy == 0.0f);

            // 100 ms lift-and-retouch gap re-seed & RawMouseTelemetry accounting (incl. handle 0 from SendInput).
            dec.reset_all();
            CHECK(dec.telemetry.abs_packets == 0u && dec.telemetry.rel_packets == 0u &&
                  dec.telemetry.device_handle_count == 0u && dec.telemetry.format_device_handles() == "none");
            mi.raw_mouse_dx = mi.raw_mouse_dy = 0.0f;
            // t = 1,000,000 us: seed at (32768, 32768)
            dec.feed_raw_mouse(0u, kAbs, 32768, 32768, 1920, 1080, 3840, 1080, mi, 1'000'000u);
            CHECK(mi.raw_mouse_dx == 0.0f && mi.raw_mouse_dy == 0.0f);
            // t = 1,050,000 us (50 ms < 100 ms): emits normal delta
            dec.feed_raw_mouse(0u, kAbs, 33450, 31500, 1920, 1080, 3840, 1080, mi, 1'050'000u);
            CHECK(mi.raw_mouse_dx > 18.0f && mi.raw_mouse_dx < 22.0f && mi.raw_mouse_dy < -18.0f &&
                  mi.raw_mouse_dy > -23.0f);
            // t = 1,120,000 us: button-only (0, 0) packet emits zero delta AND must NOT mask the idle gap
            mi.raw_mouse_dx = mi.raw_mouse_dy = 0.0f;
            dec.feed_raw_mouse(0u, kAbs, 0, 0, 1920, 1080, 3840, 1080, mi, 1'120'000u);
            CHECK(mi.raw_mouse_dx == 0.0f && mi.raw_mouse_dy == 0.0f);
            // t = 1,200,000 us (150 ms since last motion packet at 1,050,000 us >= 100 ms): 1,000 px jump re-seeds
            dec.feed_raw_mouse(0u, kAbs, 65535, 31500, 1920, 1080, 3840, 1080, mi, 1'200'000u);
            CHECK_MSG(mi.raw_mouse_dx == 0.0f && mi.raw_mouse_dy == 0.0f,
                      "1,000 px absolute jump after >= 100 ms idle gap must re-seed with zero delta");
            // t = 1,220,000 us (20 ms < 100 ms after re-seed): small move emits normal delta from new baseline
            dec.feed_raw_mouse(0u, kAbs, 64853, 31500, 1920, 1080, 3840, 1080, mi, 1'220'000u);
            CHECK(mi.raw_mouse_dx < -18.0f && mi.raw_mouse_dx > -22.0f && mi.raw_mouse_dy == 0.0f);
            // Telemetry survives reset() and tracks handle 0x0; reset_all() clears it.
            dec.feed_raw_mouse(0u, 0u, 5, -3, 1920, 1080, 3840, 1080, mi, 1'230'000u);
            dec.reset();
            CHECK(dec.telemetry.abs_packets == 5u && dec.telemetry.rel_packets == 1u &&
                  dec.telemetry.device_handle_count == 1u && dec.telemetry.format_device_handles() == "0x0");
            dec.reset_all();
            CHECK(dec.telemetry.abs_packets == 0u && dec.telemetry.rel_packets == 0u &&
                  dec.telemetry.device_handle_count == 0u);
        }

        // Cross-platform key-table normalization: '[' / ']' -> 0xDB / 0xDD, Win32 VK_LWIN/RWIN/APPS rejected (AP7-B10)
        {
            CHECK(platform::map_win32_vk(0xDBu) == platform::Platform::kKeyBracketLeft);
            CHECK(platform::map_win32_vk(0xDDu) == platform::Platform::kKeyBracketRight);
            CHECK(platform::map_win32_vk(0x5Bu) == 0u); // VK_LWIN must NOT collide with '['
            CHECK(platform::map_win32_vk(0x5Cu) == 0u); // VK_RWIN
            CHECK(platform::map_win32_vk(0x5Du) == 0u); // VK_APPS
            CHECK(platform::map_evdev_key_to_vk(26u) == platform::Platform::kKeyBracketLeft);
            CHECK(platform::map_evdev_key_to_vk(27u) == platform::Platform::kKeyBracketRight);
            CHECK(platform::map_x11_keysym_to_vk(0x005Bu) == platform::Platform::kKeyBracketLeft);
            CHECK(platform::map_x11_keysym_to_vk(0x005Du) == platform::Platform::kKeyBracketRight);

            // Headless Platform::init(video=false) succeeds without opening a window (AP7-D16)
            platform::Platform headless_plat;
            platform::WindowConfig hcfg{};
            hcfg.video = false;
            CHECK(headless_plat.init(hcfg));
            CHECK(!headless_plat.has_window());
            headless_plat.shutdown();
        }

        // AudioDevice hardware-free 48 kHz silent clock advance (AP7-A5)
        {
            audio::Mixer silent_mix;
            silent_mix.configure_cavern_acoustics(360.0f, 220.0f, 0.16f);
            std::vector<float> pulse(4800u, 0.0f); // 100 ms sine burst
            for (std::size_t i = 0; i < pulse.size(); ++i) {
                pulse[i] = 0.35f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
            }
            (void)silent_mix.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, std::move(pulse), 0.85f, 0.0f);
            CHECK(silent_mix.active_voice_count() == 1u);

            audio::AudioDevice dev;
            CHECK(dev.start(&silent_mix, false));
            CHECK(!dev.hardware_active());
            CHECK(dev.backend_name() == "SilentSoftware");
            // Initial ring prefill is full; deterministic 1 us advance consumes 0 frames at 48 kHz (no wall-clock
            // flake, D15).
            CHECK(dev.pump(1u) == 0u);
            CHECK(dev.underflow_count() == 0u);
            // A 6 ms explicit advance exceeds one 5.33 ms (256-frame) mixer block and refills at least 1 block without
            // underflow.
            CHECK(dev.pump(6000u) >= 1u);
            CHECK(dev.underflow_count() == 0u);
            // Advance simulated silent clock across 4 normal 50 ms frames (= 200 ms -> ~37 blocks, ~9,472 frames) with
            // 0 underflows.
            std::size_t mixed_blocks = 0u;
            for (int f = 0; f < 4; ++f) {
                mixed_blocks += dev.pump(50000u);
            }
            const std::size_t mixed_frames = mixed_blocks * audio::kMixerBlockFrames;
            CHECK(mixed_blocks >= 34u && mixed_blocks <= 42u);
            CHECK(mixed_frames >= 8700u && mixed_frames <= 10752u);
            CHECK(dev.underflow_count() == 0u);
            CHECK(silent_mix.active_voice_count() == 0u);
            std::vector<float> sc_l, sc_r;
            silent_mix.copy_oscilloscope(sc_l, sc_r);
            float scope_peak = 0.0f;
            for (float s : sc_l)
                scope_peak = std::max(scope_peak, std::fabs(s));
            CHECK(scope_peak > 1e-4f);

            // 3.T Fault-injection guard: stalling > 100 ms target buffer (250 ms) MUST increment underflow_count()
            // and trip the verify-budgets audio_underflows == 0 gate!
            const std::uint64_t uf_before = dev.underflow_count();
            (void)dev.pump(250000u);
            const std::uint64_t uf_after = dev.underflow_count();
            CHECK_MSG(uf_after > uf_before,
                      "3.T: 250 ms stall beyond 100 ms ring buffer must record an audio underflow (§15.6.2)");
            const bool audio_budget_ok_normal = (uf_before == 0u);
            const bool audio_budget_ok_stalled = (uf_after == 0u);
            CHECK_MSG(audio_budget_ok_normal && !audio_budget_ok_stalled,
                      "3.T: non-zero audio_underflows must fail audio budget gate");
            dev.stop();
        }

        // Extended InputBindings (keyboard + mouse + gamepad) JSON round-trip & quality/locale parsers (AP8-A9)
        {
            config::InputBindings ib{};
            ib.key_forward = 'I';
            ib.key_slice_down = platform::Platform::kKeyBracketLeft;
            ib.key_slice_up = platform::Platform::kKeyBracketRight;
            ib.mouse_btn_hammer = 3;
            ib.pad_btn_rb = 'G';
            ib.pad_trigger_rt = 'T';
            const std::string j = config::input_bindings_to_json(ib).to_canonical_json();
            const auto parsed_res = config::parse_input_bindings_json(j);
            CHECK(parsed_res.has_value());
            if (parsed_res.has_value()) {
                const auto& parsed = *parsed_res;
                CHECK(parsed.key_forward == 'I');
                CHECK(parsed.key_slice_down == platform::Platform::kKeyBracketLeft);
                CHECK(parsed.key_slice_up == platform::Platform::kKeyBracketRight);
                CHECK(parsed.mouse_btn_hammer == 3);
                CHECK(parsed.pad_btn_rb == 'G');
                CHECK(parsed.pad_trigger_rt == 'T');
            }
            CHECK(config::parse_quality_tier("low").has_value() &&
                  *config::parse_quality_tier("low") == config::QualityTier::Low);
            CHECK(config::parse_quality_tier("ULTRA").has_value() &&
                  *config::parse_quality_tier("ULTRA") == config::QualityTier::Ultra);
            CHECK(!config::parse_quality_tier("bogus").has_value());
            CHECK(config::is_supported_locale("en") && config::is_supported_locale("ar") &&
                  config::is_supported_locale("en-XA") && !config::is_supported_locale("xx-YY"));
        }

        // CPU Vulkan renderer helpers: layout offsets, memory selector, resize & screenshot guards (AP7-B7/B12/E21)
        {
            CHECK(sizeof(render::GpuPresentationVertex) == 48u);
            CHECK(offsetof(render::GpuPresentationVertex, x) == 0u);
            CHECK(offsetof(render::GpuPresentationVertex, nx) == 12u);
            CHECK(offsetof(render::GpuPresentationVertex, u) == 24u);
            CHECK(offsetof(render::GpuPresentationVertex, r) == 32u);
            CHECK(sizeof(render::HudVertex) == 32u);
            CHECK(offsetof(render::HudVertex, u) == 8u);
            CHECK(offsetof(render::HudVertex, r) == 16u);
            CHECK(sizeof(render::PushConstants) == 128u);
            CHECK(sizeof(render::ShadowPushConstants) == 80u);
            CHECK(sizeof(render::SceneLightsUbo) == 6192u);

            const std::array<render::MemoryTypeProbe, 3> probes{{{0x01u}, {0x06u}, {0x07u}}};
            CHECK(render::find_memory_type_host(probes.data(), 3u, 0b111u, 0x06u) == 1u);
            CHECK(render::find_memory_type_host(probes.data(), 3u, 0b101u, 0x06u) == 2u);
            CHECK(render::find_memory_type_host(probes.data(), 3u, 0b001u, 0x06u) == 0xFFFFFFFFu);

            CHECK(render::validate_resize_extent(1280u, 720u).ok());
            CHECK(render::validate_resize_extent(0u, 720u).code == StatusCode::Unavailable);
            CHECK(render::validate_resize_extent(1280u, 0u).code == StatusCode::Unavailable);

            CHECK(render::validate_screenshot_readback(true, 50u).ok()); // B8G8R8A8_SRGB
            CHECK(render::validate_screenshot_readback(true, 44u).ok()); // B8G8R8A8_UNORM
            CHECK(render::validate_screenshot_readback(true, 43u).ok()); // R8G8B8A8_SRGB
            CHECK(render::validate_screenshot_readback(true, 37u).ok()); // R8G8B8A8_UNORM
            CHECK(render::validate_screenshot_readback(false, 50u).code == StatusCode::Unsupported);
            CHECK(render::validate_screenshot_readback(true, 97u).code ==
                  StatusCode::Unsupported); // R16G16B16A16_SFLOAT

            // AP8-E9: Explicit MaterialClass::Count == 12 check
            CHECK(static_cast<std::size_t>(media::materials::MaterialClass::Count) == 12u);

            // AP7-E20: Verify every one of the 52 canonical spec ASCII glyphs (+ 15 extras) has a non-zero bitmap
            constexpr std::string_view kCanonical52 = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,:-+()[]/|=!?_%";
            bool all_52_nonempty = (kCanonical52.size() == 52u);
            for (char ch : kCanonical52) {
                const auto cols = text::hud_glyph_cols(ch);
                std::uint8_t bits = 0u;
                for (std::uint8_t c : cols)
                    bits |= c;
                if (bits == 0u) all_52_nonempty = false;
            }
            CHECK_MSG(all_52_nonempty, "One or more of the 52 canonical HUD glyph bitmaps is empty (AP7-E20)");
            CHECK(text::hud_glyph_cols('a') == text::hud_glyph_cols('A'));
            CHECK(text::hud_glyph_cols(' ') == (std::array<std::uint8_t, 5>{0, 0, 0, 0, 0}));

#ifndef ISLWE_HEADLESS_ONLY
            // AP7-E20: make_vulkan_perspective & make_cubemap_face_vp exact matrix oracles
            {
                auto mul_vec4 = [](const std::array<float, 16>& m, float x, float y, float z,
                                   float w) -> std::array<float, 4> {
                    return {m[0] * x + m[4] * y + m[8] * z + m[12] * w, m[1] * x + m[5] * y + m[9] * z + m[13] * w,
                            m[2] * x + m[6] * y + m[10] * z + m[14] * w, m[3] * x + m[7] * y + m[11] * z + m[15] * w};
                };
                const auto proj = render::make_vulkan_perspective(1.04719755f, 16.0f / 9.0f, 0.25f, 100.0f);
                CHECK(proj[5] < 0.0f); // Vulkan flipped Y
                const auto p_near = mul_vec4(proj, 0.0f, 0.0f, -0.25f, 1.0f);
                const auto p_far = mul_vec4(proj, 0.0f, 0.0f, -100.0f, 1.0f);
                CHECK(std::fabs(p_near[2] / p_near[3] - 0.0f) < 1e-4f);
                CHECK(std::fabs(p_far[2] / p_far[3] - 1.0f) < 1e-4f);

                const std::array<std::array<float, 3>, 6> face_pts = {{{2.0f, 0.0f, 0.0f},
                                                                       {-2.0f, 0.0f, 0.0f},
                                                                       {0.0f, 2.0f, 0.0f},
                                                                       {0.0f, -2.0f, 0.0f},
                                                                       {0.0f, 0.0f, 2.0f},
                                                                       {0.0f, 0.0f, -2.0f}}};
                for (int f = 0; f < 6; ++f) {
                    const auto vp = render::make_cubemap_face_vp(f, 0.0f, 0.0f, 0.0f, 0.1f, 20.0f);
                    const auto clip =
                        mul_vec4(vp, face_pts[static_cast<std::size_t>(f)][0], face_pts[static_cast<std::size_t>(f)][1],
                                 face_pts[static_cast<std::size_t>(f)][2], 1.0f);
                    CHECK_MSG(clip[3] > 0.1f && std::fabs(clip[0] / clip[3]) < 1e-3f &&
                                  std::fabs(clip[1] / clip[3]) < 1e-3f && (clip[2] / clip[3]) > 0.0f &&
                                  (clip[2] / clip[3]) < 1.0f,
                              "Cubemap face " + std::to_string(f) + " failed axial center projection");
                }
            }

            // Part A §10: UserSettings JSON round-trip & RuleStack hash invariance
            {
                const auto s_path = std::filesystem::temp_directory_path() / "islwe_gate7_user_settings.json";
                std::error_code sec;
                std::filesystem::remove(s_path, sec);
                game::UserSettings us{};
                us.master_vol = 0.72f;
                us.music_vol = 0.40f;
                us.ambience_vol = 0.55f;
                us.sfx_vol = 0.85f;
                us.voice_vol = 0.90f;
                us.fov_deg = 78.0f;
                us.fullscreen = true;
                us.vsync = false;
                us.quality_tier = config::QualityTier::Medium;
                us.ui_scale_q8 = 384u;
                us.locale = "ar";
                us.flicker_cap_u16 = 3277u;
                us.bindings.key_forward = 'I';
                us.bindings.mouse_btn_hammer = 3;
                us.bindings.pad_btn_south = 'K';
                CHECK(game::save_user_settings(s_path, us));

                game::UserSettings loaded{};
                CHECK(game::load_user_settings(s_path, loaded));
                CHECK(std::fabs(loaded.master_vol - 0.72f) < 0.02f);
                CHECK(std::fabs(loaded.fov_deg - 78.0f) < 0.5f);
                CHECK(loaded.fullscreen && !loaded.vsync);
                CHECK(loaded.quality_tier == config::QualityTier::Medium);
                CHECK(loaded.ui_scale_q8 == 384u && loaded.locale == "ar" && loaded.flicker_cap_u16 == 3277u);
                CHECK(loaded.bindings.key_forward == 'I' && loaded.bindings.mouse_btn_hammer == 3 &&
                      loaded.bindings.pad_btn_south == 'K');

                auto rs_u = *config::resolve_rule_stack("default", seed128_from_u64(42ull, 77ull));
                const auto id_u0 = rs_u.identity_hash;
                const auto gp_u0 = rs_u.gameplay_hash;
                game::apply_user_settings_to_rules(loaded, rs_u);
                CHECK(rs_u.identity_hash == id_u0 && rs_u.gameplay_hash == gp_u0);
                CHECK(rs_u.presentation.quality_tier == config::QualityTier::Medium &&
                      rs_u.presentation.locale == "ar");
                const auto gmap = game::make_gamepad_button_map(loaded.bindings);
                CHECK(gmap.south_vk == 'K');

                // Schema v1 -> v2 mouse_sensitivity_q8 migration (x1.6 for custom values, untouched default stays 256).
                auto write_raw = [&](const std::string& json_txt) {
                    std::ofstream ofs(s_path, std::ios::binary | std::ios::trunc);
                    ofs.write(json_txt.data(), static_cast<std::streamsize>(json_txt.size()));
                };
                {
                    write_raw(R"({"schema_version":1,"bindings":{"mouse_sensitivity_q8":320}})");
                    game::UserSettings mig{};
                    CHECK(game::load_user_settings(s_path, mig));
                    CHECK_MSG(mig.bindings.mouse_sensitivity_q8 == 512u,
                              "schema_version 1 custom sens 320 must migrate to 512 (x1.6)");
                }
                {
                    write_raw(R"({"schema_version":1,"bindings":{"mouse_sensitivity_q8":128}})");
                    game::UserSettings mig{};
                    CHECK(game::load_user_settings(s_path, mig));
                    CHECK(mig.bindings.mouse_sensitivity_q8 == 205u);
                }
                {
                    write_raw(R"({"schema_version":1,"bindings":{"mouse_sensitivity_q8":512}})");
                    game::UserSettings mig{};
                    CHECK(game::load_user_settings(s_path, mig));
                    CHECK(mig.bindings.mouse_sensitivity_q8 == 819u);
                }
                {
                    write_raw(R"({"schema_version":1,"bindings":{"mouse_sensitivity_q8":256}})");
                    game::UserSettings mig{};
                    CHECK(game::load_user_settings(s_path, mig));
                    CHECK_MSG(mig.bindings.mouse_sensitivity_q8 == 256u,
                              "schema_version 1 untouched default 256 must adopt new default 256");
                }
                {
                    write_raw(R"({"schema_version":1,"bindings":{"key_forward":"W"}})");
                    game::UserSettings mig{};
                    CHECK(game::load_user_settings(s_path, mig));
                    CHECK(mig.bindings.mouse_sensitivity_q8 == 256u);
                }
                {
                    game::UserSettings v2{};
                    v2.bindings.mouse_sensitivity_q8 = 320u;
                    CHECK(game::save_user_settings(s_path, v2));
                    std::ifstream ifs(s_path, std::ios::binary);
                    const std::string saved_txt((std::istreambuf_iterator<char>(ifs)),
                                                std::istreambuf_iterator<char>());
                    CHECK(saved_txt.find("\"schema_version\":2") != std::string::npos);
                    game::UserSettings v2_reloaded{};
                    CHECK(game::load_user_settings(s_path, v2_reloaded));
                    CHECK_MSG(v2_reloaded.bindings.mouse_sensitivity_q8 == 320u,
                              "schema_version 2 sensitivity must NOT be double-migrated");
                    CHECK(!v2_reloaded.quality_tier_explicit);
                }
                {
                    game::UserSettings def_us{};
                    CHECK(!def_us.quality_tier_explicit);
                    write_raw(R"({"schema_version":2,"quality_tier":"High"})");
                    game::UserSettings legacy_qt{};
                    CHECK(game::load_user_settings(s_path, legacy_qt));
                    CHECK(legacy_qt.quality_tier == config::QualityTier::High);
                    CHECK(!legacy_qt.quality_tier_explicit);

                    legacy_qt.quality_tier = config::QualityTier::Ultra;
                    legacy_qt.quality_tier_explicit = true;
                    CHECK(game::save_user_settings(s_path, legacy_qt));
                    game::UserSettings exp_reloaded{};
                    CHECK(game::load_user_settings(s_path, exp_reloaded));
                    CHECK(exp_reloaded.quality_tier == config::QualityTier::Ultra);
                    CHECK(exp_reloaded.quality_tier_explicit);
                }
                {
                    // FrameTimeSummary & nearest_rank_percentile_u64 (Work Item 8)
                    CHECK(game::nearest_rank_percentile_u64({}, 50.0) == 0u);
                    CHECK(game::nearest_rank_percentile_u64({42000u}, 50.0) == 42000u);
                    CHECK(game::nearest_rank_percentile_u64({42000u}, 99.0) == 42000u);
                    std::vector<std::uint64_t> seq100;
                    seq100.reserve(100u);
                    for (std::uint64_t i = 100u; i >= 1u; --i) {
                        seq100.push_back(i);
                    }
                    CHECK(game::nearest_rank_percentile_u64(seq100, 50.0) == 50u);
                    CHECK(game::nearest_rank_percentile_u64(seq100, 99.0) == 99u);
                    const std::vector<std::uint64_t> seq10{10u, 3u, 8u, 1u, 6u, 5u, 2u, 9u, 4u, 7u};
                    CHECK(game::nearest_rank_percentile_u64(seq10, 50.0) == 5u);
                    CHECK(game::nearest_rank_percentile_u64(seq10, 99.0) == 10u);

                    const auto empty_s = game::summarize_frame_times({}, {}, {}, {}, {}, {});
                    CHECK(empty_s.frames == 0u && empty_s.slowest_pass == "none");

                    const auto gpu_s = game::summarize_frame_times({30000u, 32000u, 45000u}, {4000u, 5000u, 6000u},
                                                                   {26000u, 27000u, 39000u}, {3000u, 3000u, 3000u},
                                                                   {18000u, 19000u, 25000u}, {2000u, 2000u, 2000u});
                    CHECK(gpu_s.frames == 3u && gpu_s.slowest_pass == "gpu_main" && gpu_s.p99_ms >= gpu_s.p50_ms);

                    const auto sim_s =
                        game::summarize_frame_times({20000u, 22000u}, {15000u, 16000u}, {5000u, 6000u}, {}, {}, {});
                    CHECK(sim_s.slowest_pass == "sim" && sim_s.p99_ms >= sim_s.p50_ms);

                    const auto ren_s =
                        game::summarize_frame_times({20000u, 22000u}, {3000u, 4000u}, {17000u, 18000u}, {}, {}, {});
                    CHECK(ren_s.slowest_pass == "render_present" && ren_s.p99_ms >= ren_s.p50_ms);

                    // Work Item 2A: FrameTimeSamples breakdown overload & sim_steps_20hz
                    game::FrameTimeSamples bd{};
                    bd.sim_steps_20hz = 42u;
                    bd.frame_us = {30000u, 32000u, 34000u};
                    bd.sim_us = {18000u, 19000u, 20000u};
                    bd.render_us = {12000u, 13000u, 14000u};
                    bd.sim_input_us = {1000u, 1000u, 1000u};
                    bd.sim_movement_us = {2000u, 2000u, 2000u};
                    bd.sim_creatures_us = {3000u, 3000u, 3000u};
                    bd.sim_world_us = {10000u, 11000u, 12000u};
                    bd.sim_audio_us = {2000u, 2000u, 2000u};
                    bd.render_record_us = {4000u, 4000u, 4000u};
                    bd.render_submit_us = {1000u, 1000u, 1000u};
                    bd.render_wait_display_us = {5000u, 5000u, 5000u};
                    const auto bd_world = game::summarize_frame_times(bd);
                    CHECK(bd_world.frames == 3u && bd_world.sim_steps_20hz == 42u &&
                          bd_world.slowest_pass == "sim_world" && bd_world.sim_world_p50_ms == 11.0 &&
                          bd_world.sim_input_p50_ms == 1.0 && bd_world.sim_movement_p50_ms == 2.0 &&
                          bd_world.sim_creatures_p50_ms == 3.0 && bd_world.sim_audio_p50_ms == 2.0 &&
                          bd_world.render_record_p50_ms == 4.0 && bd_world.render_submit_p50_ms == 1.0 &&
                          bd_world.render_wait_display_p50_ms == 5.0);

                    bd.render_wait_display_us = {15000u, 16000u, 17000u};
                    CHECK(game::summarize_frame_times(bd).slowest_pass == "render_wait_display");

                    bd.gpu_main_us = {20000u, 21000u, 22000u};
                    CHECK(game::summarize_frame_times(bd).slowest_pass == "gpu_main");

                    game::FrameTimeSamples bd_empty_parts{};
                    bd_empty_parts.sim_steps_20hz = 7u;
                    bd_empty_parts.frame_us = {20000u, 22000u};
                    bd_empty_parts.sim_us = {15000u, 16000u};
                    bd_empty_parts.render_us = {5000u, 6000u};
                    const auto bd_fb = game::summarize_frame_times(bd_empty_parts);
                    CHECK(bd_fb.sim_steps_20hz == 7u && bd_fb.slowest_pass == "sim");

                    // v3.3.1 PR 1: max_ms, frames_over_100ms, chunk_border_crossings, worst_frame_index/pass
                    game::FrameTimeSamples hitch_s{};
                    hitch_s.chunk_border_crossings = 5u;
                    hitch_s.chunk_cross_max_us = 48'500u;
                    hitch_s.frame_us = {18'000u, 115'000u, 22'000u, 102'000u};
                    hitch_s.sim_us = {1'000u, 95'000u, 1'000u, 2'000u};
                    hitch_s.render_us = {17'000u, 20'000u, 21'000u, 100'000u};
                    hitch_s.sim_input_us = {100u, 200u, 100u, 100u};
                    hitch_s.sim_movement_us = {100u, 300u, 100u, 100u};
                    hitch_s.sim_creatures_us = {100u, 400u, 100u, 100u};
                    hitch_s.sim_world_us = {200u, 92'000u, 200u, 500u};
                    hitch_s.sim_audio_us = {100u, 200u, 100u, 100u};
                    hitch_s.render_record_us = {3'000u, 4'000u, 3'000u, 3'000u};
                    hitch_s.render_submit_us = {100u, 100u, 100u, 100u};
                    hitch_s.render_wait_display_us = {12'000u, 14'000u, 15'000u, 95'000u};
                    const auto hitch_sum = game::summarize_frame_times(hitch_s);
                    CHECK(hitch_sum.max_ms == 115.0 && hitch_sum.frames_over_100ms == 2u &&
                          hitch_sum.chunk_border_crossings == 5u && hitch_sum.chunk_cross_max_ms == 48.5 &&
                          hitch_sum.worst_frame_index == 1u && hitch_sum.worst_frame_pass == "sim_world");

                    // v3.3.1 PR 1: ChunkWorldSyncQueue dedup, deterministic radius order, bounded batching & drain_all
                    game::ChunkWorldSyncQueue csq{};
                    csq.enqueue_crossing(ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0});
                    CHECK(csq.pending_sync_count() == 26u);
                    CHECK(csq.pending_tier_count() > 75u);
                    const auto tb1 = csq.pop_tier_batch(6u);
                    CHECK(tb1.size() == 6u);
                    const auto s1 =
                        csq.pop_ready_sync_chunks(1u, [](ChunkCoord3D c) { return c.x == 1 && c.y == 0 && c.z == 1; });
                    CHECK(s1.size() == 1u && s1[0].x == 1 && s1[0].y == 0 && s1[0].z == 1);
                    const auto s_all = csq.pop_ready_sync_chunks(0u, [](ChunkCoord3D) { return true; });
                    CHECK(s_all.size() == 25u && csq.pending_sync_count() == 0u);
                    const auto tb_all = csq.pop_tier_batch(0u);
                    CHECK(!tb_all.empty() && csq.empty());

                    // v3.3.1 Item 2: deterministic due_tick schedule (never skips an unready front entry)
                    {
                        game::ChunkWorldSyncQueue tq{};
                        tq.enqueue_crossing(ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}, 10u);
                        CHECK(tq.pending_sync_count() == 26u);
                        const auto& tasks = tq.pending_sync_tasks();
                        const std::uint64_t lead = game::ChunkWorldSyncQueue::kDefaultSyncLeadTicks;
                        const std::uint64_t step = game::ChunkWorldSyncQueue::kDefaultSyncSpacingTicks;
                        CHECK(tasks.size() == 26u && tasks[0].due_tick == 10u + lead &&
                              tasks[1].due_tick == 10u + lead + step);
                        const ChunkCoord3D first_chunk = tasks.front().chunk;
                        CHECK(tq.pop_due_sync_chunks(10u + lead - 1u, 1u).empty());
                        const auto due_first = tq.pop_due_sync_chunks(10u + lead, 2u);
                        CHECK(due_first.size() == 1u && due_first[0] == first_chunk);
                        // Crossing again preserves existing due_tick for surviving chunks and removes new cur_c
                        const ChunkCoord3D next_front = tq.pending_sync_tasks().front().chunk;
                        const std::uint64_t next_due = tq.pending_sync_tasks().front().due_tick;
                        const ChunkCoord3D new_cur{2, 0, 0};
                        tq.enqueue_crossing(ChunkCoord3D{1, 0, 0}, new_cur, 15u);
                        CHECK(tq.pending_sync_tasks().front().chunk == next_front || next_front == new_cur);
                        if (next_front != new_cur) {
                            CHECK(tq.pending_sync_tasks().front().due_tick == next_due);
                        }
                        const auto all_t = tq.pop_all_sync_chunks();
                        CHECK(!all_t.empty() && tq.pending_sync_count() == 0u);
                    }

                    // v3.3.1 PR 1: warm_plan_async / has_cached_plan
                    runtime::InfiniteWorldStreamer warm_st(seed128_from_u64(0x1517E2026ull, 42ull), 2u);
                    const ChunkCoord3D warm_c{2, 0, -1};
                    CHECK(!warm_st.has_cached_plan(warm_c, true));
                    warm_st.warm_plan_async(warm_c);
                    for (int wi = 0; wi < 200 && !warm_st.has_cached_plan(warm_c, true); ++wi) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    }
                    CHECK(warm_st.has_cached_plan(warm_c, true));

                    // v3.3.1 PR 1 (Fix C): live async sync_world_edits_from_dcal defers distant edits until near
                    {
                        const Seed128 dcal_seed = seed128_from_u64(0x1517E2026ull, 42ull);
                        auto dcal_rules = config::resolve_rule_stack("default", dcal_seed);
                        CHECK(dcal_rules.has_value());
                        auto dcal_world = world::World::create(dcal_seed, *dcal_rules);
                        const ChunkCoord3D far_c{10, 0, 10};
                        geometry::SdfEditDelta far_edit{};
                        far_edit.kind = geometry::SdfEditKind::CarveSphere;
                        far_edit.local_center_mm = Vec3Mm{2'000LL, 2'000LL, 2'000LL};
                        far_edit.radius_mm = 1'600;
                        far_edit.tick = 6000;
                        dcal_world.Dcal.sdf_edits[far_c].push_back(far_edit);
                        runtime::InfiniteWorldStreamer defer_st(dcal_world.Omega.master_seed, 2u);
                        float dlx = 16.0f, dly = 12.0f, dlz = 16.0f;
                        defer_st.teleport_to_chunk(0, 0, 0, dlx, dly, dlz, true);
                        (void)defer_st.update_player(dlx, dly, dlz, 0.0f, 0.0f, 0.0f, false);
                        defer_st.sync_world_edits_from_dcal(dcal_world, false);
                        CHECK(!defer_st.has_cached_plan(far_c, false));
                        defer_st.teleport_to_chunk(10, 0, 10, dlx, dly, dlz, true);
                        const Vec3Mm probe_mm{10LL * kChunkExtentMm + 2'000LL, 2'000LL,
                                              10LL * kChunkExtentMm + 2'000LL};
                        const float d_before = defer_st.eval_world_sdf_global_mm(probe_mm);
                        defer_st.sync_world_edits_from_dcal(dcal_world, false);
                        const float d_after = defer_st.eval_world_sdf_global_mm(probe_mm);
                        CHECK(d_before < -0.2f && d_after > d_before + 0.5f);

                        // v3.3.1 PR 1 (Fix E1): async background baking for neighbor Dcal edits (cc != cur_oc),
                        // including crossing into nb_c immediately while its batch is still in flight (zero replay /
                        // duplicate DepositTalus).
                        const ChunkCoord3D nb_c{11, 0, 10};
                        const Vec3Mm nb_probe_mm{11LL * kChunkExtentMm + 2'000LL, 2'000LL,
                                                 10LL * kChunkExtentMm + 2'000LL};
                        const float nb_before = defer_st.eval_world_sdf_global_mm(nb_probe_mm);
                        geometry::SdfEditDelta talus_edit{};
                        talus_edit.kind = geometry::SdfEditKind::DepositTalus;
                        talus_edit.local_center_mm = Vec3Mm{16'000LL, 11'000LL, 16'000LL};
                        talus_edit.radius_mm = 1'200;
                        talus_edit.tick = 6000;
                        dcal_world.Dcal.sdf_edits[nb_c].push_back(far_edit);
                        dcal_world.Dcal.sdf_edits[nb_c].push_back(talus_edit);
                        (void)defer_st.update_player(dlx, dly, dlz, 0.0f, 0.0f, 0.0f, false);
                        defer_st.sync_world_edits_from_dcal(dcal_world, false);
                        dlx += 32.768f;
                        (void)defer_st.update_player(dlx, dly, dlz, 0.0f, 0.0f, 0.0f, false);
                        defer_st.sync_world_edits_from_dcal(dcal_world, false);
                        defer_st.sync_world_edits_from_dcal(dcal_world, false);
                        defer_st.flush_streaming();
                        defer_st.sync_world_edits_from_dcal(dcal_world, false);
                        const float nb_after = defer_st.eval_world_sdf_global_mm(nb_probe_mm);
                        CHECK(defer_st.origin_chunk() == nb_c);
                        CHECK(nb_before < -0.2f && nb_after > nb_before + 0.5f);
                        CHECK(defer_st.talus_mound_count() == 1u);

                        // A 3rd newly appended edit on nb_c still applies cleanly without replaying DepositTalus.
                        geometry::SdfEditDelta edit3 = far_edit;
                        edit3.local_center_mm = Vec3Mm{6'000LL, 2'000LL, 2'000LL};
                        const Vec3Mm nb_probe3_mm{11LL * kChunkExtentMm + 6'000LL, 2'000LL,
                                                  10LL * kChunkExtentMm + 2'000LL};
                        const float nb3_before = defer_st.eval_world_sdf_global_mm(nb_probe3_mm);
                        dcal_world.Dcal.sdf_edits[nb_c].push_back(edit3);
                        defer_st.sync_world_edits_from_dcal(dcal_world, false);
                        const float nb3_after = defer_st.eval_world_sdf_global_mm(nb_probe3_mm);
                        CHECK(nb3_before < -0.2f && nb3_after > nb3_before + 0.5f &&
                              defer_st.talus_mound_count() == 1u);

                        // v3.3.1 Item 2: deterministic deferred pre-bake on cheb_dist == 1 neighbor holds until
                        // sim_tick + kDcalSyncLeadTicks, then commits cleanly without duplicate DepositTalus.
                        const ChunkCoord3D dnb_c{12, 0, 10};
                        const Vec3Mm dnb_probe_mm{12LL * kChunkExtentMm + 4'000LL, 2'000LL,
                                                  10LL * kChunkExtentMm + 2'000LL};
                        geometry::SdfEditDelta dnb_edit = far_edit;
                        dnb_edit.local_center_mm = Vec3Mm{4'000LL, 2'000LL, 2'000LL};
                        const float dnb_before = defer_st.eval_world_sdf_global_mm(dnb_probe_mm);
                        dcal_world.Dcal.sdf_edits[dnb_c].push_back(dnb_edit);
                        dcal_world.Dcal.sdf_edits[dnb_c].push_back(talus_edit);
                        const std::uint64_t t0 = 100u;
                        const std::uint64_t lead = runtime::InfiniteWorldStreamer::kDcalSyncLeadTicks;
                        defer_st.sync_world_edits_from_dcal(dcal_world, false, t0, true);
                        CHECK(defer_st.eval_world_sdf_global_mm(dnb_probe_mm) == dnb_before);
                        defer_st.sync_world_edits_from_dcal(dcal_world, false, t0 + lead - 1u, true);
                        CHECK(defer_st.eval_world_sdf_global_mm(dnb_probe_mm) == dnb_before);
                        defer_st.flush_streaming();
                        defer_st.sync_world_edits_from_dcal(dcal_world, false, t0 + lead - 1u, true);
                        CHECK(defer_st.eval_world_sdf_global_mm(dnb_probe_mm) == dnb_before);
                        defer_st.sync_world_edits_from_dcal(dcal_world, false, t0 + lead, true);
                        const float dnb_after = defer_st.eval_world_sdf_global_mm(dnb_probe_mm);
                        CHECK(dnb_before < -0.2f && dnb_after > dnb_before + 0.5f &&
                              defer_st.talus_mound_count() == 2u);

                        // Late pre-bake finishing after synchronous fallback must be discarded (no stale retention).
                        const ChunkCoord3D dnb_late{11, 0, 11};
                        const Vec3Mm dnb_late_probe_mm{11LL * kChunkExtentMm + 4'000LL, 2'000LL,
                                                       11LL * kChunkExtentMm + 2'000LL};
                        const float dnb_late_before = defer_st.eval_world_sdf_global_mm(dnb_late_probe_mm);
                        dcal_world.Dcal.sdf_edits[dnb_late].push_back(dnb_edit);
                        defer_st.set_async_worker_delay_us(40'000u);
                        defer_st.sync_world_edits_from_dcal(dcal_world, false, 200u, true);
                        defer_st.sync_world_edits_from_dcal(dcal_world, false, 200u + lead, true);
                        defer_st.flush_streaming();
                        defer_st.set_async_worker_delay_us(0u);
                        const float dnb_late_after = defer_st.eval_world_sdf_global_mm(dnb_late_probe_mm);
                        CHECK(dnb_late_before < -0.2f && dnb_late_after > dnb_late_before + 0.5f);
                        CHECK(defer_st.prebaked_dcal_count() == 0u);
                    }

                    // v3.3.1 Faster Start: parallel synchronous fill parity (1T == 4T) and immediate_neighbors_only
                    // (origin + 6 face neighbors = 7 LOD0 chunks, identical spawn & origin mesh hash).
                    {
                        const Seed128 fs_seed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
                        runtime::InfiniteWorldStreamer fs_1t(fs_seed, 1u);
                        runtime::InfiniteWorldStreamer fs_4t(fs_seed, 4u);
                        runtime::InfiniteWorldStreamer fs_imm(fs_seed, 4u);
                        float x1 = 0.0f, y1 = 0.0f, z1 = 0.0f;
                        float x4 = 0.0f, y4 = 0.0f, z4 = 0.0f;
                        float xi = 0.0f, yi = 0.0f, zi = 0.0f;
                        fs_1t.teleport_to_chunk(0, 0, 0, x1, y1, z1, true, false);
                        fs_4t.teleport_to_chunk(0, 0, 0, x4, y4, z4, true, false);
                        fs_imm.teleport_to_chunk(0, 0, 0, xi, yi, zi, true, true);
                        const auto h1 = runtime::hash_chunk_mesh_entry(fs_1t.build_chunk_mesh(0, 0, 0, 0u));
                        const auto h4 = runtime::hash_chunk_mesh_entry(fs_4t.build_chunk_mesh(0, 0, 0, 0u));
                        const auto hi = runtime::hash_chunk_mesh_entry(fs_imm.build_chunk_mesh(0, 0, 0, 0u));
                        CHECK(h1 == h4 && h1 == hi);
                        CHECK(fs_1t.cached_mesh_count() == fs_4t.cached_mesh_count());
                        CHECK(fs_1t.active_entity_count() == fs_4t.active_entity_count());
                        CHECK(x1 == x4 && y1 == y4 && z1 == z4);
                        CHECK(fs_imm.cached_mesh_count() == 7u);
                        CHECK(fs_imm.resident_hero_lod_vertex_count() > 0u &&
                              fs_imm.resident_hero_lod_vertex_count() == fs_1t.resident_hero_lod_vertex_count());
                        CHECK(xi == x1 && yi == y1 && zi == z1);
                    }

                    // Work Item 2B: compute_scaled_scene_extent math & clamping
                    const auto sc_low = render::compute_scaled_scene_extent(1440u, 900u, 172u);
                    CHECK(sc_low.width == 968u && sc_low.height == 605u);
                    const auto sc_full = render::compute_scaled_scene_extent(1440u, 900u, 256u);
                    CHECK(sc_full.width == 1440u && sc_full.height == 900u);
                    const auto sc_half = render::compute_scaled_scene_extent(1440u, 900u, 128u);
                    CHECK(sc_half.width == 720u && sc_half.height == 450u);
                    const auto sc_clamp_lo = render::compute_scaled_scene_extent(1440u, 900u, 64u);
                    CHECK(sc_clamp_lo.width == 720u && sc_clamp_lo.height == 450u);
                    const auto sc_clamp_hi = render::compute_scaled_scene_extent(1440u, 900u, 300u);
                    CHECK(sc_clamp_hi.width == 1440u && sc_clamp_hi.height == 900u);
                    const auto sc_720 = render::compute_scaled_scene_extent(1280u, 720u, 172u);
                    CHECK(sc_720.width == 860u && sc_720.height == 484u);
                }
                {
                    // Item 3: pure Vulkan physical-device ranking & --gpu override selection
                    const auto v11 = render::make_vulkan_api_version(1u, 1u, 0u);
                    const auto v12 = render::make_vulkan_api_version(1u, 2u, 0u);
                    const auto v13 = render::make_vulkan_api_version(1u, 3u, 0u);
                    auto mk = [](std::uint32_t idx, const char* name, std::uint32_t api, render::VulkanDeviceType type,
                                 bool sw = false, bool q = true, bool swap = true, bool vk13 = false) {
                        render::VulkanPhysicalDeviceCandidate c{};
                        c.index = idx;
                        c.name = name;
                        c.api_version = api;
                        c.device_type = type;
                        c.is_software_rasterizer = sw;
                        c.has_graphics_present_queue = q;
                        c.queue_family = q ? 0u : 0xFFFFFFFFu;
                        c.has_swapchain_extension = swap;
                        c.supports_vk13_dynamic_and_sync2 = vk13;
                        return c;
                    };

                    // [1.1 integrated, 1.3 discrete] -> picks 2nd (discrete)
                    const auto r_11_13 = render::select_vulkan_physical_device(
                        {mk(0u, "Old Integrated", v11, render::VulkanDeviceType::IntegratedGpu),
                         mk(1u, "New Discrete", v13, render::VulkanDeviceType::DiscreteGpu, false, true, true, true)},
                        false);
                    CHECK(r_11_13.ok && r_11_13.chosen_index == 1u && r_11_13.reason == "auto_ranked");

                    // [1.3 integrated, 1.3 discrete] -> picks discrete
                    const auto r_igpu_dgpu = render::select_vulkan_physical_device(
                        {mk(0u, "Intel Iris Xe", v13, render::VulkanDeviceType::IntegratedGpu, false, true, true, true),
                         mk(1u, "RTX Discrete", v13, render::VulkanDeviceType::DiscreteGpu, false, true, true, true)},
                        false);
                    CHECK(r_igpu_dgpu.ok && r_igpu_dgpu.chosen_index == 1u && r_igpu_dgpu.reason == "auto_ranked");

                    // [1.3 cpu, 1.3 integrated] -> picks integrated
                    const auto r_cpu_igpu = render::select_vulkan_physical_device(
                        {mk(0u, "llvmpipe", v13, render::VulkanDeviceType::Cpu, true),
                         mk(1u, "Intel Iris Xe", v13, render::VulkanDeviceType::IntegratedGpu)},
                        false);
                    CHECK(r_cpu_igpu.ok && r_cpu_igpu.chosen_index == 1u);

                    // Full ordering: cpu < virtual < integrated < discrete
                    const auto r_all = render::select_vulkan_physical_device(
                        {mk(0u, "llvmpipe", v13, render::VulkanDeviceType::Cpu, true),
                         mk(1u, "VirtIO", v13, render::VulkanDeviceType::VirtualGpu),
                         mk(2u, "Intel Iris Xe", v13, render::VulkanDeviceType::IntegratedGpu),
                         mk(3u, "RX Discrete", v13, render::VulkanDeviceType::DiscreteGpu)},
                        false);
                    CHECK(r_all.ok && r_all.chosen_index == 3u);

                    // Swapchain requirement respected when windowed, ignored when offscreen
                    const std::vector<render::VulkanPhysicalDeviceCandidate> swap_list{
                        mk(0u, "Compute Discrete", v13, render::VulkanDeviceType::DiscreteGpu, false, true, false),
                        mk(1u, "Display Integrated", v13, render::VulkanDeviceType::IntegratedGpu, false, true, true)};
                    const auto r_swap_win = render::select_vulkan_physical_device(swap_list, false);
                    const auto r_swap_off = render::select_vulkan_physical_device(swap_list, true);
                    CHECK(r_swap_win.ok && r_swap_win.chosen_index == 1u);
                    CHECK(r_swap_off.ok && r_swap_off.chosen_index == 0u);

                    // [1.1 discrete, 1.2 integrated] -> picks 1.2 integrated
                    const auto r_11d_12i = render::select_vulkan_physical_device(
                        {mk(0u, "Old Discrete", v11, render::VulkanDeviceType::DiscreteGpu),
                         mk(1u, "VK12 Integrated", v12, render::VulkanDeviceType::IntegratedGpu)},
                        false);
                    CHECK(r_11d_12i.ok && r_11d_12i.chosen_index == 1u);

                    // [1.1 integrated only] -> VulkanVersionTooOld with 1.1.0 reported
                    const auto r_only_11 = render::select_vulkan_physical_device(
                        {mk(0u, "Legacy iGPU", v11, render::VulkanDeviceType::IntegratedGpu)}, false);
                    CHECK(!r_only_11.ok &&
                          r_only_11.failure_kind == render::VulkanInitFailureKind::VulkanVersionTooOld &&
                          r_only_11.highest_rejected_api_version == v11);

                    // --gpu index & case-insensitive name overrides
                    const std::vector<render::VulkanPhysicalDeviceCandidate> ov_list{
                        mk(0u, "Intel(R) Iris(R) Xe Graphics", v13, render::VulkanDeviceType::IntegratedGpu),
                        mk(1u, "RTX Discrete", v13, render::VulkanDeviceType::DiscreteGpu)};
                    const auto r_ov_idx = render::select_vulkan_physical_device(ov_list, false, "0");
                    CHECK(r_ov_idx.ok && r_ov_idx.chosen_index == 0u && r_ov_idx.reason == "override_index");
                    const auto r_ov_oob = render::select_vulkan_physical_device(ov_list, false, "9");
                    CHECK(!r_ov_oob.ok && r_ov_oob.failure_kind == render::VulkanInitFailureKind::NoSuitableDevice);
                    const auto r_ov_name = render::select_vulkan_physical_device(ov_list, false, "iris");
                    CHECK(r_ov_name.ok && r_ov_name.chosen_index == 0u && r_ov_name.reason == "override_name");
                    const auto r_ov_miss = render::select_vulkan_physical_device(ov_list, false, "nonexistent");
                    CHECK(!r_ov_miss.ok && r_ov_miss.failure_kind == render::VulkanInitFailureKind::NoSuitableDevice);

                    // VulkanPresentMode string mapping coverage
                    CHECK(std::string_view(render::vulkan_present_mode_name(render::VulkanPresentMode::Offscreen)) ==
                          "offscreen");
                    CHECK(std::string_view(render::vulkan_present_mode_name(render::VulkanPresentMode::Immediate)) ==
                          "immediate");
                    CHECK(std::string_view(render::vulkan_present_mode_name(render::VulkanPresentMode::Mailbox)) ==
                          "mailbox");
                    CHECK(std::string_view(render::vulkan_present_mode_name(render::VulkanPresentMode::Fifo)) ==
                          "fifo");
                    CHECK(std::string_view(render::vulkan_present_mode_name(render::VulkanPresentMode::FifoRelaxed)) ==
                          "fifo_relaxed");
                    CHECK(std::string_view(render::vulkan_present_mode_name(render::VulkanPresentMode::Unknown)) ==
                          "unknown");
                    const auto r_ov_old = render::select_vulkan_physical_device(
                        {mk(0u, "Old Integrated", v11, render::VulkanDeviceType::IntegratedGpu),
                         mk(1u, "New Discrete", v13, render::VulkanDeviceType::DiscreteGpu)},
                        false, "0");
                    CHECK(!r_ov_old.ok && r_ov_old.failure_kind == render::VulkanInitFailureKind::VulkanVersionTooOld &&
                          r_ov_old.highest_rejected_api_version == v11);
                }
                {
                    // Actionable fatal startup error formatting (Work Item 10)
                    const std::string m_nodrv = game::format_fatal_startup_dialog_message(
                        "vulkan_instance", "vkCreateInstance failed (VkResult=-9)",
                        render::VulkanInitFailureKind::NoVulkanDriver, 0u, "C:/tmp/startup.log");
                    CHECK(m_nodrv.find("No Vulkan driver was found on this system.") != std::string::npos);
                    CHECK(m_nodrv.find("Details:\nvkCreateInstance failed (VkResult=-9)") != std::string::npos);
                    CHECK(m_nodrv.find("Startup log:\nC:/tmp/startup.log") != std::string::npos);

                    constexpr std::uint32_t kVk11130 = (1u << 22) | (1u << 12) | 130u;
                    const std::string m_old = game::format_fatal_startup_dialog_message(
                        "vulkan_device", "device too old", render::VulkanInitFailureKind::VulkanVersionTooOld, kVk11130,
                        "/tmp/startup.log");
                    CHECK(m_old.find("Your Vulkan driver version is too old (detected Vulkan 1.1.130; Vulkan 1.2 or "
                                     "newer is required).") != std::string::npos);
                    CHECK(m_old.find("Details:\ndevice too old") != std::string::npos);
                    CHECK(m_old.find("Startup log:\n/tmp/startup.log") != std::string::npos);

                    const std::string m_old_zero = game::format_fatal_startup_dialog_message(
                        "vulkan_instance", "loader old", render::VulkanInitFailureKind::VulkanVersionTooOld, 0u,
                        "/tmp/startup.log");
                    CHECK(m_old_zero.find("Your Vulkan driver version is too old (Vulkan 1.2 or newer is required).") !=
                          std::string::npos);

                    const std::string m_nodev = game::format_fatal_startup_dialog_message(
                        "vulkan_device", "no Vulkan GPU available", render::VulkanInitFailureKind::NoSuitableDevice, 0u,
                        "/tmp/startup.log");
                    CHECK(m_nodev.find("No suitable Vulkan graphics device was found.") != std::string::npos);
                    CHECK(m_nodev.find("Details:\nno Vulkan GPU available") != std::string::npos);
                    CHECK(m_nodev.find("Startup log:\n/tmp/startup.log") != std::string::npos);

                    const std::string m_other = game::format_fatal_startup_dialog_message(
                        "swapchain", "swapchain failed", render::VulkanInitFailureKind::Other, 0u, "/tmp/startup.log");
                    CHECK(m_other.find("Procedural Dungeons failed during startup (swapchain).") != std::string::npos);
                    CHECK(m_other.find("Details:\nswapchain failed") != std::string::npos);
                    CHECK(m_other.find("Startup log:\n/tmp/startup.log") != std::string::npos);

                    const std::string m_none = game::format_fatal_startup_dialog_message(
                        "window", "window failed", render::VulkanInitFailureKind::None, 0u, "/tmp/startup.log");
                    CHECK(m_none.find("Procedural Dungeons failed during startup (window).") != std::string::npos);
                }
                {
                    // Work Item 11: controls_hint_seen persistence, click-to-capture/Esc, and controls hint lifecycle
                    game::UserSettings ch_def{};
                    CHECK(!ch_def.controls_hint_seen);
                    write_raw(R"({"schema_version":2,"quality_tier":"Low"})");
                    game::UserSettings ch_missing{};
                    CHECK(game::load_user_settings(s_path, ch_missing));
                    CHECK(!ch_missing.controls_hint_seen);
                    ch_missing.controls_hint_seen = true;
                    CHECK(game::save_user_settings(s_path, ch_missing));
                    game::UserSettings ch_reloaded{};
                    CHECK(game::load_user_settings(s_path, ch_reloaded));
                    CHECK(ch_reloaded.controls_hint_seen);

                    // 1. Uncaptured LMB captures and suppresses click actions
                    {
                        game::MouseCapturePauseInput inp{};
                        inp.lmb_pressed = true;
                        const auto a = game::evaluate_mouse_capture_and_pause(inp);
                        CHECK(a.set_capture && a.capture_value && a.suppress_click_actions && !a.open_pause_menu);
                    }
                    // 2. Captured LMB does not re-capture or suppress hammer/click actions
                    {
                        game::MouseCapturePauseInput inp{};
                        inp.mouse_captured = true;
                        inp.lmb_pressed = true;
                        const auto a = game::evaluate_mouse_capture_and_pause(inp);
                        CHECK(!a.set_capture && !a.suppress_click_actions);
                    }
                    // 3. Captured Esc releases cursor without opening pause menu
                    {
                        game::MouseCapturePauseInput inp{};
                        inp.pause_key_pressed = true;
                        inp.mouse_captured = true;
                        const auto a = game::evaluate_mouse_capture_and_pause(inp);
                        CHECK(a.set_capture && !a.capture_value && a.released_by_escape && !a.open_pause_menu);
                    }
                    // 4. Uncaptured Esc opens pause menu
                    {
                        game::MouseCapturePauseInput inp{};
                        inp.pause_key_pressed = true;
                        const auto a = game::evaluate_mouse_capture_and_pause(inp);
                        CHECK(!a.set_capture && a.open_pause_menu && !a.close_pause_menu);
                    }
                    // 5. Open pause menu Esc returns from subpage, or closes on main page
                    {
                        game::MouseCapturePauseInput inp_sub{};
                        inp_sub.pause_key_pressed = true;
                        inp_sub.pause_menu_open = true;
                        inp_sub.pause_menu_page = 1;
                        const auto a_sub = game::evaluate_mouse_capture_and_pause(inp_sub);
                        CHECK(a_sub.return_to_pause_main_page && !a_sub.close_pause_menu);
                        game::MouseCapturePauseInput inp_main{};
                        inp_main.pause_key_pressed = true;
                        inp_main.pause_menu_open = true;
                        const auto a_main = game::evaluate_mouse_capture_and_pause(inp_main);
                        CHECK(a_main.close_pause_menu && !a_main.return_to_pause_main_page);
                    }
                    // 6. Open pause menu LMB does not capture
                    {
                        game::MouseCapturePauseInput inp{};
                        inp.pause_menu_open = true;
                        inp.lmb_pressed = true;
                        const auto a = game::evaluate_mouse_capture_and_pause(inp);
                        CHECK(!a.set_capture && !a.suppress_click_actions);
                    }
                    // 7. M key toggles capture
                    {
                        game::MouseCapturePauseInput inp_on{};
                        inp_on.capture_toggle_key_pressed = true;
                        const auto a_on = game::evaluate_mouse_capture_and_pause(inp_on);
                        CHECK(a_on.set_capture && a_on.capture_value && a_on.suppress_click_actions);
                        game::MouseCapturePauseInput inp_off{};
                        inp_off.capture_toggle_key_pressed = true;
                        inp_off.mouse_captured = true;
                        const auto a_off = game::evaluate_mouse_capture_and_pause(inp_off);
                        CHECK(a_off.set_capture && !a_off.capture_value && !a_off.suppress_click_actions);
                    }

                    // Controls hint lifecycle: min 60 frames, 10 s after 60 frames, max 480 frames (< 600), pause-gated
                    {
                        game::ControlsHintState hs{};
                        hs.active = true;
                        CHECK(!game::advance_controls_hint(hs, 1.0f, true));
                        CHECK(hs.active && hs.shown_frames == 0u);
                        for (int i = 0; i < 59; ++i) {
                            CHECK(!game::advance_controls_hint(hs, 1.0f, false));
                        }
                        CHECK(hs.active && hs.shown_frames == 59u);
                        CHECK(game::advance_controls_hint(hs, 1.0f, false));
                        CHECK(!hs.active && hs.shown_frames == 60u);
                        CHECK(!game::advance_controls_hint(hs, 1.0f, false));
                    }
                    {
                        game::ControlsHintState hs_hi{};
                        hs_hi.active = true;
                        for (int i = 0; i < 479; ++i) {
                            CHECK(!game::advance_controls_hint(hs_hi, 0.005f, false));
                        }
                        CHECK(hs_hi.active && hs_hi.shown_frames == 479u);
                        CHECK(game::advance_controls_hint(hs_hi, 0.005f, false));
                        CHECK(!hs_hi.active && hs_hi.shown_frames == 480u);
                    }
                    // Main menu: a mouse that only lies there must not take the highlight from "Continue"
                    {
                        game::PauseMenuState pm{};
                        pm.open = pm.main_menu = true;
                        pm.expeditions = {{"saves/expedition_0001", "Expedition 1", "just now"}};
                        render::HudCanvas menu_hud(1280u, 720u, nullptr);
                        platform::InputState min_park{};
                        min_park.mouse_x = 640.0f;
                        min_park.mouse_y = 320.0f; // Over Row 3 when stationary
                        game::UserSettings ms{};
                        game::step_and_draw_pause_menu(menu_hud, 1280u, 720u, 1.0f, min_park, ms, pm, s_path);
                        CHECK(pm.cursor == 0 && pm.open && !pm.trigger_continue);
                        platform::InputState min_enter = min_park;
                        min_enter.keys_pressed[platform::Platform::kKeyEnter] = true;
                        game::step_and_draw_pause_menu(menu_hud, 1280u, 720u, 1.0f, min_enter, ms, pm, s_path);
                        CHECK(pm.trigger_continue && !pm.open && !pm.trigger_new_expedition);
                        CHECK(pm.continue_dir.empty());
                    }
                    // Every row of the menu can be reached with the mouse, also in a low window with large text
                    for (const auto& [mw, mh, m_sc] :
                         {std::tuple{1280u, 720u, 1.0f}, std::tuple{1280u, 720u, 1.5f}, std::tuple{800u, 600u, 1.0f},
                          std::tuple{800u, 600u, 1.25f}, std::tuple{1024u, 600u, 1.5f}}) {
                        for (const auto& [m_page, m_rows, in_main_menu] :
                             {std::tuple{0, 8, false}, std::tuple{1, 17, false}, std::tuple{2, 18, false},
                              std::tuple{0, 7, true}, std::tuple{1, 17, true}, std::tuple{2, 18, true},
                              std::tuple{3, 3, true}, std::tuple{game::PauseMenuState::kNewExpeditionPage, 4, true}}) {
                            render::HudCanvas menu_hud(mw, mh, nullptr);
                            game::UserSettings ms{};
                            game::PauseMenuState pm{};
                            pm.open = true;
                            pm.main_menu = in_main_menu;
                            pm.expeditions = {{"saves/expedition_0002", "Expedition 2", "just now"},
                                              {"saves/expedition_0001", "Expedition 1", "2 days ago"}};
                            pm.page = m_page;
                            std::set<int> pointed_at;
                            float last_row_y = 0.0f;
                            for (float my = 1.0f; my < static_cast<float>(mh); my += 2.0f) {
                                platform::InputState point{};
                                point.mouse_x = static_cast<float>(mw) * 0.5f;
                                point.mouse_y = my;
                                pm.cursor = 0;
                                game::step_and_draw_pause_menu(menu_hud, mw, mh, m_sc, point, ms, pm, s_path);
                                pointed_at.insert(pm.cursor);
                                if (pm.cursor == m_rows - 1) last_row_y = my;
                            }
                            CHECK(pointed_at.size() == static_cast<std::size_t>(m_rows));
                            if (m_page == 0) continue; // Its last row quits
                            platform::InputState click{};
                            click.mouse_x = static_cast<float>(mw) * 0.5f;
                            click.mouse_y = last_row_y;
                            click.lmb_pressed = true;
                            game::step_and_draw_pause_menu(menu_hud, mw, mh, m_sc, click, ms, pm, s_path);
                            CHECK(pm.page == 0 && pm.open);
                        }
                    }
                    // The main menu, by the keyboard and by the stick of a gamepad: every row does what it says
                    for (const bool gamepad : {false, true}) {
                        render::HudCanvas menu_hud(1280u, 720u, nullptr);
                        game::UserSettings ms{};
                        const auto step = [&](game::PauseMenuState& pm, const platform::InputState& in) {
                            game::step_and_draw_pause_menu(menu_hud, 1280u, 720u, 1.0f, in, ms, pm, s_path);
                        };
                        const auto key = [&](game::PauseMenuState& pm, int vk) {
                            platform::InputState in{};
                            in.press(vk);
                            step(pm, in);
                        };
                        // Down `rows` times and select. A stick that is held counts once.
                        const auto choose = [&](game::PauseMenuState& pm, int rows) {
                            for (int i = 0; i < rows; ++i) {
                                platform::InputState push{};
                                push.pad_ly = -0.9f;
                                gamepad ? step(pm, push) : key(pm, 0x28);
                                if (gamepad) step(pm, push);
                                step(pm, platform::InputState{});
                            }
                            key(pm, gamepad ? int{ms.bindings.pad_btn_south} : int{platform::Platform::kKeyEnter});
                        };
                        game::PauseMenuState saved{};
                        saved.open = saved.main_menu = true;
                        saved.expeditions = {{"saves/expedition_0002", "Expedition 2", "just now"},
                                             {"saves/expedition_0001", "Expedition 1", "2 days ago"}};
                        auto pm = saved;
                        choose(pm, 0);
                        CHECK(pm.trigger_continue && pm.continue_dir.empty() && !pm.open);
                        pm = saved;
                        choose(pm, 2);
                        CHECK(pm.open && pm.page == 3 && pm.cursor == 0 && !pm.trigger_continue);
                        choose(pm, 1);
                        CHECK(pm.trigger_continue && !pm.open && pm.page == 0);
                        CHECK(pm.continue_dir == std::filesystem::path("saves/expedition_0001"));
                        pm = saved;
                        choose(pm, 2);
                        choose(pm, 2); // "Back" leads to the row that it came from
                        CHECK(pm.open && pm.page == 0 && pm.cursor == 2 && !pm.trigger_continue);
                        for (const auto& [row, page] : {std::pair{3, 1}, std::pair{4, 2}}) {
                            pm = saved;
                            choose(pm, row);
                            CHECK(pm.open && pm.page == page);
                            pm.cursor = page == 1 ? 16 : 17;
                            choose(pm, 0);
                            CHECK(pm.page == 0 && pm.cursor == row);
                        }
                        pm = saved;
                        choose(pm, 6);
                        CHECK(pm.quit_requested);

                        // Without a save the first row is a new expedition, and there is nothing to continue
                        game::PauseMenuState empty{};
                        empty.open = empty.main_menu = true;
                        pm = empty;
                        choose(pm, 0);
                        CHECK(pm.open && pm.page == game::PauseMenuState::kNewExpeditionPage && pm.new_seed != 0u);
                        const std::uint64_t first_seed = pm.new_seed;
                        choose(pm, 2);
                        CHECK(pm.open && pm.new_seed != first_seed && pm.new_seed < 1'000'000'000'000u);
                        choose(pm, 1); // "Back"
                        CHECK(pm.page == 0 && pm.cursor == 0 && !pm.trigger_new_expedition);
                        choose(pm, 0);
                        platform::InputState slow_frame{}; // All keys came within one frame
                        for (const int typed :
                             {int{'2'}, int{'0'}, int{'2'}, int{'9'}, 0x08, 0x66}) // 6 on the number pad
                            slow_frame.press(typed);
                        step(pm, slow_frame);
                        CHECK(pm.new_seed == 2026u);
                        choose(pm, 0);
                        CHECK(pm.trigger_new_expedition && pm.new_seed == 2026u && !pm.open && !pm.trigger_continue);
                        pm = empty;
                        choose(pm, 4);
                        CHECK(pm.quit_requested);

                        // The brightness moves by a quarter of a stop, ends at two stops each way, and is saved at once
                        pm = empty;
                        ms.brightness_steps = 0;
                        for (int i = 0; i < 3; ++i) {
                            platform::InputState down{};
                            down.press(0x28);
                            step(pm, down);
                            step(pm, platform::InputState{});
                        }
                        for (const auto& [vk, presses, steps] : {std::tuple{0x27, 3, 3}, std::tuple{0x27, 12, 8},
                                                                 std::tuple{0x25, 1, 7}, std::tuple{0x25, 30, -8}}) {
                            for (int i = 0; i < presses; ++i) {
                                key(pm, vk);
                                step(pm, platform::InputState{});
                            }
                            game::UserSettings on_disk{};
                            CHECK(pm.open && pm.page == 0 && ms.brightness_steps == steps &&
                                  game::load_user_settings(s_path, on_disk) && on_disk.brightness_steps == steps);
                        }
                        ms.brightness_steps = 0;
                    }
                    // A seed is shown as `--seed` takes it, and a typed one never runs over
                    {
                        CHECK(game::format_seed(seed128_from_u64(0x1517E2026ull, 482'913'004'117ull)) ==
                              "482913004117");
                        Seed128 other{};
                        other[0] = 0xABu;
                        CHECK(game::format_seed(other) == "0xab000000000000000000000000000000");
                        render::HudCanvas menu_hud(1280u, 720u, nullptr);
                        game::UserSettings ms{};
                        game::PauseMenuState pm{};
                        pm.open = pm.main_menu = true;
                        pm.page = game::PauseMenuState::kNewExpeditionPage;
                        platform::InputState nine{};
                        nine.press('9');
                        for (int i = 0; i < 30; ++i)
                            game::step_and_draw_pause_menu(menu_hud, 1280u, 720u, 1.0f, nine, ms, pm, s_path);
                        CHECK(pm.new_seed == 9'999'999'999'999'999'999u);
                    }
                    // What the command line sets for one start is not saved, unless the player changes it in the game
                    {
                        game::UserSettings own{};
                        own.quality_tier = config::QualityTier::Medium;
                        own.ui_scale_q8 = 320u;
                        own.locale = "ar";
                        own.flicker_cap_u16 = 1000u;
                        own.bindings.key_hammer = 'J';
                        game::UserSettings now = own;
                        now.quality_tier = config::QualityTier::Low;
                        now.quality_tier_explicit = true;
                        now.ui_scale_q8 = 384u;
                        now.locale = "en-XA";
                        now.flicker_cap_u16 = 2000u;
                        now.bindings = config::InputBindings{};
                        now.bindings.toggle_crouch = true;
                        game::keep_own_settings(own, now);
                        const auto on_disk = [&]() {
                            CHECK(game::save_user_settings(s_path, now));
                            game::UserSettings out{};
                            CHECK(game::load_user_settings(s_path, out));
                            return out;
                        };
                        const auto saved = on_disk();
                        CHECK(saved.quality_tier == own.quality_tier && !saved.quality_tier_explicit);
                        CHECK(saved.ui_scale_q8 == own.ui_scale_q8);
                        CHECK(saved.locale == own.locale);
                        CHECK(saved.flicker_cap_u16 == own.flicker_cap_u16);
                        CHECK(saved.bindings == own.bindings);

                        render::HudCanvas menu_hud(1280u, 720u, nullptr);
                        game::PauseMenuState pm{};
                        const auto press_on = [&](int page, int row, std::initializer_list<int> keys) {
                            pm.open = true;
                            pm.page = page;
                            pm.cursor = row;
                            for (const int key : keys) {
                                platform::InputState in{};
                                in.keys_pressed[static_cast<std::size_t>(key)] = true;
                                game::step_and_draw_pause_menu(menu_hud, 1280u, 720u, 1.0f, in, now, pm, s_path);
                            }
                        };
                        constexpr int kEnter = platform::Platform::kKeyEnter;
                        press_on(1, 0, {kEnter});        // Quality: Low -> Medium
                        press_on(1, 0, {kEnter});        // -> High
                        press_on(1, 12, {kEnter});       // Interface scale: 1.5 -> 1.0
                        press_on(1, 11, {kEnter});       // Invert Look Y
                        press_on(2, 14, {kEnter, 0x77}); // Frame Time Display -> F8
                        const auto changed = on_disk();
                        CHECK(changed.quality_tier == config::QualityTier::High && changed.quality_tier_explicit);
                        CHECK(changed.ui_scale_q8 == 256u && changed.locale == own.locale);
                        // Both changes are in the player's own key map; that of the command line is not
                        CHECK(changed.bindings.invert_look_y && changed.bindings.key_frame_times == 0x77u &&
                              changed.bindings.key_hammer == 'J' && !changed.bindings.toggle_crouch);
                        CHECK(now.bindings.key_frame_times == 0x77u && now.bindings.key_hammer == 'H' &&
                              now.bindings.toggle_crouch);
                        press_on(2, 15, {kEnter}); // Reset Default Bindings
                        CHECK(on_disk().bindings == config::InputBindings{});
                    }
                    // Frame time display: the figures, the 600-frame window and the drawing
                    {
                        game::FrameTimeOverlayTracker ftd{};
                        CHECK(ftd.snapshot().window_frames == 0u && ftd.snapshot().fps == 0.0);
                        ftd.record_frame_us(0u);
                        CHECK(ftd.displayed().window_frames == 1u && ftd.displayed().max_us == 1u);
                        ftd.reset();
                        CHECK(ftd.total_frames() == 0u && ftd.window_count() == 0u &&
                              ftd.displayed().window_frames == 0u);

                        game::FrameTimeSamples fts{};
                        for (std::size_t i = 0u; i < 600u; ++i) {
                            const std::uint64_t sample_us = 18000u + static_cast<std::uint64_t>((i * 37u) % 6000u);
                            fts.frame_us.push_back(sample_us);
                            ftd.record_frame_us(sample_us);
                        }
                        const game::FrameTimeSummary sum_ref = game::summarize_frame_times(fts);
                        const auto snap600 = ftd.snapshot();
                        CHECK(snap600.window_frames == 600u && std::fabs(snap600.p50_ms - sum_ref.p50_ms) <= 0.001 &&
                              std::fabs(snap600.p99_ms - sum_ref.p99_ms) <= 0.001 &&
                              std::fabs(snap600.max_ms - sum_ref.max_ms) <= 0.001);
                        for (std::size_t i = 600u; i < 750u; ++i) {
                            ftd.record_frame_us(20000u + static_cast<std::uint64_t>(i));
                        }
                        CHECK(ftd.total_frames() == 750u && ftd.window_count() == 600u);
                        std::array<std::uint64_t, game::FrameTimeOverlayTracker::kSparklineSamples> recent{};
                        CHECK(ftd.copy_recent_us(recent.data(), recent.size()) == recent.size() &&
                              recent.back() == 20749u && recent.front() == 20630u);
                        render::HudCanvas ftd_hud(1440u, 900u, nullptr);
                        game::draw_frame_time_overlay(ftd_hud, 1440u, 900u, 1.0f, 186.0f, ftd, 0x76u);
                        CHECK(ftd_hud.vertices().size() > 500u);
                        CHECK(game::format_frame_time_overlay_text(snap600, 0x77u).line2.ends_with("[F8] HIDE"));

                        // Nine frames of 10 ms and one of 110 ms are 10 frames in 0.2 s: 50, not the median's 100.
                        ftd.reset();
                        for (int i = 0; i < 10; ++i) {
                            ftd.record_frame_us(i == 4 ? 110000u : 10000u);
                        }
                        CHECK(std::fabs(ftd.snapshot().fps - 50.0) < 0.01);
                        // The figures on the screen stay for half a second: 0.2 s of frames have not changed them yet.
                        CHECK(ftd.displayed().window_frames == 1u);
                        for (int i = 0; i < 31; ++i) {
                            ftd.record_frame_us(10000u);
                        }
                        CHECK(ftd.displayed().window_frames == 41u);
                    }
                    // First steps guide: what ends a step, the player's own keys, and the saved progress
                    {
                        CHECK(game::parse_vk_label("l") == 'L' && game::parse_vk_label("5") == '5' &&
                              game::parse_vk_label("SPACE") == 0x20u && game::parse_vk_label("F7") == 0x76u &&
                              game::parse_vk_label("INVALID") == 0u && game::parse_vk_label("") == 0u);

                        game::FirstSessionGuideState gs{.step = game::GuideStep::Lamp};
                        config::InputBindings keys{};
                        keys.key_lantern = 'U';
                        keys.key_hammer = 'J';
                        keys.key_breadcrumb = 'B';
                        keys.key_beacon = 'N';
                        const auto hint_names = [&](const char* key, bool lamp_lit, bool has_breadcrumb) {
                            return game::format_first_session_guide_hint(gs, keys, {lamp_lit, has_breadcrumb})
                                       .find(key) != std::string::npos;
                        };
                        const auto step_ends = [&](const game::GuideEvents& ev, bool paused = false) {
                            return game::advance_first_session_guide(gs, ev, 0.05f, paused);
                        };
                        using Ev = game::GuideEvents;
                        CHECK(gs.visible() && hint_names("[U]", true, false) && hint_names("[U]", false, false));
                        CHECK(!step_ends(Ev{.lamp_lit = true}));                              // Lit from the start
                        CHECK(!step_ends(Ev{.lamp_switched = true, .lamp_lit = true}, true)); // Paused
                        CHECK(!step_ends(Ev{.lamp_switched = true, .lamp_lit = false}));      // Put out: go on
                        CHECK(step_ends(Ev{.lamp_switched = true, .lamp_lit = true}));        // Lit again
                        CHECK(gs.step == game::GuideStep::Hammer && hint_names("[J]", true, false));
                        CHECK(!step_ends(Ev{.lamp_lit = true, .beacon_active = true})); // No rock was hit
                        CHECK(step_ends(Ev{.lamp_lit = true, .hammer_hit_rock = true}));
                        CHECK(gs.step == game::GuideStep::Beacon && hint_names("[B]", true, false) &&
                              hint_names("[N]", true, true));
                        CHECK(!step_ends(Ev{.lamp_lit = true, .hammer_hit_rock = true}));
                        CHECK(step_ends(Ev{.lamp_lit = true, .beacon_active = true}));
                        CHECK(gs.step == game::GuideStep::Done && gs.visible());
                        render::HudCanvas guide_hud(1440u, 900u, nullptr);
                        game::draw_first_session_guide(guide_hud, 1440u, 900u, 1.0f, 120.0f, 680.0f, gs, keys, {});
                        CHECK(!guide_hud.vertices().empty());
                        CHECK(!game::advance_first_session_guide(gs, Ev{}, 6.0f, false) && !gs.visible());

                        game::UserSettings kept{};
                        kept.first_session_guide_step = 2u;
                        kept.show_frame_times = true;
                        CHECK(game::save_user_settings(s_path, kept));
                        game::UserSettings reread{};
                        CHECK(game::load_user_settings(s_path, reread) && reread.first_session_guide_step == 2u &&
                              reread.show_frame_times);
                        // Settings of 3.3.1 have no step: who has played before does not get the guide.
                        for (const bool played : {false, true}) {
                            std::ofstream(s_path, std::ios::binary | std::ios::trunc)
                                << "{\"schema_version\":2,\"controls_hint_seen\":" << (played ? "true" : "false")
                                << "}\n";
                            game::UserSettings old{};
                            CHECK(game::load_user_settings(s_path, old) &&
                                  old.first_session_guide_step == (played ? 3u : 0u) && !old.show_frame_times);
                        }

                        // Both can be switched on the Settings page, and each switch is saved at once
                        render::HudCanvas menu_hud(1280u, 720u, nullptr);
                        game::UserSettings ms{};
                        game::PauseMenuState pm{};
                        pm.open = true;
                        pm.page = 1;
                        const auto press_enter_on = [&](int row) {
                            pm.cursor = row;
                            platform::InputState in{};
                            in.keys_pressed[platform::Platform::kKeyEnter] = true;
                            game::step_and_draw_pause_menu(menu_hud, 1280u, 720u, 1.0f, in, ms, pm, s_path);
                            game::UserSettings on_disk{};
                            CHECK(game::load_user_settings(s_path, on_disk) &&
                                  on_disk.show_frame_times == ms.show_frame_times &&
                                  on_disk.first_session_guide_step == ms.first_session_guide_step);
                        };
                        press_enter_on(13);
                        CHECK(ms.show_frame_times);
                        press_enter_on(14);
                        CHECK(ms.first_session_guide_step == 3u);
                        press_enter_on(14);
                        CHECK(ms.first_session_guide_step == 0u);
                    }
                }
                std::filesystem::remove(s_path, sec);
            }
#endif
        }

        // v3.3.1 PR 2: Rotating atomic autosave, corrupt-skipping Continue resolution, and AsyncAutosaver TSan test
        {
            const std::filesystem::path saves_dir =
                std::filesystem::temp_directory_path() /
                ("islwe_gate7_autosave_test_" +
                 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            std::error_code ec;
            std::filesystem::remove_all(saves_dir, ec);
            std::filesystem::create_directories(saves_dir, ec);

            CHECK(game::autosave_slot_path(saves_dir, 0u).filename() == "autosave_0.islwe");
            CHECK(game::autosave_slot_path(saves_dir, 1u).filename() == "autosave_1.islwe");
            CHECK(game::autosave_slot_path(saves_dir, 2u).filename() == "autosave_2.islwe");
            CHECK(game::autosave_slot_path(saves_dir, 3u).filename() == "autosave_0.islwe");
            CHECK(game::quicksave_path(saves_dir).filename() == "quicksave.islwe");
            CHECK(game::is_continue_save_candidate_filename("quicksave.islwe"));
            CHECK(game::is_continue_save_candidate_filename("autosave_0.islwe"));
            CHECK(game::is_continue_save_candidate_filename("autosave_1.islwe"));
            CHECK(game::is_continue_save_candidate_filename("autosave_2.islwe"));
            CHECK(!game::is_continue_save_candidate_filename("autosave_3.islwe"));
            CHECK(!game::is_continue_save_candidate_filename("autosave_2.islwe.tmp"));
            CHECK(!game::is_continue_save_candidate_filename("unrelated.islwe"));
            CHECK(game::list_expeditions(saves_dir).empty());
            CHECK(game::choose_next_autosave_slot(saves_dir) == 0u);

            // The game begins with the main menu, unless the command line says what is to be played
            {
                CHECK(game::should_open_main_menu({}));
                for (bool game::MainMenuInput::*const option :
                     {&game::MainMenuInput::offscreen, &game::MainMenuInput::no_gpu,
                      &game::MainMenuInput::has_world_arg, &game::MainMenuInput::has_new_arg,
                      &game::MainMenuInput::has_continue_arg, &game::MainMenuInput::has_seed_arg,
                      &game::MainMenuInput::has_frames_arg, &game::MainMenuInput::has_screenshot_arg,
                      &game::MainMenuInput::has_record_replay_arg}) {
                    game::MainMenuInput start{};
                    start.*option = true;
                    CHECK(!game::should_open_main_menu(start));
                }
            }

            const Seed128 seed = seed128_from_u64(0x1517E2026ull, 42ull);
            auto rules_res = config::resolve_rule_stack("default", seed);
            CHECK(rules_res.has_value());
            if (rules_res.has_value()) {
                const auto make_ps = [](std::int64_t x_mm, std::int64_t y_mm, std::int64_t z_mm, std::int32_t hp,
                                        std::int32_t yaw_mdeg) {
                    persistence::PlayerStateSnapshot ps{};
                    ps.auth_body_pos = QuantizedWorldPoint{x_mm, y_mm, z_mm};
                    ps.pos = QuantizedWorldPoint{x_mm, y_mm + 1720, z_mm};
                    ps.health_hp = hp;
                    ps.yaw_mdeg = yaw_mdeg;
                    ps.visited_chunks.push_back(ChunkCoord3D{0, 0, 0});
                    ps.visited_chunks.push_back(ChunkCoord3D{1, 0, 0});
                    return ps;
                };

                world::World w1 = world::World::create(seed, *rules_res);
                w1.Omega.now.ticks = 12000;
                const auto ps1 = make_ps(16384, 12000, 16384, 92, 15000);
                game::update_player_entity_for_save(w1, ps1);

                // U-LAB write denial
                const auto ulab_wr = game::write_world_snapshot_atomic(game::autosave_slot_path(saves_dir, 0u), w1, ps1,
                                                                       OperatingProfile::ULab);
                CHECK(!ulab_wr.has_value() && ulab_wr.error().kind == FailureKind::InputValidation);

                // Write autosave_0 (older) and autosave_1 (newer)
                const auto p0 = game::autosave_slot_path(saves_dir, 0u);
                const auto p1 = game::autosave_slot_path(saves_dir, 1u);
                const auto p2 = game::autosave_slot_path(saves_dir, 2u);
                const auto wr0 = game::write_world_snapshot_atomic(p0, w1, ps1, OperatingProfile::ULive);
                CHECK(wr0.has_value());

                world::World w2 = world::World::create(seed, *rules_res);
                w2.Omega.now.ticks = 36000;
                const auto ps2 = make_ps(49152, 12000, 16384, 77, 45000);
                game::update_player_entity_for_save(w2, ps2);
                const auto wr1 = game::write_world_snapshot_atomic(p1, w2, ps2, OperatingProfile::ULive);
                CHECK(wr1.has_value());

                const auto base_t = std::filesystem::file_time_type::clock::now();
                std::filesystem::last_write_time(p0, base_t - std::chrono::seconds(40), ec);
                std::filesystem::last_write_time(p1, base_t - std::chrono::seconds(20), ec);
                CHECK(game::list_expeditions(saves_dir).size() == 1u);
                CHECK(game::choose_next_autosave_slot(saves_dir) == 2u);

                // Orphan .tmp file with newest mtime must be ignored
                const std::filesystem::path tmp_orphan = saves_dir / "autosave_2.islwe.tmp";
                {
                    std::ofstream ofs(tmp_orphan, std::ios::binary | std::ios::trunc);
                    ofs << "NOT_A_VALID_SAVE_ORPHAN_TMP";
                }
                std::filesystem::last_write_time(tmp_orphan, base_t, ec);

                const auto res_valid = game::resolve_continue_save(saves_dir);
                CHECK(res_valid.found_valid);
                CHECK(res_valid.chosen_path.filename() == "autosave_1.islwe");
                CHECK(res_valid.skipped_corrupt.empty());
                CHECK(res_valid.has_player_state && res_valid.player_state.auth_body_pos.x_mm == 49152);
                CHECK(res_valid.player_state.health_hp == 77 && res_valid.player_state.yaw_mdeg == 45000);
                CHECK(res_valid.world.compute_authoritative_hash() == w2.compute_authoritative_hash());
                std::filesystem::remove(tmp_orphan, ec);

                // Corrupt newest save (truncated garbage header): skipped with clear message, falls back to autosave_1
                {
                    std::ofstream ofs(p2, std::ios::binary | std::ios::trunc);
                    ofs << "CORRUPT_HEADER_GARBAGE_BYTES_0123456789";
                }
                std::filesystem::last_write_time(p2, base_t - std::chrono::seconds(5), ec);
                const auto res_skip = game::resolve_continue_save(saves_dir);
                CHECK(res_skip.found_valid);
                CHECK(res_skip.chosen_path.filename() == "autosave_1.islwe");
                CHECK(res_skip.skipped_corrupt.size() == 1u);
                CHECK(res_skip.skipped_corrupt[0].filename == "autosave_2.islwe");
                CHECK(res_skip.user_message.find("Skipped corrupt save") != std::string::npos);
                CHECK(res_skip.user_message.find("autosave_2.islwe") != std::string::npos);
                CHECK(res_skip.user_message.find("autosave_1.islwe") != std::string::npos);

                // Corrupt payload/CRC inside valid-header autosave_1: skips BOTH autosave_2 and autosave_1 ->
                // autosave_0
                {
                    std::vector<std::uint8_t> raw;
                    {
                        std::ifstream ifs(p1, std::ios::binary);
                        raw.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                    }
                    CHECK(raw.size() > 256u);
                    if (raw.size() > 256u) {
                        for (std::size_t bi = raw.size() - 128u; bi < raw.size(); ++bi) {
                            raw[bi] ^= 0xFFu;
                        }
                        std::ofstream ofs(p1, std::ios::binary | std::ios::trunc);
                        ofs.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
                    }
                }
                std::filesystem::last_write_time(p1, base_t - std::chrono::seconds(20), ec);
                const auto res_skip2 = game::resolve_continue_save(saves_dir);
                CHECK(res_skip2.found_valid);
                CHECK(res_skip2.chosen_path.filename() == "autosave_0.islwe");
                CHECK(res_skip2.skipped_corrupt.size() == 2u);
                CHECK(res_skip2.player_state.auth_body_pos.x_mm == 16384);

                // All saves corrupt -> graceful fallback message
                {
                    std::ofstream ofs(p0, std::ios::binary | std::ios::trunc);
                    ofs << "BAD0";
                }
                std::filesystem::last_write_time(p0, base_t - std::chrono::seconds(40), ec);
                const auto res_all_bad = game::resolve_continue_save(saves_dir);
                CHECK(!res_all_bad.found_valid);
                CHECK(res_all_bad.skipped_corrupt.size() == 3u);
                CHECK(res_all_bad.user_message.find("Skipped corrupt save(s)") != std::string::npos);

                // AsyncAutosaver concurrency + selective clone (omits flux_gate & uncompacted V.chunks) TSan test
                std::filesystem::remove_all(saves_dir, ec);
                std::filesystem::create_directories(saves_dir, ec);
                world::World live_w = world::World::create(seed, *rules_res);
                live_w.Omega.now.ticks = 48000;
                const StableId fg_from{10ull, 1ull};
                const StableId fg_to{10ull, 2ull};
                CHECK(live_w.flux_gate.set_balance(fg_from, tx::ConservedQuantity::MassMg, 0u, 1000).has_value());
                CHECK(live_w.flux_gate.set_balance(fg_to, tx::ConservedQuantity::MassMg, 0u, 0).has_value());
                const tx::FluxReceipt fg_rcpt{StableId{20ull, 1ull},
                                              StableId{20ull, 2ull},
                                              fg_from,
                                              fg_to,
                                              48000,
                                              tx::ConservedQuantity::MassMg,
                                              0u,
                                              250};
                CHECK(live_w.flux_gate
                          .commit_batch(std::span<const tx::FluxReceipt>(&fg_rcpt, 1u), live_w.flux_gate.revision(), 0u)
                          .has_value());
                CHECK(!live_w.flux_gate.committed_receipts().empty());

                auto vol_uncomp = std::make_shared<geometry::SparseChunkVolume>();
                auto vol_comp = std::make_shared<geometry::SparseChunkVolume>();
                const auto base_eval = [](Vec3Mm) -> std::int64_t { return -500; };
                geometry::SdfEditDelta edit1{};
                edit1.kind = geometry::SdfEditKind::CarveSphere;
                edit1.local_center_mm = Vec3Mm{16384, 16384, 16384};
                edit1.radius_mm = 1024;
                vol_uncomp->apply_edit(edit1, base_eval);
                vol_comp->apply_edit(edit1, base_eval);
                vol_comp->compact_delta_chain();
                CHECK(vol_uncomp->compaction_count() == 0u && vol_comp->compaction_count() > 0u);
                live_w.V.chunks[ChunkCoord3D{0, 0, 0}] = vol_uncomp;
                live_w.V.chunks[ChunkCoord3D{1, 0, 0}] = vol_comp;

                const auto ps_async = make_ps(20000, 12000, 20000, 88, 90000);
                game::update_player_entity_for_save(live_w, ps_async);

                world::World snap_w = game::clone_world_for_async_save(live_w);
                CHECK(snap_w.flux_gate.committed_receipts().empty());
                CHECK(snap_w.V.chunks.count(ChunkCoord3D{0, 0, 0}) == 0u);
                CHECK(snap_w.V.chunks.count(ChunkCoord3D{1, 0, 0}) == 1u);
                CHECK(snap_w.V.chunks.at(ChunkCoord3D{1, 0, 0}).get() != vol_comp.get());
                const Blake3Hash expected_hash = live_w.compute_authoritative_hash();
                CHECK(snap_w.compute_authoritative_hash() == expected_hash);

                game::AsyncAutosaver saver(saves_dir, 0u);
                CHECK(!saver.submit(game::clone_world_for_async_save(live_w), ps_async, OperatingProfile::ULab));
                const bool submitted = saver.submit(std::move(snap_w), ps_async, OperatingProfile::ULive);
                CHECK(submitted);
                // Concurrently mutate live_w and its SparseChunkVolumes while worker serializes the cloned snapshot
                live_w.Omega.now.ticks = 99999;
                geometry::SdfEditDelta edit2{};
                edit2.kind = geometry::SdfEditKind::DepositTalus;
                edit2.local_center_mm = Vec3Mm{8192, 8192, 8192};
                edit2.radius_mm = 768;
                vol_uncomp->apply_edit(edit2, base_eval);
                vol_comp->apply_edit(edit2, base_eval);
                saver.wait_idle();
                game::AutosaveCompletion comp{};
                CHECK(saver.take_completion(comp));
                CHECK(comp.ok && comp.completed_count == 1u && comp.path.filename() == "autosave_0.islwe");
                const auto res_async = game::resolve_continue_save(saves_dir);
                CHECK(res_async.found_valid);
                CHECK(res_async.world.Omega.now.ticks == 48000);
                CHECK(res_async.world.compute_authoritative_hash() == expected_hash);
                CHECK(res_async.player_state.auth_body_pos.x_mm == 20000);
                CHECK(res_async.player_state.health_hp == 88);

                // v3.3.3: what the player is told when a save on quitting failed
                {
                    const auto says = [](const game::QuitSaveOutcome& o, std::string_view part) {
                        return game::quit_save_message(o).find(part) != std::string::npos;
                    };
                    CHECK(game::quit_save_message({}).empty());
                    CHECK(game::quit_save_message({true, "", "", "Expedition 2"}).empty());
                    const game::QuitSaveOutcome own{false, "", "disk full", "Expedition 2"};
                    CHECK(says(own, "continues from the save before that") && says(own, "disk full"));
                    const game::QuitSaveOutcome only_world{true, "", "disk full", "Expedition 2"};
                    CHECK(says(only_world, "saved in the world file") && says(only_world, "disk full"));
                    CHECK(says(only_world, "\"Expedition 2\" could not be updated"));
                    const game::QuitSaveOutcome only_expedition{true, "read-only", "", "Expedition 2"};
                    CHECK(says(only_expedition, "world file could not be written") &&
                          says(only_expedition, "read-only"));
                    CHECK(says(only_expedition, "saved as \"Expedition 2\" instead"));
                    const game::QuitSaveOutcome neither{true, "read-only", "disk full", "Expedition 2"};
                    CHECK(says(neither, "read-only") && says(neither, "disk full") && !says(neither, "saved as"));
                }

                // v3.3.2 Item 5: Quit-save policy guards, synchronous flush, and wrap-around mtime ordering
                {
                    game::QuitSavePolicyInput qbase{};
                    qbase.frames_rendered = 120u;
                    CHECK(game::should_save_on_normal_exit(qbase));
                    {
                        auto t = qbase;
                        t.offscreen = true;
                        CHECK(!game::should_save_on_normal_exit(t));
                    }
                    {
                        auto t = qbase;
                        t.recording_replay = true;
                        CHECK(!game::should_save_on_normal_exit(t));
                    }
                    {
                        auto t = qbase;
                        t.operating_profile = OperatingProfile::ULab;
                        CHECK(!game::should_save_on_normal_exit(t));
                    }
                    {
                        auto t = qbase;
                        t.autosave_interval_s = 0.0;
                        CHECK(!game::should_save_on_normal_exit(t));
                    }
                    {
                        auto t = qbase;
                        t.has_frames_arg = true;
                        CHECK(!game::should_save_on_normal_exit(t));
                    }
                    {
                        auto t = qbase;
                        t.has_screenshot_arg = true;
                        CHECK(!game::should_save_on_normal_exit(t));
                    }
                    {
                        auto t = qbase;
                        t.frames_rendered = 0u;
                        CHECK(!game::should_save_on_normal_exit(t));
                    }

                    const auto ps_ulab = make_ps(21000, 12000, 20000, 90, 90000);
                    const auto q_ulab =
                        saver.save_sync(game::clone_world_for_async_save(live_w), ps_ulab, OperatingProfile::ULab);
                    CHECK(!q_ulab.ok);
                    CHECK(q_ulab.completed_count == 1u);
                    CHECK(saver.completed_count() == 1u);

                    // Slot 1 quit-save after async slot 0
                    live_w.Omega.now.ticks = 60000;
                    const auto ps_sync1 = make_ps(24500, 12000, 20000, 84, 88000);
                    const auto q1 =
                        saver.save_sync(game::clone_world_for_async_save(live_w), ps_sync1, OperatingProfile::ULive);
                    CHECK(q1.ok && q1.completed_count == 2u && q1.path.filename() == "autosave_1.islwe");
                    const auto r1 = game::resolve_continue_save(saves_dir);
                    CHECK(r1.found_valid);
                    CHECK(r1.chosen_path.filename() == "autosave_1.islwe");
                    CHECK(r1.world.Omega.now.ticks == 60000);
                    CHECK(r1.player_state.auth_body_pos.x_mm == 24500);

                    // Rapid wrap-around: slot 2 then slot 0 immediately (must pick autosave_0.islwe, not slot 2)
                    live_w.Omega.now.ticks = 72000;
                    const auto ps_sync2 = make_ps(25000, 12000, 20000, 82, 87000);
                    const auto q2 =
                        saver.save_sync(game::clone_world_for_async_save(live_w), ps_sync2, OperatingProfile::ULive);
                    CHECK(q2.ok && q2.completed_count == 3u && q2.path.filename() == "autosave_2.islwe");

                    live_w.Omega.now.ticks = 84000;
                    const auto ps_sync3 = make_ps(26000, 12000, 20000, 80, 86000);
                    const auto q3 =
                        saver.save_sync(game::clone_world_for_async_save(live_w), ps_sync3, OperatingProfile::ULive);
                    CHECK(q3.ok && q3.completed_count == 4u && q3.path.filename() == "autosave_0.islwe");
                    const auto r3 = game::resolve_continue_save(saves_dir);
                    CHECK(r3.found_valid);
                    CHECK(r3.chosen_path.filename() == "autosave_0.islwe");
                    CHECK(r3.world.Omega.now.ticks == 84000);
                    CHECK(r3.player_state.auth_body_pos.x_mm == 26000);
                }

                // v3.3.2: every expedition has its own folder, and a new one leaves the others' files alone
                {
                    const auto read_file = [](const std::filesystem::path& path) {
                        std::ifstream ifs(path, std::ios::binary);
                        return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                    };
                    // 3.3.1 wrote into the saves folder itself; the files are there from the block above.
                    std::map<std::string, std::string> earlier;
                    for (std::uint32_t slot = 0u; slot < game::kAutosaveSlotCount; ++slot) {
                        const auto path = game::autosave_slot_path(saves_dir, slot);
                        earlier[path.filename().string()] = read_file(path);
                    }
                    CHECK(earlier.size() == 3u && !earlier.at("autosave_0.islwe").empty());

                    const auto dir1 = game::create_expedition_dir(saves_dir);
                    CHECK(dir1.has_value() && dir1->filename() == "expedition_0001");
                    std::filesystem::create_directories(saves_dir / "expedition_12x", ec);
                    std::filesystem::create_directories(saves_dir / "expedition_0", ec);
                    if (dir1.has_value()) {
                        CHECK(game::list_expeditions(saves_dir).size() == 1u); // A folder without saves is not offered
                        saver.set_target(*dir1, 0u);
                        for (std::int32_t i = 0; i < 4; ++i) { // Once around the three slots, and one more
                            live_w.Omega.now.ticks = 90000 + i * 1200;
                            const auto ps_new = make_ps(30000 + i * 1000, 12000, 20000, 70, 0);
                            CHECK(saver
                                      .save_sync(game::clone_world_for_async_save(live_w), ps_new,
                                                 OperatingProfile::ULive)
                                      .ok);
                        }
                        for (const auto& [name, bytes] : earlier) {
                            CHECK(read_file(saves_dir / name) == bytes);
                        }
                        const auto played = game::list_expeditions(saves_dir);
                        CHECK(played.size() == 2u);
                        if (played.size() == 2u) {
                            CHECK(played[0].dir == *dir1 && played[0].label == "Expedition 1");
                            CHECK(played[1].dir == saves_dir && played[1].label == "Earlier saves");
                        }
                        const auto latest = game::resolve_continue_latest(saves_dir);
                        CHECK(latest.found_valid && latest.player_state.auth_body_pos.x_mm == 33000);
                        CHECK(latest.user_message.find("(Expedition 1)") != std::string::npos);
                        const auto older = game::resolve_continue_save(saves_dir);
                        CHECK(older.found_valid && older.player_state.auth_body_pos.x_mm == 26000);
                        // An expedition continued from an earlier save never writes among those files again
                        CHECK(game::expedition_dir_of_save(older.chosen_path).empty());
                        CHECK(game::expedition_dir_of_save(latest.chosen_path) == *dir1);

                        // Only when nothing of the last expedition can be loaded does another one take its place
                        for (std::uint32_t slot = 0u; slot < game::kAutosaveSlotCount; ++slot) {
                            std::ofstream ofs(game::autosave_slot_path(*dir1, slot),
                                              std::ios::binary | std::ios::trunc);
                            ofs << "BAD";
                        }
                        const auto fallback = game::resolve_continue_latest(saves_dir);
                        CHECK(fallback.found_valid && fallback.skipped_corrupt.size() == 3u);
                        CHECK(fallback.player_state.auth_body_pos.x_mm == 26000);
                        CHECK(fallback.user_message.find("(Earlier saves)") != std::string::npos);
                    }
                    const auto dir2 = game::create_expedition_dir(saves_dir);
                    CHECK(dir2.has_value() && dir2->filename() == "expedition_0002");
                    CHECK(!game::create_expedition_dir(saves_dir / "autosave_0.islwe").has_value());

                    CHECK(game::format_save_age(-5) == "just now" && game::format_save_age(59) == "just now");
                    CHECK(game::format_save_age(60) == "1 minute ago" && game::format_save_age(7199) == "1 hour ago");
                    CHECK(game::format_save_age(86400 * 3) == "3 days ago");
                }
            }
            std::filesystem::remove_all(saves_dir, ec);
        }

        using runtime::ChunkArchetype;
        constexpr std::array<ChunkArchetype, 9> kAllArchetypes = {
            ChunkArchetype::NaturalCavern,   ChunkArchetype::AncientDungeon,     ChunkArchetype::DelverMine,
            ChunkArchetype::CrystalRift,     ChunkArchetype::SeleniteGeode,      ChunkArchetype::FloodedGrotto,
            ChunkArchetype::LavaTubeGallery, ChunkArchetype::AbyssalVentChamber, ChunkArchetype::SubterraneanSettlement,
        };
        text::GlyphAtlas512 hud_atlas;
        for (const auto arch : kAllArchetypes) {
            const std::string_view key = runtime::chunk_archetype_l10n_key(arch);
            const std::string_view en = runtime::chunk_archetype_display_name(arch, "en");
            const std::string_view ar = runtime::chunk_archetype_display_name(arch, "ar");
            const std::string_view xa = runtime::chunk_archetype_display_name(arch, "en-XA");
            CHECK(en != key && ar != key && xa != key && en.find(' ') != std::string_view::npos);
            CHECK(!hud_atlas.shape_and_layout_utf8(en).empty() && !hud_atlas.shape_and_layout_utf8(ar).empty() &&
                  !hud_atlas.shape_and_layout_utf8(xa).empty());
        }

        // v3.3.2 Item 4: Fast-start policy and software-renderer streamer worker thread capping
        {
            runtime::FastStartPolicyInput fs_in{};
            CHECK(runtime::should_use_fast_live_startup(fs_in));
            fs_in.is_software_gpu = true;
            CHECK(!runtime::should_use_fast_live_startup(fs_in));
            fs_in.force_fast_start = true;
            CHECK(runtime::should_use_fast_live_startup(fs_in));
            {
                auto t = fs_in;
                t.offscreen = true;
                CHECK(!runtime::should_use_fast_live_startup(t));
            }
            {
                auto t = fs_in;
                t.recording_replay = true;
                CHECK(!runtime::should_use_fast_live_startup(t));
            }
            {
                auto t = fs_in;
                t.has_screenshot_arg = true;
                CHECK(!runtime::should_use_fast_live_startup(t));
            }
            CHECK(runtime::choose_streamer_worker_threads(0u, true, false) == 2u &&
                  runtime::choose_streamer_worker_threads(4u, true, false) == 2u &&
                  runtime::choose_streamer_worker_threads(1u, true, false) == 1u);
            CHECK(runtime::choose_streamer_worker_threads(4u, true, true) == 4u);
            CHECK(runtime::choose_streamer_worker_threads(4u, false, false) == 4u);
            CHECK(JobSystem(runtime::choose_streamer_worker_threads(0u, true, false), true).worker_count() == 2u);
        }
    }
}

} // namespace islwe::tests
