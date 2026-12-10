#include "islwe/media/geometry_assets.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <queue>
#include <set>
#include <tuple>

namespace islwe::media::geometry {

namespace {

constexpr float kPi = 3.14159265358979323846f;

// Cross-compiler bit-identical Q16.16 trig & power evaluators (zero OS libm drift in hashed LOD0 meshes)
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
inline float det_pow_pos_f(float base, float exp) noexcept {
    if (base <= 0.0f) return 0.0f;
    if (exp == 0.0f) return 1.0f;
    if (exp == 1.0f) return base;
    double x = static_cast<double>(base);
    std::int64_t int_part = 0;
    while (x >= 2.0) {
        x *= 0.5;
        ++int_part;
    }
    while (x < 1.0 && int_part > -24) {
        x *= 2.0;
        --int_part;
    }
    std::int64_t log2_q16 = int_part * 65536LL;
    std::int64_t bit = 32768LL;
    for (int b = 0; b < 16; ++b) {
        x *= x;
        if (x >= 2.0) {
            x *= 0.5;
            log2_q16 += bit;
        }
        bit >>= 1;
    }
    const auto exp_q16 = static_cast<std::int64_t>(std::floor(static_cast<double>(exp) * 65536.0 + 0.5));
    const std::int64_t prod_q16 = math::mul_q16(log2_q16, exp_q16);
    return static_cast<float>(math::exp2_q16(prod_q16)) * (1.0f / 65536.0f);
}

struct Vec3f {
    float x{0.0f}, y{0.0f}, z{0.0f};
};

inline Vec3f v3_add(Vec3f a, Vec3f b) noexcept {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
inline Vec3f v3_sub(Vec3f a, Vec3f b) noexcept {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
inline Vec3f v3_scale(Vec3f a, float s) noexcept {
    return {a.x * s, a.y * s, a.z * s};
}
inline float v3_dot(Vec3f a, Vec3f b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline Vec3f v3_cross(Vec3f a, Vec3f b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float v3_len(Vec3f a) noexcept {
    return std::sqrt(v3_dot(a, a));
}
inline Vec3f v3_norm(Vec3f a, Vec3f fallback = {0.0f, 1.0f, 0.0f}) noexcept {
    const float l = v3_len(a);
    return (l > 1e-6f) ? v3_scale(a, 1.0f / l) : fallback;
}

inline Vec3f rotate_around_axis(Vec3f v, Vec3f axis, float angle) noexcept {
    const float c = det_cos_f(angle);
    const float s = det_sin_f(angle);
    const Vec3f k = v3_norm(axis);
    const Vec3f kxv = v3_cross(k, v);
    const float kdv = v3_dot(k, v);
    return {v.x * c + kxv.x * s + k.x * kdv * (1.0f - c), v.y * c + kxv.y * s + k.y * kdv * (1.0f - c),
            v.z * c + kxv.z * s + k.z * kdv * (1.0f - c)};
}

// 3x3 linear solve for Dual-Contouring regularized QEF: A * x = b
inline bool solve_3x3(const double a[3][3], const double b[3], double x[3]) noexcept {
    const double det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) -
                       a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                       a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    if (std::fabs(det) < 1e-12) return false;
    const double inv = 1.0 / det;
    x[0] = (b[0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (b[1] * a[2][2] - a[1][2] * b[2]) +
            a[0][2] * (b[1] * a[2][1] - a[1][1] * b[2])) *
           inv;
    x[1] = (a[0][0] * (b[1] * a[2][2] - a[1][2] * b[2]) - b[0] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
            a[0][2] * (a[1][0] * b[2] - b[1] * a[2][0])) *
           inv;
    x[2] = (a[0][0] * (a[1][1] * b[2] - b[1] * a[2][1]) - a[0][1] * (a[1][0] * b[2] - b[1] * a[2][0]) +
            b[0] * (a[1][0] * a[2][1] - a[1][1] * a[2][0])) *
           inv;
    return true;
}

inline void recompute_vertex_normals(ProceduralMesh& mesh) {
    const std::size_t nv = mesh.vertices.size();
    std::vector<std::array<double, 3>> nrm(nv, {0.0, 0.0, 0.0});
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto i0 = mesh.indices[i], i1 = mesh.indices[i + 1], i2 = mesh.indices[i + 2];
        if (i0 >= nv || i1 >= nv || i2 >= nv) continue;
        const auto& p0 = mesh.vertices[i0].p;
        const auto& p1 = mesh.vertices[i1].p;
        const auto& p2 = mesh.vertices[i2].p;
        const double ax = static_cast<double>(p1.x - p0.x), ay = static_cast<double>(p1.y - p0.y),
                     az = static_cast<double>(p1.z - p0.z);
        const double bx = static_cast<double>(p2.x - p0.x), by = static_cast<double>(p2.y - p0.y),
                     bz = static_cast<double>(p2.z - p0.z);
        const double nx = ay * bz - az * by;
        const double ny = az * bx - ax * bz;
        const double nz = ax * by - ay * bx;
        for (auto vi : {i0, i1, i2}) {
            nrm[vi][0] += nx;
            nrm[vi][1] += ny;
            nrm[vi][2] += nz;
        }
    }
    for (std::size_t i = 0; i < nv; ++i) {
        const double len = std::sqrt(nrm[i][0] * nrm[i][0] + nrm[i][1] * nrm[i][1] + nrm[i][2] * nrm[i][2]);
        if (len > 1e-6) {
            mesh.vertices[i].nx_q16 = static_cast<std::int32_t>(std::llround((nrm[i][0] / len) * 65536.0));
            mesh.vertices[i].ny_q16 = static_cast<std::int32_t>(std::llround((nrm[i][1] / len) * 65536.0));
            mesh.vertices[i].nz_q16 = static_cast<std::int32_t>(std::llround((nrm[i][2] / len) * 65536.0));
        } else {
            mesh.vertices[i].nx_q16 = 0;
            mesh.vertices[i].ny_q16 = 65536;
            mesh.vertices[i].nz_q16 = 0;
        }
    }
}

// Strict 2D triangle overlap predicate (interior intersection check for overlap-free chart growth)
inline double cross2d(double ax, double ay, double bx, double by, double cx, double cy) noexcept {
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

inline bool tris_overlap_2d(const std::array<std::array<double, 2>, 3>& a,
                            const std::array<std::array<double, 2>, 3>& b) noexcept {
    auto bbox_sep = [&](std::size_t ax) {
        const double amin = std::min({a[0][ax], a[1][ax], a[2][ax]});
        const double amax = std::max({a[0][ax], a[1][ax], a[2][ax]});
        const double bmin = std::min({b[0][ax], b[1][ax], b[2][ax]});
        const double bmax = std::max({b[0][ax], b[1][ax], b[2][ax]});
        return (amax <= bmin + 1e-7) || (bmax <= amin + 1e-7);
    };
    if (bbox_sep(0u) || bbox_sep(1u)) return false;

    auto separated_by = [](const std::array<std::array<double, 2>, 3>& p,
                           const std::array<std::array<double, 2>, 3>& q) noexcept -> bool {
        for (std::size_t i = 0; i < 3u; ++i) {
            const auto& v0 = p[i];
            const auto& v1 = p[(i + 1u) % 3u];
            const double ex = v1[0] - v0[0];
            const double ey = v1[1] - v0[1];
            const double nx = -ey;
            const double ny = ex;
            double pmin = 1e30, pmax = -1e30, qmin = 1e30, qmax = -1e30;
            for (std::size_t k = 0; k < 3u; ++k) {
                const double dp = p[k][0] * nx + p[k][1] * ny;
                const double dq = q[k][0] * nx + q[k][1] * ny;
                pmin = std::min(pmin, dp);
                pmax = std::max(pmax, dp);
                qmin = std::min(qmin, dq);
                qmax = std::max(qmax, dq);
            }
            if (pmax <= qmin + 1e-7 || qmax <= pmin + 1e-7) return true;
        }
        return false;
    };
    return !separated_by(a, b) && !separated_by(b, a);
}

struct MeshBuilder {
    ProceduralMesh mesh;

    std::uint32_t add_v(float xm, float ym, float zm, float u, float v, float r, float g, float b, float em = 0.0f) {
        MeshVertex mv{};
        mv.p = Vec3Mm{static_cast<std::int64_t>(std::llround(xm * 1000.0f)),
                      static_cast<std::int64_t>(std::llround(ym * 1000.0f)),
                      static_cast<std::int64_t>(std::llround(zm * 1000.0f))};
        mv.u_q16 = static_cast<std::int32_t>(std::llround(u * 65536.0f));
        mv.v_q16 = static_cast<std::int32_t>(std::llround(v * 65536.0f));
        mv.r = r;
        mv.g = g;
        mv.b = b;
        mv.emissive = em;
        mesh.max_emissive = std::max(mesh.max_emissive, em);
        const auto id = static_cast<std::uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back(mv);
        return id;
    }

    void add_tri(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        mesh.indices.push_back(a);
        mesh.indices.push_back(b);
        mesh.indices.push_back(c);
    }

    void add_quad(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
        add_tri(a, b, c);
        add_tri(a, c, d);
    }

    void append_mesh(const ProceduralMesh& src) {
        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
        mesh.vertices.insert(mesh.vertices.end(), src.vertices.begin(), src.vertices.end());
        for (std::uint32_t idx : src.indices)
            mesh.indices.push_back(base + idx);
        mesh.max_emissive = std::max(mesh.max_emissive, src.max_emissive);
    }

    // Revolved lathe with optional radial fluting (§13.1)
    void add_lathe(const std::vector<std::pair<float, float>>& profile_ry, int segs, float flute_amp, int flute_freq,
                   float ox, float oy, float oz, float r, float g, float b, float em = 0.0f) {
        if (profile_ry.size() < 2 || segs < 3) return;
        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
        const int rings = static_cast<int>(profile_ry.size());
        for (int ri = 0; ri < rings; ++ri) {
            const float rad = profile_ry[static_cast<std::size_t>(ri)].first;
            const float y = profile_ry[static_cast<std::size_t>(ri)].second;
            const float vv = static_cast<float>(ri) / static_cast<float>(rings - 1);
            for (int si = 0; si <= segs; ++si) {
                const float uu = static_cast<float>(si) / static_cast<float>(segs);
                const float ang = uu * 2.0f * kPi;
                const float fr = rad * (1.0f + flute_amp * det_cos_f(ang * static_cast<float>(flute_freq)));
                add_v(ox + fr * det_cos_f(ang), oy + y, oz + fr * det_sin_f(ang), uu, vv, r, g, b, em);
            }
        }
        const int stride = segs + 1;
        for (int ri = 0; ri + 1 < rings; ++ri) {
            for (int si = 0; si < segs; ++si) {
                const std::uint32_t a = base + static_cast<std::uint32_t>(ri * stride + si);
                const std::uint32_t b0 = a + 1u;
                const std::uint32_t c = a + static_cast<std::uint32_t>(stride + 1);
                const std::uint32_t d = a + static_cast<std::uint32_t>(stride);
                add_quad(a, b0, c, d);
            }
        }
    }

    // Signed-power superquadric (§13.1)
    void add_superquadric(float cx, float cy, float cz, float sx, float sy, float sz, float e1, float e2, int stacks,
                          int slices, float r, float g, float b, float em = 0.0f) {
        auto spow = [](float v, float p) -> float {
            const float s = (v < 0.0f) ? -1.0f : 1.0f;
            return s * det_pow_pos_f(std::fabs(v), p);
        };
        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
        for (int i = 0; i <= stacks; ++i) {
            const float v = static_cast<float>(i) / static_cast<float>(stacks);
            const float phi = (v - 0.5f) * kPi;
            const float cphi = spow(det_cos_f(phi), e1);
            const float sphi = spow(det_sin_f(phi), e1);
            for (int j = 0; j <= slices; ++j) {
                const float u = static_cast<float>(j) / static_cast<float>(slices);
                const float th = u * 2.0f * kPi;
                const float x = cx + sx * cphi * spow(det_cos_f(th), e2);
                const float y = cy + sy * sphi;
                const float z = cz + sz * cphi * spow(det_sin_f(th), e2);
                add_v(x, y, z, u, v, r, g, b, em);
            }
        }
        const int stride = slices + 1;
        for (int i = 0; i < stacks; ++i) {
            for (int j = 0; j < slices; ++j) {
                const std::uint32_t a = base + static_cast<std::uint32_t>(i * stride + j);
                add_quad(a, a + 1u, a + static_cast<std::uint32_t>(stride + 1), a + static_cast<std::uint32_t>(stride));
            }
        }
    }

    // Hexagonal crystal with pointed pyramid cap (§13.1)
    void add_hex_crystal(float cx, float cy, float cz, float radius, float height, float tilt_x, float tilt_z, float r,
                         float g, float b, float em = 0.0f) {
        const float shaft_h = height * 0.78f;
        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
        auto pt = [&](float lx, float ly, float lz) -> std::array<float, 3> {
            return {cx + lx + ly * tilt_x, cy + ly, cz + lz + ly * tilt_z};
        };
        for (int ring = 0; ring < 2; ++ring) {
            const float ly = (ring == 0) ? 0.0f : shaft_h;
            for (int k = 0; k < 6; ++k) {
                const float a = static_cast<float>(k) * (kPi / 3.0f);
                const auto p = pt(radius * det_cos_f(a), ly, radius * det_sin_f(a));
                add_v(p[0], p[1], p[2], static_cast<float>(k) / 6.0f, ring ? 0.78f : 0.0f, r, g, b, em);
            }
        }
        const auto tip_p = pt(0.0f, height, 0.0f);
        const std::uint32_t tip = add_v(tip_p[0], tip_p[1], tip_p[2], 0.5f, 1.0f, r, g, b, em);
        const auto bot_p = pt(0.0f, 0.0f, 0.0f);
        const std::uint32_t bot = add_v(bot_p[0], bot_p[1], bot_p[2], 0.5f, 0.0f, r, g, b, em);

        for (int k = 0; k < 6; ++k) {
            const int kn = (k + 1) % 6;
            add_quad(base + static_cast<std::uint32_t>(k), base + static_cast<std::uint32_t>(kn),
                     base + static_cast<std::uint32_t>(6 + kn), base + static_cast<std::uint32_t>(6 + k));
            add_tri(base + static_cast<std::uint32_t>(6 + k), base + static_cast<std::uint32_t>(6 + kn), tip);
            add_tri(bot, base + static_cast<std::uint32_t>(kn), base + static_cast<std::uint32_t>(k));
        }
    }

    // Box primitive (disjoint face vertices for crisp flat shading & clean UV charts)
    void add_box(float cx, float cy, float cz, float hx, float hy, float hz, float r, float g, float b,
                 float em = 0.0f) {
        const std::uint32_t v0 = add_v(cx - hx, cy - hy, cz + hz, 0, 0, r, g, b, em);
        const std::uint32_t v1 = add_v(cx + hx, cy - hy, cz + hz, 1, 0, r, g, b, em);
        const std::uint32_t v2 = add_v(cx + hx, cy + hy, cz + hz, 1, 1, r, g, b, em);
        const std::uint32_t v3 = add_v(cx - hx, cy + hy, cz + hz, 0, 1, r, g, b, em);
        const std::uint32_t v4 = add_v(cx - hx, cy - hy, cz - hz, 0, 0, r, g, b, em);
        const std::uint32_t v5 = add_v(cx + hx, cy - hy, cz - hz, 1, 0, r, g, b, em);
        const std::uint32_t v6 = add_v(cx + hx, cy + hy, cz - hz, 1, 1, r, g, b, em);
        const std::uint32_t v7 = add_v(cx - hx, cy + hy, cz - hz, 0, 1, r, g, b, em);
        add_quad(v0, v1, v2, v3); // +Z
        add_quad(v5, v4, v7, v6); // -Z
        add_quad(v1, v5, v6, v2); // +X
        add_quad(v4, v0, v3, v7); // -X
        add_quad(v3, v2, v6, v7); // +Y
        add_quad(v4, v5, v1, v0); // -Y
    }

    // Tapered frustum / beveled wedge box (bottom half-extents b* -> top half-extents t*)
    void add_tapered_box(float cx, float cy, float cz, float bx, float bz, float tx, float tz, float hy, float r,
                         float g, float b, float em = 0.0f) {
        const std::uint32_t v0 = add_v(cx - bx, cy - hy, cz + bz, 0, 0, r, g, b, em);
        const std::uint32_t v1 = add_v(cx + bx, cy - hy, cz + bz, 1, 0, r, g, b, em);
        const std::uint32_t v2 = add_v(cx + tx, cy + hy, cz + tz, 1, 1, r, g, b, em);
        const std::uint32_t v3 = add_v(cx - tx, cy + hy, cz + tz, 0, 1, r, g, b, em);
        const std::uint32_t v4 = add_v(cx - bx, cy - hy, cz - bz, 0, 0, r, g, b, em);
        const std::uint32_t v5 = add_v(cx + bx, cy - hy, cz - bz, 1, 0, r, g, b, em);
        const std::uint32_t v6 = add_v(cx + tx, cy + hy, cz - tz, 1, 1, r, g, b, em);
        const std::uint32_t v7 = add_v(cx - tx, cy + hy, cz - tz, 0, 1, r, g, b, em);
        add_quad(v0, v1, v2, v3);
        add_quad(v5, v4, v7, v6);
        add_quad(v1, v5, v6, v2);
        add_quad(v4, v0, v3, v7);
        add_quad(v3, v2, v6, v7);
        add_quad(v4, v5, v1, v0);
    }

    // Parallel-transport (Bishop) twist-free swept tube along 3D polyline (§13.1, AP6-B18)
    void add_swept_tube(const std::vector<std::array<float, 3>>& pts, float rad, int segs, float r, float g, float b,
                        float em = 0.0f, float end_rad_scale = 1.0f) {
        if (pts.size() < 2) return;
        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());

        std::vector<Vec3f> tangents(pts.size());
        for (std::size_t i = 0; i < pts.size(); ++i) {
            const auto& prev = pts[i > 0 ? i - 1 : 0];
            const auto& next = pts[i + 1 < pts.size() ? i + 1 : pts.size() - 1];
            tangents[i] = v3_norm({next[0] - prev[0], next[1] - prev[1], next[2] - prev[2]}, {0.0f, 1.0f, 0.0f});
        }

        // Initial reference normal perpendicular to tangents[0]
        Vec3f ref = (std::fabs(tangents[0].y) < 0.85f) ? Vec3f{0.0f, 1.0f, 0.0f} : Vec3f{1.0f, 0.0f, 0.0f};
        Vec3f cur_b = v3_norm(v3_cross(tangents[0], ref), {0.0f, 0.0f, 1.0f});
        Vec3f cur_n = v3_norm(v3_cross(cur_b, tangents[0]), {1.0f, 0.0f, 0.0f});

        for (std::size_t i = 0; i < pts.size(); ++i) {
            if (i > 0) {
                const Vec3f t_prev = tangents[i - 1];
                const Vec3f t_cur = tangents[i];
                const Vec3f rot_ax = v3_cross(t_prev, t_cur);
                const float sin_a = v3_len(rot_ax);
                const float cos_a = std::clamp(v3_dot(t_prev, t_cur), -1.0f, 1.0f);
                if (sin_a > 1e-5f) {
                    const float ang = det_atan2_f(sin_a, cos_a);
                    cur_n = rotate_around_axis(cur_n, rot_ax, ang);
                }
                // Re-orthogonalize cleanly onto plane perpendicular to t_cur
                cur_n = v3_norm(v3_sub(cur_n, v3_scale(t_cur, v3_dot(cur_n, t_cur))), cur_n);
                cur_b = v3_norm(v3_cross(t_cur, cur_n), cur_b);
            }
            const float vv = static_cast<float>(i) / static_cast<float>(pts.size() - 1);
            const float cur_rad = rad * (1.0f + (end_rad_scale - 1.0f) * vv);
            for (int k = 0; k <= segs; ++k) {
                const float uu = static_cast<float>(k) / static_cast<float>(segs);
                const float a = uu * 2.0f * kPi;
                const float ca = det_cos_f(a) * cur_rad, sa = det_sin_f(a) * cur_rad;
                add_v(pts[i][0] + cur_n.x * ca + cur_b.x * sa, pts[i][1] + cur_n.y * ca + cur_b.y * sa,
                      pts[i][2] + cur_n.z * ca + cur_b.z * sa, uu, vv, r, g, b, em);
            }
        }
        const int stride = segs + 1;
        for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
            for (int k = 0; k < segs; ++k) {
                const std::uint32_t a = base + static_cast<std::uint32_t>(i * static_cast<std::size_t>(stride) +
                                                                          static_cast<std::size_t>(k));
                add_quad(a, a + 1u, a + static_cast<std::uint32_t>(stride + 1), a + static_cast<std::uint32_t>(stride));
            }
        }
    }

    // 3D bracketed L-system turtle interpreter for branching cave flora (§13.1, AP6-A4)
    void add_lsystem_flora(std::string_view lstr, Vec3f origin, float step_len, float base_rad, float yaw_deg,
                           float pitch_deg, float r, float g, float b, float em) {
        struct TurtleState {
            Vec3f pos;
            Vec3f fwd;
            Vec3f right;
            Vec3f up;
            float rad;
            int depth;
        };
        std::vector<TurtleState> stack;
        TurtleState st{origin, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, base_rad, 0};
        const float y_rad = yaw_deg * (kPi / 180.0f);
        const float p_rad = pitch_deg * (kPi / 180.0f);

        for (char ch : lstr) {
            if (ch == 'F') {
                float seg_l = step_len;
                for (int d = 0; d < st.depth; ++d)
                    seg_l *= 0.84f;
                const Vec3f next_p = v3_add(st.pos, v3_scale(st.fwd, seg_l));
                add_swept_tube({{st.pos.x, st.pos.y, st.pos.z}, {next_p.x, next_p.y, next_p.z}}, st.rad, 5, r, g, b, em,
                               0.78f);
                st.pos = next_p;
                st.rad *= 0.82f;
            } else if (ch == '+') {
                st.fwd = v3_norm(rotate_around_axis(st.fwd, st.up, y_rad));
                st.right = v3_norm(v3_cross(st.fwd, st.up));
            } else if (ch == '-') {
                st.fwd = v3_norm(rotate_around_axis(st.fwd, st.up, -y_rad));
                st.right = v3_norm(v3_cross(st.fwd, st.up));
            } else if (ch == '&') {
                st.fwd = v3_norm(rotate_around_axis(st.fwd, st.right, p_rad));
                st.up = v3_norm(v3_cross(st.right, st.fwd));
            } else if (ch == '^') {
                st.fwd = v3_norm(rotate_around_axis(st.fwd, st.right, -p_rad));
                st.up = v3_norm(v3_cross(st.right, st.fwd));
            } else if (ch == '/') {
                st.right = v3_norm(rotate_around_axis(st.right, st.fwd, y_rad));
                st.up = v3_norm(v3_cross(st.right, st.fwd));
            } else if (ch == '\\') {
                st.right = v3_norm(rotate_around_axis(st.right, st.fwd, -y_rad));
                st.up = v3_norm(v3_cross(st.right, st.fwd));
            } else if (ch == '[') {
                stack.push_back(st);
                st.depth += 1;
            } else if (ch == ']') {
                // Spore bulb at frond tip
                add_superquadric(st.pos.x, st.pos.y, st.pos.z, st.rad * 1.9f, st.rad * 1.9f, st.rad * 1.9f, 0.9f, 0.9f,
                                 4, 6, r * 1.1f, std::min(1.0f, g * 1.1f), std::min(1.0f, b * 1.15f),
                                 std::max(em, 0.58f));
                if (!stack.empty()) {
                    st = stack.back();
                    stack.pop_back();
                }
            }
        }
    }

    // True 24-iteration XPBD cloth draping with Lagrange multipliers, compliance & bending constraints (§13.1, AP6-B19)
    void add_xpbd_banner(int nx, int ny, float width, float height, float r, float g, float b) {
        const std::size_t n_pts = static_cast<std::size_t>(nx + 1) * static_cast<std::size_t>(ny + 1);
        std::vector<std::array<float, 3>> pos(n_pts);
        std::vector<float> inv_mass(n_pts, 1.0f);
        auto idx = [nx](int ix, int iy) {
            return static_cast<std::size_t>(iy) * static_cast<std::size_t>(nx + 1) + static_cast<std::size_t>(ix);
        };

        for (int iy = 0; iy <= ny; ++iy) {
            for (int ix = 0; ix <= nx; ++ix) {
                const float u = static_cast<float>(ix) / static_cast<float>(nx);
                const float v = static_cast<float>(iy) / static_cast<float>(ny);
                const float x = (u - 0.5f) * width;
                const float y = height * (1.0f - v);
                const float z = 0.025f * det_sin_f(u * kPi * 2.0f) * v;
                pos[idx(ix, iy)] = {x, y, z};
                if (iy == 0) inv_mass[idx(ix, iy)] = 0.0f; // Pinned along iron crossbar
            }
        }

        struct XpbdEdge {
            std::size_t a, b;
            float rest;
            float alpha_tilde;
            float lambda;
        };
        const float rest_x = width / static_cast<float>(nx);
        const float rest_y = height / static_cast<float>(ny);
        const float rest_diag = std::sqrt(rest_x * rest_x + rest_y * rest_y);
        constexpr float kDt = 1.0f / 60.0f;
        constexpr float kInvDt2 = 1.0f / (kDt * kDt);
        constexpr float kBendAlphaTilde = 0.0004f * kInvDt2;

        std::vector<XpbdEdge> edges;
        edges.reserve(n_pts * 5u);
        // Structural constraints (near-inextensible: compliance = 0)
        for (int iy = 0; iy <= ny; ++iy) {
            for (int ix = 0; ix < nx; ++ix)
                edges.push_back({idx(ix, iy), idx(ix + 1, iy), rest_x, 0.0f, 0.0f});
        }
        for (int iy = 0; iy < ny; ++iy) {
            for (int ix = 0; ix <= nx; ++ix)
                edges.push_back({idx(ix, iy), idx(ix, iy + 1), rest_y, 0.0f, 0.0f});
        }
        // Shear + 2-hop bending constraints
        for (int iy = 0; iy < ny; ++iy) {
            for (int ix = 0; ix < nx; ++ix) {
                edges.push_back({idx(ix, iy), idx(ix + 1, iy + 1), rest_diag, kBendAlphaTilde * 0.5f, 0.0f});
                edges.push_back({idx(ix + 1, iy), idx(ix, iy + 1), rest_diag, kBendAlphaTilde * 0.5f, 0.0f});
            }
        }
        for (int iy = 0; iy <= ny; ++iy) {
            for (int ix = 0; ix + 2 <= nx; ++ix)
                edges.push_back({idx(ix, iy), idx(ix + 2, iy), 2.0f * rest_x, kBendAlphaTilde, 0.0f});
        }
        for (int iy = 0; iy + 2 <= ny; ++iy) {
            for (int ix = 0; ix <= nx; ++ix)
                edges.push_back({idx(ix, iy), idx(ix, iy + 2), 2.0f * rest_y, kBendAlphaTilde, 0.0f});
        }

        // Apply gentle subterranean draft + gravity impulse once, then converge 24 true XPBD iterations
        for (int iy = 1; iy <= ny; ++iy) {
            for (int ix = 0; ix <= nx; ++ix) {
                auto& p = pos[idx(ix, iy)];
                const float v = static_cast<float>(iy) / static_cast<float>(ny);
                p[1] -= 0.015f * v;
                p[2] += 0.032f * v * det_sin_f(static_cast<float>(ix) * 0.7f + static_cast<float>(iy) * 0.35f);
            }
        }
        for (int iter = 0; iter < 24; ++iter) {
            for (auto& e : edges) {
                const float wa = inv_mass[e.a], wb = inv_mass[e.b];
                if (wa + wb <= 0.0f) continue;
                const float dx = pos[e.b][0] - pos[e.a][0];
                const float dy = pos[e.b][1] - pos[e.a][1];
                const float dz = pos[e.b][2] - pos[e.a][2];
                const float d = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 1e-6f);
                const float C = d - e.rest;
                const float dl = (-C - e.alpha_tilde * e.lambda) / (wa + wb + e.alpha_tilde);
                e.lambda += dl;
                const float corr_a = -dl * wa / d;
                const float corr_b = +dl * wb / d;
                if (wa > 0.0f) {
                    pos[e.a][0] += dx * corr_a;
                    pos[e.a][1] += dy * corr_a;
                    pos[e.a][2] += dz * corr_a;
                }
                if (wb > 0.0f) {
                    pos[e.b][0] += dx * corr_b;
                    pos[e.b][1] += dy * corr_b;
                    pos[e.b][2] += dz * corr_b;
                }
            }
        }

        const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
        for (int iy = 0; iy <= ny; ++iy) {
            for (int ix = 0; ix <= nx; ++ix) {
                const auto& p = pos[idx(ix, iy)];
                add_v(p[0], p[1], p[2], static_cast<float>(ix) / static_cast<float>(nx),
                      static_cast<float>(iy) / static_cast<float>(ny), r, g, b);
            }
        }
        const int stride = nx + 1;
        for (int iy = 0; iy < ny; ++iy) {
            for (int ix = 0; ix < nx; ++ix) {
                // Swallowtail notch at bottom center
                if (iy == ny - 1 && ix >= nx / 3 && ix < (2 * nx) / 3) continue;
                const std::uint32_t a = base + static_cast<std::uint32_t>(iy * stride + ix);
                add_quad(a, a + 1u, a + static_cast<std::uint32_t>(stride + 1), a + static_cast<std::uint32_t>(stride));
            }
        }
    }

    void add_anchor(std::string name, float xm, float ym, float zm) {
        mesh.anchors.push_back(
            SemanticAnchor{std::move(name), Vec3Mm{static_cast<std::int64_t>(std::llround(xm * 1000.0f)),
                                                   static_cast<std::int64_t>(std::llround(ym * 1000.0f)),
                                                   static_cast<std::int64_t>(std::llround(zm * 1000.0f))}});
    }

    // Recompute normals, run 64-iter CG LSCM + Skyline UV packing, and 32-iter screened-Poisson 4-bone heat skinning
    void finalize(const std::vector<Vec3Mm>& bones) {
        unwrap_lscm_and_pack_skyline(mesh);
        recompute_vertex_normals(mesh);
        compute_screened_poisson_skinning(mesh, bones, 32);
    }
};

} // namespace

// =============================================================================
// §13.1 Required Solvers: Dual-Contouring CSG, Catmull-Clark / Loop Subdivision,
// 64-iter CG LSCM + Skyline Packing, 3D L-System & 32-iter Screened-Poisson Skinning
// =============================================================================

float csg_eval(CsgOp op, float da, float db, float chamfer_r) noexcept {
    switch (op) {
    case CsgOp::Union:
        return std::min(da, db);
    case CsgOp::Subtract:
        return std::max(da, -db);
    case CsgOp::Chamfer: {
        const float m = std::min(da, db);
        if (chamfer_r <= 0.0f) return m;
        return std::min(m, (da + db - chamfer_r) * 0.70710678f);
    }
    }
    return std::min(da, db);
}

ProceduralMesh dual_contour_csg(const HermiteSdfFn& sdf, std::array<float, 3> bmin, std::array<float, 3> bmax,
                                int grid_n, float r, float g, float b, float em) {
    ProceduralMesh out{};
    if (!sdf) return out;
    const int n = std::clamp(grid_n, 4, 64);
    const int np = n + 1;
    const float hx = (bmax[0] - bmin[0]) / static_cast<float>(n);
    const float hy = (bmax[1] - bmin[1]) / static_cast<float>(n);
    const float hz = (bmax[2] - bmin[2]) / static_cast<float>(n);
    const float eps = std::max(1e-4f, std::min({hx, hy, hz}) * 0.25f);

    const std::size_t np_s = static_cast<std::size_t>(np);
    const std::size_t n_s = static_cast<std::size_t>(n);
    auto nidx = [np_s](int ix, int iy, int iz) -> std::size_t {
        return (static_cast<std::size_t>(iz) * np_s + static_cast<std::size_t>(iy)) * np_s +
               static_cast<std::size_t>(ix);
    };
    auto cidx = [n_s](int ix, int iy, int iz) -> std::size_t {
        return (static_cast<std::size_t>(iz) * n_s + static_cast<std::size_t>(iy)) * n_s + static_cast<std::size_t>(ix);
    };

    std::vector<float> vals(np_s * np_s * np_s, 1.0f);
    for (int iz = 0; iz <= n; ++iz) {
        const float z = bmin[2] + static_cast<float>(iz) * hz;
        for (int iy = 0; iy <= n; ++iy) {
            const float y = bmin[1] + static_cast<float>(iy) * hy;
            for (int ix = 0; ix <= n; ++ix) {
                const float x = bmin[0] + static_cast<float>(ix) * hx;
                vals[nidx(ix, iy, iz)] = sdf(x, y, z);
            }
        }
    }

    auto grad_unit = [&](float x, float y, float z) -> Vec3f {
        const float gx = sdf(x + eps, y, z) - sdf(x - eps, y, z);
        const float gy = sdf(x, y + eps, z) - sdf(x, y - eps, z);
        const float gz = sdf(x, y, z + eps) - sdf(x, y, z - eps);
        return v3_norm({gx, gy, gz});
    };

    static constexpr int kCellEdges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3},
                                              {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};

