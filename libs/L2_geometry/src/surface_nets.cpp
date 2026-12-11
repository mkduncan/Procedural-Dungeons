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

// Local-cell corner index + canonical axis for each of the 12 cube edges (c0 -> edge axis)
inline constexpr int kCubeEdgeLowerCorner[12] = {0, 2, 4, 6, 0, 1, 4, 5, 0, 1, 2, 3};
inline constexpr int kCubeEdgeAxis[12] = {0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2};

// 6 cube faces in cyclic corner order (c0,c1,c2,c3) and matching cyclic edge indices (e0..e3)
struct CubeFaceDesc {
    int c[4];
    int e[4];
};
inline constexpr CubeFaceDesc kCubeFaces[6] = {
    {{0, 1, 3, 2}, {0, 5, 1, 4}},   // z = 0
    {{4, 5, 7, 6}, {2, 7, 3, 6}},   // z = 1
    {{0, 1, 5, 4}, {0, 9, 2, 8}},   // y = 0
    {{2, 3, 7, 6}, {1, 11, 3, 10}}, // y = 1
    {{0, 2, 6, 4}, {4, 10, 6, 8}},  // x = 0
    {{1, 3, 7, 5}, {5, 11, 7, 9}},  // x = 1
};

// Compile-time table: true iff cube sign mask has >= 2 topological edge components or any checkerboard face.
constexpr std::array<std::uint8_t, 256> make_mask_may_split_table() noexcept {
    std::array<std::uint8_t, 256> tbl{};
    for (std::uint32_t m = 1u; m < 255u; ++m) {
        bool ambiguous_face = false;
        std::uint8_t uf[12]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
        auto find_r = [&](std::uint8_t a) noexcept -> std::uint8_t {
            while (uf[a] != a)
                a = uf[a];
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

inline Vec3Mm shift_axis_mm(Vec3Mm p, std::uint8_t axis, std::int64_t delta_mm) noexcept {
    if (axis == 0u) return Vec3Mm{p.x + delta_mm, p.y, p.z};
    if (axis == 1u) return Vec3Mm{p.x, p.y + delta_mm, p.z};
    return Vec3Mm{p.x, p.y, p.z + delta_mm};
}

// 12-sweep symmetric 3x3 Jacobi eigendecomposition (pure algebraic binary64, zero transcendentals) (§7.2 #3)
inline void jacobi_sym3_12(double a[3][3], double v[3][3]) noexcept {
    v[0][0] = 1.0;
    v[0][1] = 0.0;
    v[0][2] = 0.0;
    v[1][0] = 0.0;
    v[1][1] = 1.0;
    v[1][2] = 0.0;
    v[2][0] = 0.0;
    v[2][1] = 0.0;
    v[2][2] = 1.0;

    for (int sweep = 0; sweep < 12; ++sweep) {
        if (std::fabs(a[0][1]) <= 1e-30 && std::fabs(a[0][2]) <= 1e-30 && std::fabs(a[1][2]) <= 1e-30) break;
        constexpr int kPairs[3][2] = {{0, 1}, {0, 2}, {1, 2}};
        for (int pi = 0; pi < 3; ++pi) {
            const int p = kPairs[pi][0];
            const int q = kPairs[pi][1];
            const double apq = a[p][q];
            if (std::fabs(apq) <= 1e-30) continue;

            const double tau = (a[q][q] - a[p][p]) / (2.0 * apq);
            const double abs_tau = std::fabs(tau);
            const double t = (tau >= 0.0) ? (1.0 / (abs_tau + std::sqrt(1.0 + tau * tau)))
                                          : (-1.0 / (abs_tau + std::sqrt(1.0 + tau * tau)));
            const double c = 1.0 / std::sqrt(1.0 + t * t);
            const double s = t * c;
            const double tau_rot = s / (1.0 + c);

            const double app = a[p][p];
            const double aqq = a[q][q];
            a[p][p] = app - t * apq;
            a[q][q] = aqq + t * apq;
            a[p][q] = 0.0;
            a[q][p] = 0.0;

            const int r = 3 - p - q;
            const double arp = a[r][p];
            const double arq = a[r][q];
            a[r][p] = arp - s * (arq + tau_rot * arp);
            a[p][r] = a[r][p];
            a[r][q] = arq + s * (arp - tau_rot * arq);
            a[q][r] = a[r][q];

            for (int k = 0; k < 3; ++k) {
                const double vkp = v[k][p];
                const double vkq = v[k][q];
                v[k][p] = vkp - s * (vkq + tau_rot * vkp);
                v[k][q] = vkq + s * (vkp - tau_rot * vkq);
            }
        }
    }
}

// Exact algebraic 2x2 symmetric Jacobi solve with singular truncation rank_eps
inline void solve_sym2_truncated(double m00, double m01, double m11, double rhs0, double rhs1, double rank_eps,
                                 double& x0_out, double& x1_out) noexcept {
    double d0 = m00;
    double d1 = m11;
    double c = 1.0;
    double s = 0.0;
    if (std::fabs(m01) > 1e-30) {
        const double tau = (m11 - m00) / (2.0 * m01);
        const double abs_tau = std::fabs(tau);
        const double t = (tau >= 0.0) ? (1.0 / (abs_tau + std::sqrt(1.0 + tau * tau)))
                                      : (-1.0 / (abs_tau + std::sqrt(1.0 + tau * tau)));
        c = 1.0 / std::sqrt(1.0 + t * t);
        s = t * c;
        d0 = m00 - t * m01;
        d1 = m11 + t * m01;
    }
    const double proj0 = c * rhs0 - s * rhs1;
    const double proj1 = s * rhs0 + c * rhs1;
    const double y0 = (d0 > rank_eps) ? (proj0 / d0) : 0.0;
    const double y1 = (d1 > rank_eps) ? (proj1 / d1) : 0.0;
    x0_out = c * y0 + s * y1;
    x1_out = -s * y0 + c * y1;
}

HermiteEdgeCrossing bisect_canonical_edge_12_raw(const CanonicalEdgeKey& key, std::int64_t delta_mm, float d0, float d1,
                                                 SurfaceFieldRawFn field_fn, void* field_ctx,
                                                 SurfaceBoxScopeRawFn scope_fn = nullptr) {
    HermiteEdgeCrossing out{};
    out.key = key;

    const std::int64_t safe_delta = std::max<std::int64_t>(2LL, delta_mm);
    struct ScopedBoxGuard {
        SurfaceBoxScopeRawFn fn{nullptr};
        void* ctx{nullptr};
        ~ScopedBoxGuard() noexcept {
            if (fn != nullptr) fn(ctx, nullptr);
        }
    };
    ScopedBoxGuard box_guard{};
    if (scope_fn != nullptr && field_fn != nullptr) {
        const std::int64_t h_mm = std::max<std::int64_t>(16LL, safe_delta / 32LL);
        const Vec3Mm p1 = shift_axis_mm(key.lower_endpoint_mm, key.axis, safe_delta);
        const AabbMm edge_box{
            Vec3Mm{key.lower_endpoint_mm.x - h_mm, key.lower_endpoint_mm.y - h_mm, key.lower_endpoint_mm.z - h_mm},
            Vec3Mm{p1.x + h_mm, p1.y + h_mm, p1.z + h_mm}};
        scope_fn(field_ctx, &edge_box);
        box_guard = ScopedBoxGuard{scope_fn, field_ctx};
    }

    EdgeParamQ24 lo_q24 = 0u;
    EdgeParamQ24 hi_q24 = (1u << 24);
    std::int64_t lo_mm = 0LL;
    std::int64_t hi_mm = safe_delta;
    EdgeParamQ24 lo_eval_q24 = 0u;
    EdgeParamQ24 hi_eval_q24 = (1u << 24);
    double d_lo = static_cast<double>(d0);
    double d_hi = static_cast<double>(d1);
    const bool pos0 = (d0 > 0.0f);

    // 12 fixed bisection steps (EdgeParamQ24) (§7.2 #2)
    for (int step = 0; step < 12; ++step) {
        const EdgeParamQ24 mid_q24 = (lo_q24 + hi_q24) >> 1u;
        const std::int64_t off_mm = static_cast<std::int64_t>(
            (static_cast<std::uint64_t>(safe_delta) * static_cast<std::uint64_t>(mid_q24)) >> 24);
        if (off_mm > lo_mm && off_mm < hi_mm && field_fn != nullptr) {
            const Vec3Mm p_mid = shift_axis_mm(key.lower_endpoint_mm, key.axis, off_mm);
            const double d_mid = static_cast<double>(field_fn(field_ctx, p_mid));
            if ((d_mid > 0.0) == pos0) {
                lo_q24 = mid_q24;
                lo_mm = off_mm;
                lo_eval_q24 = mid_q24;
                d_lo = d_mid;
            } else {
                hi_q24 = mid_q24;
                hi_mm = off_mm;
                hi_eval_q24 = mid_q24;
                d_hi = d_mid;
            }
        } else {
            const EdgeParamQ24 span = std::max<EdgeParamQ24>(1u, hi_eval_q24 - lo_eval_q24);
            const double frac = static_cast<double>(mid_q24 - lo_eval_q24) / static_cast<double>(span);
            const double d_mid = d_lo + (d_hi - d_lo) * frac;
            if ((d_mid > 0.0) == pos0) {
                lo_q24 = mid_q24;
            } else {
                hi_q24 = mid_q24;
            }
        }
    }

    out.param_q24 = (lo_q24 + hi_q24) >> 1u;
    const std::int64_t final_off_mm = static_cast<std::int64_t>(
        (static_cast<std::uint64_t>(safe_delta) * static_cast<std::uint64_t>(out.param_q24) + (1ull << 23)) >> 24);
    out.pos_mm =
        shift_axis_mm(key.lower_endpoint_mm, key.axis, std::clamp<std::int64_t>(final_off_mm, 0LL, safe_delta));

    // Symmetric central-difference outward rock-to-void unit gradient +grad D(p_e) / ||grad D(p_e)||_2 (§7.2 #2)
    if (field_fn != nullptr) {
        const std::int64_t h_mm = std::max<std::int64_t>(16LL, safe_delta / 32LL);
        const double gx =
            static_cast<double>(field_fn(field_ctx, Vec3Mm{out.pos_mm.x + h_mm, out.pos_mm.y, out.pos_mm.z})) -
            static_cast<double>(field_fn(field_ctx, Vec3Mm{out.pos_mm.x - h_mm, out.pos_mm.y, out.pos_mm.z}));
        const double gy =
            static_cast<double>(field_fn(field_ctx, Vec3Mm{out.pos_mm.x, out.pos_mm.y + h_mm, out.pos_mm.z})) -
            static_cast<double>(field_fn(field_ctx, Vec3Mm{out.pos_mm.x, out.pos_mm.y - h_mm, out.pos_mm.z}));
        const double gz =
            static_cast<double>(field_fn(field_ctx, Vec3Mm{out.pos_mm.x, out.pos_mm.y, out.pos_mm.z + h_mm})) -
            static_cast<double>(field_fn(field_ctx, Vec3Mm{out.pos_mm.x, out.pos_mm.y, out.pos_mm.z - h_mm}));
        const double len = std::sqrt(gx * gx + gy * gy + gz * gz);
        if (len > 1e-12) {
            out.nx = gx / len;
            out.ny = gy / len;
            out.nz = gz / len;
            return out;
        }
    }

    const double sgn = pos0 ? -1.0 : 1.0;
    out.nx = (key.axis == 0u) ? sgn : 0.0;
    out.ny = (key.axis == 1u) ? sgn : 0.0;
    out.nz = (key.axis == 2u) ? sgn : 0.0;
    return out;
}

} // namespace

HermiteEdgeCrossing bisect_canonical_edge_12(const CanonicalEdgeKey& key, std::int64_t delta_mm, float d0, float d1,
                                             const SurfaceFieldFn& field_fn) {
    if (!field_fn) {
        return bisect_canonical_edge_12_raw(key, delta_mm, d0, d1, nullptr, nullptr);
    }
    auto call = [](void* ctx, Vec3Mm p) -> float { return (*static_cast<const SurfaceFieldFn*>(ctx))(p); };
    return bisect_canonical_edge_12_raw(key, delta_mm, d0, d1, call, const_cast<SurfaceFieldFn*>(&field_fn));
}

namespace {
QefSolveResult solve_qef_jacobi_12_ptrs(Vec3Mm cell_origin_mm, std::int64_t delta_mm,
                                        const HermiteEdgeCrossing* const* ptrs_in, std::size_t n) {
    QefSolveResult res{};
    const std::int64_t safe_delta = std::max<std::int64_t>(4LL, delta_mm);
    const std::int64_t margin_mm = 2LL;
    const std::int64_t max_rel_mm = safe_delta - margin_mm;
    if (n == 0u || ptrs_in == nullptr) {
        res.local_mm = Vec3Mm{safe_delta / 2, safe_delta / 2, safe_delta / 2};
        return res;
    }

    const HermiteEdgeCrossing* stack_buf[16];
    std::vector<const HermiteEdgeCrossing*> heap_buf;
    const HermiteEdgeCrossing** sorted = nullptr;
    if (n <= 16u) {
        std::copy(ptrs_in, ptrs_in + n, stack_buf);
        sorted = stack_buf;
    } else {
        heap_buf.assign(ptrs_in, ptrs_in + n);
        sorted = heap_buf.data();
    }
    // Canonical accumulation order invariant to chunk coordinates (§7.2 #3)
    if (n <= 16u) {
        for (std::size_t i = 1; i < n; ++i) {
            const HermiteEdgeCrossing* cur = sorted[i];
            std::size_t j = i;
            while (j > 0 && cur->key < sorted[j - 1]->key) {
                sorted[j] = sorted[j - 1];
                --j;
            }
            sorted[j] = cur;
        }
    } else {
        std::sort(sorted, sorted + n,
                  [](const HermiteEdgeCrossing* a, const HermiteEdgeCrossing* b) { return a->key < b->key; });
    }

    const double delta_m = static_cast<double>(safe_delta) * 0.001;
    constexpr double kQ24Scale = 1.0 / 16777216.0;

    double px_buf[16];
    double py_buf[16];
    double pz_buf[16];
    std::vector<double> px_heap, py_heap, pz_heap;
    double* px = px_buf;
    double* py = py_buf;
    double* pz = pz_buf;
    if (n > 16u) {
        px_heap.resize(n);
        py_heap.resize(n);
        pz_heap.resize(n);
        px = px_heap.data();
        py = py_heap.data();
        pz = pz_heap.data();
    }

    double mx = 0.0, my = 0.0, mz = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const auto& c = *sorted[i];
        const double off_m = (static_cast<double>(c.param_q24) * kQ24Scale) * delta_m;
        double lx = static_cast<double>(c.key.lower_endpoint_mm.x - cell_origin_mm.x) * 0.001;
        double ly = static_cast<double>(c.key.lower_endpoint_mm.y - cell_origin_mm.y) * 0.001;
        double lz = static_cast<double>(c.key.lower_endpoint_mm.z - cell_origin_mm.z) * 0.001;
        if (c.key.axis == 0u) {
            lx += off_m;
        } else if (c.key.axis == 1u) {
            ly += off_m;
        } else {
            lz += off_m;
        }
        px[i] = lx;
        py[i] = ly;
        pz[i] = lz;
        mx += lx;
        my += ly;
        mz += lz;
    }
    const double inv_n = 1.0 / static_cast<double>(n);
    mx *= inv_n;
    my *= inv_n;
    mz *= inv_n;

    double nrm_mat[3][3]{};
    double rhs_r[3]{};
    double c0 = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double nx = sorted[i]->nx;
        const double ny = sorted[i]->ny;
        const double nz = sorted[i]->nz;
        const double d_i = nx * (px[i] - mx) + ny * (py[i] - my) + nz * (pz[i] - mz);
        nrm_mat[0][0] += nx * nx;
        nrm_mat[0][1] += nx * ny;
        nrm_mat[0][2] += nx * nz;
        nrm_mat[1][1] += ny * ny;
        nrm_mat[1][2] += ny * nz;
        nrm_mat[2][2] += nz * nz;
        rhs_r[0] += nx * d_i;
        rhs_r[1] += ny * d_i;
        rhs_r[2] += nz * d_i;
        c0 += d_i * d_i;
    }
    nrm_mat[1][0] = nrm_mat[0][1];
    nrm_mat[2][0] = nrm_mat[0][2];
    nrm_mat[2][1] = nrm_mat[1][2];

    double eig_d[3][3]{
        {nrm_mat[0][0], nrm_mat[0][1], nrm_mat[0][2]},
        {nrm_mat[1][0], nrm_mat[1][1], nrm_mat[1][2]},
        {nrm_mat[2][0], nrm_mat[2][1], nrm_mat[2][2]},
    };
    double eig_v[3][3]{};
    jacobi_sym3_12(eig_d, eig_v);

    const double lambda_max = std::max({0.0, eig_d[0][0], eig_d[1][1], eig_d[2][2]});
    // 2^-40 * lambda_max (§7.2 #3)
    const double rank_eps = 9.094947017729282379150390625e-13 * lambda_max;
    constexpr double kLambda = 0.08;

    std::uint8_t rank = 0u;
    double dy[3]{0.0, 0.0, 0.0};
    for (int k = 0; k < 3; ++k) {
        if (eig_d[k][k] > rank_eps) {
            ++rank;
            const double proj = eig_v[0][k] * rhs_r[0] + eig_v[1][k] * rhs_r[1] + eig_v[2][k] * rhs_r[2];
            const double coeff = proj / (eig_d[k][k] + kLambda);
            dy[0] += coeff * eig_v[0][k];
            dy[1] += coeff * eig_v[1][k];
            dy[2] += coeff * eig_v[2][k];
        }
    }
    res.rank = rank;

    double best_x[3]{mx + dy[0], my + dy[1], mz + dy[2]};
    double m_reg[3][3]{
        {nrm_mat[0][0] + kLambda, nrm_mat[0][1], nrm_mat[0][2]},
        {nrm_mat[1][0], nrm_mat[1][1] + kLambda, nrm_mat[1][2]},
        {nrm_mat[2][0], nrm_mat[2][1], nrm_mat[2][2] + kLambda},
    };
    auto eval_qef_rel = [&](const double y[3]) noexcept -> double {
        double mv[3]{0.0, 0.0, 0.0};
        for (int r = 0; r < 3; ++r) {
            mv[r] = m_reg[r][0] * y[0] + m_reg[r][1] * y[1] + m_reg[r][2] * y[2];
        }
        const double quad = y[0] * mv[0] + y[1] * mv[1] + y[2] * mv[2];
        const double lin = y[0] * rhs_r[0] + y[1] * rhs_r[1] + y[2] * rhs_r[2];
        return c0 + quad - 2.0 * lin;
    };

    const bool inside_box = (best_x[0] >= 0.0 && best_x[0] <= delta_m && best_x[1] >= 0.0 && best_x[1] <= delta_m &&
                             best_x[2] >= 0.0 && best_x[2] <= delta_m);
    if (!inside_box) {
        res.clamped = true;
        double best_e = 1e300;
        const double mass_v[3]{mx, my, mz};
        double cur_x[3]{};

        // 1. Check 6 faces of [0, delta_m]^3
        for (int fixed = 0; fixed < 3; ++fixed) {
            const int u = (fixed == 0) ? 1 : 0;
            const int v = (fixed == 2) ? 1 : 2;
            for (int side = 0; side < 2; ++side) {
                const double x_f = (side == 0) ? 0.0 : delta_m;
                const double y_f = x_f - mass_v[fixed];
                const double sub_r0 = rhs_r[u] - m_reg[u][fixed] * y_f;
                const double sub_r1 = rhs_r[v] - m_reg[v][fixed] * y_f;
                double y_u = 0.0, y_v = 0.0;
                solve_sym2_truncated(m_reg[u][u], m_reg[u][v], m_reg[v][v], sub_r0, sub_r1, rank_eps + kLambda * 0.5,
                                     y_u, y_v);
                const double x_u = mass_v[u] + y_u;
                const double x_v = mass_v[v] + y_v;
                if (x_u >= -1e-9 && x_u <= delta_m + 1e-9 && x_v >= -1e-9 && x_v <= delta_m + 1e-9) {
                    const double y_cand[3]{
                        (fixed == 0)
                            ? y_f
                            : ((u == 0) ? (std::clamp(x_u, 0.0, delta_m) - mx) : (std::clamp(x_v, 0.0, delta_m) - mx)),
                        (fixed == 1)
                            ? y_f
                            : ((u == 1) ? (std::clamp(x_u, 0.0, delta_m) - my) : (std::clamp(x_v, 0.0, delta_m) - my)),
                        (fixed == 2)
                            ? y_f
                            : ((u == 2) ? (std::clamp(x_u, 0.0, delta_m) - mz) : (std::clamp(x_v, 0.0, delta_m) - mz)),
                    };
                    const double e = eval_qef_rel(y_cand);
                    if (e < best_e) {
                        best_e = e;
                        best_x[0] = mx + y_cand[0];
                        best_x[1] = my + y_cand[1];
                        best_x[2] = mz + y_cand[2];
                    }
                }
            }
        }

        // 2. Check 12 edges (and 8 corners inherently via clamping)
        for (int free_ax = 0; free_ax < 3; ++free_ax) {
            const int a1 = (free_ax + 1) % 3;
            const int a2 = (free_ax + 2) % 3;
            for (int s1 = 0; s1 < 2; ++s1) {
                for (int s2 = 0; s2 < 2; ++s2) {
                    const double x1 = (s1 == 0) ? 0.0 : delta_m;
                    const double x2 = (s2 == 0) ? 0.0 : delta_m;
                    const double y1 = x1 - mass_v[a1];
                    const double y2 = x2 - mass_v[a2];
                    const double num = rhs_r[free_ax] - m_reg[free_ax][a1] * y1 - m_reg[free_ax][a2] * y2;
                    const double diag = std::max(m_reg[free_ax][free_ax], kLambda);
                    const double x_free = std::clamp(mass_v[free_ax] + num / diag, 0.0, delta_m);
                    cur_x[free_ax] = x_free;
                    cur_x[a1] = x1;
                    cur_x[a2] = x2;
                    const double y_cand[3]{cur_x[0] - mx, cur_x[1] - my, cur_x[2] - mz};
                    const double e = eval_qef_rel(y_cand);
                    if (e < best_e) {
                        best_e = e;
                        best_x[0] = cur_x[0];
                        best_x[1] = cur_x[1];
                        best_x[2] = cur_x[2];
                    }
                }
            }
        }
    }

    const double y_final[3]{best_x[0] - mx, best_x[1] - my, best_x[2] - mz};
    res.residual = std::max(0.0, eval_qef_rel(y_final));
    res.local_mm = Vec3Mm{
        std::clamp<std::int64_t>(static_cast<std::int64_t>(std::llround(best_x[0] * 1000.0)), margin_mm, max_rel_mm),
        std::clamp<std::int64_t>(static_cast<std::int64_t>(std::llround(best_x[1] * 1000.0)), margin_mm, max_rel_mm),
        std::clamp<std::int64_t>(static_cast<std::int64_t>(std::llround(best_x[2] * 1000.0)), margin_mm, max_rel_mm)};
    return res;
}
} // namespace

