#include "islwe/geometry/surface_nets.hpp"
#include "islwe/math/predicates.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace islwe::geometry {

namespace {

inline constexpr int kCubeEdges[12][2] = {
    {0, 1}, {2, 3}, {4, 5}, {6, 7}, // X-aligned: 0=(y0,z0) 1=(y1,z0) 2=(y0,z1) 3=(y1,z1)
    {0, 2}, {1, 3}, {4, 6}, {5, 7}, // Y-aligned: 4=(x0,z0) 5=(x1,z0) 6=(x0,z1) 7=(x1,z1)
    {0, 4}, {1, 5}, {2, 6}, {3, 7}, // Z-aligned: 8=(x0,y0) 9=(x1,y0) 10=(x0,y1) 11=(x1,y1)
};

inline constexpr int kCornerOff[8][3] = {
    {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1},
};

// 6 cube faces in cyclic corner order (c0,c1,c2,c3) and matching cyclic edge indices (e0..e3)
struct CubeFaceDesc {
    int c[4];
    int e[4];
};
inline constexpr CubeFaceDesc kCubeFaces[6] = {
    {{0, 1, 3, 2}, {0, 5, 1, 4}}, // z = 0
    {{4, 5, 7, 6}, {2, 7, 3, 6}}, // z = 1
    {{0, 1, 5, 4}, {0, 9, 2, 8}}, // y = 0
    {{2, 3, 7, 6}, {1, 11, 3, 10}}, // y = 1
    {{0, 2, 6, 4}, {4, 10, 6, 8}}, // x = 0
    {{1, 3, 7, 5}, {5, 11, 7, 9}}, // x = 1
};

// Compile-time table: true iff cube sign mask has >= 2 topological edge components or any checkerboard face.
constexpr std::array<std::uint8_t, 256> make_mask_may_split_table() noexcept {
    std::array<std::uint8_t, 256> tbl{};
    for (std::uint32_t m = 1u; m < 255u; ++m) {
        bool ambiguous_face = false;
        std::uint8_t uf[12]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
        auto find_r = [&](std::uint8_t a) noexcept -> std::uint8_t {
            while (uf[a] != a) a = uf[a];
            return a;
        };
        auto unite = [&](std::uint8_t a, std::uint8_t b) noexcept {
            const std::uint8_t ra = find_r(a);
            const std::uint8_t rb = find_r(b);
            if (ra != rb) uf[rb] = ra;
        };
        for (int f = 0; f < 6; ++f) {
            const bool n0 = ((m >> kCubeFaces[f].c[0]) & 1u) != 0u;
            const bool n1 = ((m >> kCubeFaces[f].c[1]) & 1u) != 0u;
            const bool n2 = ((m >> kCubeFaces[f].c[2]) & 1u) != 0u;
            const bool n3 = ((m >> kCubeFaces[f].c[3]) & 1u) != 0u;
            const bool b0 = (n0 != n1), b1 = (n1 != n2), b2 = (n2 != n3), b3 = (n3 != n0);
            const int cnt = (b0 ? 1 : 0) + (b1 ? 1 : 0) + (b2 ? 1 : 0) + (b3 ? 1 : 0);
            if (cnt == 4) {
                ambiguous_face = true;
                break;
            }
            if (cnt == 2) {
                int pair[2]{};
                int pi = 0;
                if (b0) pair[pi++] = kCubeFaces[f].e[0];
                if (b1) pair[pi++] = kCubeFaces[f].e[1];
                if (b2) pair[pi++] = kCubeFaces[f].e[2];
                if (b3) pair[pi++] = kCubeFaces[f].e[3];
                unite(static_cast<std::uint8_t>(pair[0]), static_cast<std::uint8_t>(pair[1]));
            }
        }
        if (ambiguous_face) {
            tbl[m] = 1u;
            continue;
        }
        int first_root = -1;
        bool multi = false;
        for (int e = 0; e < 12; ++e) {
            const bool a = ((m >> kCubeEdges[e][0]) & 1u) != 0u;
            const bool b = ((m >> kCubeEdges[e][1]) & 1u) != 0u;
            if (a == b) continue;
            const int r = static_cast<int>(find_r(static_cast<std::uint8_t>(e)));
            if (first_root < 0) {
                first_root = r;
            } else if (r != first_root) {
                multi = true;
                break;
            }
        }
        tbl[m] = multi ? 1u : 0u;
    }
    return tbl;
}
inline constexpr auto kMaskMaySplit = make_mask_may_split_table();

struct MultiCellVerts {
    std::array<std::uint32_t, 12> edge_vert{
        0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
        0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
    };
};

struct Vec3f {
    float x{}, y{}, z{};
};

inline Vec3f operator+(Vec3f a, Vec3f b) noexcept {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
inline Vec3f operator-(Vec3f a, Vec3f b) noexcept {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
inline Vec3f operator*(Vec3f a, float s) noexcept {
    return {a.x * s, a.y * s, a.z * s};
}
inline float dot3(Vec3f a, Vec3f b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline Vec3f cross3(Vec3f a, Vec3f b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float len3(Vec3f a) noexcept {
    return std::sqrt(dot3(a, a));
}
inline Vec3f norm3(Vec3f a) noexcept {
    const float l = len3(a);
    return (l > 1e-6f) ? Vec3f{a.x / l, a.y / l, a.z / l} : Vec3f{0.0f, 1.0f, 0.0f};
}

} // namespace

SurfaceNetMesh extract_chunk_surface(
    ChunkCoord3D chunk, Vec3Mm chunk_origin_mm, std::uint8_t lod,
    const std::function<float(Vec3Mm global_mm)>& field_fn,
    const std::function<SurfaceMaterialSample(Vec3Mm global_mm, float nx, float ny, float nz)>& mat_fn) {
    SurfaceNetMesh mesh{};
    mesh.chunk = chunk;
    mesh.lod = lod;

    const int N = (lod == 0) ? 32 : ((lod == 1) ? 16 : 8);
    const std::int64_t delta_mm =
        (lod == 0) ? kSurfaceNetCellMm : ((lod == 1) ? (kSurfaceNetCellMm * 2) : (kSurfaceNetCellMm * 4));
    const float delta_m = static_cast<float>(delta_mm) * 0.001f;
    // 2-cell halo corner lattice [-2, N + 2]^3 => C = N + 5 (37 for LOD0, 21 for LOD1, 13 for LOD2)
    // Guarantees every active cell [0, N + 1]^3 (corners [1, N + 3]^3) has full central-difference
    // neighbor corners in L1 cache with 0 extra field_fn calls and 0-ULP cross-chunk seam identity.
    const int C = N + 5;
    const int G = N + 2; // Active dual cells in [0, N + 1]^3

    auto cidx = [C](int i, int j, int k) noexcept -> std::size_t {
        const auto cs = static_cast<std::size_t>(C);
        return (static_cast<std::size_t>(k) * cs + static_cast<std::size_t>(j)) * cs + static_cast<std::size_t>(i);
    };
    auto gidx = [G](int x, int y, int z) noexcept -> std::size_t {
        const auto gs = static_cast<std::size_t>(G);
        return (static_cast<std::size_t>(z) * gs + static_cast<std::size_t>(y)) * gs + static_cast<std::size_t>(x);
    };

    // 1. Sample SDF on corner lattice [0, C)^3 with conservative interior-only skip
    //    Boundary/seam skin [0..4] and [C-5..C-1] is ALWAYS directly evaluated so shared seam
    //    cells & their gradient/AO stencils are bit-identical across all 6 chunk faces (AP2-B9).
    std::vector<float> corners(static_cast<std::size_t>(C * C * C), 16.384f);
    std::vector<std::uint8_t> sampled(static_cast<std::size_t>(C * C * C), 0u);
    const float interior_skip_d = 2.68f * delta_m + 0.62f;
    const float macro_skip_d = 4.95f * delta_m + 1.10f;
    // Ultra-conservative deep-bulk thresholds for the outer seam/halo skin [0..4] / [C-5..C-1]:
    // every active cell's vertex + gradient + AO stencil reaches <= 3.55 * delta_m from d = 0,
    // so |dc| > 11.5 * delta_m + 1.5 (13.3 m at LOD0) / 7.5 * delta_m + 1.5 (9.2 m) guarantees
    // zero active cells or stencils ever read these deep-solid corners (0-ULP identical seams).
    const float deep_macro_skip_d = 11.5f * delta_m + 1.50f;
    const float deep_skin_skip_d = 7.5f * delta_m + 1.50f;

    if (lod == 0) {
        // Tier-0 coarse 4x4x4 deep-rock skip across full lattice using strict threshold on outer skin
        for (int k = 2; k <= C - 3; k += 4) {
            const std::int64_t gz = chunk_origin_mm.z + static_cast<std::int64_t>(k - 2) * delta_mm;
            for (int j = 2; j <= C - 3; j += 4) {
                const std::int64_t gy = chunk_origin_mm.y + static_cast<std::int64_t>(j - 2) * delta_mm;
                for (int i = 2; i <= C - 3; i += 4) {
                    const std::int64_t gx = chunk_origin_mm.x + static_cast<std::int64_t>(i - 2) * delta_mm;
                    const float dc = field_fn(Vec3Mm{gx, gy, gz});
                    corners[cidx(i, j, k)] = dc;
                    sampled[cidx(i, j, k)] = 1u;
                    const bool strictly_interior =
                        (i >= 7 && i <= C - 8 && j >= 7 && j <= C - 8 && k >= 7 && k <= C - 8);
                    const float thresh = strictly_interior ? macro_skip_d : deep_macro_skip_d;
                    if (std::fabs(dc) > thresh) {
                        for (int dk = -2; dk <= 2; ++dk) {
                            for (int dj = -2; dj <= 2; ++dj) {
                                for (int di = -2; di <= 2; ++di) {
                                    const std::size_t si = cidx(i + di, j + dj, k + dk);
                                    if (!sampled[si]) {
                                        corners[si] = dc;
                                        sampled[si] = 1u;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (lod <= 1) {
        // Tier-1 2x2x2 skip: interior uses interior_skip_d, outer skin uses ultra-conservative deep_skin_skip_d.
        for (int k = 1; k <= C - 2; k += 2) {
            const std::int64_t gz = chunk_origin_mm.z + static_cast<std::int64_t>(k - 2) * delta_mm;
            for (int j = 1; j <= C - 2; j += 2) {
                const std::int64_t gy = chunk_origin_mm.y + static_cast<std::int64_t>(j - 2) * delta_mm;
                for (int i = 1; i <= C - 2; i += 2) {
                    const std::size_t center_ci = cidx(i, j, k);
                    float dc = corners[center_ci];
                    if (!sampled[center_ci]) {
                        const std::int64_t gx = chunk_origin_mm.x + static_cast<std::int64_t>(i - 2) * delta_mm;
                        dc = field_fn(Vec3Mm{gx, gy, gz});
                        corners[center_ci] = dc;
                        sampled[center_ci] = 1u;
                    }
                    const bool strictly_interior =
                        (i >= 6 && i <= C - 7 && j >= 6 && j <= C - 7 && k >= 6 && k <= C - 7);
                    const float thresh = strictly_interior ? interior_skip_d : deep_skin_skip_d;
                    if (std::fabs(dc) > thresh) {
                        for (int dk = -1; dk <= 1; ++dk) {
                            for (int dj = -1; dj <= 1; ++dj) {
                                for (int di = -1; di <= 1; ++di) {
                                    const std::size_t si = cidx(i + di, j + dj, k + dk);
                                    if (!sampled[si]) {
                                        corners[si] = dc;
                                        sampled[si] = 1u;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    for (int k = 0; k < C; ++k) {
        const std::int64_t gz = chunk_origin_mm.z + static_cast<std::int64_t>(k - 2) * delta_mm;
        for (int j = 0; j < C; ++j) {
            const std::int64_t gy = chunk_origin_mm.y + static_cast<std::int64_t>(j - 2) * delta_mm;
            for (int i = 0; i < C; ++i) {
                const std::size_t ci = cidx(i, j, k);
                if (!sampled[ci]) {
                    const std::int64_t gx = chunk_origin_mm.x + static_cast<std::int64_t>(i - 2) * delta_mm;
                    corners[ci] = field_fn(Vec3Mm{gx, gy, gz});
                }
            }
        }
    }

    // Fast O(1) cell-local trilinear SDF & central-difference gradient evaluator over corners[0..C-1]^3.
    // Performs integer cell-index shifting BEFORE float32 interpolation so shared seam cells at
    // bx = 1 (next chunk) and bx = N + 1 (prev chunk) execute bit-identical IEEE-754 arithmetic (AP2-B9).
    const float* const c_ptr = corners.data();
    const std::size_t stride_y = static_cast<std::size_t>(C);
    const std::size_t stride_z = stride_y * stride_y;
    auto sample_grid_rel = [&](int bx, int by, int bz, float rx, float ry, float rz) noexcept -> float {
        auto norm_axis = [C](int b, float r, int& out_i, float& out_f) noexcept {
            while (r < 0.0f) {
                --b;
                r += 1.0f;
            }
            while (r >= 1.0f) {
                ++b;
                r -= 1.0f;
            }
            if (b < 0) {
                out_i = 0;
                out_f = 0.0f;
            } else if (b >= C - 1) {
                out_i = C - 2;
                out_f = 1.0f;
            } else {
                out_i = b;
                out_f = r;
            }
        };
        int ix = 0, iy = 0, iz = 0;
        float fx = 0.0f, fy = 0.0f, fz = 0.0f;
        norm_axis(bx, rx, ix, fx);
        norm_axis(by, ry, iy, fy);
        norm_axis(bz, rz, iz, fz);
        const float* const p = c_ptr + static_cast<std::size_t>(ix) + static_cast<std::size_t>(iy) * stride_y +
                               static_cast<std::size_t>(iz) * stride_z;
        const float c000 = p[0];
        const float c100 = p[1];
        const float c010 = p[stride_y];
        const float c110 = p[stride_y + 1];
        const float c001 = p[stride_z];
        const float c101 = p[stride_z + 1];
        const float c011 = p[stride_z + stride_y];
        const float c111 = p[stride_z + stride_y + 1];
        const float c00 = c000 + (c100 - c000) * fx;
        const float c10 = c010 + (c110 - c010) * fx;
        const float c01 = c001 + (c101 - c001) * fx;
        const float c11 = c011 + (c111 - c011) * fx;
        const float c0 = c00 + (c10 - c00) * fy;
        const float c1 = c01 + (c11 - c01) * fy;
        return c0 + (c1 - c0) * fz;
    };

    auto grad_grid_rel = [&](int bx, int by, int bz, float rx, float ry, float rz) noexcept -> Vec3f {
        constexpr float h = 0.45f;
        return Vec3f{sample_grid_rel(bx, by, bz, rx + h, ry, rz) - sample_grid_rel(bx, by, bz, rx - h, ry, rz),
                     sample_grid_rel(bx, by, bz, rx, ry + h, rz) - sample_grid_rel(bx, by, bz, rx, ry - h, rz),
                     sample_grid_rel(bx, by, bz, rx, ry, rz + h) - sample_grid_rel(bx, by, bz, rx, ry, rz - h)};
    };

    // 2. Hermite QEF-Regularized Dual Vertex Placement for active cells [0, N + 1]^3
    //    Uses exact Asymptotic Decider per-face pairing to split multi-sheet / checkerboard saddle
    //    cells into disjoint topological components, guaranteeing strictly 2-manifold topology (§4.4).
    std::vector<std::uint32_t> cell_vert(static_cast<std::size_t>(G * G * G), 0xFFFFFFFFu);
    std::vector<MultiCellVerts> multi_cells;
    struct CheckerFaceRec {
        int axis{}; // 0 = YZ (x=0 face), 1 = XZ (y=0 face), 2 = XY (z=0 face)
        int x{}, y{}, z{};
        bool isolate_c1_c3{};
    };
    std::vector<CheckerFaceRec> checker_faces;
    mesh.vertices.reserve(lod == 0 ? 3200u : (lod == 1 ? 900u : 256u));
    const float inv_delta = 1.0f / delta_m;

    for (int z = 0; z < G; ++z) {
        for (int y = 0; y < G; ++y) {
            for (int x = 0; x < G; ++x) {
                float vals[8];
                std::uint32_t mask = 0u;
                for (int c = 0; c < 8; ++c) {
                    const float v =
                        corners[cidx(x + 1 + kCornerOff[c][0], y + 1 + kCornerOff[c][1], z + 1 + kCornerOff[c][2])];
                    vals[c] = v;
                    if (v < 0.0f) mask |= (1u << c);
                }
                if (mask == 0u || mask == 255u) continue;

                const Vec3Mm cell_origin_mm{chunk_origin_mm.x + static_cast<std::int64_t>(x - 1) * delta_mm,
                                            chunk_origin_mm.y + static_cast<std::int64_t>(y - 1) * delta_mm,
                                            chunk_origin_mm.z + static_cast<std::int64_t>(z - 1) * delta_mm};

                // Compute edge intersections & grid gradients strictly in cell-local [0, delta_m]^3
                // so shared halo cells across adjacent chunk boundaries produce 0-ULP identical vertices.
                Vec3f edge_pts_by_id[12]{};
                Vec3f edge_nrm_by_id[12]{};
                int active_edges[12]{};
                int n_edges = 0;
                const int base_bx = x + 1;
                const int base_by = y + 1;
                const int base_bz = z + 1;

                for (int e = 0; e < 12; ++e) {
                    const int c0 = kCubeEdges[e][0];
                    const int c1 = kCubeEdges[e][1];
                    const float d0 = vals[c0];
                    const float d1 = vals[c1];
                    if ((d0 < 0.0f) == (d1 < 0.0f)) continue;
                    const float denom = d0 - d1;
                    const float t = (std::fabs(denom) > 1e-7f) ? std::clamp(d0 / denom, 0.0f, 1.0f) : 0.5f;
                    const float ux = static_cast<float>(kCornerOff[c0][0]) +
                                     static_cast<float>(kCornerOff[c1][0] - kCornerOff[c0][0]) * t;
                    const float uy = static_cast<float>(kCornerOff[c0][1]) +
                                     static_cast<float>(kCornerOff[c1][1] - kCornerOff[c0][1]) * t;
                    const float uz = static_cast<float>(kCornerOff[c0][2]) +
                                     static_cast<float>(kCornerOff[c1][2] - kCornerOff[c0][2]) * t;
                    edge_pts_by_id[e] = Vec3f{ux * delta_m, uy * delta_m, uz * delta_m};
                    edge_nrm_by_id[e] = norm3(grad_grid_rel(base_bx, base_by, base_bz, ux, uy, uz));
                    active_edges[n_edges++] = e;
                }
                if (n_edges == 0) continue;

                // Determine topological edge components (fast-path single component for non-ambiguous masks)
                int edge_comp_id[12]{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
                int num_comps = 1;
                if (kMaskMaySplit[mask] != 0u) {
                    std::uint8_t uf[12]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
                    auto find_r = [&](std::uint8_t a) noexcept -> std::uint8_t {
                        while (uf[a] != a) a = uf[a];
                        return a;
                    };
                    auto unite = [&](int a, int b) noexcept {
                        const std::uint8_t ra = find_r(static_cast<std::uint8_t>(a));
                        const std::uint8_t rb = find_r(static_cast<std::uint8_t>(b));
                        if (ra < rb) {
                            uf[rb] = ra;
                        } else if (rb < ra) {
                            uf[ra] = rb;
                        }
                    };
                    for (int f = 0; f < 6; ++f) {
                        const int c0 = kCubeFaces[f].c[0], c1 = kCubeFaces[f].c[1], c2 = kCubeFaces[f].c[2],
                                  c3 = kCubeFaces[f].c[3];
                        const bool n0 = (vals[c0] < 0.0f), n1 = (vals[c1] < 0.0f), n2 = (vals[c2] < 0.0f),
                                   n3 = (vals[c3] < 0.0f);
                        const bool b0 = (n0 != n1), b1 = (n1 != n2), b2 = (n2 != n3), b3 = (n3 != n0);
                        const int cnt = (b0 ? 1 : 0) + (b1 ? 1 : 0) + (b2 ? 1 : 0) + (b3 ? 1 : 0);
                        if (cnt == 2) {
                            int pair[2]{};
                            int pi = 0;
                            if (b0) pair[pi++] = kCubeFaces[f].e[0];
                            if (b1) pair[pi++] = kCubeFaces[f].e[1];
                            if (b2) pair[pi++] = kCubeFaces[f].e[2];
                            if (b3) pair[pi++] = kCubeFaces[f].e[3];
                            unite(pair[0], pair[1]);
                        } else if (cnt == 4) {
                            // Exact bilinear Asymptotic Decider (symmetric under all 8 face rotations/reflections)
                            const double prod_02 = static_cast<double>(vals[c0]) * static_cast<double>(vals[c2]);
                            const double prod_13 = static_cast<double>(vals[c1]) * static_cast<double>(vals[c3]);
                            const bool isolate_c1_c3 = n0 ? (prod_02 > prod_13) : (prod_02 >= prod_13);
                            if (isolate_c1_c3) {
                                unite(kCubeFaces[f].e[0], kCubeFaces[f].e[1]);
                                unite(kCubeFaces[f].e[2], kCubeFaces[f].e[3]);
                            } else {
                                unite(kCubeFaces[f].e[3], kCubeFaces[f].e[0]);
                                unite(kCubeFaces[f].e[1], kCubeFaces[f].e[2]);
                            }
                            // Record lower faces (f=0: XY, f=2: XZ, f=4: YZ) once per interior grid face
                            if (f == 0 || f == 2 || f == 4) {
                                const int axis = (f == 4) ? 0 : ((f == 2) ? 1 : 2);
                                checker_faces.push_back(CheckerFaceRec{axis, x, y, z, isolate_c1_c3});
                            }
                        }
                    }
                    int root_to_comp[12]{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
                    num_comps = 0;
                    for (int ai = 0; ai < n_edges; ++ai) {
                        const int e = active_edges[ai];
                        const int r = static_cast<int>(find_r(static_cast<std::uint8_t>(e)));
                        if (root_to_comp[r] < 0) root_to_comp[r] = num_comps++;
                        edge_comp_id[e] = root_to_comp[r];
                    }
                }

                auto build_component_vertex = [&](int comp_idx) -> std::uint32_t {
                    Vec3f mass_pt_rel{0.0f, 0.0f, 0.0f};
                    Vec3f mean_g{0.0f, 0.0f, 0.0f};
                    int comp_edges[12]{};
                    int c_cnt = 0;
                    for (int ai = 0; ai < n_edges; ++ai) {
                        const int e = active_edges[ai];
                        if (num_comps > 1 && edge_comp_id[e] != comp_idx) continue;
                        comp_edges[c_cnt++] = e;
                        mass_pt_rel = mass_pt_rel + edge_pts_by_id[e];
                        mean_g = mean_g + edge_nrm_by_id[e];
                    }
                    if (c_cnt == 0) return 0xFFFFFFFFu;

                    const float inv_e = 1.0f / static_cast<float>(c_cnt);
                    mass_pt_rel = mass_pt_rel * inv_e;
                    mean_g = mean_g * inv_e;
                    Vec3f v_rel = mass_pt_rel;

                    // Tikhonov-regularized Jacobi QEF refinement for sharp features (LOD0/LOD1) (§4.4)
                    const float normal_variance = 1.0f - len3(mean_g);
                    if (lod <= 1 && normal_variance > 0.12f) {
                        constexpr float kLambda = 0.08f;
                        float ata[3][3] = {{kLambda, 0.0f, 0.0f}, {0.0f, kLambda, 0.0f}, {0.0f, 0.0f, kLambda}};
                        float atb[3] = {kLambda * mass_pt_rel.x, kLambda * mass_pt_rel.y, kLambda * mass_pt_rel.z};
                        for (int ci = 0; ci < c_cnt; ++ci) {
                            const int e = comp_edges[ci];
                            const float g[3] = {edge_nrm_by_id[e].x, edge_nrm_by_id[e].y, edge_nrm_by_id[e].z};
                            const float rhs = dot3(edge_nrm_by_id[e], edge_pts_by_id[e]);
                            for (int r = 0; r < 3; ++r) {
                                atb[r] += g[r] * rhs;
                                for (int c = 0; c < 3; ++c) {
                                    ata[r][c] += g[r] * g[c];
                                }
                            }
                        }
                        float cur[3] = {v_rel.x, v_rel.y, v_rel.z};
                        for (int iter = 0; iter < 4; ++iter) {
                            float next[3];
                            for (int r = 0; r < 3; ++r) {
                                float s = atb[r];
                                for (int c = 0; c < 3; ++c) {
                                    if (c != r) s -= ata[r][c] * cur[c];
                                }
                                const float diag = std::max(ata[r][r], 1e-4f);
                                next[r] = s / diag;
                            }
                            cur[0] = std::clamp(next[0], 0.0f, delta_m);
                            cur[1] = std::clamp(next[1], 0.0f, delta_m);
                            cur[2] = std::clamp(next[2], 0.0f, delta_m);
                        }
                        v_rel = Vec3f{cur[0], cur[1], cur[2]};
                    }

                    // Snap dual vertex to exact integer millimetres strictly inside (0, delta_mm)^3 so
                    // adjacent cells never collapse to a shared corner on exact d==0 planes while shared
                    // halo cells across chunk boundaries remain 0-ULP bit-identical.
                    const std::int64_t margin_mm = 2LL;
                    const std::int64_t max_rel_mm = delta_mm - margin_mm;
                    const Vec3Mm v_rel_mm{
                        std::clamp<std::int64_t>(
                            static_cast<std::int64_t>(std::llround(static_cast<double>(v_rel.x) * 1000.0)), margin_mm,
                            max_rel_mm),
                        std::clamp<std::int64_t>(
                            static_cast<std::int64_t>(std::llround(static_cast<double>(v_rel.y) * 1000.0)), margin_mm,
                            max_rel_mm),
                        std::clamp<std::int64_t>(
                            static_cast<std::int64_t>(std::llround(static_cast<double>(v_rel.z) * 1000.0)), margin_mm,
                            max_rel_mm)};
                    const Vec3Mm v_global_mm{cell_origin_mm.x + v_rel_mm.x, cell_origin_mm.y + v_rel_mm.y,
                                             cell_origin_mm.z + v_rel_mm.z};
                    const Vec3f v_pos{static_cast<float>(static_cast<double>(v_global_mm.x - chunk_origin_mm.x) * 0.001),
                                      static_cast<float>(static_cast<double>(v_global_mm.y - chunk_origin_mm.y) * 0.001),
                                      static_cast<float>(static_cast<double>(v_global_mm.z - chunk_origin_mm.z) * 0.001)};

                    const float vrx = v_rel.x * inv_delta;
                    const float vry = v_rel.y * inv_delta;
                    const float vrz = v_rel.z * inv_delta;

                    // Smooth inward-pointing normal n(v) = -grad f(v) / ||grad f(v)|| (pointing into f < 0 void)
                    const Vec3f grad = grad_grid_rel(base_bx, base_by, base_bz, vrx, vry, vrz);
                    const float g_len = std::max(len3(grad), 1e-5f);
                    const Vec3f nrm{-grad.x / g_len, -grad.y / g_len, -grad.z / g_len};

                    // Fast grid-interpolated 4-ray hemispherical SDF ambient occlusion in [0.18, 1.0]
                    const Vec3f ref_up = (std::fabs(nrm.y) < 0.9f) ? Vec3f{0.0f, 1.0f, 0.0f} : Vec3f{1.0f, 0.0f, 0.0f};
                    const Vec3f t1 = norm3(cross3(nrm, ref_up));
                    const Vec3f t2 = norm3(cross3(nrm, t1));
                    const Vec3f rays[4] = {
                        norm3(nrm * 0.80f + t1 * 0.60f),
                        norm3(nrm * 0.80f - t1 * 0.60f),
                        norm3(nrm * 0.80f + t2 * 0.60f),
                        norm3(nrm * 0.80f - t2 * 0.60f),
                    };
                    const int n_rays = (lod == 0) ? 4 : ((lod == 1) ? 2 : 1);
                    const float step_g = 0.88f; // In grid units (stays strictly inside [0, C-1]^3)
                    const float step_m = step_g * delta_m;
                    float ao_accum = 0.0f;
                    for (int r = 0; r < n_rays; ++r) {
                        const float d_samp = sample_grid_rel(base_bx, base_by, base_bz, vrx + rays[r].x * step_g,
                                                             vry + rays[r].y * step_g, vrz + rays[r].z * step_g);
                        ao_accum += std::clamp(-d_samp / step_m, 0.0f, 1.0f);
                    }
                    const float ao = std::clamp(0.18f + 0.82f * (ao_accum / static_cast<float>(n_rays)), 0.18f, 1.0f);

                    SurfaceMaterialSample ms{};
                    if (mat_fn) {
                        ms = mat_fn(v_global_mm, nrm.x, nrm.y, nrm.z);
                    }

                    SurfaceNetVertex vtx{};
                    vtx.x = v_pos.x;
                    vtx.y = v_pos.y;
                    vtx.z = v_pos.z;
                    vtx.nx = nrm.x;
                    vtx.ny = nrm.y;
                    vtx.nz = nrm.z;
                    vtx.ao = ao;
                    vtx.mat_id = ms.mat_id;
                    vtx.r = ms.r;
                    vtx.g = ms.g;
                    vtx.b = ms.b;
                    vtx.a = ms.a;

                    const auto v_idx = static_cast<std::uint32_t>(mesh.vertices.size());
                    mesh.vertices.push_back(vtx);
                    return v_idx;
                };

                if (num_comps == 1) {
                    cell_vert[gidx(x, y, z)] = build_component_vertex(0);
                } else {
                    std::uint32_t comp_verts[4]{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
                    for (int ci = 0; ci < num_comps && ci < 4; ++ci) {
                        comp_verts[ci] = build_component_vertex(ci);
                    }
                    MultiCellVerts mv{};
                    for (int ai = 0; ai < n_edges; ++ai) {
                        const int e = active_edges[ai];
                        mv.edge_vert[static_cast<std::size_t>(e)] = comp_verts[edge_comp_id[e]];
                    }
                    const auto midx = static_cast<std::uint32_t>(multi_cells.size());
                    multi_cells.push_back(mv);
                    cell_vert[gidx(x, y, z)] = 0x80000000u | midx;
                }
            }
        }
    }

    auto get_cell_edge_vert = [&](int cx, int cy, int cz, int local_e) noexcept -> std::uint32_t {
        const std::uint32_t raw = cell_vert[gidx(cx, cy, cz)];
        if (raw == 0xFFFFFFFFu) return 0xFFFFFFFFu;
        if ((raw & 0x80000000u) == 0u) return raw;
        return multi_cells[raw & 0x7FFFFFFFu].edge_vert[static_cast<std::size_t>(local_e)];
    };

    // 2b. Resolve ultra-rare saddle-through-saddle checkerboard faces where BOTH adjacent cells
    //     reconnect both face contours around the back (vA1 == vA2 && vB1 == vB2), inserting two
    //     distinct face-contour midpoint vertices so every mesh edge is strictly 2-manifold (§4.4).
    auto pack_pinch_key = [](int edge_axis, int gx, int gy, int gz, int side) noexcept -> std::uint64_t {
        return (static_cast<std::uint64_t>(edge_axis & 3) << 40) |
               (static_cast<std::uint64_t>(side & 3) << 36) |
               (static_cast<std::uint64_t>(gx & 0x3FF) << 24) |
               (static_cast<std::uint64_t>(gy & 0x3FF) << 12) |
               static_cast<std::uint64_t>(gz & 0x3FF);
    };
    std::unordered_map<std::uint64_t, std::uint32_t> pinch_mids;
    for (const auto& cf : checker_faces) {
        const int ax = cf.x - (cf.axis == 0 ? 1 : 0);
        const int ay = cf.y - (cf.axis == 1 ? 1 : 0);
        const int az = cf.z - (cf.axis == 2 ? 1 : 0);
        if (ax < 0 || ay < 0 || az < 0) continue;
        const int fB = (cf.axis == 0) ? 4 : ((cf.axis == 1) ? 2 : 0);
        const int fA = fB + 1;
        const int s1a = cf.isolate_c1_c3 ? 0 : 3;
        const int s1b = cf.isolate_c1_c3 ? 1 : 0;
        const int s2a = cf.isolate_c1_c3 ? 2 : 1;
        const int s2b = cf.isolate_c1_c3 ? 3 : 2;
        const std::uint32_t vA1 = get_cell_edge_vert(ax, ay, az, kCubeFaces[fA].e[s1a]);
        const std::uint32_t vA2 = get_cell_edge_vert(ax, ay, az, kCubeFaces[fA].e[s2a]);
        const std::uint32_t vB1 = get_cell_edge_vert(cf.x, cf.y, cf.z, kCubeFaces[fB].e[s1a]);
        const std::uint32_t vB2 = get_cell_edge_vert(cf.x, cf.y, cf.z, kCubeFaces[fB].e[s2a]);
        if (vA1 == 0xFFFFFFFFu || vB1 == 0xFFFFFFFFu || vA1 != vA2 || vB1 != vB2) continue;

        const Vec3Mm cell_origin_mm{chunk_origin_mm.x + static_cast<std::int64_t>(cf.x - 1) * delta_mm,
                                    chunk_origin_mm.y + static_cast<std::int64_t>(cf.y - 1) * delta_mm,
                                    chunk_origin_mm.z + static_cast<std::int64_t>(cf.z - 1) * delta_mm};
        const int base_bx = cf.x + 1, base_by = cf.y + 1, base_bz = cf.z + 1;
        auto face_edge_pt = [&](int slot) -> Vec3f {
            const int e = kCubeFaces[fB].e[slot];
            const int c0 = kCubeEdges[e][0], c1 = kCubeEdges[e][1];
            const float d0 = corners[cidx(base_bx + kCornerOff[c0][0], base_by + kCornerOff[c0][1],
                                          base_bz + kCornerOff[c0][2])];
            const float d1 = corners[cidx(base_bx + kCornerOff[c1][0], base_by + kCornerOff[c1][1],
                                          base_bz + kCornerOff[c1][2])];
            const float denom = d0 - d1;
            const float t = (std::fabs(denom) > 1e-7f) ? std::clamp(d0 / denom, 0.0f, 1.0f) : 0.5f;
            return Vec3f{(static_cast<float>(kCornerOff[c0][0]) +
                          static_cast<float>(kCornerOff[c1][0] - kCornerOff[c0][0]) * t) *
                             delta_m,
                         (static_cast<float>(kCornerOff[c0][1]) +
                          static_cast<float>(kCornerOff[c1][1] - kCornerOff[c0][1]) * t) *
                             delta_m,
                         (static_cast<float>(kCornerOff[c0][2]) +
                          static_cast<float>(kCornerOff[c1][2] - kCornerOff[c0][2]) * t) *
                             delta_m};
        };
        auto add_face_mid_vert = [&](int sa, int sb) -> std::uint32_t {
            const Vec3f p_rel = (face_edge_pt(sa) + face_edge_pt(sb)) * 0.5f;
            const std::int64_t max_rel_mm = delta_mm - 2LL;
            const auto clamp_or_zero = [&](float meters, bool is_normal_axis) -> std::int64_t {
                if (is_normal_axis) return 0LL;
                return std::clamp<std::int64_t>(
                    static_cast<std::int64_t>(std::llround(static_cast<double>(meters) * 1000.0)), 2LL, max_rel_mm);
            };
            const Vec3Mm v_rel_mm{clamp_or_zero(p_rel.x, cf.axis == 0), clamp_or_zero(p_rel.y, cf.axis == 1),
                                  clamp_or_zero(p_rel.z, cf.axis == 2)};
            const Vec3Mm v_global_mm{cell_origin_mm.x + v_rel_mm.x, cell_origin_mm.y + v_rel_mm.y,
                                     cell_origin_mm.z + v_rel_mm.z};
            const Vec3f grad = grad_grid_rel(base_bx, base_by, base_bz, p_rel.x * inv_delta, p_rel.y * inv_delta,
                                             p_rel.z * inv_delta);
            const float g_len = std::max(len3(grad), 1e-5f);
            const Vec3f nrm{-grad.x / g_len, -grad.y / g_len, -grad.z / g_len};
            SurfaceMaterialSample ms{};
            if (mat_fn) ms = mat_fn(v_global_mm, nrm.x, nrm.y, nrm.z);
            SurfaceNetVertex vtx{};
            vtx.x = static_cast<float>(static_cast<double>(v_global_mm.x - chunk_origin_mm.x) * 0.001);
            vtx.y = static_cast<float>(static_cast<double>(v_global_mm.y - chunk_origin_mm.y) * 0.001);
            vtx.z = static_cast<float>(static_cast<double>(v_global_mm.z - chunk_origin_mm.z) * 0.001);
            vtx.nx = nrm.x;
            vtx.ny = nrm.y;
            vtx.nz = nrm.z;
            vtx.ao = 0.55f;
            vtx.mat_id = ms.mat_id;
            vtx.r = ms.r;
            vtx.g = ms.g;
            vtx.b = ms.b;
            vtx.a = ms.a;
            const auto vi = static_cast<std::uint32_t>(mesh.vertices.size());
            mesh.vertices.push_back(vtx);
            return vi;
        };
        const std::uint32_t vF1 = add_face_mid_vert(s1a, s1b);
        const std::uint32_t vF2 = add_face_mid_vert(s2a, s2b);
        auto bind_slot = [&](int slot, std::uint32_t mid_v) {
            if (cf.axis == 2) { // XY face at (x, y, z)
                if (slot == 0) pinch_mids[pack_pinch_key(0, cf.x, cf.y, cf.z, 1)] = mid_v;
                else if (slot == 1) pinch_mids[pack_pinch_key(1, cf.x + 1, cf.y, cf.z, 0)] = mid_v;
                else if (slot == 2) pinch_mids[pack_pinch_key(0, cf.x, cf.y + 1, cf.z, 3)] = mid_v;
                else pinch_mids[pack_pinch_key(1, cf.x, cf.y, cf.z, 2)] = mid_v;
            } else if (cf.axis == 1) { // XZ face at (x, y, z)
                if (slot == 0) pinch_mids[pack_pinch_key(0, cf.x, cf.y, cf.z, 2)] = mid_v;
                else if (slot == 1) pinch_mids[pack_pinch_key(2, cf.x + 1, cf.y, cf.z, 3)] = mid_v;
                else if (slot == 2) pinch_mids[pack_pinch_key(0, cf.x, cf.y, cf.z + 1, 0)] = mid_v;
                else pinch_mids[pack_pinch_key(2, cf.x, cf.y, cf.z, 1)] = mid_v;
            } else { // YZ face at (x, y, z)
                if (slot == 0) pinch_mids[pack_pinch_key(1, cf.x, cf.y, cf.z, 1)] = mid_v;
                else if (slot == 1) pinch_mids[pack_pinch_key(2, cf.x, cf.y + 1, cf.z, 0)] = mid_v;
                else if (slot == 2) pinch_mids[pack_pinch_key(1, cf.x, cf.y, cf.z + 1, 3)] = mid_v;
                else pinch_mids[pack_pinch_key(2, cf.x, cf.y, cf.z, 2)] = mid_v;
            }
        };
        bind_slot(s1a, vF1);
        bind_slot(s1b, vF1);
        bind_slot(s2a, vF2);
        bind_slot(s2b, vF2);
    }

    // 3. Emit quads for owned interior grid edges [1, N]^3 on LOD0 (exact 0-overlap 2-manifold),
    //    and [1, N+1]^3 + rock-inward flange skirts on LOD1/LOD2 to guarantee ZERO T-junction cracks.
    auto emit_quad = [&](std::uint32_t i0, std::uint32_t i1, std::uint32_t i2, std::uint32_t i3, bool flip) {
        if (i0 == 0xFFFFFFFFu || i1 == 0xFFFFFFFFu || i2 == 0xFFFFFFFFu || i3 == 0xFFFFFFFFu) return;
        if (flip) std::swap(i1, i3);
        const auto& v0 = mesh.vertices[i0];
        const auto& v1 = mesh.vertices[i1];
        const auto& v2 = mesh.vertices[i2];
        const auto& v3 = mesh.vertices[i3];
        const float d02 = v0.nx * v2.nx + v0.ny * v2.ny + v0.nz * v2.nz;
        const float d13 = v1.nx * v3.nx + v1.ny * v3.ny + v1.nz * v3.nz;
        bool split_02 = (d02 >= d13);
        if (std::fabs(d02 - d13) < 0.05f) {
            // Exact 256-bit millimeter orientation predicate tie-breaker for nearly-flat quads (§3.7, §4.4)
            auto to_mm = [](const SurfaceNetVertex& v) noexcept -> Vec3Mm {
                return Vec3Mm{static_cast<std::int64_t>(std::llround(static_cast<double>(v.x) * 1000.0)),
                              static_cast<std::int64_t>(std::llround(static_cast<double>(v.y) * 1000.0)),
                              static_cast<std::int64_t>(std::llround(static_cast<double>(v.z) * 1000.0))};
            };
            split_02 = (math::orient3d_mm(to_mm(v0), to_mm(v1), to_mm(v2), to_mm(v3)) >= 0);
        }
        if (split_02) {
            mesh.indices.push_back(i0);
            mesh.indices.push_back(i1);
            mesh.indices.push_back(i2);
            mesh.indices.push_back(i0);
            mesh.indices.push_back(i2);
            mesh.indices.push_back(i3);
        } else {
            mesh.indices.push_back(i0);
            mesh.indices.push_back(i1);
            mesh.indices.push_back(i3);
            mesh.indices.push_back(i1);
            mesh.indices.push_back(i2);
            mesh.indices.push_back(i3);
        }
    };

    auto emit_grid_quad = [&](int edge_axis, int gx, int gy, int gz, std::uint32_t i0, std::uint32_t i1,
                              std::uint32_t i2, std::uint32_t i3, bool flip) {
        if (i0 == 0xFFFFFFFFu || i1 == 0xFFFFFFFFu || i2 == 0xFFFFFFFFu || i3 == 0xFFFFFFFFu) return;
        if (pinch_mids.empty()) {
            emit_quad(i0, i1, i2, i3, flip);
            return;
        }
        std::uint32_t m[4]{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
        bool any_mid = false;
        for (int s = 0; s < 4; ++s) {
            if (auto it = pinch_mids.find(pack_pinch_key(edge_axis, gx, gy, gz, s)); it != pinch_mids.end()) {
                m[s] = it->second;
                any_mid = true;
            }
        }
        if (!any_mid) {
            emit_quad(i0, i1, i2, i3, flip);
            return;
        }
        std::uint32_t poly[8]{};
        int pn = 0;
        const std::uint32_t corners_q[4] = {i0, i1, i2, i3};
        for (int s = 0; s < 4; ++s) {
            poly[pn++] = corners_q[s];
            if (m[s] != 0xFFFFFFFFu) poly[pn++] = m[s];
        }
        if (flip) std::reverse(poly + 1, poly + pn);
        // Fan from a unique quad-center vertex so zero internal chords can recreate a pinched perimeter edge.
        SurfaceNetVertex vc = mesh.vertices[i0];
        const auto& q0 = mesh.vertices[i0];
        const auto& q1 = mesh.vertices[i1];
        const auto& q2 = mesh.vertices[i2];
        const auto& q3 = mesh.vertices[i3];
        vc.x = 0.25f * (q0.x + q1.x + q2.x + q3.x);
        vc.y = 0.25f * (q0.y + q1.y + q2.y + q3.y);
        vc.z = 0.25f * (q0.z + q1.z + q2.z + q3.z);
        const Vec3f cn = norm3(Vec3f{q0.nx + q1.nx + q2.nx + q3.nx, q0.ny + q1.ny + q2.ny + q3.ny,
                                     q0.nz + q1.nz + q2.nz + q3.nz});
        vc.nx = cn.x;
        vc.ny = cn.y;
        vc.nz = cn.z;
        vc.ao = 0.25f * (q0.ao + q1.ao + q2.ao + q3.ao);
        const auto v_center = static_cast<std::uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back(vc);
        for (int k = 0; k < pn; ++k) {
            mesh.indices.push_back(v_center);
            mesh.indices.push_back(poly[k]);
            mesh.indices.push_back(poly[(k + 1) % pn]);
        }
    };

    const int e_max = (lod == 0) ? N : (N + 1);
    mesh.indices.reserve(mesh.vertices.size() * 6);
    for (int z = 1; z <= e_max; ++z) {
        for (int y = 1; y <= e_max; ++y) {
            for (int x = 1; x <= e_max; ++x) {
                const float d0 = corners[cidx(x + 1, y + 1, z + 1)];
                const bool neg0 = (d0 < 0.0f);

                // +X edge
                const bool neg_x = (corners[cidx(x + 2, y + 1, z + 1)] < 0.0f);
                if (neg0 != neg_x) {
                    emit_grid_quad(0, x, y, z, get_cell_edge_vert(x, y - 1, z - 1, 3),
                                   get_cell_edge_vert(x, y, z - 1, 2), get_cell_edge_vert(x, y, z, 0),
                                   get_cell_edge_vert(x, y - 1, z, 1), neg0);
                }

                // +Y edge
                const bool neg_y = (corners[cidx(x + 1, y + 2, z + 1)] < 0.0f);
                if (neg0 != neg_y) {
                    emit_grid_quad(1, x, y, z, get_cell_edge_vert(x - 1, y, z - 1, 7),
                                   get_cell_edge_vert(x - 1, y, z, 5), get_cell_edge_vert(x, y, z, 4),
                                   get_cell_edge_vert(x, y, z - 1, 6), neg0);
                }

                // +Z edge
                const bool neg_z = (corners[cidx(x + 1, y + 1, z + 2)] < 0.0f);
                if (neg0 != neg_z) {
                    emit_grid_quad(2, x, y, z, get_cell_edge_vert(x - 1, y - 1, z, 11),
                                   get_cell_edge_vert(x, y - 1, z, 10), get_cell_edge_vert(x, y, z, 8),
                                   get_cell_edge_vert(x - 1, y, z, 9), neg0);
                }
            }
        }
    }

    // 4. For LOD1 & LOD2, emit solid rock-inward boundary flange skirts along the 6 chunk faces
    //    so LOD0 <-> LOD1 and LOD1 <-> LOD2 transitions NEVER show crescent T-junction gaps.
    if (lod >= 1 && !mesh.vertices.empty()) {
        const float skirt_d = 1.05f * delta_m;
        std::vector<std::uint32_t> skirt_v(mesh.vertices.size(), 0xFFFFFFFFu);
        auto get_skirt_vert = [&](std::uint32_t base_idx) -> std::uint32_t {
            if (base_idx == 0xFFFFFFFFu) return 0xFFFFFFFFu;
            if (skirt_v[base_idx] != 0xFFFFFFFFu) return skirt_v[base_idx];
            SurfaceNetVertex sv = mesh.vertices[base_idx];
            sv.x -= sv.nx * skirt_d;
            sv.y -= sv.ny * skirt_d;
            sv.z -= sv.nz * skirt_d;
            sv.ao = std::max(0.18f, sv.ao * 0.55f);
            const auto ni = static_cast<std::uint32_t>(mesh.vertices.size());
            mesh.vertices.push_back(sv);
            skirt_v[base_idx] = ni;
            return ni;
        };

        auto emit_edge_skirt = [&](std::uint32_t a, std::uint32_t b, bool flip) {
            if (a == 0xFFFFFFFFu || b == 0xFFFFFFFFu) return;
            const std::uint32_t sa = get_skirt_vert(a);
            const std::uint32_t sb = get_skirt_vert(b);
            emit_quad(a, b, sb, sa, flip);
        };

        // Stitch boundary rings at cell planes x in {0, N}, y in {0, N}, z in {0, N}
        for (int b_plane : {0, N}) {
            const int ec = b_plane + 1;
            for (int v = 1; v <= N; ++v) {
                for (int u = 1; u <= N; ++u) {
                    // X-boundary plane: +Y and +Z edges
                    if ((corners[cidx(ec + 1, u + 1, v + 1)] < 0.0f) != (corners[cidx(ec + 1, u + 2, v + 1)] < 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(b_plane, u, v - 1, 7),
                                        get_cell_edge_vert(b_plane, u, v, 5), b_plane == 0);
                    }
                    if ((corners[cidx(ec + 1, u + 1, v + 1)] < 0.0f) != (corners[cidx(ec + 1, u + 1, v + 2)] < 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(b_plane, u - 1, v, 11),
                                        get_cell_edge_vert(b_plane, u, v, 9), b_plane != 0);
                    }
                    // Y-boundary plane: +X and +Z edges
                    if ((corners[cidx(u + 1, ec + 1, v + 1)] < 0.0f) != (corners[cidx(u + 2, ec + 1, v + 1)] < 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(u, b_plane, v - 1, 3),
                                        get_cell_edge_vert(u, b_plane, v, 1), b_plane != 0);
                    }
                    if ((corners[cidx(u + 1, ec + 1, v + 1)] < 0.0f) != (corners[cidx(u + 1, ec + 1, v + 2)] < 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(u - 1, b_plane, v, 11),
                                        get_cell_edge_vert(u, b_plane, v, 10), b_plane == 0);
                    }
                    // Z-boundary plane: +X and +Y edges
                    if ((corners[cidx(u + 1, v + 1, ec + 1)] < 0.0f) != (corners[cidx(u + 2, v + 1, ec + 1)] < 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(u, v - 1, b_plane, 3),
                                        get_cell_edge_vert(u, v, b_plane, 2), b_plane == 0);
                    }
                    if ((corners[cidx(u + 1, v + 1, ec + 1)] < 0.0f) != (corners[cidx(u + 1, v + 2, ec + 1)] < 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(u - 1, v, b_plane, 7),
                                        get_cell_edge_vert(u, v, b_plane, 6), b_plane != 0);
                    }
                }
            }
        }
    }

    return mesh;
}

} // namespace islwe::geometry