    std::vector<std::int32_t> cell_vert(static_cast<std::size_t>(n * n * n), -1);
    for (int iz = 0; iz < n; ++iz) {
        for (int iy = 0; iy < n; ++iy) {
            for (int ix = 0; ix < n; ++ix) {
                float cv[8];
                Vec3f cp[8];
                int inside_cnt = 0;
                for (int c = 0; c < 8; ++c) {
                    const int dx = (c & 1), dy = ((c >> 1) & 1), dz = ((c >> 2) & 1);
                    cv[c] = vals[nidx(ix + dx, iy + dy, iz + dz)];
                    cp[c] = {bmin[0] + static_cast<float>(ix + dx) * hx, bmin[1] + static_cast<float>(iy + dy) * hy,
                             bmin[2] + static_cast<float>(iz + dz) * hz};
                    if (cv[c] < 0.0f) ++inside_cnt;
                }
                if (inside_cnt == 0 || inside_cnt == 8) continue;

                // Collect Hermite edge crossings & solve regularized 3x3 QEF
                std::vector<Vec3f> pts;
                std::vector<Vec3f> nrms;
                Vec3f mean{0.0f, 0.0f, 0.0f};
                for (const auto& e : kCellEdges) {
                    const float va = cv[e[0]], vb = cv[e[1]];
                    if ((va < 0.0f) == (vb < 0.0f)) continue;
                    const float denom = va - vb;
                    const float t = (std::fabs(denom) > 1e-8f) ? std::clamp(va / denom, 0.0f, 1.0f) : 0.5f;
                    const Vec3f p = v3_add(cp[e[0]], v3_scale(v3_sub(cp[e[1]], cp[e[0]]), t));
                    pts.push_back(p);
                    nrms.push_back(grad_unit(p.x, p.y, p.z));
                    mean = v3_add(mean, p);
                }
                if (pts.empty()) continue;
                mean = v3_scale(mean, 1.0f / static_cast<float>(pts.size()));

                double ata[3][3] = {{0.02, 0.0, 0.0}, {0.0, 0.02, 0.0}, {0.0, 0.0, 0.02}};
                double atb[3] = {0.0, 0.0, 0.0};
                for (std::size_t k = 0; k < pts.size(); ++k) {
                    const double n0[3] = {nrms[k].x, nrms[k].y, nrms[k].z};
                    const double d0[3] = {pts[k].x - mean.x, pts[k].y - mean.y, pts[k].z - mean.z};
                    const double rhs = n0[0] * d0[0] + n0[1] * d0[1] + n0[2] * d0[2];
                    for (int r0 = 0; r0 < 3; ++r0) {
                        atb[r0] += n0[r0] * rhs;
                        for (int c0 = 0; c0 < 3; ++c0)
                            ata[r0][c0] += n0[r0] * n0[c0];
                    }
                }
                double sol[3] = {0.0, 0.0, 0.0};
                Vec3f qef_p = mean;
                if (solve_3x3(ata, atb, sol)) {
                    qef_p = {static_cast<float>(mean.x + sol[0]), static_cast<float>(mean.y + sol[1]),
                             static_cast<float>(mean.z + sol[2])};
                }
                qef_p.x = std::clamp(qef_p.x, cp[0].x, cp[7].x);
                qef_p.y = std::clamp(qef_p.y, cp[0].y, cp[7].y);
                qef_p.z = std::clamp(qef_p.z, cp[0].z, cp[7].z);

                MeshVertex mv{};
                mv.p = Vec3Mm{static_cast<std::int64_t>(std::llround(qef_p.x * 1000.0f)),
                              static_cast<std::int64_t>(std::llround(qef_p.y * 1000.0f)),
                              static_cast<std::int64_t>(std::llround(qef_p.z * 1000.0f))};
                mv.r = r;
                mv.g = g;
                mv.b = b;
                mv.emissive = em;
                out.max_emissive = std::max(out.max_emissive, em);
                cell_vert[cidx(ix, iy, iz)] = static_cast<std::int32_t>(out.vertices.size());
                out.vertices.push_back(mv);
            }
        }
    }