QefSolveResult solve_qef_jacobi_12(Vec3Mm cell_origin_mm, std::int64_t delta_mm,
                                   std::span<const HermiteEdgeCrossing> crossings) {
    if (crossings.empty()) {
        return solve_qef_jacobi_12_ptrs(cell_origin_mm, delta_mm, nullptr, 0u);
    }
    const std::size_t n = crossings.size();
    const HermiteEdgeCrossing* stack_ptrs[16];
    std::vector<const HermiteEdgeCrossing*> heap_ptrs;
    const HermiteEdgeCrossing** ptrs = stack_ptrs;
    if (n > 16u) {
        heap_ptrs.resize(n);
        ptrs = heap_ptrs.data();
    }
    for (std::size_t i = 0; i < n; ++i) {
        ptrs[i] = &crossings[i];
    }
    return solve_qef_jacobi_12_ptrs(cell_origin_mm, delta_mm, ptrs, n);
}

SurfaceNetMesh extract_surface_grid(ChunkCoord3D chunk, Vec3Mm origin_mm, int cells_per_axis, std::int64_t delta_mm,
                                    std::uint8_t lod_tag, SurfaceFieldRawFn field_fn, void* field_ctx,
                                    SurfaceMaterialRawFn mat_fn, void* mat_ctx, bool emit_lod_skirts,
                                    SurfaceBoxScopeRawFn scope_fn) {
    SurfaceNetMesh mesh{};
    mesh.chunk = chunk;
    mesh.lod = lod_tag;
    if (field_fn == nullptr || cells_per_axis <= 0 || delta_mm < 4LL) return mesh;

    const int N = cells_per_axis;
    const float delta_m = static_cast<float>(delta_mm) * 0.001f;
    // 2-cell halo corner lattice [-2, N + 2]^3 => C = N + 5
    // Shared boundary faces, edges, and corners evaluate identical global integer inputs across adjacent chunks.
    const int C = N + 5;
    const int G =
        emit_lod_skirts ? (N + 2) : (N + 1); // Active dual cells ([0, N]^3 on LOD0, [0, N+1]^3 on coarse LODs)
    const auto cs = static_cast<std::size_t>(C);
    const std::size_t total_corner_slots = cs * cs * cs;
    const auto gs = static_cast<std::size_t>(G);
    const std::size_t total_cell_slots = gs * gs * gs;

    auto cidx = [cs](int i, int j, int k) noexcept -> std::size_t {
        return (static_cast<std::size_t>(k) * cs + static_cast<std::size_t>(j)) * cs + static_cast<std::size_t>(i);
    };
    auto gidx = [gs](int x, int y, int z) noexcept -> std::size_t {
        return (static_cast<std::size_t>(z) * gs + static_cast<std::size_t>(y)) * gs + static_cast<std::size_t>(x);
    };

    // 1. Sample SDF on corner lattice [0, C)^3 with conservative interior & outer-skin skip.
    //    sampled encoding: 0 = unsampled, 1 = skin-skipped (lazily upgraded if read by an active cell),
    //    2 = directly evaluated, 3 = interior-skipped ([5, C-6]^3 exact legacy behavior).
    std::vector<float> corners(total_corner_slots, -16.384f);
    std::vector<std::uint8_t> sampled(total_corner_slots, 0u);
    const float interior_skip_d = 2.68f * delta_m + 0.62f;
    const float macro_skip_d = 4.95f * delta_m + 1.10f;
    const float skin_interior_skip_d = 4.20f * delta_m + 1.00f;
    const float skin_macro_skip_d = 6.20f * delta_m + 1.40f;
    auto is_skin = [C](int i, int j, int k) noexcept -> bool {
        return i < 5 || i >= C - 5 || j < 5 || j >= C - 5 || k < 5 || k >= C - 5;
    };

    if (N >= 24) {
        // Skin Tier-0 4x4x4 probe strictly restricted to filling skin corners (LOD0)
        for (int pk = 2; pk <= C - 3; pk += 4) {
            const std::int64_t gz = origin_mm.z + static_cast<std::int64_t>(pk - 2) * delta_mm;
            for (int pj = 2; pj <= C - 3; pj += 4) {
                const std::int64_t gy = origin_mm.y + static_cast<std::int64_t>(pj - 2) * delta_mm;
                for (int pi = 2; pi <= C - 3; pi += 4) {
                    if (!is_skin(pi, pj, pk)) continue;
                    const std::size_t ci = cidx(pi, pj, pk);
                    const std::int64_t gx = origin_mm.x + static_cast<std::int64_t>(pi - 2) * delta_mm;
                    const float dc = field_fn(field_ctx, Vec3Mm{gx, gy, gz});
                    corners[ci] = dc;
                    sampled[ci] = 2u;
                    if (std::fabs(dc) > skin_macro_skip_d) {
                        const int k_lo = std::max(0, pk - 2);
                        const int k_hi = std::min(C - 1, pk + 2);
                        const int j_lo = std::max(0, pj - 2);
                        const int j_hi = std::min(C - 1, pj + 2);
                        const int i_lo = std::max(0, pi - 2);
                        const int i_hi = std::min(C - 1, pi + 2);
                        for (int kk = k_lo; kk <= k_hi; ++kk) {
                            for (int jj = j_lo; jj <= j_hi; ++jj) {
                                for (int ii = i_lo; ii <= i_hi; ++ii) {
                                    if (!is_skin(ii, jj, kk)) continue;
                                    const std::size_t si = cidx(ii, jj, kk);
                                    if (sampled[si] == 0u) {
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

    if (N >= 24) {
        // Skin Tier-1 2x2x2 probe strictly restricted to filling skin corners (LOD0)
        for (int pk = 1; pk <= C - 2; pk += 2) {
            const std::int64_t gz = origin_mm.z + static_cast<std::int64_t>(pk - 2) * delta_mm;
            for (int pj = 1; pj <= C - 2; pj += 2) {
                const std::int64_t gy = origin_mm.y + static_cast<std::int64_t>(pj - 2) * delta_mm;
                for (int pi = 1; pi <= C - 2; pi += 2) {
                    if (!is_skin(pi, pj, pk)) continue;
                    const std::size_t center_ci = cidx(pi, pj, pk);
                    float dc = corners[center_ci];
                    if (sampled[center_ci] != 0u) continue;
                    const std::int64_t gx = origin_mm.x + static_cast<std::int64_t>(pi - 2) * delta_mm;
                    dc = field_fn(field_ctx, Vec3Mm{gx, gy, gz});
                    corners[center_ci] = dc;
                    sampled[center_ci] = 2u;
                    if (std::fabs(dc) > skin_interior_skip_d) {
                        const int k_lo = std::max(0, pk - 1);
                        const int k_hi = std::min(C - 1, pk + 1);
                        const int j_lo = std::max(0, pj - 1);
                        const int j_hi = std::min(C - 1, pj + 1);
                        const int i_lo = std::max(0, pi - 1);
                        const int i_hi = std::min(C - 1, pi + 1);
                        for (int kk = k_lo; kk <= k_hi; ++kk) {
                            for (int jj = j_lo; jj <= j_hi; ++jj) {
                                for (int ii = i_lo; ii <= i_hi; ++ii) {
                                    if (!is_skin(ii, jj, kk)) continue;
                                    const std::size_t si = cidx(ii, jj, kk);
                                    if (sampled[si] == 0u) {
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

    if (N >= 16) {
        // Tier-0 coarse 4x4x4 interior-only skip strictly filling [5, C-6]^3 (probes in [7, C-8]^3)
        for (int k = 7; k <= C - 8; k += 4) {
            const std::int64_t gz = origin_mm.z + static_cast<std::int64_t>(k - 2) * delta_mm;
            for (int j = 7; j <= C - 8; j += 4) {
                const std::int64_t gy = origin_mm.y + static_cast<std::int64_t>(j - 2) * delta_mm;
                for (int i = 7; i <= C - 8; i += 4) {
                    const std::int64_t gx = origin_mm.x + static_cast<std::int64_t>(i - 2) * delta_mm;
                    const float dc = field_fn(field_ctx, Vec3Mm{gx, gy, gz});
                    corners[cidx(i, j, k)] = dc;
                    sampled[cidx(i, j, k)] = 2u;
                    if (std::fabs(dc) > macro_skip_d) {
                        for (int dk = -2; dk <= 2; ++dk) {
                            for (int dj = -2; dj <= 2; ++dj) {
                                for (int di = -2; di <= 2; ++di) {
                                    const std::size_t si = cidx(i + di, j + dj, k + dk);
                                    if (sampled[si] == 0u) {
                                        corners[si] = dc;
                                        sampled[si] = 3u;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (N >= 12) {
        // Tier-1 2x2x2 interior-only skip strictly filling [5, C-6]^3 (probes in [6, C-7]^3)
        for (int k = 6; k <= C - 7; k += 2) {
            const std::int64_t gz = origin_mm.z + static_cast<std::int64_t>(k - 2) * delta_mm;
            for (int j = 6; j <= C - 7; j += 2) {
                const std::int64_t gy = origin_mm.y + static_cast<std::int64_t>(j - 2) * delta_mm;
                for (int i = 6; i <= C - 7; i += 2) {
                    const std::size_t center_ci = cidx(i, j, k);
                    float dc = corners[center_ci];
                    if (sampled[center_ci] == 0u) {
                        const std::int64_t gx = origin_mm.x + static_cast<std::int64_t>(i - 2) * delta_mm;
                        dc = field_fn(field_ctx, Vec3Mm{gx, gy, gz});
                        corners[center_ci] = dc;
                        sampled[center_ci] = 2u;
                    }
                    if (std::fabs(dc) > interior_skip_d) {
                        for (int dk = -1; dk <= 1; ++dk) {
                            for (int dj = -1; dj <= 1; ++dj) {
                                for (int di = -1; di <= 1; ++di) {
                                    const std::size_t si = cidx(i + di, j + dj, k + dk);
                                    if (sampled[si] == 0u) {
                                        corners[si] = dc;
                                        sampled[si] = 3u;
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
        const std::int64_t gz = origin_mm.z + static_cast<std::int64_t>(k - 2) * delta_mm;
        for (int j = 0; j < C; ++j) {
            const std::int64_t gy = origin_mm.y + static_cast<std::int64_t>(j - 2) * delta_mm;
            for (int i = 0; i < C; ++i) {
                const std::size_t ci = cidx(i, j, k);
                if (sampled[ci] == 0u) {
                    const std::int64_t gx = origin_mm.x + static_cast<std::int64_t>(i - 2) * delta_mm;
                    corners[ci] = field_fn(field_ctx, Vec3Mm{gx, gy, gz});
                    sampled[ci] = 2u;
                }
            }
        }
    }

    // Dense CanonicalEdgeKey Hermite crossing cache: each unique sign-changing edge is bisected ONCE (§7.2 #2)
    std::vector<std::uint32_t> edge_cache_idx(3u * total_corner_slots, 0xFFFFFFFFu);
    std::vector<HermiteEdgeCrossing> edge_cache;
    edge_cache.reserve(N >= 24 ? 8192u : 2048u);

    auto get_or_bisect_edge_idx = [&](int base_bx, int base_by, int base_bz, int local_e, float d0,
                                      float d1) -> std::uint32_t {
        const int lc = kCubeEdgeLowerCorner[local_e];
        const int axis = kCubeEdgeAxis[local_e];
        const int ci = base_bx + kCornerOff[lc][0];
        const int cj = base_by + kCornerOff[lc][1];
        const int ck = base_bz + kCornerOff[lc][2];
        const std::size_t slot = static_cast<std::size_t>(axis) * total_corner_slots + cidx(ci, cj, ck);
        const std::uint32_t existing = edge_cache_idx[slot];
        if (existing != 0xFFFFFFFFu) {
            return existing;
        }
        const CanonicalEdgeKey key{Vec3Mm{origin_mm.x + static_cast<std::int64_t>(ci - 2) * delta_mm,
                                          origin_mm.y + static_cast<std::int64_t>(cj - 2) * delta_mm,
                                          origin_mm.z + static_cast<std::int64_t>(ck - 2) * delta_mm},
                                   static_cast<std::uint8_t>(axis), lod_tag};
        const auto new_idx = static_cast<std::uint32_t>(edge_cache.size());
        edge_cache.push_back(bisect_canonical_edge_12_raw(key, delta_mm, d0, d1, field_fn, field_ctx, scope_fn));
        edge_cache_idx[slot] = new_idx;
        return new_idx;
    };
    auto get_or_bisect_edge = [&](int base_bx, int base_by, int base_bz, int local_e, float d0,
                                  float d1) -> const HermiteEdgeCrossing& {
        return edge_cache[get_or_bisect_edge_idx(base_bx, base_by, base_bz, local_e, d0, d1)];
    };

    // Fast O(1) cell-local trilinear SDF & central-difference gradient evaluator over corners[0..C-1]^3
    const float* const c_ptr = corners.data();
    const std::size_t stride_y = static_cast<std::size_t>(C);
    const std::size_t stride_z = stride_y * stride_y;
    auto sample_grid_rel = [&](int bx, int by, int bz, float rx, float ry, float rz) noexcept -> float {
        auto norm_axis = [C](int b, float r, int& out_i, float& out_f) noexcept {
            if (r < 0.0f) {
                --b;
                r += 1.0f;
                while (r < 0.0f) {
                    --b;
                    r += 1.0f;
                }
            } else if (r >= 1.0f) {
                ++b;
                r -= 1.0f;
                while (r >= 1.0f) {
                    ++b;
                    r -= 1.0f;
                }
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

    // 2. 12-Sweep Jacobi QEF Dual Vertex Placement for active cells [0, N + 1]^3
    std::vector<std::uint32_t> cell_vert(total_cell_slots, 0xFFFFFFFFu);
    std::vector<MultiCellVerts> multi_cells;
    struct CheckerFaceRec {
        int axis{};
        int x{}, y{}, z{};
        bool isolate_c1_c3{};
    };
    std::vector<CheckerFaceRec> checker_faces;
    mesh.vertices.reserve(N >= 24 ? 3200u : 900u);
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
                    if (v > 0.0f) mask |= (1u << c);
                }
                if (mask == 0u || mask == 255u) continue;

                const int base_bx = x + 1;
                const int base_by = y + 1;
                const int base_bz = z + 1;
                if (base_bx <= 5 || base_bx >= C - 7 || base_by <= 5 || base_by >= C - 7 || base_bz <= 5 ||
                    base_bz >= C - 7) {
                    bool upgraded = false;
                    const int k_lo = std::max(0, base_bz - 1);
                    const int k_hi = std::min(C - 1, base_bz + 2);
                    const int j_lo = std::max(0, base_by - 1);
                    const int j_hi = std::min(C - 1, base_by + 2);
                    const int i_lo = std::max(0, base_bx - 1);
                    const int i_hi = std::min(C - 1, base_bx + 2);
                    for (int kk = k_lo; kk <= k_hi; ++kk) {
                        const std::int64_t gz = origin_mm.z + static_cast<std::int64_t>(kk - 2) * delta_mm;
                        for (int jj = j_lo; jj <= j_hi; ++jj) {
                            const std::int64_t gy = origin_mm.y + static_cast<std::int64_t>(jj - 2) * delta_mm;
                            for (int ii = i_lo; ii <= i_hi; ++ii) {
                                const std::size_t ci = cidx(ii, jj, kk);
                                if (sampled[ci] == 1u) {
                                    const std::int64_t gx = origin_mm.x + static_cast<std::int64_t>(ii - 2) * delta_mm;
                                    corners[ci] = field_fn(field_ctx, Vec3Mm{gx, gy, gz});
                                    sampled[ci] = 2u;
                                    upgraded = true;
                                }
                            }
                        }
                    }
                    if (upgraded) {
                        mask = 0u;
                        for (int c = 0; c < 8; ++c) {
                            const float v = corners[cidx(base_bx + kCornerOff[c][0], base_by + kCornerOff[c][1],
                                                         base_bz + kCornerOff[c][2])];
                            vals[c] = v;
                            if (v > 0.0f) mask |= (1u << c);
                        }
                        if (mask == 0u || mask == 255u) continue;
                    }
                }

                const Vec3Mm cell_origin_mm{origin_mm.x + static_cast<std::int64_t>(x - 1) * delta_mm,
                                            origin_mm.y + static_cast<std::int64_t>(y - 1) * delta_mm,
                                            origin_mm.z + static_cast<std::int64_t>(z - 1) * delta_mm};

                std::uint32_t edge_crossing_idx[12];
                int active_edges[12];
                int n_edges = 0;

                for (int e = 0; e < 12; ++e) {
                    const int c0 = kCubeEdges[e][0];
                    const int c1 = kCubeEdges[e][1];
                    const float d0 = vals[c0];
                    const float d1 = vals[c1];
                    if ((d0 > 0.0f) == (d1 > 0.0f)) continue;
                    edge_crossing_idx[e] = get_or_bisect_edge_idx(base_bx, base_by, base_bz, e, d0, d1);
                    active_edges[n_edges++] = e;
                }
                if (n_edges == 0) continue;

                // Determine topological edge components via bilinear Asymptotic Decider (§7.2 #2)
                int edge_comp_id[12]{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
                int num_comps = 1;
                if (kMaskMaySplit[mask] != 0u) {
                    std::uint8_t uf[12]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
                    auto find_r = [&](std::uint8_t a) noexcept -> std::uint8_t {
                        while (uf[a] != a)
                            a = uf[a];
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
                        const bool n0 = (vals[c0] > 0.0f), n1 = (vals[c1] > 0.0f), n2 = (vals[c2] > 0.0f),
                                   n3 = (vals[c3] > 0.0f);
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
                    const HermiteEdgeCrossing* comp_ptrs[12];
                    int c_cnt = 0;
                    for (int ai = 0; ai < n_edges; ++ai) {
                        const int e = active_edges[ai];
                        if (num_comps > 1 && edge_comp_id[e] != comp_idx) continue;
                        comp_ptrs[c_cnt++] = &edge_cache[edge_crossing_idx[e]];
                    }
                    if (c_cnt == 0) return 0xFFFFFFFFu;

                    const QefSolveResult qef =
                        solve_qef_jacobi_12_ptrs(cell_origin_mm, delta_mm, comp_ptrs, static_cast<std::size_t>(c_cnt));
                    const Vec3Mm v_rel_mm = qef.local_mm;
                    const Vec3Mm v_global_mm{cell_origin_mm.x + v_rel_mm.x, cell_origin_mm.y + v_rel_mm.y,
                                             cell_origin_mm.z + v_rel_mm.z};
                    const Vec3f v_pos{static_cast<float>(static_cast<double>(v_global_mm.x - origin_mm.x) * 0.001),
                                      static_cast<float>(static_cast<double>(v_global_mm.y - origin_mm.y) * 0.001),
                                      static_cast<float>(static_cast<double>(v_global_mm.z - origin_mm.z) * 0.001)};

                    const float vrx = static_cast<float>(static_cast<double>(v_rel_mm.x) * 0.001) * inv_delta;
                    const float vry = static_cast<float>(static_cast<double>(v_rel_mm.y) * 0.001) * inv_delta;
                    const float vrz = static_cast<float>(static_cast<double>(v_rel_mm.z) * 0.001) * inv_delta;

                    // Outward rock-to-void normal n(v) = +grad D(v) / ||grad D(v)|| (pointing into D > 0 void, §7.2)
                    const Vec3f grad = grad_grid_rel(base_bx, base_by, base_bz, vrx, vry, vrz);
                    Vec3f nrm{};
                    const float g_len = len3(grad);
                    if (g_len > 1e-5f) {
                        nrm = Vec3f{grad.x / g_len, grad.y / g_len, grad.z / g_len};
                    } else {
                        double sx = 0.0, sy = 0.0, sz = 0.0;
                        for (int ci = 0; ci < c_cnt; ++ci) {
                            sx += comp_ptrs[ci]->nx;
                            sy += comp_ptrs[ci]->ny;
                            sz += comp_ptrs[ci]->nz;
                        }
                        nrm = norm3(Vec3f{static_cast<float>(sx), static_cast<float>(sy), static_cast<float>(sz)});
                    }

                    // Fast grid-interpolated hemispherical SDF ambient occlusion in [0.18, 1.0]
                    const Vec3f ref_up = (std::fabs(nrm.y) < 0.9f) ? Vec3f{0.0f, 1.0f, 0.0f} : Vec3f{1.0f, 0.0f, 0.0f};
                    const Vec3f t1 = norm3(cross3(nrm, ref_up));
                    const Vec3f t2 = norm3(cross3(nrm, t1));
                    const Vec3f rays[4] = {
                        norm3(nrm * 0.80f + t1 * 0.60f),
                        norm3(nrm * 0.80f - t1 * 0.60f),
                        norm3(nrm * 0.80f + t2 * 0.60f),
                        norm3(nrm * 0.80f - t2 * 0.60f),
                    };
                    const int n_rays = (lod_tag == 0u) ? 4 : ((lod_tag == 1u) ? 2 : 1);
                    const float step_g = 0.88f;
                    const float step_m = step_g * delta_m;
                    float ao_accum = 0.0f;
                    for (int r = 0; r < n_rays; ++r) {
                        const float d_samp = sample_grid_rel(base_bx, base_by, base_bz, vrx + rays[r].x * step_g,
                                                             vry + rays[r].y * step_g, vrz + rays[r].z * step_g);
                        ao_accum += std::clamp(d_samp / step_m, 0.0f, 1.0f);
                    }
                    const float ao = std::clamp(0.18f + 0.82f * (ao_accum / static_cast<float>(n_rays)), 0.18f, 1.0f);

                    SurfaceMaterialSample ms{};
                    if (mat_fn != nullptr) {
                        ms = mat_fn(mat_ctx, v_global_mm, nrm.x, nrm.y, nrm.z);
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

    // 2b. Resolve saddle-through-saddle checkerboard faces so every edge is strictly 2-manifold (§7.2 #2)
    auto pack_pinch_key = [](int edge_axis, int gx, int gy, int gz, int side) noexcept -> std::uint64_t {
        return (static_cast<std::uint64_t>(edge_axis & 3) << 40) | (static_cast<std::uint64_t>(side & 3) << 36) |
               (static_cast<std::uint64_t>(gx & 0x3FF) << 24) | (static_cast<std::uint64_t>(gy & 0x3FF) << 12) |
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

        const Vec3Mm cell_origin_mm{origin_mm.x + static_cast<std::int64_t>(cf.x - 1) * delta_mm,
                                    origin_mm.y + static_cast<std::int64_t>(cf.y - 1) * delta_mm,
                                    origin_mm.z + static_cast<std::int64_t>(cf.z - 1) * delta_mm};
        const int base_bx = cf.x + 1, base_by = cf.y + 1, base_bz = cf.z + 1;
        auto face_edge_pt = [&](int slot) -> Vec3f {
            const int e = kCubeFaces[fB].e[slot];
            const int c0 = kCubeEdges[e][0], c1 = kCubeEdges[e][1];
            const float d0 =
                corners[cidx(base_bx + kCornerOff[c0][0], base_by + kCornerOff[c0][1], base_bz + kCornerOff[c0][2])];
            const float d1 =
                corners[cidx(base_bx + kCornerOff[c1][0], base_by + kCornerOff[c1][1], base_bz + kCornerOff[c1][2])];
            if ((d0 > 0.0f) != (d1 > 0.0f)) {
                const HermiteEdgeCrossing& cr = get_or_bisect_edge(base_bx, base_by, base_bz, e, d0, d1);
                return Vec3f{static_cast<float>(cr.pos_mm.x - cell_origin_mm.x) * 0.001f,
                             static_cast<float>(cr.pos_mm.y - cell_origin_mm.y) * 0.001f,
                             static_cast<float>(cr.pos_mm.z - cell_origin_mm.z) * 0.001f};
            }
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
            const Vec3f grad =
                grad_grid_rel(base_bx, base_by, base_bz, p_rel.x * inv_delta, p_rel.y * inv_delta, p_rel.z * inv_delta);
            const float g_len = std::max(len3(grad), 1e-5f);
            const Vec3f nrm{grad.x / g_len, grad.y / g_len, grad.z / g_len};
            SurfaceMaterialSample ms{};
            if (mat_fn != nullptr) ms = mat_fn(mat_ctx, v_global_mm, nrm.x, nrm.y, nrm.z);
            SurfaceNetVertex vtx{};
            vtx.x = static_cast<float>(static_cast<double>(v_global_mm.x - origin_mm.x) * 0.001);
            vtx.y = static_cast<float>(static_cast<double>(v_global_mm.y - origin_mm.y) * 0.001);
            vtx.z = static_cast<float>(static_cast<double>(v_global_mm.z - origin_mm.z) * 0.001);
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
            if (cf.axis == 2) {
                if (slot == 0)
                    pinch_mids[pack_pinch_key(0, cf.x, cf.y, cf.z, 1)] = mid_v;
                else if (slot == 1)
                    pinch_mids[pack_pinch_key(1, cf.x + 1, cf.y, cf.z, 0)] = mid_v;
                else if (slot == 2)
                    pinch_mids[pack_pinch_key(0, cf.x, cf.y + 1, cf.z, 3)] = mid_v;
                else
                    pinch_mids[pack_pinch_key(1, cf.x, cf.y, cf.z, 2)] = mid_v;
            } else if (cf.axis == 1) {
                if (slot == 0)
                    pinch_mids[pack_pinch_key(0, cf.x, cf.y, cf.z, 2)] = mid_v;
                else if (slot == 1)
                    pinch_mids[pack_pinch_key(2, cf.x + 1, cf.y, cf.z, 3)] = mid_v;
                else if (slot == 2)
                    pinch_mids[pack_pinch_key(0, cf.x, cf.y, cf.z + 1, 0)] = mid_v;
                else
                    pinch_mids[pack_pinch_key(2, cf.x, cf.y, cf.z, 1)] = mid_v;
            } else {
                if (slot == 0)
                    pinch_mids[pack_pinch_key(1, cf.x, cf.y, cf.z, 1)] = mid_v;
                else if (slot == 1)
                    pinch_mids[pack_pinch_key(2, cf.x, cf.y + 1, cf.z, 0)] = mid_v;
                else if (slot == 2)
                    pinch_mids[pack_pinch_key(1, cf.x, cf.y, cf.z + 1, 3)] = mid_v;
                else
                    pinch_mids[pack_pinch_key(2, cf.x, cf.y, cf.z, 2)] = mid_v;
            }
        };
        bind_slot(s1a, vF1);
        bind_slot(s1b, vF1);
        bind_slot(s2a, vF2);
        bind_slot(s2b, vF2);
    }

    // 3. Emit quads for owned interior grid edges [1, N]^3 on LOD0/HeroLOD,
    //    and [1, N+1]^3 + rock-inward flange skirts on coarse LOD1/LOD2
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
        SurfaceNetVertex vc = mesh.vertices[i0];
        const auto& q0 = mesh.vertices[i0];
        const auto& q1 = mesh.vertices[i1];
        const auto& q2 = mesh.vertices[i2];
        const auto& q3 = mesh.vertices[i3];
        vc.x = 0.25f * (q0.x + q1.x + q2.x + q3.x);
        vc.y = 0.25f * (q0.y + q1.y + q2.y + q3.y);
        vc.z = 0.25f * (q0.z + q1.z + q2.z + q3.z);
        const Vec3f cn =
            norm3(Vec3f{q0.nx + q1.nx + q2.nx + q3.nx, q0.ny + q1.ny + q2.ny + q3.ny, q0.nz + q1.nz + q2.nz + q3.nz});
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

    const int e_max = emit_lod_skirts ? (N + 1) : N;
    mesh.indices.reserve(mesh.vertices.size() * 6);
    for (int z = 1; z <= e_max; ++z) {
        for (int y = 1; y <= e_max; ++y) {
            for (int x = 1; x <= e_max; ++x) {
                const float d0 = corners[cidx(x + 1, y + 1, z + 1)];
                const bool void0 = (d0 > 0.0f);

                // +X edge
                const bool void_x = (corners[cidx(x + 2, y + 1, z + 1)] > 0.0f);
                if (void0 != void_x) {
                    emit_grid_quad(0, x, y, z, get_cell_edge_vert(x, y - 1, z - 1, 3),
                                   get_cell_edge_vert(x, y, z - 1, 2), get_cell_edge_vert(x, y, z, 0),
                                   get_cell_edge_vert(x, y - 1, z, 1), void0);
                }

                // +Y edge
                const bool void_y = (corners[cidx(x + 1, y + 2, z + 1)] > 0.0f);
                if (void0 != void_y) {
                    emit_grid_quad(1, x, y, z, get_cell_edge_vert(x - 1, y, z - 1, 7),
                                   get_cell_edge_vert(x - 1, y, z, 5), get_cell_edge_vert(x, y, z, 4),
                                   get_cell_edge_vert(x, y, z - 1, 6), void0);
                }

                // +Z edge
                const bool void_z = (corners[cidx(x + 1, y + 1, z + 2)] > 0.0f);
                if (void0 != void_z) {
                    emit_grid_quad(2, x, y, z, get_cell_edge_vert(x - 1, y - 1, z, 11),
                                   get_cell_edge_vert(x, y - 1, z, 10), get_cell_edge_vert(x, y, z, 8),
                                   get_cell_edge_vert(x - 1, y, z, 9), void0);
                }
            }
        }
    }

    // 4. For coarse LODs, emit solid rock-inward boundary flange skirts along the 6 chunk faces
    if (emit_lod_skirts && !mesh.vertices.empty()) {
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

        for (int b_plane : {0, N}) {
            const int ec = b_plane + 1;
            for (int v = 1; v <= N; ++v) {
                for (int u = 1; u <= N; ++u) {
                    if ((corners[cidx(ec + 1, u + 1, v + 1)] > 0.0f) != (corners[cidx(ec + 1, u + 2, v + 1)] > 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(b_plane, u, v - 1, 7), get_cell_edge_vert(b_plane, u, v, 5),
                                        b_plane == 0);
                    }
                    if ((corners[cidx(ec + 1, u + 1, v + 1)] > 0.0f) != (corners[cidx(ec + 1, u + 1, v + 2)] > 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(b_plane, u - 1, v, 11), get_cell_edge_vert(b_plane, u, v, 9),
                                        b_plane != 0);
                    }
                    if ((corners[cidx(u + 1, ec + 1, v + 1)] > 0.0f) != (corners[cidx(u + 2, ec + 1, v + 1)] > 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(u, b_plane, v - 1, 3), get_cell_edge_vert(u, b_plane, v, 1),
                                        b_plane != 0);
                    }
                    if ((corners[cidx(u + 1, ec + 1, v + 1)] > 0.0f) != (corners[cidx(u + 1, ec + 1, v + 2)] > 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(u - 1, b_plane, v, 11),
                                        get_cell_edge_vert(u, b_plane, v, 10), b_plane == 0);
                    }
                    if ((corners[cidx(u + 1, v + 1, ec + 1)] > 0.0f) != (corners[cidx(u + 2, v + 1, ec + 1)] > 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(u, v - 1, b_plane, 3), get_cell_edge_vert(u, v, b_plane, 2),
                                        b_plane == 0);
                    }
                    if ((corners[cidx(u + 1, v + 1, ec + 1)] > 0.0f) != (corners[cidx(u + 1, v + 2, ec + 1)] > 0.0f)) {
                        emit_edge_skirt(get_cell_edge_vert(u - 1, v, b_plane, 7), get_cell_edge_vert(u, v, b_plane, 6),
                                        b_plane != 0);
                    }
                }
            }
        }
    }

    return mesh;
}

SurfaceNetMesh extract_surface_grid(ChunkCoord3D chunk, Vec3Mm origin_mm, int cells_per_axis, std::int64_t delta_mm,
                                    std::uint8_t lod_tag, const SurfaceFieldFn& field_fn,
                                    const SurfaceMaterialFn& mat_fn, bool emit_lod_skirts) {
    if (!field_fn)
        return extract_surface_grid(chunk, origin_mm, cells_per_axis, delta_mm, lod_tag, nullptr, nullptr, nullptr,
                                    nullptr, emit_lod_skirts);
    const SurfaceFieldRawFn raw_field = [](void* ctx, Vec3Mm p) -> float {
        return (*static_cast<const SurfaceFieldFn*>(ctx))(p);
    };
    const SurfaceMaterialRawFn raw_mat = [](void* ctx, Vec3Mm p, float nx, float ny,
                                            float nz) -> SurfaceMaterialSample {
        return (*static_cast<const SurfaceMaterialFn*>(ctx))(p, nx, ny, nz);
    };
    return extract_surface_grid(chunk, origin_mm, cells_per_axis, delta_mm, lod_tag, raw_field,
                                const_cast<SurfaceFieldFn*>(&field_fn), mat_fn ? raw_mat : nullptr,
                                mat_fn ? const_cast<SurfaceMaterialFn*>(&mat_fn) : nullptr, emit_lod_skirts);
}

SurfaceNetMesh extract_chunk_surface(ChunkCoord3D chunk, Vec3Mm chunk_origin_mm, std::uint8_t lod,
                                     SurfaceFieldRawFn field_fn, void* field_ctx, SurfaceMaterialRawFn mat_fn,
                                     void* mat_ctx, SurfaceBoxScopeRawFn scope_fn) {
    const int n = (lod == 0u) ? 32 : ((lod == 1u) ? 16 : 8);
    const std::int64_t delta_mm =
        (lod == 0u) ? kSurfaceNetCellMm : ((lod == 1u) ? (kSurfaceNetCellMm * 2) : (kSurfaceNetCellMm * 4));
    return extract_surface_grid(chunk, chunk_origin_mm, n, delta_mm, lod, field_fn, field_ctx, mat_fn, mat_ctx,
                                lod >= 1u, scope_fn);
}

SurfaceNetMesh extract_chunk_surface(ChunkCoord3D chunk, Vec3Mm chunk_origin_mm, std::uint8_t lod,
                                     const SurfaceFieldFn& field_fn, const SurfaceMaterialFn& mat_fn) {
    const int n = (lod == 0u) ? 32 : ((lod == 1u) ? 16 : 8);
    const std::int64_t delta_mm =
        (lod == 0u) ? kSurfaceNetCellMm : ((lod == 1u) ? (kSurfaceNetCellMm * 2) : (kSurfaceNetCellMm * 4));
    return extract_surface_grid(chunk, chunk_origin_mm, n, delta_mm, lod, field_fn, mat_fn, lod >= 1u);
}

} // namespace islwe::geometry
