#pragma once

// A small path tracer on the CPU, which the light fixtures S01, S12 and S13 (§16.3) compare the renderer with. It takes
// the triangles, the camera and the lights of a frame, and knows nothing of shadow maps, light lists or fitted curves:
// whether light arrives is asked of the triangles, and how a surface returns it is integrated.

#include "islwe/render/render_types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <vector>

namespace islwe::lightcheck {

using Vec = std::array<double, 3>;

[[nodiscard]] inline Vec add(const Vec& a, const Vec& b) {
    return {a[0] + b[0], a[1] + b[1], a[2] + b[2]};
}
[[nodiscard]] inline Vec sub(const Vec& a, const Vec& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
[[nodiscard]] inline Vec mul(const Vec& a, double s) {
    return {a[0] * s, a[1] * s, a[2] * s};
}
[[nodiscard]] inline double dot(const Vec& a, const Vec& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
[[nodiscard]] inline Vec cross(const Vec& a, const Vec& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
[[nodiscard]] inline Vec unit(const Vec& a) {
    return mul(a, 1.0 / std::max(std::sqrt(dot(a, a)), 1e-12));
}

// A light as §14.4 has it: candela, falling with the square of the distance, and nothing beyond its reach.
struct Light {
    Vec at{};
    double candela{0.0};
    double reach_m{1.0};
    double nearest_m{0.15}; // Nearer than this it does not get brighter (0.20 for the lamp)
};

[[nodiscard]] inline double arriving(const Light& l, double d) {
    const double q = std::pow(d / l.reach_m, 4.0);
    const double window = std::clamp(1.0 - q, 0.0, 1.0);
    return l.candela * window * window / std::max(d * d, l.nearest_m * l.nearest_m);
}

// One surface for the whole picture, without colour
struct Surface {
    double albedo{0.5};
    double roughness{1.0};
    double metallic{0.0};
};

[[nodiscard]] inline double ggx_d(double ndoth, double a2) {
    const double den = ndoth * ndoth * (a2 - 1.0) + 1.0;
    return a2 / (std::numbers::pi * den * den);
}
// Height-correlated Smith: G2 / (4 * ndotl * ndotv)
[[nodiscard]] inline double smith_v(double ndotl, double ndotv, double a2) {
    const double gv = ndotl * std::sqrt(ndotv * ndotv * (1.0 - a2) + a2);
    const double gl = ndotv * std::sqrt(ndotl * ndotl * (1.0 - a2) + a2);
    return 0.5 / std::max(gv + gl, 1e-12);
}

// What share of white light a surface returns towards a viewer by reflection, split as F0 * a + b
struct Returned {
    double a{0.0}, b{0.0};
};

[[nodiscard]] inline Returned returned_by_reflection(double ndotv, double roughness, int samples = 4096) {
    const double alpha = std::max(roughness * roughness, 0.002);
    const double a2 = alpha * alpha;
    const Vec v{std::sqrt(std::max(0.0, 1.0 - ndotv * ndotv)), ndotv, 0.0};
    Returned r{};
    for (int i = 0; i < samples; ++i) {
        const double u1 = (i + 0.5) / samples;
        const double u2 = std::fmod(0.5 + i * 0.6180339887498949, 1.0);
        const double ct = std::sqrt((1.0 - u1) / (1.0 + (a2 - 1.0) * u1));
        const double st = std::sqrt(std::max(0.0, 1.0 - ct * ct));
        const double phi = 2.0 * std::numbers::pi * u2;
        const Vec h{st * std::cos(phi), ct, st * std::sin(phi)};
        const double vdoth = dot(v, h);
        if (vdoth <= 0.0) continue;
        const Vec l = sub(mul(h, 2.0 * vdoth), v);
        if (l[1] <= 0.0) continue;
        const double f = smith_v(l[1], ndotv, a2) * l[1] * 4.0 * vdoth / std::max(ct, 1e-9) / samples;
        const double fc = std::pow(1.0 - vdoth, 5.0);
        r.a += f * (1.0 - fc);
        r.b += f * fc;
    }
    return r;
}

class PathTracer {
public:
    struct Hit {
        double t{0.0};
        Vec at{}, normal{};
    };

    PathTracer(const std::vector<render::GpuPresentationVertex>& vertices, const std::vector<std::uint32_t>& indices) {
        for (std::size_t i = 0; i + 2u < indices.size(); i += 3u) {
            Triangle t{};
            for (std::size_t k = 0; k < 3u; ++k) {
                const auto& v = vertices[indices[i + k]];
                t.p[k] = {v.x, v.y, v.z};
            }
            triangles_.push_back(t);
        }
        if (!triangles_.empty()) (void)build(0u, triangles_.size());
    }

    [[nodiscard]] std::optional<Hit> nearest(const Vec& from, const Vec& dir, double reach) const {
        double best = reach;
        const Triangle* hit = nullptr;
        walk(from, dir, best, [&](const Triangle& t, double at) {
            best = at;
            hit = &t;
            return false;
        });
        if (hit == nullptr) return std::nullopt;
        Vec n = unit(cross(sub(hit->p[1], hit->p[0]), sub(hit->p[2], hit->p[0])));
        if (dot(n, dir) > 0.0) n = mul(n, -1.0);
        return Hit{best, add(from, mul(dir, best)), n};
    }

    [[nodiscard]] bool blocked(const Vec& from, const Vec& to) const {
        const Vec d = sub(to, from);
        const double len = std::sqrt(dot(d, d));
        double best = len - 1e-4;
        bool hit = false;
        walk(from, mul(d, 1.0 / std::max(len, 1e-12)), best, [&](const Triangle&, double) { return hit = true; });
        return hit;
    }

    // The light that comes out of a direction: what the lights send straight to the surface seen, and with bounces what
    // arrives there over other surfaces.
    [[nodiscard]] double light_from(const Vec& eye, const Vec& dir, const std::vector<Light>& lights, const Surface& s,
                                    int bounces, std::uint64_t& dice) const {
        Vec from = eye, along = dir;
        double carried = 1.0, sum = 0.0;
        for (int b = 0;; ++b) {
            const auto hit = nearest(from, along, 1e6);
            if (!hit) break;
            const Vec v = mul(along, -1.0);
            const Vec p = add(hit->at, mul(hit->normal, 1e-4));
            for (const Light& l : lights) {
                const Vec to = sub(l.at, hit->at);
                const double d = std::sqrt(dot(to, to));
                const Vec ld = mul(to, 1.0 / std::max(d, 1e-12));
                const double ndotl = dot(hit->normal, ld);
                if (ndotl <= 0.0 || d >= l.reach_m || blocked(p, l.at)) continue;
                sum += carried * arriving(l, d) * returned(hit->normal, v, ld, s);
            }
            if (b >= bounces) break;
            // The next direction by the cosine, which leaves the albedo as the weight of a matte surface
            const double u1 = roll(dice), u2 = roll(dice) * 2.0 * std::numbers::pi;
            const Vec side =
                unit(cross(std::fabs(hit->normal[1]) < 0.9 ? Vec{0.0, 1.0, 0.0} : Vec{1.0, 0.0, 0.0}, hit->normal));
            const Vec other = cross(hit->normal, side);
            along = unit(add(add(mul(side, std::sqrt(u1) * std::cos(u2)), mul(other, std::sqrt(u1) * std::sin(u2))),
                             mul(hit->normal, std::sqrt(1.0 - u1))));
            from = p;
            carried *= s.albedo;
        }
        return sum;
    }

private:
    struct Triangle {
        std::array<Vec, 3> p{};
    };
    struct Node {
        Vec lo{}, hi{};
        std::size_t first{0}, count{0}; // count 0: an inner node, whose children are left and right
        std::size_t left{0}, right{0};
    };

    [[nodiscard]] static double roll(std::uint64_t& s) {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>(s >> 11) * 0x1.0p-53;
    }

    // Light returned towards v, the cosine at the surface within
    [[nodiscard]] double returned(const Vec& n, const Vec& v, const Vec& l, const Surface& s) const {
        const double ndotl = std::max(dot(n, l), 1e-6), ndotv = std::clamp(dot(n, v), 1e-4, 1.0);
        const Vec h = unit(add(v, l));
        const double alpha = std::max(s.roughness * s.roughness, 0.002), a2 = alpha * alpha;
        const double f0 = 0.04 + (s.albedo - 0.04) * s.metallic;
        const double f = f0 + (1.0 - f0) * std::pow(1.0 - std::clamp(dot(v, h), 0.0, 1.0), 5.0);
        const Returned e = table(ndotv, s.roughness);
        const double more = 1.0 + f0 * (1.0 / std::max(e.a + e.b, 1e-3) - 1.0);
        const double mirrored = ggx_d(std::max(dot(n, h), 0.0), a2) * smith_v(ndotl, ndotv, a2) * f * more;
        const double rest = std::max(1.0 - (f0 * e.a + e.b) * more, 0.0) * (1.0 - s.metallic);
        return (mirrored + rest * s.albedo / std::numbers::pi) * ndotl;
    }

    [[nodiscard]] Returned table(double ndotv, double roughness) const {
        if (roughness != table_for_) {
            for (std::size_t i = 0; i < table_.size(); ++i) {
                table_[i] = returned_by_reflection(
                    std::max(static_cast<double>(i) / static_cast<double>(table_.size() - 1u), 1e-3), roughness);
            }
            table_for_ = roughness;
        }
        const double at = ndotv * static_cast<double>(table_.size() - 1u);
        const auto i = std::min(static_cast<std::size_t>(at), table_.size() - 2u);
        const double w = at - static_cast<double>(i);
        return {table_[i].a + (table_[i + 1u].a - table_[i].a) * w, table_[i].b + (table_[i + 1u].b - table_[i].b) * w};
    }

    std::size_t build(std::size_t first, std::size_t count) {
        Node node{};
        node.lo = {1e30, 1e30, 1e30};
        node.hi = {-1e30, -1e30, -1e30};
        for (std::size_t i = first; i < first + count; ++i) {
            for (const Vec& p : triangles_[i].p) {
                for (std::size_t k = 0; k < 3u; ++k) {
                    node.lo[k] = std::min(node.lo[k], p[k]);
                    node.hi[k] = std::max(node.hi[k], p[k]);
                }
            }
        }
        const std::size_t self = nodes_.size();
        nodes_.push_back(node);
        if (count <= 4u) {
            nodes_[self].first = first;
            nodes_[self].count = count;
            return self;
        }
        std::size_t axis = 0;
        for (std::size_t k = 1; k < 3u; ++k) {
            if (node.hi[k] - node.lo[k] > node.hi[axis] - node.lo[axis]) axis = k;
        }
        const auto begin = triangles_.begin() + static_cast<std::ptrdiff_t>(first);
        const std::size_t half = count / 2u;
        std::nth_element(begin, begin + static_cast<std::ptrdiff_t>(half), begin + static_cast<std::ptrdiff_t>(count),
                         [axis](const Triangle& a, const Triangle& b) {
                             return a.p[0][axis] + a.p[1][axis] + a.p[2][axis] <
                                    b.p[0][axis] + b.p[1][axis] + b.p[2][axis];
                         });
        const std::size_t left = build(first, half);
        const std::size_t right = build(first + half, count - half);
        nodes_[self].left = left;
        nodes_[self].right = right;
        return self;
    }

    // Calls found(triangle, distance) for triangles nearer than best, which found may lower; stops when it says so.
    template <typename Found> void walk(const Vec& from, const Vec& dir, const double& best, Found&& found) const {
        if (nodes_.empty()) return;
        std::array<std::size_t, 64> stack{};
        std::size_t depth = 1u;
        while (depth > 0u) {
            const Node& node = nodes_[stack[--depth]];
            double in = 0.0, out = best;
            for (std::size_t k = 0; k < 3u; ++k) {
                const double inv = 1.0 / (std::fabs(dir[k]) > 1e-15 ? dir[k] : 1e-15);
                const double a = (node.lo[k] - 1e-6 - from[k]) * inv, b = (node.hi[k] + 1e-6 - from[k]) * inv;
                in = std::max(in, std::min(a, b));
                out = std::min(out, std::max(a, b));
            }
            if (in > out) continue;
            if (node.count == 0u) {
                stack[depth++] = node.left;
                stack[depth++] = node.right;
                continue;
            }
            for (std::size_t i = node.first; i < node.first + node.count; ++i) {
                const Triangle& t = triangles_[i];
                const Vec e1 = sub(t.p[1], t.p[0]), e2 = sub(t.p[2], t.p[0]);
                const Vec pv = cross(dir, e2);
                const double det = dot(e1, pv);
                if (std::fabs(det) < 1e-14) continue;
                const Vec tv = sub(from, t.p[0]);
                const double u = dot(tv, pv) / det;
                if (u < 0.0 || u > 1.0) continue;
                const Vec qv = cross(tv, e1);
                const double w = dot(dir, qv) / det;
                if (w < 0.0 || u + w > 1.0) continue;
                const double at = dot(e2, qv) / det;
                if (at > 1e-9 && at < best && found(t, at)) return;
            }
        }
    }

    std::vector<Triangle> triangles_;
    std::vector<Node> nodes_;
    mutable std::array<Returned, 65> table_{};
    mutable double table_for_{-1.0};
};

// The picture of a camera that looks from eye to at, as make_look_at and make_vulkan_perspective have it: one figure a
// pixel, rows from the top
[[nodiscard]] inline std::vector<double> traced_picture(const PathTracer& scene, const Vec& eye, const Vec& at,
                                                        double fov_y, std::uint32_t w, std::uint32_t h,
                                                        const std::vector<Light>& lights, const Surface& s,
                                                        int bounces = 0, int samples = 1) {
    const Vec ahead = unit(sub(at, eye));
    const Vec right = unit(cross(ahead, {0.0, 1.0, 0.0}));
    const Vec up = cross(right, ahead);
    const double tall = std::tan(fov_y * 0.5), wide = tall * w / h;
    std::vector<double> out(static_cast<std::size_t>(w) * h, 0.0);
    std::uint64_t dice = 88172645463325252ull;
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            const double sx = ((x + 0.5) / w * 2.0 - 1.0) * wide, sy = (1.0 - (y + 0.5) / h * 2.0) * tall;
            const Vec dir = unit(add(ahead, add(mul(right, sx), mul(up, sy))));
            double sum = 0.0;
            for (int i = 0; i < samples; ++i)
                sum += scene.light_from(eye, dir, lights, s, bounces, dice);
            out[static_cast<std::size_t>(y) * w + x] = sum / samples;
        }
    }
    return out;
}

} // namespace islwe::lightcheck