    auto emit_quad = [&](std::int32_t a, std::int32_t b0, std::int32_t c, std::int32_t d, bool flip) {
        if (a < 0 || b0 < 0 || c < 0 || d < 0) return;
        const auto ua = static_cast<std::uint32_t>(a);
        const auto ub = static_cast<std::uint32_t>(b0);
        const auto uc = static_cast<std::uint32_t>(c);
        const auto ud = static_cast<std::uint32_t>(d);
        if (!flip) {
            out.indices.insert(out.indices.end(), {ua, ub, uc, ua, uc, ud});
        } else {
            out.indices.insert(out.indices.end(), {ua, ud, uc, ua, uc, ub});
        }
    };

    // Emit manifold dual quads across every interior sign-change X, Y, Z edge
    for (int iz = 1; iz < n; ++iz) {
        for (int iy = 1; iy < n; ++iy) {
            for (int ix = 0; ix < n; ++ix) {
                const bool s0 = vals[nidx(ix, iy, iz)] < 0.0f;
                const bool s1 = vals[nidx(ix + 1, iy, iz)] < 0.0f;
                if (s0 != s1) {
                    emit_quad(cell_vert[cidx(ix, iy - 1, iz - 1)], cell_vert[cidx(ix, iy, iz - 1)],
                              cell_vert[cidx(ix, iy, iz)], cell_vert[cidx(ix, iy - 1, iz)], !s0);
                }
            }
        }
    }
    for (int iz = 1; iz < n; ++iz) {
        for (int iy = 0; iy < n; ++iy) {
            for (int ix = 1; ix < n; ++ix) {
                const bool s0 = vals[nidx(ix, iy, iz)] < 0.0f;
                const bool s1 = vals[nidx(ix, iy + 1, iz)] < 0.0f;
                if (s0 != s1) {
                    emit_quad(cell_vert[cidx(ix - 1, iy, iz - 1)], cell_vert[cidx(ix - 1, iy, iz)],
                              cell_vert[cidx(ix, iy, iz)], cell_vert[cidx(ix, iy, iz - 1)], !s0);
                }
            }
        }
    }
    for (int iz = 0; iz < n; ++iz) {
        for (int iy = 1; iy < n; ++iy) {
            for (int ix = 1; ix < n; ++ix) {
                const bool s0 = vals[nidx(ix, iy, iz)] < 0.0f;
                const bool s1 = vals[nidx(ix, iy, iz + 1)] < 0.0f;
                if (s0 != s1) {
                    emit_quad(cell_vert[cidx(ix - 1, iy - 1, iz)], cell_vert[cidx(ix, iy - 1, iz)],
                              cell_vert[cidx(ix, iy, iz)], cell_vert[cidx(ix - 1, iy, iz)], !s0);
                }
            }
        }
    }
    recompute_vertex_normals(out);
    return out;
}

QuadMesh subdivide_catmull_clark(const QuadMesh& in) {
    QuadMesh out{};
    if (in.verts.empty() || in.quads.empty()) return out;

    const std::size_t nv = in.verts.size();
    const std::size_t nf = in.quads.size();

    // 1. Face points F_f
    std::vector<std::array<float, 3>> face_pts(nf);
    std::vector<std::vector<std::size_t>> vert_faces(nv);
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::size_t>> edge_faces;
    for (std::size_t fi = 0; fi < nf; ++fi) {
        const auto& q = in.quads[fi];
        std::array<float, 3> c{0.0f, 0.0f, 0.0f};
        for (int k = 0; k < 4; ++k) {
            const auto v = q[static_cast<std::size_t>(k)];
            c[0] += in.verts[v][0];
            c[1] += in.verts[v][1];
            c[2] += in.verts[v][2];
            vert_faces[v].push_back(fi);
            const auto vn = q[static_cast<std::size_t>((k + 1) & 3)];
            edge_faces[{std::min(v, vn), std::max(v, vn)}].push_back(fi);
        }
        face_pts[fi] = {c[0] * 0.25f, c[1] * 0.25f, c[2] * 0.25f};
    }

    // 2. Edge points E_e
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> edge_pt_idx;
    std::vector<std::array<float, 3>> edge_pts;
    std::vector<std::vector<std::pair<std::uint32_t, std::uint32_t>>> vert_edges(nv);
    for (const auto& [ek, fs] : edge_faces) {
        const auto& a = in.verts[ek.first];
        const auto& b = in.verts[ek.second];
        std::array<float, 3> ep{};
        if (fs.size() == 2u) {
            const auto& f0 = face_pts[fs[0]];
            const auto& f1 = face_pts[fs[1]];
            ep = {(a[0] + b[0] + f0[0] + f1[0]) * 0.25f, (a[1] + b[1] + f0[1] + f1[1]) * 0.25f,
                  (a[2] + b[2] + f0[2] + f1[2]) * 0.25f};
        } else {
            ep = {(a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f, (a[2] + b[2]) * 0.5f};
        }
        edge_pt_idx[ek] = static_cast<std::uint32_t>(nv + nf + edge_pts.size());
        edge_pts.push_back(ep);
        vert_edges[ek.first].push_back(ek);
        vert_edges[ek.second].push_back(ek);
    }

    // 3. Updated original vertices P' = (F_avg + 2 * R_avg + (n - 3) * P) / n
    out.verts.reserve(nv + nf + edge_pts.size());
    for (std::size_t vi = 0; vi < nv; ++vi) {
        const auto& p = in.verts[vi];
        const auto& fs = vert_faces[vi];
        const auto& es = vert_edges[vi];
        bool is_boundary = false;
        std::array<float, 3> b_sum{0.0f, 0.0f, 0.0f};
        int b_cnt = 0;
        for (const auto& ek : es) {
            if (edge_faces[ek].size() < 2u) {
                is_boundary = true;
                const std::uint32_t other = (ek.first == vi) ? ek.second : ek.first;
                b_sum[0] += in.verts[other][0];
                b_sum[1] += in.verts[other][1];
                b_sum[2] += in.verts[other][2];
                ++b_cnt;
            }
        }
        if (is_boundary && b_cnt == 2) {
            out.verts.push_back({(6.0f * p[0] + b_sum[0]) * 0.125f, (6.0f * p[1] + b_sum[1]) * 0.125f,
                                 (6.0f * p[2] + b_sum[2]) * 0.125f});
        } else if (!fs.empty() && !es.empty()) {
            const float n = static_cast<float>(es.size());
            std::array<float, 3> favg{0.0f, 0.0f, 0.0f};
            for (std::size_t fi : fs) {
                favg[0] += face_pts[fi][0];
                favg[1] += face_pts[fi][1];
                favg[2] += face_pts[fi][2];
            }
            const float inv_f = 1.0f / static_cast<float>(fs.size());
            favg = {favg[0] * inv_f, favg[1] * inv_f, favg[2] * inv_f};

            std::array<float, 3> ravg{0.0f, 0.0f, 0.0f};
            for (const auto& ek : es) {
                ravg[0] += (in.verts[ek.first][0] + in.verts[ek.second][0]) * 0.5f;
                ravg[1] += (in.verts[ek.first][1] + in.verts[ek.second][1]) * 0.5f;
                ravg[2] += (in.verts[ek.first][2] + in.verts[ek.second][2]) * 0.5f;
            }
            const float inv_e = 1.0f / n;
            ravg = {ravg[0] * inv_e, ravg[1] * inv_e, ravg[2] * inv_e};

            out.verts.push_back({(favg[0] + 2.0f * ravg[0] + (n - 3.0f) * p[0]) / n,
                                 (favg[1] + 2.0f * ravg[1] + (n - 3.0f) * p[1]) / n,
                                 (favg[2] + 2.0f * ravg[2] + (n - 3.0f) * p[2]) / n});
        } else {
            out.verts.push_back(p);
        }
    }
    for (const auto& fp : face_pts)
        out.verts.push_back(fp);
    for (const auto& ep : edge_pts)
        out.verts.push_back(ep);

    // 4. Emit 4 sub-quads per input quad
    out.quads.reserve(nf * 4u);
    for (std::size_t fi = 0; fi < nf; ++fi) {
        const auto& q = in.quads[fi];
        const auto f_id = static_cast<std::uint32_t>(nv + fi);
        std::array<std::uint32_t, 4> e_id{};
        for (int k = 0; k < 4; ++k) {
            const auto a = q[static_cast<std::size_t>(k)];
            const auto b = q[static_cast<std::size_t>((k + 1) & 3)];
            e_id[static_cast<std::size_t>(k)] = edge_pt_idx[{std::min(a, b), std::max(a, b)}];
        }
        for (int k = 0; k < 4; ++k) {
            out.quads.push_back({q[static_cast<std::size_t>(k)], e_id[static_cast<std::size_t>(k)], f_id,
                                 e_id[static_cast<std::size_t>((k + 3) & 3)]});
        }
    }
    return out;
}

ProceduralMesh subdivide_loop(const ProceduralMesh& in) {
    ProceduralMesh out = in;
    if (in.vertices.empty() || in.indices.size() < 3u) return out;
    const std::size_t nv = in.vertices.size();

    struct EdgeAdj {
        std::vector<std::uint32_t> opp;
        std::uint32_t mid_idx{0};
    };
    std::map<std::pair<std::uint32_t, std::uint32_t>, EdgeAdj> edges;
    std::vector<std::set<std::uint32_t>> nbrs(nv);

    for (std::size_t i = 0; i + 2 < in.indices.size(); i += 3) {
        const std::uint32_t tri[3] = {in.indices[i], in.indices[i + 1], in.indices[i + 2]};
        for (int k = 0; k < 3; ++k) {
            const std::uint32_t a = tri[k], b = tri[(k + 1) % 3], opp = tri[(k + 2) % 3];
            edges[{std::min(a, b), std::max(a, b)}].opp.push_back(opp);
            nbrs[a].insert(b);
            nbrs[b].insert(a);
        }
    }

    out.vertices.clear();
    out.vertices.reserve(nv + edges.size());
    out.indices.clear();
    out.indices.reserve(in.indices.size() * 4u);

    // Even vertex updates
    for (std::size_t vi = 0; vi < nv; ++vi) {
        MeshVertex v = in.vertices[vi];
        const std::size_t n = nbrs[vi].size();
        if (n >= 3u) {
            const double beta = (n == 3u) ? (3.0 / 16.0) : (3.0 / (8.0 * static_cast<double>(n)));
            double sx = 0.0, sy = 0.0, sz = 0.0;
            for (std::uint32_t nb : nbrs[vi]) {
                sx += static_cast<double>(in.vertices[nb].p.x);
                sy += static_cast<double>(in.vertices[nb].p.y);
                sz += static_cast<double>(in.vertices[nb].p.z);
            }
            const double self_w = 1.0 - static_cast<double>(n) * beta;
            v.p.x = static_cast<std::int64_t>(std::llround(self_w * static_cast<double>(v.p.x) + beta * sx));
            v.p.y = static_cast<std::int64_t>(std::llround(self_w * static_cast<double>(v.p.y) + beta * sy));
            v.p.z = static_cast<std::int64_t>(std::llround(self_w * static_cast<double>(v.p.z) + beta * sz));
        }
        out.vertices.push_back(v);
    }

    // Odd edge vertices
    for (auto& [ek, adj] : edges) {
        const auto& va = in.vertices[ek.first];
        const auto& vb = in.vertices[ek.second];
        MeshVertex mv = va;
        if (adj.opp.size() == 2u) {
            const auto& vc = in.vertices[adj.opp[0]];
            const auto& vd = in.vertices[adj.opp[1]];
            mv.p.x = static_cast<std::int64_t>(std::llround(0.375 * static_cast<double>(va.p.x + vb.p.x) +
                                                            0.125 * static_cast<double>(vc.p.x + vd.p.x)));
            mv.p.y = static_cast<std::int64_t>(std::llround(0.375 * static_cast<double>(va.p.y + vb.p.y) +
                                                            0.125 * static_cast<double>(vc.p.y + vd.p.y)));
            mv.p.z = static_cast<std::int64_t>(std::llround(0.375 * static_cast<double>(va.p.z + vb.p.z) +
                                                            0.125 * static_cast<double>(vc.p.z + vd.p.z)));
        } else {
            mv.p.x = (va.p.x + vb.p.x) / 2LL;
            mv.p.y = (va.p.y + vb.p.y) / 2LL;
            mv.p.z = (va.p.z + vb.p.z) / 2LL;
        }
        mv.r = 0.5f * (va.r + vb.r);
        mv.g = 0.5f * (va.g + vb.g);
        mv.b = 0.5f * (va.b + vb.b);
        mv.emissive = 0.5f * (va.emissive + vb.emissive);
        adj.mid_idx = static_cast<std::uint32_t>(out.vertices.size());
        out.vertices.push_back(mv);
    }

    for (std::size_t i = 0; i + 2 < in.indices.size(); i += 3) {
        const std::uint32_t a = in.indices[i], b = in.indices[i + 1], c = in.indices[i + 2];
        const std::uint32_t mab = edges[{std::min(a, b), std::max(a, b)}].mid_idx;
        const std::uint32_t mbc = edges[{std::min(b, c), std::max(b, c)}].mid_idx;
        const std::uint32_t mca = edges[{std::min(c, a), std::max(c, a)}].mid_idx;
        out.indices.insert(out.indices.end(), {a, mab, mca, mab, b, mbc, mca, mbc, c, mab, mbc, mca});
    }
    recompute_vertex_normals(out);
    return out;
}

std::vector<PackedRect> pack_skyline_rects(const std::vector<std::array<float, 2>>& sizes, float pad) {
    const std::size_t n = sizes.size();
    std::vector<PackedRect> out(n);
    if (n == 0) return out;

    struct Item {
        std::uint32_t id;
        float w, h;
    };
    std::vector<Item> items;
    items.reserve(n);
    double total_area = 0.0;
    float max_w = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float w = std::max(1e-4f, sizes[i][0]) + pad;
        const float h = std::max(1e-4f, sizes[i][1]) + pad;
        items.push_back({static_cast<std::uint32_t>(i), w, h});
        total_area += static_cast<double>(w) * static_cast<double>(h);
        max_w = std::max(max_w, w);
    }
    // Canonical deterministic sort: height desc, width desc, id asc
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (std::fabs(a.h - b.h) > 1e-6f) return a.h > b.h;
        if (std::fabs(a.w - b.w) > 1e-6f) return a.w > b.w;
        return a.id < b.id;
    });

    const float bin_w = std::max(max_w * 1.05f, static_cast<float>(std::sqrt(total_area * 1.18)));
    struct SkyNode {
        float x, y, w;
    };
    std::vector<SkyNode> sky = {{0.0f, 0.0f, bin_w}};
    float max_used_x = 0.0f, max_used_y = 0.0f;

    for (const auto& it : items) {
        int best_i = -1;
        float best_y = 1e30f;
        float best_x = 0.0f;
        for (int i = 0; i < static_cast<int>(sky.size()); ++i) {
            const float x0 = sky[static_cast<std::size_t>(i)].x;
            if (x0 + it.w > bin_w + 1e-5f) continue;
            float y_top = sky[static_cast<std::size_t>(i)].y;
            float rem = it.w;
            int j = i;
            while (rem > 1e-6f && j < static_cast<int>(sky.size())) {
                y_top = std::max(y_top, sky[static_cast<std::size_t>(j)].y);
                rem -= sky[static_cast<std::size_t>(j)].w;
                ++j;
            }
            if (rem <= 1e-5f && (y_top < best_y - 1e-6f || (std::fabs(y_top - best_y) <= 1e-6f && x0 < best_x))) {
                best_y = y_top;
                best_x = x0;
                best_i = i;
            }
        }
        if (best_i < 0) {
            best_i = 0;
            best_x = 0.0f;
            best_y = max_used_y;
            sky = {{0.0f, best_y, bin_w}};
        }

        out[it.id] = PackedRect{it.id, best_x, best_y, it.w - pad, it.h - pad};
        max_used_x = std::max(max_used_x, best_x + it.w);
        max_used_y = std::max(max_used_y, best_y + it.h);

        // Insert new skyline node and trim covered nodes
        const SkyNode added{best_x, best_y + it.h, it.w};
        sky.insert(sky.begin() + best_i, added);
        for (int k = best_i + 1; k < static_cast<int>(sky.size());) {
            const float prev_end = sky[static_cast<std::size_t>(k - 1)].x + sky[static_cast<std::size_t>(k - 1)].w;
            if (sky[static_cast<std::size_t>(k)].x < prev_end) {
                const float shrink = prev_end - sky[static_cast<std::size_t>(k)].x;
                sky[static_cast<std::size_t>(k)].x += shrink;
                sky[static_cast<std::size_t>(k)].w -= shrink;
                if (sky[static_cast<std::size_t>(k)].w <= 1e-6f) {
                    sky.erase(sky.begin() + k);
                    continue;
                }
            }
            ++k;
        }
        // Merge adjacent equal-height segments
        for (std::size_t k = 0; k + 1 < sky.size();) {
            if (std::fabs(sky[k].y - sky[k + 1].y) <= 1e-6f) {
                sky[k].w += sky[k + 1].w;
                sky.erase(sky.begin() + static_cast<std::ptrdiff_t>(k + 1));
            } else {
                ++k;
            }
        }
    }

    const float span = std::max({1e-4f, max_used_x, max_used_y});
    constexpr float kMargin = 0.004f;
    const float scale = (1.0f - 2.0f * kMargin) / span;
    for (auto& r : out) {
        r.x = kMargin + r.x * scale;
        r.y = kMargin + r.y * scale;
        r.w = r.w * scale;
        r.h = r.h * scale;
    }
    return out;
}

void unwrap_lscm_and_pack_skyline(ProceduralMesh& mesh) {
    const std::size_t n_tris = mesh.indices.size() / 3u;
    if (n_tris == 0 || mesh.vertices.empty()) return;

    // 1. Precompute triangle normals & adjacency
    std::vector<Vec3f> tri_n(n_tris);
    std::vector<double> tri_area(n_tris, 0.0);
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::size_t>> edge_tris;
    for (std::size_t t = 0; t < n_tris; ++t) {
        const auto i0 = mesh.indices[t * 3u], i1 = mesh.indices[t * 3u + 1u], i2 = mesh.indices[t * 3u + 2u];
        const auto& p0 = mesh.vertices[i0].p;
        const auto& p1 = mesh.vertices[i1].p;
        const auto& p2 = mesh.vertices[i2].p;
        const Vec3f a{static_cast<float>(p1.x - p0.x) * 0.001f, static_cast<float>(p1.y - p0.y) * 0.001f,
                      static_cast<float>(p1.z - p0.z) * 0.001f};
        const Vec3f b{static_cast<float>(p2.x - p0.x) * 0.001f, static_cast<float>(p2.y - p0.y) * 0.001f,
                      static_cast<float>(p2.z - p0.z) * 0.001f};
        const Vec3f cr = v3_cross(a, b);
        const float len = v3_len(cr);
        tri_area[t] = 0.5 * static_cast<double>(len);
        tri_n[t] = (len > 1e-8f) ? v3_scale(cr, 1.0f / len) : Vec3f{0.0f, 1.0f, 0.0f};
        const std::uint32_t vs[3] = {i0, i1, i2};
        for (int k = 0; k < 3; ++k) {
            const auto u = vs[k], v = vs[(k + 1) % 3];
            edge_tris[{std::min(u, v), std::max(u, v)}].push_back(t);
        }
    }

    // 2. Partition into strictly overlap-free, heightfield-cone connected charts
    struct Chart {
        std::vector<std::size_t> tris;
        Vec3f e1, e2, mean_n;
    };
    std::vector<bool> visited(n_tris, false);
    std::vector<Chart> charts;
    charts.reserve(64u);

    auto make_basis = [](Vec3f n) -> std::pair<Vec3f, Vec3f> {
        const Vec3f ref = (std::fabs(n.y) < 0.85f) ? Vec3f{0.0f, 1.0f, 0.0f} : Vec3f{1.0f, 0.0f, 0.0f};
        const Vec3f e1 = v3_norm(v3_cross(ref, n), {1.0f, 0.0f, 0.0f});
        const Vec3f e2 = v3_norm(v3_cross(n, e1), {0.0f, 0.0f, 1.0f});
        return {e1, e2};
    };

    for (std::size_t seed_t = 0; seed_t < n_tris; ++seed_t) {
        if (visited[seed_t]) continue;
        visited[seed_t] = true;
        Chart ch{};
        ch.mean_n = tri_n[seed_t];
        std::tie(ch.e1, ch.e2) = make_basis(ch.mean_n);

        auto proj_tri = [&](std::size_t t) -> std::array<std::array<double, 2>, 3> {
            std::array<std::array<double, 2>, 3> p2{};
            for (int k = 0; k < 3; ++k) {
                const auto& p = mesh.vertices[mesh.indices[t * 3u + static_cast<std::size_t>(k)]].p;
                const double x = static_cast<double>(p.x) * 0.001;
                const double y = static_cast<double>(p.y) * 0.001;
                const double z = static_cast<double>(p.z) * 0.001;
                p2[static_cast<std::size_t>(k)] = {x * ch.e1.x + y * ch.e1.y + z * ch.e1.z,
                                                   x * ch.e2.x + y * ch.e2.y + z * ch.e2.z};
            }
            return p2;
        };

        std::vector<std::array<std::array<double, 2>, 3>> ch_proj;
        ch.tris.push_back(seed_t);
        ch_proj.push_back(proj_tri(seed_t));

        std::queue<std::size_t> q;
        q.push(seed_t);
        while (!q.empty() && ch.tris.size() < 48u) {
            const std::size_t cur = q.front();
            q.pop();
            const std::uint32_t vs[3] = {mesh.indices[cur * 3u], mesh.indices[cur * 3u + 1u],
                                         mesh.indices[cur * 3u + 2u]};
            for (int k = 0; k < 3; ++k) {
                const auto u = vs[k], v = vs[(k + 1) % 3];
                const auto& adj = edge_tris[{std::min(u, v), std::max(u, v)}];
                for (std::size_t nb : adj) {
                    if (visited[nb] || ch.tris.size() >= 48u) continue;
                    if (v3_dot(tri_n[nb], ch.mean_n) < 0.78f) continue;
                    const auto np2 = proj_tri(nb);
                    if (cross2d(np2[0][0], np2[0][1], np2[1][0], np2[1][1], np2[2][0], np2[2][1]) <= 1e-9) continue;
                    bool ov = false;
                    for (const auto& ep : ch_proj) {
                        if (tris_overlap_2d(np2, ep)) {
                            ov = true;
                            break;
                        }
                    }
                    if (ov) continue;
                    visited[nb] = true;
                    ch.tris.push_back(nb);
                    ch_proj.push_back(np2);
                    q.push(nb);
                }
            }
        }
        charts.push_back(std::move(ch));
    }

    // 3. Per-chart 64-iteration Conjugate-Gradient LSCM conformal UV solve + chart splitting
    std::vector<MeshVertex> new_verts;
    std::vector<std::uint32_t> new_indices;
    new_verts.reserve(mesh.vertices.size() + charts.size() * 4u);
    new_indices.reserve(mesh.indices.size());

    struct ChartUV {
        std::size_t v_start, v_count;
        std::vector<std::array<double, 2>> uv;
        double min_u, min_v, width, height;
    };
    std::vector<ChartUV> chart_uvs;
    chart_uvs.reserve(charts.size());
    std::vector<std::array<float, 2>> rect_sizes;
    rect_sizes.reserve(charts.size());

    for (const auto& ch : charts) {
        std::map<std::uint32_t, std::size_t> local_map;
        std::vector<std::uint32_t> local_to_orig;
        std::vector<std::array<std::size_t, 3>> ltris;
        ltris.reserve(ch.tris.size());

        const std::size_t v_start = new_verts.size();
        for (std::size_t t : ch.tris) {
            std::array<std::size_t, 3> lt{};
            for (int k = 0; k < 3; ++k) {
                const std::uint32_t orig_v = mesh.indices[t * 3u + static_cast<std::size_t>(k)];
                auto it = local_map.find(orig_v);
                if (it == local_map.end()) {
                    const std::size_t li = local_to_orig.size();
                    local_map.emplace(orig_v, li);
                    local_to_orig.push_back(orig_v);
                    new_verts.push_back(mesh.vertices[orig_v]);
                    lt[static_cast<std::size_t>(k)] = li;
                } else {
                    lt[static_cast<std::size_t>(k)] = it->second;
                }
            }
            ltris.push_back(lt);
            new_indices.push_back(static_cast<std::uint32_t>(v_start + lt[0]));
            new_indices.push_back(static_cast<std::uint32_t>(v_start + lt[1]));
            new_indices.push_back(static_cast<std::uint32_t>(v_start + lt[2]));
        }

        const std::size_t lv = local_to_orig.size();
        // Initial tangent-plane projection (guaranteed fold-free & overlap-free)
        std::vector<std::array<double, 2>> proj_uv(lv);
        for (std::size_t i = 0; i < lv; ++i) {
            const auto& p = mesh.vertices[local_to_orig[i]].p;
            const double x = static_cast<double>(p.x) * 0.001;
            const double y = static_cast<double>(p.y) * 0.001;
            const double z = static_cast<double>(p.z) * 0.001;
            proj_uv[i] = {x * ch.e1.x + y * ch.e1.y + z * ch.e1.z, x * ch.e2.x + y * ch.e2.y + z * ch.e2.z};
        }

        std::vector<std::array<double, 2>> uv = proj_uv;

        // Run 64-iteration Conjugate-Gradient LSCM when chart has >= 4 vertices (2 free DOFs+)
        if (lv >= 4u) {
            // Pin 2 farthest vertices along e1
            std::size_t pin0 = 0, pin1 = 1;
            double min_p = 1e30, max_p = -1e30;
            for (std::size_t i = 0; i < lv; ++i) {
                if (proj_uv[i][0] < min_p) {
                    min_p = proj_uv[i][0];
                    pin0 = i;
                }
                if (proj_uv[i][0] > max_p) {
                    max_p = proj_uv[i][0];
                    pin1 = i;
                }
            }
            if (pin0 != pin1) {
                std::vector<int> free_id(lv, -1);
                std::size_t n_free = 0;
                for (std::size_t i = 0; i < lv; ++i) {
                    if (i != pin0 && i != pin1) free_id[i] = static_cast<int>(n_free++);
                }
                const std::size_t dim = n_free * 2u;
                // Assemble exact LSCM normal equations A * x = b (matrix-free via per-triangle 2D gradients)
                struct TriGrad {
                    std::array<std::size_t, 3> idx;
                    std::array<double, 3> gx, gy; // grad u = sum gx_k u_k, grad v = sum gy_k v_k scaled by sqrt(area)
                };
                std::vector<TriGrad> tgrads;
                tgrads.reserve(ltris.size());
                for (const auto& lt : ltris) {
                    const auto& p0 = mesh.vertices[local_to_orig[lt[0]]].p;
                    const auto& p1 = mesh.vertices[local_to_orig[lt[1]]].p;
                    const auto& p2 = mesh.vertices[local_to_orig[lt[2]]].p;
                    const Vec3f e_a{static_cast<float>(p1.x - p0.x) * 0.001f, static_cast<float>(p1.y - p0.y) * 0.001f,
                                    static_cast<float>(p1.z - p0.z) * 0.001f};
                    const Vec3f e_b{static_cast<float>(p2.x - p0.x) * 0.001f, static_cast<float>(p2.y - p0.y) * 0.001f,
                                    static_cast<float>(p2.z - p0.z) * 0.001f};
                    const double la = static_cast<double>(v3_len(e_a));
                    if (la < 1e-6) continue;
                    const Vec3f lx = v3_scale(e_a, static_cast<float>(1.0 / la));
                    const Vec3f ln = v3_norm(v3_cross(e_a, e_b));
                    const Vec3f ly = v3_cross(ln, lx);
                    const double x1 = la, y1 = 0.0;
                    const double x2 = static_cast<double>(v3_dot(e_b, lx));
                    const double y2 = static_cast<double>(v3_dot(e_b, ly));
                    const double area2 = x1 * y2 - y1 * x2;
                    if (std::fabs(area2) < 1e-9) continue;
                    const double s = std::sqrt(0.5 * std::fabs(area2)) / area2;
                    TriGrad tg{};
                    tg.idx = lt;
                    // Real/imag coefficients of conformal Cauchy-Riemann residual: dU/dx - dV/dy = 0, dU/dy + dV/dx = 0
                    tg.gx = {(y1 - y2) * s, (y2 - 0.0) * s, (0.0 - y1) * s};
                    tg.gy = {(x2 - x1) * s, (0.0 - x2) * s, (x1 - 0.0) * s};
                    tgrads.push_back(tg);
                }

                // Matrix-vector product M^T M x (with tiny Tikhonov regularization 1e-7 for guaranteed SPD)
                auto apply_A = [&](const std::vector<double>& x, std::vector<double>& y) {
                    std::fill(y.begin(), y.end(), 0.0);
                    for (const auto& tg : tgrads) {
                        double r1 = 0.0, r2 = 0.0;
                        for (int k = 0; k < 3; ++k) {
                            const int fi = free_id[tg.idx[static_cast<std::size_t>(k)]];
                            if (fi < 0) continue;
                            const std::size_t fi2 = static_cast<std::size_t>(fi) * 2u;
                            const double uk = x[fi2];
                            const double vk = x[fi2 + 1u];
                            r1 += tg.gx[static_cast<std::size_t>(k)] * uk - tg.gy[static_cast<std::size_t>(k)] * vk;
                            r2 += tg.gy[static_cast<std::size_t>(k)] * uk + tg.gx[static_cast<std::size_t>(k)] * vk;
                        }
                        for (int k = 0; k < 3; ++k) {
                            const int fi = free_id[tg.idx[static_cast<std::size_t>(k)]];
                            if (fi < 0) continue;
                            const std::size_t fi2 = static_cast<std::size_t>(fi) * 2u;
                            y[fi2] += tg.gx[static_cast<std::size_t>(k)] * r1 + tg.gy[static_cast<std::size_t>(k)] * r2;
                            y[fi2 + 1u] +=
                                -tg.gy[static_cast<std::size_t>(k)] * r1 + tg.gx[static_cast<std::size_t>(k)] * r2;
                        }
                    }
                    for (std::size_t i = 0; i < dim; ++i)
                        y[i] += 1e-7 * x[i];
                };

                // RHS from pinned vertices (at their tangent-plane positions to preserve chart scale/orientation!)
                std::vector<double> rhs(dim, 0.0);
                for (const auto& tg : tgrads) {
                    double r1 = 0.0, r2 = 0.0;
                    for (int k = 0; k < 3; ++k) {
                        const std::size_t vi = tg.idx[static_cast<std::size_t>(k)];
                        if (free_id[vi] >= 0) continue;
                        const double uk = proj_uv[vi][0], vk = proj_uv[vi][1];
                        r1 += tg.gx[static_cast<std::size_t>(k)] * uk - tg.gy[static_cast<std::size_t>(k)] * vk;
                        r2 += tg.gy[static_cast<std::size_t>(k)] * uk + tg.gx[static_cast<std::size_t>(k)] * vk;
                    }
                    for (int k = 0; k < 3; ++k) {
                        const int fi = free_id[tg.idx[static_cast<std::size_t>(k)]];
                        if (fi < 0) continue;
                        const std::size_t fi2 = static_cast<std::size_t>(fi) * 2u;
                        rhs[fi2] -= tg.gx[static_cast<std::size_t>(k)] * r1 + tg.gy[static_cast<std::size_t>(k)] * r2;
                        rhs[fi2 + 1u] -=
                            -tg.gy[static_cast<std::size_t>(k)] * r1 + tg.gx[static_cast<std::size_t>(k)] * r2;
                    }
                }

                // 64-iteration Conjugate Gradient initialized at tangent projection
                std::vector<double> x(dim, 0.0);
                for (std::size_t i = 0; i < lv; ++i) {
                    if (free_id[i] >= 0) {
                        const std::size_t fi2 = static_cast<std::size_t>(free_id[i]) * 2u;
                        x[fi2] = proj_uv[i][0];
                        x[fi2 + 1u] = proj_uv[i][1];
                    }
                }
                std::vector<double> Ax(dim), r(dim), p(dim), Ap(dim);
                apply_A(x, Ax);
                double rr = 0.0;
                for (std::size_t i = 0; i < dim; ++i) {
                    r[i] = rhs[i] - Ax[i];
                    p[i] = r[i];
                    rr += r[i] * r[i];
                }
                for (int cg = 0; cg < 64 && rr > 1e-18; ++cg) {
                    apply_A(p, Ap);
                    double pAp = 0.0;
                    for (std::size_t i = 0; i < dim; ++i)
                        pAp += p[i] * Ap[i];
                    if (pAp <= 1e-22) break;
                    const double alpha = rr / pAp;
                    double rr_new = 0.0;
                    for (std::size_t i = 0; i < dim; ++i) {
                        x[i] += alpha * p[i];
                        r[i] -= alpha * Ap[i];
                        rr_new += r[i] * r[i];
                    }
                    const double beta = rr_new / rr;
                    for (std::size_t i = 0; i < dim; ++i)
                        p[i] = r[i] + beta * p[i];
                    rr = rr_new;
                }

                // Validate zero flipped or overlapping triangles in LSCM solution; fallback to proj_uv if degenerate
                std::vector<std::array<double, 2>> cand_uv = proj_uv;
                for (std::size_t i = 0; i < lv; ++i) {
                    if (free_id[i] >= 0) {
                        const std::size_t fi2 = static_cast<std::size_t>(free_id[i]) * 2u;
                        cand_uv[i][0] = x[fi2];
                        cand_uv[i][1] = x[fi2 + 1u];
                    }
                }
                bool valid_lscm = true;
                std::vector<std::array<std::array<double, 2>, 3>> solved_tris;
                solved_tris.reserve(ltris.size());
                for (const auto& lt : ltris) {
                    const std::array<std::array<double, 2>, 3> st = {cand_uv[lt[0]], cand_uv[lt[1]], cand_uv[lt[2]]};
                    if (!std::isfinite(st[0][0]) || !std::isfinite(st[0][1]) ||
                        cross2d(st[0][0], st[0][1], st[1][0], st[1][1], st[2][0], st[2][1]) <= 1e-9) {
                        valid_lscm = false;
                        break;
                    }
                    for (const auto& prev : solved_tris) {
                        if (tris_overlap_2d(st, prev)) {
                            valid_lscm = false;
                            break;
                        }
                    }
                    if (!valid_lscm) break;
                    solved_tris.push_back(st);
                }
                if (valid_lscm) uv = std::move(cand_uv);
            }
        }

        double min_u = 1e30, max_u = -1e30, min_v = 1e30, max_v = -1e30;
        for (const auto& pt : uv) {
            min_u = std::min(min_u, pt[0]);
            max_u = std::max(max_u, pt[0]);
            min_v = std::min(min_v, pt[1]);
            max_v = std::max(max_v, pt[1]);
        }
        const double cw = std::max(1e-4, max_u - min_u);
        const double ch_h = std::max(1e-4, max_v - min_v);
        rect_sizes.push_back({static_cast<float>(cw), static_cast<float>(ch_h)});
        chart_uvs.push_back(ChartUV{v_start, lv, std::move(uv), min_u, min_v, cw, ch_h});
    }

    // 4. Deterministic Skyline rectangle packing into [0, 1]^2
    const auto packed = pack_skyline_rects(rect_sizes, 0.004f);
    for (std::size_t ci = 0; ci < chart_uvs.size(); ++ci) {
        const auto& cu = chart_uvs[ci];
        const auto& pr = packed[ci];
        for (std::size_t i = 0; i < cu.v_count; ++i) {
            const double nu = (cu.uv[i][0] - cu.min_u) / cu.width;
            const double nv = (cu.uv[i][1] - cu.min_v) / cu.height;
            const double u_final = std::clamp(static_cast<double>(pr.x) + nu * static_cast<double>(pr.w), 0.0, 1.0);
            const double v_final = std::clamp(static_cast<double>(pr.y) + nv * static_cast<double>(pr.h), 0.0, 1.0);
            new_verts[cu.v_start + i].u_q16 = static_cast<std::int32_t>(std::llround(u_final * 65536.0));
            new_verts[cu.v_start + i].v_q16 = static_cast<std::int32_t>(std::llround(v_final * 65536.0));
        }
    }

    mesh.vertices = std::move(new_verts);
    mesh.indices = std::move(new_indices);
}

std::string expand_lsystem_grammar(std::string_view axiom, const std::vector<std::pair<char, std::string>>& rules,
                                   int generations) {
    std::string cur(axiom);
    const int gens = std::clamp(generations, 0, 6);
    for (int g = 0; g < gens; ++g) {
        std::string next;
        next.reserve(cur.size() * 3u);
        for (char c : cur) {
            bool matched = false;
            for (const auto& [lhs, rhs] : rules) {
                if (lhs == c) {
                    next += rhs;
                    matched = true;
                    break;
                }
            }
            if (!matched) next.push_back(c);
        }
        cur = std::move(next);
        if (cur.size() > 8192u) break;
    }
    return cur;
}

void compute_screened_poisson_skinning(ProceduralMesh& mesh, const std::vector<Vec3Mm>& bones, int iterations) {
    const std::size_t nv = mesh.vertices.size();
    if (nv == 0) return;
    const std::size_t nb = std::min<std::size_t>(4u, bones.size());
    if (nb == 0) {
        for (auto& v : mesh.vertices) {
            v.bone_idx = {0, 0, 0, 0};
            v.bone_w_u16 = {65535, 0, 0, 0};
        }
        return;
    }
    if (nb == 1) {
        for (auto& v : mesh.vertices) {
            v.bone_idx = {0, 0, 0, 0};
            v.bone_w_u16 = {65535, 0, 0, 0};
        }
        return;
    }

    // Group coincident vertices across UV seams by Vec3Mm so heat diffuses seamlessly over the 3D surface graph
    std::map<Vec3Mm, std::size_t> pos_to_node;
    std::vector<std::size_t> v_to_node(nv);
    std::vector<Vec3Mm> node_pos;
    for (std::size_t i = 0; i < nv; ++i) {
        auto [it, ins] = pos_to_node.emplace(mesh.vertices[i].p, node_pos.size());
        if (ins) node_pos.push_back(mesh.vertices[i].p);
        v_to_node[i] = it->second;
    }
    const std::size_t nn = node_pos.size();
    std::vector<std::vector<std::size_t>> adj(nn);
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const std::size_t a = v_to_node[mesh.indices[i]];
        const std::size_t b = v_to_node[mesh.indices[i + 1]];
        const std::size_t c = v_to_node[mesh.indices[i + 2]];
        if (a != b) {
            adj[a].push_back(b);
            adj[b].push_back(a);
        }
        if (b != c) {
            adj[b].push_back(c);
            adj[c].push_back(b);
        }
        if (c != a) {
            adj[c].push_back(a);
            adj[a].push_back(c);
        }
    }
    for (auto& nbr : adj) {
        std::sort(nbr.begin(), nbr.end());
        nbr.erase(std::unique(nbr.begin(), nbr.end()), nbr.end());
    }

    // Boundary bone ownership & confidence c_i = 1 / (d_min^2 + eps) for screened-Poisson (C + lambda * L) H = C * B
    std::vector<std::size_t> nearest_b(nn, 0u);
    std::vector<double> conf(nn, 1.0);
    for (std::size_t u = 0; u < nn; ++u) {
        double best_d2 = 1e30;
        std::size_t best_b = 0;
        for (std::size_t bi = 0; bi < nb; ++bi) {
            const double dx = static_cast<double>(node_pos[u].x - bones[bi].x) * 0.001;
            const double dy = static_cast<double>(node_pos[u].y - bones[bi].y) * 0.001;
            const double dz = static_cast<double>(node_pos[u].z - bones[bi].z) * 0.001;
            const double d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < best_d2) {
                best_d2 = d2;
                best_b = bi;
            }
        }
        nearest_b[u] = best_b;
        conf[u] = 1.0 / (best_d2 + 0.004);
    }

    // 32-iteration screened-Poisson heat diffusion solver: (c_u + lambda * deg(u)) H_b(u) = c_u * B_b(u) + lambda *
    // sum_{v in N(u)} H_b(v)
    constexpr double kLambda = 1.6;
    std::array<std::vector<double>, 4> H{};
    std::array<std::vector<double>, 4> H_next{};
    for (std::size_t bi = 0; bi < nb; ++bi) {
        H[bi].resize(nn, 0.0);
        H_next[bi].resize(nn, 0.0);
        for (std::size_t u = 0; u < nn; ++u)
            H[bi][u] = (nearest_b[u] == bi) ? 1.0 : 0.0;
    }
    const int n_iter = std::max(1, iterations);
    for (int it = 0; it < n_iter; ++it) {
        for (std::size_t bi = 0; bi < nb; ++bi) {
            for (std::size_t u = 0; u < nn; ++u) {
                const double deg = static_cast<double>(adj[u].size());
                double sum_nb = 0.0;
                for (std::size_t v : adj[u])
                    sum_nb += H[bi][v];
                const double src = (nearest_b[u] == bi) ? conf[u] : 0.0;
                H_next[bi][u] = (src + kLambda * sum_nb) / (conf[u] + kLambda * deg);
            }
            H[bi].swap(H_next[bi]);
        }
    }

    // Normalize 4-bone weights to exact uint16 sum == 65535
    for (std::size_t i = 0; i < nv; ++i) {
        auto& v = mesh.vertices[i];
        const std::size_t u = v_to_node[i];
        double sum = 0.0;
        std::array<double, 4> w = {0.0, 0.0, 0.0, 0.0};
        for (std::size_t bi = 0; bi < nb; ++bi) {
            w[bi] = std::max(0.0, H[bi][u]);
            sum += w[bi];
        }
        std::uint32_t rem = 65535u;
        for (std::size_t bi = 0; bi < 4u; ++bi) {
            v.bone_idx[bi] = static_cast<std::uint8_t>(bi < nb ? bi : 0u);
            if (bi + 1u < nb && sum > 1e-12) {
                const auto q = static_cast<std::uint16_t>(
                    std::clamp(std::llround((w[bi] / sum) * 65535.0), 0LL, static_cast<long long>(rem)));
                v.bone_w_u16[bi] = q;
                rem -= q;
            } else if (bi + 1u == nb) {
                v.bone_w_u16[bi] = static_cast<std::uint16_t>(rem);
                rem = 0;
            } else {
                v.bone_w_u16[bi] = 0;
            }
        }
        if (rem > 0u) v.bone_w_u16[0] = static_cast<std::uint16_t>(v.bone_w_u16[0] + rem);
    }
}

std::string ProceduralMesh::to_obj_string() const {
    std::string out = "# ISLWE Procedural 3D Asset: " + subject_id + "\n";
    char buf[128];
    for (const auto& v : vertices) {
        std::snprintf(buf, sizeof(buf), "v %.4f %.4f %.4f\n", static_cast<double>(v.p.x) * 0.001,
                      static_cast<double>(v.p.y) * 0.001, static_cast<double>(v.p.z) * 0.001);
        out += buf;
    }
    for (const auto& v : vertices) {
        std::snprintf(buf, sizeof(buf), "vn %.4f %.4f %.4f\n", static_cast<double>(v.nx_q16) / 65536.0,
                      static_cast<double>(v.ny_q16) / 65536.0, static_cast<double>(v.nz_q16) / 65536.0);
        out += buf;
    }
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const unsigned a = indices[i] + 1u, b = indices[i + 1] + 1u, c = indices[i + 2] + 1u;
        std::snprintf(buf, sizeof(buf), "f %u//%u %u//%u %u//%u\n", a, a, b, b, c, c);
        out += buf;
    }
    return out;
}

bool ProceduralMesh::verify_bone_weight_sums() const noexcept {
    if (vertices.empty()) return false;
    for (const auto& v : vertices) {
        const std::uint32_t s =
            static_cast<std::uint32_t>(v.bone_w_u16[0]) + static_cast<std::uint32_t>(v.bone_w_u16[1]) +
            static_cast<std::uint32_t>(v.bone_w_u16[2]) + static_cast<std::uint32_t>(v.bone_w_u16[3]);
        if (s != 65535u) return false;
    }
    return true;
}

const char* asset_family_name(AssetFamily f) noexcept {
    switch (f) {
    case AssetFamily::Manufactured:
        return "Manufactured";
    case AssetFamily::Geological:
        return "Geological";
    case AssetFamily::Plant:
        return "Plant";
    case AssetFamily::Creature:
        return "Creature";
    case AssetFamily::Cloth:
        return "Cloth";
    case AssetFamily::Damaged:
        return "Damaged";
    }
    return "Unknown";
}

const std::vector<SubjectRecipeId>& canonical_subject_recipes() {
    // All 27 addressable (AssetFamily, subject_id) entries covering rows 1..27 of §13.1
    static const std::vector<SubjectRecipeId> kRecipes = {
        {AssetFamily::Manufactured, "item.lantern", "Forged Oil Lantern"},
        {AssetFamily::Manufactured, "item.miners_safety_lamp", "Davy Miner's Safety Lamp"},
        {AssetFamily::Manufactured, "", "Stoneware Ceramic Mug"},
        {AssetFamily::Manufactured, "item.survey_hammer", "Survey Cross-Peen Hammer"},
        {AssetFamily::Manufactured, "item.survey_transit", "Gyroscopic Survey Transit"},
        {AssetFamily::Manufactured, "item.votive_amulet", "Carved Votive Amulet"},
        {AssetFamily::Manufactured, "good.lamp_oil", "Stoneware Lamp Oil Flask"},
        {AssetFamily::Manufactured, "good.climb_piton", "Forged Steel Climb Piton"},
        {AssetFamily::Manufactured, "item.parchment_map", "Sealed Parchment Map Scroll"},
        {AssetFamily::Manufactured, "structure.sluice_wheel", "Cast-Iron Sluice Capstan"},
        {AssetFamily::Manufactured, "structure.minecart", "Riveted Iron Minecart"},
        {AssetFamily::Geological, "material.crystal", "Hexagonal Quartz Crystal Cluster"},
        {AssetFamily::Geological, "material.selenite_beam", "Giant Selenite Megacrystal"},
        {AssetFamily::Geological, "material.basalt", "Columnar Basalt Prism"},
        {AssetFamily::Geological, "material.sandstone", "Cross-Bedded Sandstone Slab"},
        {AssetFamily::Geological, "good.ore_lump", "Iridescent Sulfide Ore Cobble"},
        {AssetFamily::Plant, "", "Bioluminescent Cave Flora"},
        {AssetFamily::Plant, "species.mycelial_cord", "Conductive Mycelial Web"},
        {AssetFamily::Creature, "species.cave_bat", "Troglomorphic Cave Bat"},
        {AssetFamily::Creature, "species.cave_salamander", "Blind Cave Salamander (Olm)"},
        {AssetFamily::Creature, "species.cave_cricket", "Saltatorial Cave Cricket"},
        {AssetFamily::Creature, "species.cave_isopod", "Articulated Cave Isopod"},
        {AssetFamily::Creature, "species.blind_cavefish", "Depigmented Blind Cavefish"},
        {AssetFamily::Creature, "species.snare_glowworm", "Starry Snare Glowworm"},
        {AssetFamily::Cloth, "", "XPBD Expedition Banner"},
        {AssetFamily::Damaged, "material.limestone", "Voronoi-Chipped Ashlar Block"},
        {AssetFamily::Damaged, "material.metal", "Impact-Dented Iron Plate"},
    };
    return kRecipes;
}

Result<ProceduralMesh> compile_subject_mesh(const WorldKey& key, AssetFamily family, std::string_view subject_id,
                                            std::uint32_t variant) {
    MeshBuilder b{};
    b.mesh.family = family;
    b.mesh.subject_id = std::string(subject_id);

    std::vector<std::uint8_t> scope(subject_id.begin(), subject_id.end());
    scope.push_back(static_cast<std::uint8_t>(family));
    auto st = derive_philox_stream(key, "ISLWE/MEDIA/SUBJECT", scope, variant);
    const auto rnd = philox4x32_10(st.counter, st.key);
    increment_philox_counter(st.counter);
    const float v_jit = (static_cast<float>(rnd[3] & 0xFFu) / 255.0f - 0.5f) * 0.06f;

    std::vector<Vec3Mm> bones = {{0, 0, 0}};

    if (family == AssetFamily::Manufactured && subject_id == "item.lantern") {
        b.mesh.default_material_class = 2; // Metal
        b.add_lathe({{0.01f, 0.0f},
                     {0.11f, 0.01f},
                     {0.12f, 0.06f},
                     {0.09f, 0.08f},
                     {0.09f, 0.28f},
                     {0.11f, 0.30f},
                     {0.05f, 0.36f},
                     {0.01f, 0.38f}},
                    8, 0.0f, 0, 0, 0, 0, 0.24f, 0.24f, 0.27f);
        for (int k = 0; k < 4; ++k) {
            const float a = static_cast<float>(k) * (kPi * 0.5f);
            b.add_box(det_cos_f(a) * 0.11f, 0.18f, det_sin_f(a) * 0.11f, 0.012f, 0.11f, 0.012f, 0.20f, 0.20f, 0.22f);
        }
        b.add_superquadric(0.0f, 0.17f, 0.0f, 0.06f, 0.08f, 0.06f, 0.8f, 0.8f, 8, 12, 1.0f, 0.72f, 0.28f, 0.85f);
        b.add_anchor("hang_ring", 0.0f, 0.40f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "item.miners_safety_lamp") {
        b.mesh.default_material_class = 2;
        b.add_lathe({{0.01f, 0.0f},
                     {0.095f, 0.01f},
                     {0.095f, 0.09f},
                     {0.075f, 0.10f},
                     {0.070f, 0.26f},
                     {0.085f, 0.29f},
                     {0.02f, 0.33f}},
                    16, 0.02f, 16, 0, 0, 0, 0.76f, 0.58f, 0.24f);
        b.add_superquadric(0.0f, 0.15f, 0.0f, 0.035f, 0.055f, 0.035f, 0.9f, 0.9f, 6, 10, 0.35f, 0.72f, 1.0f, 0.65f);
        b.add_anchor("gauze_top", 0.0f, 0.31f, 0.0f);
        b.add_anchor("hang_ring", 0.0f, 0.35f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id.empty()) {
        // R3 Ceramic mug: Hermite Dual-Contouring hollowed stoneware cylinder (outer - inner) + parallel-transport
        // handle (AP6-A1, AP6-A6)
        b.mesh.default_material_class = 0;
        auto mug_sdf = [](float x, float y, float z) -> float {
            const float rad = std::sqrt(x * x + z * z);
            // Outer cylinder: r=0.072, y in [0.000, 0.125]
            const float outer_r = rad - 0.072f;
            const float outer_y = std::max(-y, y - 0.125f);
            const float d_outer = std::min(std::max(outer_r, outer_y), 0.0f) +
                                  std::sqrt(std::max(outer_r, 0.0f) * std::max(outer_r, 0.0f) +
                                            std::max(outer_y, 0.0f) * std::max(outer_y, 0.0f));
            // Inner cavity cylinder: r=0.056, y in [0.015, 0.160]
            const float inner_r = rad - 0.056f;
            const float inner_y = std::max(0.015f - y, y - 0.160f);
            const float d_inner = std::min(std::max(inner_r, inner_y), 0.0f) +
                                  std::sqrt(std::max(inner_r, 0.0f) * std::max(inner_r, 0.0f) +
                                            std::max(inner_y, 0.0f) * std::max(inner_y, 0.0f));
            return csg_eval(CsgOp::Subtract, d_outer, d_inner);
        };
        const ProceduralMesh dc_mug =
            dual_contour_csg(mug_sdf, {-0.095f, -0.025f, -0.095f}, {0.095f, 0.150f, 0.095f}, 18, 0.68f, 0.58f, 0.48f);
        b.append_mesh(dc_mug);
        b.add_swept_tube(
            {{0.068f, 0.098f, 0}, {0.114f, 0.092f, 0}, {0.118f, 0.056f, 0}, {0.110f, 0.028f, 0}, {0.068f, 0.024f, 0}},
            0.011f, 8, 0.65f, 0.55f, 0.45f);
        b.add_anchor("grip", 0.115f, 0.060f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "item.survey_hammer") {
        // R4 Survey hammer: ash shaft + forged steel collar + flat poll + beveled cross-peen pick head (AP6-A6)
        b.mesh.default_material_class = 1;
        b.add_lathe({{0.012f, 0.0f}, {0.020f, 0.03f}, {0.017f, 0.34f}, {0.019f, 0.39f}}, 10, 0.0f, 0, 0, 0, 0, 0.52f,
                    0.38f, 0.24f);
        b.add_box(0.0f, 0.36f, 0.0f, 0.034f, 0.028f, 0.026f, 0.38f, 0.40f, 0.44f); // Forged eye collar
        // Flat octagonal striking poll (+X side)
        b.add_box(0.072f, 0.36f, 0.0f, 0.038f, 0.024f, 0.023f, 0.44f, 0.46f, 0.50f);
        // Beveled cross-peen pick wedge tapering to sharp horizontal edge on -X side
        const std::uint32_t p0 = b.add_v(-0.034f, 0.336f, -0.024f, 0, 0, 0.40f, 0.42f, 0.46f);
        const std::uint32_t p1 = b.add_v(-0.034f, 0.336f, +0.024f, 1, 0, 0.40f, 0.42f, 0.46f);
        const std::uint32_t p2 = b.add_v(-0.034f, 0.384f, +0.024f, 1, 1, 0.40f, 0.42f, 0.46f);
        const std::uint32_t p3 = b.add_v(-0.034f, 0.384f, -0.024f, 0, 1, 0.40f, 0.42f, 0.46f);
        const std::uint32_t t0 = b.add_v(-0.125f, 0.354f, -0.005f, 0, 0, 0.50f, 0.52f, 0.56f);
        const std::uint32_t t1 = b.add_v(-0.125f, 0.354f, +0.005f, 1, 0, 0.50f, 0.52f, 0.56f);
        const std::uint32_t t2 = b.add_v(-0.125f, 0.366f, +0.005f, 1, 1, 0.50f, 0.52f, 0.56f);
        const std::uint32_t t3 = b.add_v(-0.125f, 0.366f, -0.005f, 0, 1, 0.50f, 0.52f, 0.56f);
        b.add_quad(t0, t1, t2, t3);
        b.add_quad(p1, t1, t2, p2);
        b.add_quad(t0, p0, p3, t3);
        b.add_quad(p2, t2, t3, p3);
        b.add_quad(p0, t0, t1, p1);
        b.add_anchor("grip", 0.0f, 0.14f, 0.0f);
        b.add_anchor("strike_face", 0.11f, 0.36f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "item.survey_transit") {
        b.mesh.default_material_class = 2;
        for (int leg = 0; leg < 3; ++leg) {
            const float a = static_cast<float>(leg) * (2.0f * kPi / 3.0f);
            b.add_swept_tube({{det_cos_f(a) * 0.32f, 0.0f, det_sin_f(a) * 0.32f}, {0.0f, 0.92f, 0.0f}}, 0.016f, 6,
                             0.48f, 0.36f, 0.22f);
        }
        b.add_lathe({{0.01f, 0.92f}, {0.09f, 0.94f}, {0.09f, 0.98f}, {0.02f, 1.02f}}, 12, 0.0f, 0, 0, 0, 0, 0.78f,
                    0.62f, 0.26f);
        b.add_swept_tube({{0, 1.04f, -0.14f}, {0, 1.04f, 0.14f}}, 0.026f, 10, 0.80f, 0.64f, 0.28f);
        b.add_anchor("eyepiece", 0.0f, 1.04f, 0.14f);
        b.add_anchor("plumb_hook", 0.0f, 0.90f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "item.votive_amulet") {
        b.mesh.default_material_class = 2;
        b.add_lathe({{0.005f, 0.0f}, {0.055f, 0.005f}, {0.058f, 0.014f}, {0.005f, 0.018f}}, 8, 0.0f, 0, 0, 0, 0, 0.66f,
                    0.54f, 0.30f);
        // Catmull-Clark subdivided cabochon gem dome (AP6-A2)
        QuadMesh gem_q{};
        gem_q.verts = {{-0.022f, 0.008f, -0.022f}, {0.022f, 0.008f, -0.022f},  {0.022f, 0.008f, 0.022f},
                       {-0.022f, 0.008f, 0.022f},  {-0.022f, 0.028f, -0.022f}, {0.022f, 0.028f, -0.022f},
                       {0.022f, 0.028f, 0.022f},   {-0.022f, 0.028f, 0.022f}};
        gem_q.quads = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
        const QuadMesh sub_gem = subdivide_catmull_clark(gem_q);
        const std::uint32_t gb = static_cast<std::uint32_t>(b.mesh.vertices.size());
        for (const auto& vp : sub_gem.verts)
            b.add_v(vp[0], vp[1], vp[2], 0.5f, 0.5f, 0.25f, 0.85f, 0.92f, 0.42f);
        for (const auto& qf : sub_gem.quads)
            b.add_quad(gb + qf[0], gb + qf[1], gb + qf[2], gb + qf[3]);
        b.add_anchor("cord_loop", 0.0f, 0.02f, -0.06f);
        b.add_anchor("gem_core", 0.0f, 0.02f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "good.lamp_oil") {
        b.mesh.default_material_class = 0;
        b.add_lathe({{0.005f, 0.0f},
                     {0.065f, 0.01f},
                     {0.088f, 0.08f},
                     {0.078f, 0.15f},
                     {0.026f, 0.19f},
                     {0.030f, 0.24f},
                     {0.022f, 0.26f}},
                    16, 0.0f, 0, 0, 0, 0, 0.58f, 0.44f, 0.30f);
        b.add_anchor("pour_lip", 0.0f, 0.26f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "good.climb_piton") {
        // R8 Climb piton: tapered wedge blade spike + twist-free parallel-transport eye ring (AP6-A6, AP6-B18)
        b.mesh.default_material_class = 2;
        b.add_tapered_box(0.0f, 0.09f, 0.0f, 0.002f, 0.002f, 0.012f, 0.006f, 0.090f, 0.52f, 0.54f, 0.58f);
        std::vector<std::array<float, 3>> eye_pts;
        for (int k = 0; k <= 12; ++k) {
            const float a = static_cast<float>(k) * (2.0f * kPi / 12.0f);
            eye_pts.push_back({0.015f + 0.018f * det_cos_f(a), 0.205f + 0.024f * det_sin_f(a), 0.0f});
        }
        b.add_swept_tube(eye_pts, 0.006f, 6, 0.52f, 0.54f, 0.58f);
        b.add_anchor("eye_ring", 0.02f, 0.21f, 0.0f);
        b.add_anchor("tip", 0.0f, 0.0f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "item.parchment_map") {
        // R9 Parchment map: scroll + wax seal + helical swept tie cord (AP6-A6)
        b.mesh.default_material_class = 4;
        b.add_swept_tube({{-0.18f, 0.03f, 0}, {0.18f, 0.03f, 0}}, 0.028f, 12, 0.84f, 0.76f, 0.58f);
        std::vector<std::array<float, 3>> cord;
        for (int k = 0; k <= 16; ++k) {
            const float a = static_cast<float>(k) * (2.0f * kPi / 16.0f);
            cord.push_back({-0.012f + 0.024f * (static_cast<float>(k) / 16.0f), 0.03f + 0.031f * det_sin_f(a),
                            0.031f * det_cos_f(a)});
        }
        b.add_swept_tube(cord, 0.0035f, 5, 0.42f, 0.28f, 0.16f);
        b.add_superquadric(0.0f, 0.060f, 0.01f, 0.018f, 0.008f, 0.018f, 0.7f, 0.7f, 5, 8, 0.72f, 0.14f, 0.12f);
        b.add_anchor("seal", 0.0f, 0.058f, 0.01f);
    } else if (family == AssetFamily::Manufactured && subject_id == "structure.sluice_wheel") {
        // R10 Sluice wheel: spoked handwheel + ribbed worm-gear pedestal + threaded worm shaft (AP6-A6)
        b.mesh.default_material_class = 3;
        b.add_tapered_box(0.0f, 0.42f, 0.0f, 0.18f, 0.18f, 0.12f, 0.12f, 0.42f, 0.34f, 0.32f, 0.30f);
        b.add_box(0.0f, 0.86f, 0.0f, 0.15f, 0.06f, 0.13f, 0.28f, 0.28f, 0.30f); // Worm-gear housing
        // Horizontal threaded worm-gear spindle with helical threads
        b.add_swept_tube({{-0.22f, 0.86f, 0.0f}, {0.22f, 0.86f, 0.0f}}, 0.028f, 8, 0.46f, 0.44f, 0.42f);
        for (int g = -3; g <= 3; ++g) {
            b.add_box(static_cast<float>(g) * 0.035f, 0.86f, 0.0f, 0.010f, 0.042f, 0.042f, 0.36f, 0.34f, 0.32f);
        }
        std::vector<std::array<float, 3>> ring;
        for (int k = 0; k <= 18; ++k) {
            const float a = static_cast<float>(k) * (2.0f * kPi / 18.0f);
            ring.push_back({det_cos_f(a) * 0.42f, 0.94f, det_sin_f(a) * 0.42f});
        }
        b.add_swept_tube(ring, 0.028f, 8, 0.32f, 0.34f, 0.36f);
        for (int s = 0; s < 6; ++s) {
            const float a = static_cast<float>(s) * (kPi / 3.0f);
            b.add_swept_tube({{0, 0.94f, 0}, {det_cos_f(a) * 0.42f, 0.94f, det_sin_f(a) * 0.42f}}, 0.018f, 6, 0.32f,
                             0.34f, 0.36f);
        }
        b.add_anchor("axle", 0.0f, 0.94f, 0.0f);
        b.add_anchor("rim_grip", 0.42f, 0.94f, 0.0f);
    } else if (family == AssetFamily::Manufactured && subject_id == "structure.minecart") {
        // R11 Minecart: OPEN-TOP riveted iron tub (interior floor below rim!), oak chassis, 4 flanged wheels & brake
        // lever (AP6-A6)
        b.mesh.default_material_class = 3;
        // Bottom floor plate at y = 0.28..0.34 (open cavity above up to rim y = 0.90!)
        b.add_box(0.0f, 0.31f, 0.0f, 0.56f, 0.03f, 0.36f, 0.34f, 0.32f, 0.31f);
        // 4 separate riveted side walls enclosing open top
        b.add_box(0.0f, 0.62f, +0.36f, 0.58f, 0.28f, 0.025f, 0.38f, 0.36f, 0.35f);
        b.add_box(0.0f, 0.62f, -0.36f, 0.58f, 0.28f, 0.025f, 0.38f, 0.36f, 0.35f);
        b.add_box(+0.56f, 0.62f, 0.0f, 0.025f, 0.28f, 0.34f, 0.38f, 0.36f, 0.35f);
        b.add_box(-0.56f, 0.62f, 0.0f, 0.025f, 0.28f, 0.34f, 0.38f, 0.36f, 0.35f);
        // Exterior rivet rows along side plates
        for (int rv = -2; rv <= 2; ++rv) {
            for (float sz : {-0.39f, +0.39f}) {
                b.add_box(static_cast<float>(rv) * 0.20f, 0.78f, sz, 0.015f, 0.015f, 0.010f, 0.26f, 0.25f, 0.25f);
            }
        }
        // Oak chassis beams
        b.add_box(0.0f, 0.22f, 0.0f, 0.52f, 0.05f, 0.34f, 0.46f, 0.32f, 0.20f);
        // 4 flanged iron wheels (tread disc + larger inner rail flange)
        for (float wx : {-0.34f, 0.34f}) {
            for (float wz : {-0.36f, 0.36f}) {
                b.add_superquadric(wx, 0.13f, wz, 0.13f, 0.13f, 0.032f, 0.5f, 0.5f, 5, 8, 0.28f, 0.28f, 0.30f);
                const float fl_z = wz + (wz > 0.0f ? -0.036f : +0.036f);
                b.add_superquadric(wx, 0.13f, fl_z, 0.155f, 0.155f, 0.012f, 0.5f, 0.5f, 4, 8, 0.22f, 0.22f, 0.25f);
            }
        }
        // Physical hand brake lever + linkage rod
        b.add_swept_tube({{0.58f, 0.24f, 0.32f}, {0.64f, 0.68f, 0.32f}}, 0.016f, 6, 0.30f, 0.28f, 0.28f);
        b.add_anchor("bed_center", 0.0f, 0.55f, 0.0f);
        b.add_anchor("brake_lever", 0.64f, 0.68f, 0.32f);
    } else if (family == AssetFamily::Geological && subject_id == "material.crystal") {
        b.mesh.default_material_class = 9;
        const int count = 5 + static_cast<int>(rnd[0] % 3u);
        for (int k = 0; k < count; ++k) {
            const float a = static_cast<float>(k) * (2.0f * kPi / static_cast<float>(count)) + v_jit;
            const float rad = 0.06f + 0.03f * static_cast<float>((k + 1) % 3);
            const float h = 0.34f + 0.14f * static_cast<float>((k * 2) % 3);
            b.add_hex_crystal(det_cos_f(a) * 0.09f, 0.0f, det_sin_f(a) * 0.09f, rad, h, det_cos_f(a) * 0.26f,
                              det_sin_f(a) * 0.26f, 0.45f, 0.78f, 0.98f, 0.72f);
        }
    } else if (family == AssetFamily::Geological && subject_id == "material.selenite_beam") {
        // R13 Selenite megacrystal: intersecting twin blades + internal tilted cleavage planes (AP6-A6)
        b.mesh.default_material_class = 9;
        b.add_hex_crystal(0.0f, 0.0f, 0.0f, 0.32f, 5.2f, 0.14f, -0.08f, 0.88f, 0.92f, 0.96f, 0.28f);
        b.add_hex_crystal(0.22f, 0.0f, 0.10f, 0.22f, 3.8f, 0.20f, 0.10f, 0.84f, 0.90f, 0.95f, 0.22f);
        b.add_hex_crystal(-0.18f, 0.0f, -0.14f, 0.17f, 2.6f, -0.16f, -0.18f, 0.82f, 0.88f, 0.94f, 0.20f);
        // Internal diagonal cleavage plane lamellae visible across the megacrystal
        for (int cp = 0; cp < 6; ++cp) {
            const float cy = 0.65f + static_cast<float>(cp) * 0.72f;
            const float cx = cy * 0.14f;
            const float cz = -cy * 0.08f;
            const std::uint32_t c0 = b.add_v(cx - 0.24f, cy - 0.12f, cz - 0.22f, 0, 0, 0.95f, 0.97f, 1.0f, 0.35f);
            const std::uint32_t c1 = b.add_v(cx + 0.24f, cy + 0.12f, cz - 0.22f, 1, 0, 0.95f, 0.97f, 1.0f, 0.35f);
            const std::uint32_t c2 = b.add_v(cx + 0.24f, cy + 0.12f, cz + 0.22f, 1, 1, 0.95f, 0.97f, 1.0f, 0.35f);
            const std::uint32_t c3 = b.add_v(cx - 0.24f, cy - 0.12f, cz + 0.22f, 0, 1, 0.95f, 0.97f, 1.0f, 0.35f);
            b.add_quad(c0, c1, c2, c3);
        }
    } else if (family == AssetFamily::Geological && subject_id == "material.basalt") {
        // R14 Columnar basalt prism: 6-sided flat/cup-and-ball conchoidal fracture step top (NOT pyramid apex!, AP6-A6)
        b.mesh.default_material_class = 0;
        const float r_out = 0.28f;
        const float h_rim = 1.28f;
        const float h_cup = 1.21f; // Cup-and-ball concave fracture bowl below hexagonal rim
        const std::uint32_t base = static_cast<std::uint32_t>(b.mesh.vertices.size());
        for (int k = 0; k < 6; ++k) {
            const float a = static_cast<float>(k) * (kPi / 3.0f);
            b.add_v(r_out * det_cos_f(a), 0.0f, r_out * det_sin_f(a), static_cast<float>(k) / 6.0f, 0.0f, 0.24f, 0.25f,
                    0.28f);
        }
        for (int k = 0; k < 6; ++k) {
            const float a = static_cast<float>(k) * (kPi / 3.0f);
            const float step_y = h_rim + ((k < 3) ? 0.045f : -0.025f); // Stepped fracture lip
            b.add_v(r_out * det_cos_f(a), step_y, r_out * det_sin_f(a), static_cast<float>(k) / 6.0f, 0.85f, 0.26f,
                    0.27f, 0.30f);
        }
        for (int k = 0; k < 6; ++k) {
            const float a = static_cast<float>(k) * (kPi / 3.0f);
            b.add_v(r_out * 0.55f * det_cos_f(a), h_cup + 0.02f, r_out * 0.55f * det_sin_f(a),
                    static_cast<float>(k) / 6.0f, 0.94f, 0.20f, 0.21f, 0.24f);
        }
        const std::uint32_t cup_ctr = b.add_v(0.0f, h_cup, 0.0f, 0.5f, 1.0f, 0.18f, 0.19f, 0.22f);
        const std::uint32_t bot_ctr = b.add_v(0.0f, 0.0f, 0.0f, 0.5f, 0.0f, 0.20f, 0.21f, 0.24f);
        for (int k = 0; k < 6; ++k) {
            const int kn = (k + 1) % 6;
            b.add_quad(base + static_cast<std::uint32_t>(k), base + static_cast<std::uint32_t>(kn),
                       base + static_cast<std::uint32_t>(6 + kn), base + static_cast<std::uint32_t>(6 + k));
            b.add_quad(base + static_cast<std::uint32_t>(6 + k), base + static_cast<std::uint32_t>(6 + kn),
                       base + static_cast<std::uint32_t>(12 + kn), base + static_cast<std::uint32_t>(12 + k));
            b.add_tri(base + static_cast<std::uint32_t>(12 + k), base + static_cast<std::uint32_t>(12 + kn), cup_ctr);
            b.add_tri(bot_ctr, base + static_cast<std::uint32_t>(kn), base + static_cast<std::uint32_t>(k));
        }
    } else if (family == AssetFamily::Geological && subject_id == "material.sandstone") {
        // R15 Sandstone: cross-bedded tilted strata + sinusoidal ripple-marked top surface (AP6-A6)
        b.mesh.default_material_class = 0;
        for (int layer = 0; layer < 4; ++layer) {
            const float ly = 0.08f * static_cast<float>(layer);
            const float tilt = 0.03f * static_cast<float>(layer - 1);
            b.add_tapered_box(0.025f * static_cast<float>(layer), ly + 0.04f, 0.0f,
                              0.44f - 0.025f * static_cast<float>(layer), 0.34f,
                              0.42f - 0.025f * static_cast<float>(layer) + tilt, 0.33f, 0.04f, 0.72f, 0.58f, 0.42f);
        }
        // Tessellated sinusoidal ripple-marked top bedding surface
        const int gx = 10, gz = 6;
        const std::uint32_t rb = static_cast<std::uint32_t>(b.mesh.vertices.size());
        for (int iz = 0; iz <= gz; ++iz) {
            const float v = static_cast<float>(iz) / static_cast<float>(gz);
            const float z = (v - 0.5f) * 0.64f;
            for (int ix = 0; ix <= gx; ++ix) {
                const float u = static_cast<float>(ix) / static_cast<float>(gx);
                const float x = (u - 0.5f) * 0.74f + 0.05f;
                const float ripple = 0.018f * det_sin_f(x * 26.0f + z * 4.0f);
                b.add_v(x, 0.325f + ripple, z, u, v, 0.76f, 0.62f, 0.45f);
            }
        }
        for (int iz = 0; iz < gz; ++iz) {
            for (int ix = 0; ix < gx; ++ix) {
                const std::uint32_t a = rb + static_cast<std::uint32_t>(iz * (gx + 1) + ix);
                b.add_quad(a, a + 1u, a + static_cast<std::uint32_t>(gx + 2), a + static_cast<std::uint32_t>(gx + 1));
            }
        }
    } else if (family == AssetFamily::Geological && subject_id == "good.ore_lump") {
        // R16 Ore cobble: Loop-subdivided craggy cobble studded with 6 seeded sulfide nodules (AP6-A2, AP6-A6)
        b.mesh.default_material_class = 3;
        MeshBuilder base_cob{};
        base_cob.add_superquadric(0, 0.12f, 0, 0.16f, 0.12f, 0.14f, 1.3f, 1.2f, 5, 6, 0.36f, 0.35f, 0.38f);
        ProceduralMesh sub_cob = subdivide_loop(base_cob.mesh);
        for (std::size_t vi = 0; vi < sub_cob.vertices.size(); ++vi) {
            auto& v = sub_cob.vertices[vi];
            const std::uint32_t h = static_cast<std::uint32_t>(vi * 2654435761u) ^ rnd[0] ^ (variant * 977u);
            const float jitter = (static_cast<float>(h & 0xFFu) / 255.0f - 0.5f) * 0.034f;
            v.p.x += static_cast<std::int64_t>(std::llround(jitter * 1000.0f));
            v.p.y += static_cast<std::int64_t>(std::llround(jitter * 750.0f));
            v.p.z += static_cast<std::int64_t>(std::llround(jitter * 1000.0f));
        }
        b.append_mesh(sub_cob);
        for (int nd = 0; nd < 6; ++nd) {
            const float a = static_cast<float>(nd) * (2.0f * kPi / 6.0f) + v_jit * 3.0f;
            const float el = 0.09f + 0.08f * static_cast<float>(nd % 2);
            const bool gold = (nd % 2 == 0);
            b.add_superquadric(det_cos_f(a) * 0.11f, el, det_sin_f(a) * 0.10f, 0.040f, 0.036f, 0.040f, 0.65f, 0.65f, 4,
                               6, gold ? 0.84f : 0.42f, gold ? 0.68f : 0.76f, gold ? 0.24f : 0.68f);
        }
    } else if (family == AssetFamily::Plant && subject_id.empty()) {
        // R17 Bioluminescent cave flora: gill-cap mushrooms + 3D bracketed L-system spore fronds (emissive >= 0.50,
        // AP6-A4, AP6-A6)
        b.mesh.default_material_class = 7;
        for (int m = 0; m < 3; ++m) {
            const float mx = (static_cast<float>(m) - 1.0f) * 0.16f;
            const float mh = 0.22f + 0.07f * static_cast<float>(m % 2);
            b.add_lathe({{0.015f, 0.0f}, {0.022f, mh * 0.7f}, {0.11f, mh * 0.82f}, {0.085f, mh}, {0.005f, mh * 1.04f}},
                        12, 0.0f, 0, mx, 0.0f, 0.05f * static_cast<float>(m), 0.18f, 0.88f, 0.74f, 0.68f);
        }
        const std::string lstr =
            expand_lsystem_grammar("F[+F&F][-F^F]", {{'F', (variant & 1u) ? "F[&F][^F]" : "F[+F][-F]"}}, 2);
        const float yaw_ang = 26.0f + static_cast<float>((rnd[1] + variant * 17u) % 18u);
        const float pitch_ang = 22.0f + static_cast<float>((rnd[2] + variant * 11u) % 14u);
        b.add_lsystem_flora(lstr, {0.0f, 0.0f, 0.0f}, 0.095f, 0.011f, yaw_ang, pitch_ang, 0.22f, 0.84f, 0.68f, 0.58f);
    } else if (family == AssetFamily::Plant && subject_id == "species.mycelial_cord") {
        // R18 Conductive mycelial cord: anastomosing interconnected web + glowing bioluminescent nodes (AP6-A6)
        b.mesh.default_material_class = 7;
        std::array<std::array<float, 3>, 5> mid_nodes{};
        std::array<std::array<float, 3>, 5> tip_nodes{};
        for (int k = 0; k < 5; ++k) {
            const float a = static_cast<float>(k) * (2.0f * kPi / 5.0f) + v_jit;
            mid_nodes[static_cast<std::size_t>(k)] = {det_cos_f(a) * 0.32f, 0.022f, det_sin_f(a) * 0.32f};
            tip_nodes[static_cast<std::size_t>(k)] = {det_cos_f(a + 0.3f) * 0.68f, 0.015f, det_sin_f(a + 0.3f) * 0.68f};
            b.add_swept_tube(
                {{0, 0.015f, 0}, mid_nodes[static_cast<std::size_t>(k)], tip_nodes[static_cast<std::size_t>(k)]},
                0.014f, 6, 0.68f, 0.84f, 0.72f, 0.35f);
            // Bioluminescent junction nodes
            b.add_superquadric(mid_nodes[static_cast<std::size_t>(k)][0], 0.028f,
                               mid_nodes[static_cast<std::size_t>(k)][2], 0.028f, 0.020f, 0.028f, 0.8f, 0.8f, 4, 6,
                               0.35f, 0.96f, 0.86f, 0.72f);
        }
        // Anastomosing cross-links between adjacent radial strands
        for (int k = 0; k < 5; ++k) {
            const int kn = (k + 1) % 5;
            b.add_swept_tube({mid_nodes[static_cast<std::size_t>(k)], mid_nodes[static_cast<std::size_t>(kn)]}, 0.009f,
                             5, 0.58f, 0.88f, 0.78f, 0.44f);
        }
    } else if (family == AssetFamily::Creature && subject_id == "species.cave_bat") {
        // R19 Cave bat: torso + pointed acoustic pinnae (ears) + multi-panel ribbed membrane wings + 4-bone skinning
        // (AP6-A6)
        b.mesh.default_material_class = 7;
        bones = {{0, 0, 0}, {-280, 30, 0}, {280, 30, 0}, {0, 0, -120}};
        b.add_superquadric(0, 0, 0, 0.07f, 0.06f, 0.11f, 0.9f, 0.9f, 6, 8, 0.34f, 0.30f, 0.28f);
        // Pointed acoustic pinnae ears above head
        for (float side : {-1.0f, 1.0f}) {
            b.add_tapered_box(side * 0.036f, 0.088f, -0.065f, 0.016f, 0.012f, 0.003f, 0.003f, 0.042f, 0.42f, 0.34f,
                              0.32f);
            // Wing arm bone + finger ribs + stretched membrane wing panels
            b.add_swept_tube(
                {{side * 0.06f, 0.01f, -0.02f}, {side * 0.24f, 0.05f, -0.03f}, {side * 0.44f, 0.02f, 0.0f}}, 0.010f, 5,
                0.30f, 0.26f, 0.24f);
            for (int f = 0; f < 3; ++f) {
                const float fz = -0.02f + static_cast<float>(f) * 0.055f;
                const float fx = side * (0.43f - static_cast<float>(f) * 0.06f);
                b.add_swept_tube({{side * 0.24f, 0.05f, -0.03f}, {fx, 0.01f, fz + 0.06f}}, 0.005f, 4, 0.28f, 0.24f,
                                 0.22f);
            }
            // Thin cambered patagium wing membrane panels
            const std::uint32_t m0 = b.add_v(side * 0.06f, 0.01f, -0.02f, 0, 0, 0.24f, 0.20f, 0.20f);
            const std::uint32_t m1 = b.add_v(side * 0.24f, 0.05f, -0.03f, 0.5f, 0, 0.24f, 0.20f, 0.20f);
            const std::uint32_t m2 = b.add_v(side * 0.44f, 0.02f, 0.00f, 1, 0, 0.24f, 0.20f, 0.20f);
            const std::uint32_t m3 = b.add_v(side * 0.34f, -0.01f, 0.11f, 0.7f, 1, 0.22f, 0.18f, 0.18f);
            const std::uint32_t m4 = b.add_v(side * 0.07f, -0.01f, 0.09f, 0, 1, 0.22f, 0.18f, 0.18f);
            if (side > 0.0f) {
                b.add_quad(m0, m1, m3, m4);
                b.add_tri(m1, m2, m3);
            } else {
                b.add_quad(m0, m4, m3, m1);
                b.add_tri(m1, m3, m2);
            }
        }
        b.add_anchor("root", 0.0f, 0.0f, 0.0f);
        b.add_anchor("wing_l", -0.44f, 0.02f, 0.0f);
        b.add_anchor("wing_r", 0.44f, 0.02f, 0.0f);
    } else if (family == AssetFamily::Creature && subject_id == "species.cave_salamander") {
        // R20 Cave salamander (olm): 6-segment spine + 6 external feathery gill stalks + vertically flattened paddle
        // tail (AP6-A6)
        b.mesh.default_material_class = 7;
        bones = {{0, 40, -240}, {0, 40, -60}, {0, 40, 120}, {0, 40, 280}};
        for (int s = 0; s < 6; ++s) {
            const float z = -0.25f + 0.10f * static_cast<float>(s);
            const float rad = 0.042f - 0.004f * static_cast<float>(s);
            b.add_superquadric(0.0f, 0.045f, z, rad, rad * 0.78f, 0.07f, 0.9f, 0.9f, 5, 8, 0.88f, 0.76f, 0.74f);
        }
        // External feathery crimson gill stalks behind head (3 per side)
        for (float side : {-1.0f, 1.0f}) {
            for (int gi = 0; gi < 3; ++gi) {
                const float gz = -0.19f + static_cast<float>(gi) * 0.022f;
                b.add_swept_tube({{side * 0.032f, 0.052f, gz},
                                  {side * 0.088f, 0.074f + 0.010f * static_cast<float>(gi), gz + 0.015f}},
                                 0.006f, 4, 0.86f, 0.26f, 0.30f);
            }
        }
        // Vertically flattened aquatic paddle tail (+Z end)
        b.add_tapered_box(0.0f, 0.046f, 0.34f, 0.012f, 0.095f, 0.005f, 0.075f, 0.046f, 0.86f, 0.72f, 0.72f);
    } else if (family == AssetFamily::Creature && subject_id == "species.cave_cricket") {
        b.mesh.default_material_class = 7;
        bones = {{0, 50, 0}, {-80, 60, 40}, {80, 60, 40}, {0, 60, -90}};
        b.add_superquadric(0, 0.05f, 0, 0.032f, 0.036f, 0.068f, 0.9f, 0.9f, 6, 8, 0.56f, 0.44f, 0.32f);
        for (float side : {-1.0f, 1.0f}) {
            b.add_swept_tube({{side * 0.03f, 0.04f, 0.02f}, {side * 0.09f, 0.11f, 0.06f}, {side * 0.11f, 0.0f, 0.12f}},
                             0.007f, 5, 0.48f, 0.38f, 0.26f);
            b.add_swept_tube({{side * 0.015f, 0.06f, -0.06f}, {side * 0.06f, 0.11f, -0.22f}}, 0.003f, 4, 0.62f, 0.50f,
                             0.36f);
        }
    } else if (family == AssetFamily::Creature && subject_id == "species.cave_isopod") {
        // R22 Cave isopod: 7 overlapping tergites + 7 pairs of jointed ventral pereopods (AP6-A6)
        b.mesh.default_material_class = 7;
        bones = {{0, 20, -60}, {0, 20, 0}, {0, 20, 60}};
        for (int seg = 0; seg < 7; ++seg) {
            const float z = -0.075f + 0.025f * static_cast<float>(seg);
            b.add_superquadric(0.0f, 0.026f, z, 0.044f, 0.018f, 0.018f, 0.7f, 0.7f, 4, 6, 0.82f, 0.80f, 0.76f);
            for (float side : {-1.0f, 1.0f}) {
                b.add_swept_tube({{side * 0.030f, 0.018f, z}, {side * 0.056f, 0.012f, z}, {side * 0.064f, 0.0f, z}},
                                 0.003f, 4, 0.72f, 0.68f, 0.64f);
            }
        }
    } else if (family == AssetFamily::Creature && subject_id == "species.blind_cavefish") {
        b.mesh.default_material_class = 7;
        bones = {{0, 0, -100}, {0, 0, 0}, {0, 0, 120}};
        b.add_superquadric(0, 0, 0, 0.032f, 0.045f, 0.14f, 0.85f, 0.85f, 6, 8, 0.90f, 0.82f, 0.80f);
        b.add_box(0.0f, 0.0f, 0.16f, 0.005f, 0.055f, 0.045f, 0.86f, 0.82f, 0.84f);
        b.add_anchor("tail_fin", 0.0f, 0.0f, 0.20f);
    } else if (family == AssetFamily::Creature && subject_id == "species.snare_glowworm") {
        // R24 Snare glowworm: larva + 4 hanging silk threads studded with bioluminescent mucus beads (AP6-A6)
        b.mesh.default_material_class = 7;
        b.add_superquadric(0, 0.62f, 0, 0.020f, 0.018f, 0.065f, 0.9f, 0.9f, 5, 8, 0.25f, 0.88f, 0.96f, 0.82f);
        for (int t = 0; t < 4; ++t) {
            const float tx = (static_cast<float>(t) - 1.5f) * 0.035f;
            b.add_swept_tube({{tx, 0.60f, 0}, {tx, 0.02f, 0}}, 0.004f, 4, 0.45f, 0.92f, 1.0f, 0.55f);
            for (int bd = 0; bd < 5; ++bd) {
                const float by = 0.09f + static_cast<float>(bd) * 0.105f + 0.02f * static_cast<float>(t % 2);
                b.add_superquadric(tx, by, 0.0f, 0.010f, 0.012f, 0.010f, 0.9f, 0.9f, 4, 5, 0.52f, 0.96f, 1.0f, 0.78f);
            }
        }
        b.add_anchor("ceiling_mount", 0.0f, 0.64f, 0.0f);
    } else if (family == AssetFamily::Cloth) {
        b.mesh.default_material_class = 4;
        b.add_swept_tube({{-0.42f, 1.12f, 0}, {0.42f, 1.12f, 0}}, 0.020f, 8, 0.28f, 0.28f, 0.30f);
        b.add_xpbd_banner(8, 12, 0.72f, 1.10f, 0.68f, 0.18f, 0.14f);
    } else if (family == AssetFamily::Damaged && subject_id == "material.limestone") {
        // R26 Voronoi-chipped ashlar limestone block (real seeded Voronoi corner fracture planes, AP6-C23)
        b.mesh.default_material_class = 6;
        // Build tessellated 6x4x4 ashlar block surface so Voronoi clipping carves clean planar facets
        auto add_face_grid = [&](Vec3f origin, Vec3f du, Vec3f dv, int nu, int nv) {
            const std::uint32_t fb = static_cast<std::uint32_t>(b.mesh.vertices.size());
            for (int j = 0; j <= nv; ++j) {
                const float fv = static_cast<float>(j) / static_cast<float>(nv);
                for (int i = 0; i <= nu; ++i) {
                    const float fu = static_cast<float>(i) / static_cast<float>(nu);
                    const Vec3f p = v3_add(origin, v3_add(v3_scale(du, fu), v3_scale(dv, fv)));
                    b.add_v(p.x, p.y, p.z, fu, fv, 0.64f, 0.60f, 0.54f);
                }
            }
            for (int j = 0; j < nv; ++j) {
                for (int i = 0; i < nu; ++i) {
                    const std::uint32_t a = fb + static_cast<std::uint32_t>(j * (nu + 1) + i);
                    b.add_quad(a, a + 1u, a + static_cast<std::uint32_t>(nu + 2),
                               a + static_cast<std::uint32_t>(nu + 1));
                }
            }
        };
        const float hx = 0.42f, hy = 0.22f, hz = 0.26f, cy = 0.22f;
        add_face_grid({-hx, cy - hy, +hz}, {2 * hx, 0, 0}, {0, 2 * hy, 0}, 6, 4);  // +Z
        add_face_grid({+hx, cy - hy, -hz}, {-2 * hx, 0, 0}, {0, 2 * hy, 0}, 6, 4); // -Z
        add_face_grid({+hx, cy - hy, +hz}, {0, 0, -2 * hz}, {0, 2 * hy, 0}, 4, 4); // +X
        add_face_grid({-hx, cy - hy, -hz}, {0, 0, 2 * hz}, {0, 2 * hy, 0}, 4, 4);  // -X
        add_face_grid({-hx, cy + hy, +hz}, {2 * hx, 0, 0}, {0, 0, -2 * hz}, 6, 4); // +Y
        add_face_grid({-hx, cy - hy, -hz}, {2 * hx, 0, 0}, {0, 0, 2 * hz}, 6, 4);  // -Y

        // Pick 2 distinct corner Voronoi fracture seeds deterministically from (WorldKey, variant)
        const int c1 = static_cast<int>((rnd[0] + variant) % 4u);
        const int c2 = (c1 + 1 + static_cast<int>(rnd[1] % 3u)) % 4;
        const Vec3f core_seed{0.0f, cy, 0.0f};
        auto chip_corner = [&](int ci) {
            const float sx = (ci & 1) ? +1.0f : -1.0f;
            const float sz = (ci & 2) ? +1.0f : -1.0f;
            const Vec3f corner_seed{sx * (hx + 0.06f), cy + hy + 0.04f, sz * (hz + 0.04f)};
            const Vec3f dir = v3_norm(v3_sub(corner_seed, core_seed));
            const Vec3f mid = v3_add(core_seed, v3_scale(v3_sub(corner_seed, core_seed), 0.56f));
            for (auto& v : b.mesh.vertices) {
                const Vec3f p{static_cast<float>(v.p.x) * 0.001f, static_cast<float>(v.p.y) * 0.001f,
                              static_cast<float>(v.p.z) * 0.001f};
                const float signed_d = v3_dot(v3_sub(p, mid), dir);
                if (signed_d > 0.0f) {
                    const Vec3f clipped = v3_sub(p, v3_scale(dir, signed_d));
                    v.p.x = static_cast<std::int64_t>(std::llround(clipped.x * 1000.0f));
                    v.p.y = static_cast<std::int64_t>(std::llround(clipped.y * 1000.0f));
                    v.p.z = static_cast<std::int64_t>(std::llround(clipped.z * 1000.0f));
                }
            }
        };
        chip_corner(c1);
        chip_corner(c2);
    } else if (family == AssetFamily::Damaged && subject_id == "material.metal") {
        // R27 Impact-dented & torn forged iron plate: 10x10 tessellated sheet + radial dent + open tear boundary loop
        // (AP6-C22)
        b.mesh.default_material_class = 3;
        const int gx = 10, gy = 10;
        const float w = 0.72f, h = 0.70f, dent_cx = 0.04f + v_jit, dent_cy = 0.36f, dent_r = 0.24f, dent_depth = 0.062f;
        const std::uint32_t fb = static_cast<std::uint32_t>(b.mesh.vertices.size());
        for (int iy = 0; iy <= gy; ++iy) {
            const float fy = static_cast<float>(iy) / static_cast<float>(gy);
            const float y = fy * h;
            for (int ix = 0; ix <= gx; ++ix) {
                const float fx = static_cast<float>(ix) / static_cast<float>(gx);
                const float x = (fx - 0.5f) * w;
                const float dist = std::sqrt((x - dent_cx) * (x - dent_cx) + (y - dent_cy) * (y - dent_cy));
                float dz = 0.0f;
                if (dist < dent_r) {
                    const float c = det_cos_f((dist / dent_r) * (kPi * 0.5f));
                    dz = dent_depth * c * c;
                }
                // Curl tear edges outward around the central puncture slit
                if (iy >= 4 && iy <= 6 && ix >= 5 && ix <= 6) {
                    dz += 0.022f;
                }
                b.add_v(x, y, 0.018f + dz, fx, fy, 0.42f, 0.38f, 0.34f);
            }
        }
        for (int iy = 0; iy < gy; ++iy) {
            for (int ix = 0; ix < gx; ++ix) {
                // Omit interior tear slit cells (ix=5, iy in {4,5}) creating a genuine torn boundary loop!
                if (ix == 5 && (iy == 4 || iy == 5)) continue;
                const std::uint32_t a = fb + static_cast<std::uint32_t>(iy * (gx + 1) + ix);
                b.add_quad(a, a + 1u, a + static_cast<std::uint32_t>(gx + 2), a + static_cast<std::uint32_t>(gx + 1));
            }
        }
    } else {
        return std::unexpected(Error{FailureKind::InputValidationFailure,
                                     "Unknown subject recipe: " + std::string(subject_id), "compile_subject_mesh"});
    }

    b.finalize(bones);
    return b.mesh;
}

} // namespace islwe::media::geometry
