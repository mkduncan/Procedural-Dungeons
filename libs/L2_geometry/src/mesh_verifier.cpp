#include "islwe/geometry/mesh_verifier.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace islwe::geometry {

namespace {

struct WeldKey {
    std::uint32_t x{};
    std::uint32_t y{};
    std::uint32_t z{};
    bool operator==(const WeldKey& o) const noexcept { return x == o.x && y == o.y && z == o.z; }
};

struct WeldKeyHash {
    std::size_t operator()(const WeldKey& k) const noexcept {
        std::uint64_t h = (static_cast<std::uint64_t>(k.x) * 0x9E3779B97F4A7C15ull) ^
                          (static_cast<std::uint64_t>(k.y) * 0xBF58476D1CE4E5B9ull) ^
                          (static_cast<std::uint64_t>(k.z) * 0x94D049BB133111EBull);
        h ^= h >> 30;
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 27;
        return static_cast<std::size_t>(h);
    }
};

inline std::uint32_t canon_f32_bits(float v) noexcept {
    return std::bit_cast<std::uint32_t>((v == 0.0f) ? 0.0f : v);
}

inline std::uint64_t pack_edge_u64(std::uint32_t a, std::uint32_t b) noexcept {
    return (static_cast<std::uint64_t>(a) << 32) | static_cast<std::uint64_t>(b);
}

struct Vec3d {
    double x{}, y{}, z{};
};

inline Vec3d operator-(Vec3d a, Vec3d b) noexcept {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
inline double dot3(Vec3d a, Vec3d b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline Vec3d cross3(Vec3d a, Vec3d b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double len3(Vec3d a) noexcept {
    return std::sqrt(dot3(a, a));
}

// Segment p0->p1 strictly piercing interior of triangle (a, b, c) with tolerance eps to exclude boundary touches
inline bool segment_pierces_tri_strict(Vec3d p0, Vec3d p1, Vec3d a, Vec3d b, Vec3d c, double eps) noexcept {
    const Vec3d dir = p1 - p0;
    const Vec3d e1 = b - a;
    const Vec3d e2 = c - a;
    const Vec3d pvec = cross3(dir, e2);
    const double det = dot3(e1, pvec);
    if (std::fabs(det) <= 1e-12) return false;
    const double inv_det = 1.0 / det;
    const Vec3d tvec = p0 - a;
    const double u = dot3(tvec, pvec) * inv_det;
    if (u <= eps || u >= 1.0 - eps) return false;
    const Vec3d qvec = cross3(tvec, e1);
    const double v = dot3(dir, qvec) * inv_det;
    if (v <= eps || u + v >= 1.0 - eps) return false;
    const double t = dot3(e2, qvec) * inv_det;
    return t > eps && t < 1.0 - eps;
}

inline bool segs_intersect_2d_strict(double ax0, double ay0, double ax1, double ay1, double bx0, double by0, double bx1,
                                     double by1) noexcept {
    auto orient2d = [](double px, double py, double qx, double qy, double rx, double ry) noexcept -> double {
        return (qx - px) * (ry - py) - (qy - py) * (rx - px);
    };
    const double d1 = orient2d(bx0, by0, bx1, by1, ax0, ay0);
    const double d2 = orient2d(bx0, by0, bx1, by1, ax1, ay1);
    const double d3 = orient2d(ax0, ay0, ax1, ay1, bx0, by0);
    const double d4 = orient2d(ax0, ay0, ax1, ay1, bx1, by1);
    return ((d1 > 1e-8 && d2 < -1e-8) || (d1 < -1e-8 && d2 > 1e-8)) &&
           ((d3 > 1e-8 && d4 < -1e-8) || (d3 < -1e-8 && d4 > 1e-8));
}

inline bool point_in_tri_2d_interior(double px, double py, double x0, double y0, double x1, double y1, double x2,
                                     double y2) noexcept {
    const double area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (std::fabs(area) <= 1e-12) return false;
    const double sgn = (area > 0.0) ? 1.0 : -1.0;
    const double e0 = ((x1 - x0) * (py - y0) - (y1 - y0) * (px - x0)) * sgn;
    const double e1 = ((x2 - x1) * (py - y1) - (y2 - y1) * (px - x1)) * sgn;
    const double e2 = ((x0 - x2) * (py - y2) - (y0 - y2) * (px - x2)) * sgn;
    return e0 > 1e-8 && e1 > 1e-8 && e2 > 1e-8;
}

inline bool tri_tri_intersect_strict(const Vec3d a[3], const Vec3d b[3], double eps = 1e-4) noexcept {
    for (int e = 0; e < 3; ++e) {
        if (segment_pierces_tri_strict(a[e], a[(e + 1) % 3], b[0], b[1], b[2], eps)) return true;
        if (segment_pierces_tri_strict(b[e], b[(e + 1) % 3], a[0], a[1], a[2], eps)) return true;
    }

    // Coplanar triangle-triangle overlap check
    const Vec3d na_raw = cross3(a[1] - a[0], a[2] - a[0]);
    const Vec3d nb_raw = cross3(b[1] - b[0], b[2] - b[0]);
    const double la = len3(na_raw);
    const double lb = len3(nb_raw);
    if (la > 1e-10 && lb > 1e-10) {
        const Vec3d na{na_raw.x / la, na_raw.y / la, na_raw.z / la};
        const Vec3d nb{nb_raw.x / lb, nb_raw.y / lb, nb_raw.z / lb};
        if (std::fabs(dot3(na, nb)) > 1.0 - 1e-5) {
            const double d0 = std::fabs(dot3(b[0] - a[0], na));
            const double d1 = std::fabs(dot3(b[1] - a[0], na));
            const double d2 = std::fabs(dot3(b[2] - a[0], na));
            if (d0 <= 1e-5 && d1 <= 1e-5 && d2 <= 1e-5) {
                const double ax_n = std::fabs(na.x);
                const double ay_n = std::fabs(na.y);
                const double az_n = std::fabs(na.z);
                auto proj = [&](Vec3d p) noexcept -> std::pair<double, double> {
                    if (ax_n >= ay_n && ax_n >= az_n) return {p.y, p.z};
                    if (ay_n >= ax_n && ay_n >= az_n) return {p.x, p.z};
                    return {p.x, p.y};
                };
                std::pair<double, double> pa[3]{proj(a[0]), proj(a[1]), proj(a[2])};
                std::pair<double, double> pb[3]{proj(b[0]), proj(b[1]), proj(b[2])};
                for (int ea = 0; ea < 3; ++ea) {
                    const auto [ax0, ay0] = pa[ea];
                    const auto [ax1, ay1] = pa[(ea + 1) % 3];
                    for (int eb = 0; eb < 3; ++eb) {
                        const auto [bx0, by0] = pb[eb];
                        const auto [bx1, by1] = pb[(eb + 1) % 3];
                        if (segs_intersect_2d_strict(ax0, ay0, ax1, ay1, bx0, by0, bx1, by1)) return true;
                    }
                }
                for (int i = 0; i < 3; ++i) {
                    if (point_in_tri_2d_interior(pa[i].first, pa[i].second, pb[0].first, pb[0].second, pb[1].first,
                                                 pb[1].second, pb[2].first, pb[2].second)) {
                        return true;
                    }
                    if (point_in_tri_2d_interior(pb[i].first, pb[i].second, pa[0].first, pa[0].second, pa[1].first,
                                                 pa[1].second, pa[2].first, pa[2].second)) {
                        return true;
                    }
                }
                const double ca_x = (pa[0].first + pa[1].first + pa[2].first) / 3.0;
                const double ca_y = (pa[0].second + pa[1].second + pa[2].second) / 3.0;
                const double cb_x = (pb[0].first + pb[1].first + pb[2].first) / 3.0;
                const double cb_y = (pb[0].second + pb[1].second + pb[2].second) / 3.0;
                if (point_in_tri_2d_interior(ca_x, ca_y, pb[0].first, pb[0].second, pb[1].first, pb[1].second,
                                             pb[2].first, pb[2].second) ||
                    point_in_tri_2d_interior(cb_x, cb_y, pa[0].first, pa[0].second, pa[1].first, pa[1].second,
                                             pa[2].first, pa[2].second)) {
                    return true;
                }
            }
        }
    }
    return false;
}

struct CellHash {
    std::size_t operator()(const std::array<std::int32_t, 3>& k) const noexcept {
        std::uint64_t h = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k[0])) * 0x9E3779B97F4A7C15ull) ^
                          (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k[1])) * 0xBF58476D1CE4E5B9ull) ^
                          (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k[2])) * 0x94D049BB133111EBull);
        h ^= h >> 30;
        return static_cast<std::size_t>(h);
    }
};

inline bool aabb_contains_box(const AabbMm& outer, const AabbMm& inner) noexcept {
    return inner.min.x >= outer.min.x && inner.min.y >= outer.min.y && inner.min.z >= outer.min.z &&
           inner.max.x <= outer.max.x && inner.max.y <= outer.max.y && inner.max.z <= outer.max.z;
}

inline bool point_on_domain_boundary(Vec3Mm p, const AabbMm& domain, std::int64_t tol_mm) noexcept {
    return std::llabs(p.x - domain.min.x) <= tol_mm || std::llabs(p.x - domain.max.x) <= tol_mm ||
           std::llabs(p.y - domain.min.y) <= tol_mm || std::llabs(p.y - domain.max.y) <= tol_mm ||
           std::llabs(p.z - domain.min.z) <= tol_mm || std::llabs(p.z - domain.max.z) <= tol_mm;
}

} // namespace

MeshVerificationReport verify_mesh_manifold_and_enclosure(const SurfaceNetMesh& mesh, const AabbMm& domain_mm,
                                                          std::span<const AuthorizedPortalSpec> authorized_portals,
                                                          bool allow_streaming_boundary,
                                                          std::int64_t portal_tolerance_mm) {
    MeshVerificationReport report{};
    report.vertex_count = static_cast<std::uint32_t>(mesh.vertices.size());
    report.triangle_count = static_cast<std::uint32_t>(mesh.indices.size() / 3u);
    if (mesh.vertices.empty() || mesh.indices.size() < 3u) return report;

    const std::int64_t origin_x_mm = mesh.has_origin_mm ? mesh.origin_mm.x : (mesh.chunk.x * kChunkExtentMm);
    const std::int64_t origin_y_mm = mesh.has_origin_mm ? mesh.origin_mm.y : (mesh.chunk.y * kChunkExtentMm);
    const std::int64_t origin_z_mm = mesh.has_origin_mm ? mesh.origin_mm.z : (mesh.chunk.z * kChunkExtentMm);

    // 1. Weld identically positioned vertices for strict topological edge/fan inspection
    std::unordered_map<WeldKey, std::uint32_t, WeldKeyHash> weld_map;
    weld_map.reserve(mesh.vertices.size());
    std::vector<std::uint32_t> remap(mesh.vertices.size());
    std::vector<Vec3Mm> welded_mm;
    std::vector<Vec3d> welded_pos;
    welded_mm.reserve(mesh.vertices.size());
    welded_pos.reserve(mesh.vertices.size());

    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const auto& v = mesh.vertices[i];
        const WeldKey wk{canon_f32_bits(v.x), canon_f32_bits(v.y), canon_f32_bits(v.z)};
        auto [it, inserted] = weld_map.emplace(wk, static_cast<std::uint32_t>(welded_mm.size()));
        if (inserted) {
            welded_mm.push_back(
                Vec3Mm{origin_x_mm + static_cast<std::int64_t>(std::llround(static_cast<double>(v.x) * 1000.0)),
                       origin_y_mm + static_cast<std::int64_t>(std::llround(static_cast<double>(v.y) * 1000.0)),
                       origin_z_mm + static_cast<std::int64_t>(std::llround(static_cast<double>(v.z) * 1000.0))});
            welded_pos.push_back(Vec3d{static_cast<double>(v.x), static_cast<double>(v.y), static_cast<double>(v.z)});
        }
        remap[i] = it->second;
    }

    const std::size_t wv_count = welded_mm.size();
    const std::size_t tri_count = mesh.indices.size() / 3u;
    struct ValidTri {
        std::uint32_t v[3]{};
        Vec3d p[3]{};
    };
    std::vector<ValidTri> valid_tris;
    valid_tris.reserve(tri_count);

    std::unordered_map<std::uint64_t, std::uint32_t> directed_edges;
    std::unordered_map<std::uint64_t, std::uint32_t> undirected_edges;
    directed_edges.reserve(tri_count * 3u);
    undirected_edges.reserve(tri_count * 2u);
    std::vector<std::vector<std::uint32_t>> vert_tris(wv_count);

    for (std::size_t ti = 0; ti < tri_count; ++ti) {
        const std::uint32_t r0 = mesh.indices[ti * 3u + 0u];
        const std::uint32_t r1 = mesh.indices[ti * 3u + 1u];
        const std::uint32_t r2 = mesh.indices[ti * 3u + 2u];
        if (r0 >= mesh.vertices.size() || r1 >= mesh.vertices.size() || r2 >= mesh.vertices.size()) {
            ++report.degenerate_triangles;
            ++report.malformed_surface_faults;
            continue;
        }
        const std::uint32_t w0 = remap[r0];
        const std::uint32_t w1 = remap[r1];
        const std::uint32_t w2 = remap[r2];
        if (w0 == w1 || w1 == w2 || w2 == w0) {
            ++report.degenerate_triangles;
            ++report.malformed_surface_faults;
            continue;
        }
        const Vec3d p0 = welded_pos[w0];
        const Vec3d p1 = welded_pos[w1];
        const Vec3d p2 = welded_pos[w2];
        if (!std::isfinite(p0.x) || !std::isfinite(p0.y) || !std::isfinite(p0.z) || !std::isfinite(p1.x) ||
            !std::isfinite(p1.y) || !std::isfinite(p1.z) || !std::isfinite(p2.x) || !std::isfinite(p2.y) ||
            !std::isfinite(p2.z) || len3(cross3(p1 - p0, p2 - p0)) <= 1e-10) {
            ++report.degenerate_triangles;
            ++report.malformed_surface_faults;
            continue;
        }

        const auto vti = static_cast<std::uint32_t>(valid_tris.size());
        valid_tris.push_back(ValidTri{{w0, w1, w2}, {p0, p1, p2}});
        vert_tris[w0].push_back(vti);
        vert_tris[w1].push_back(vti);
        vert_tris[w2].push_back(vti);

        const std::uint32_t loop[3][2] = {{w0, w1}, {w1, w2}, {w2, w0}};
        for (int e = 0; e < 3; ++e) {
            const std::uint32_t a = loop[e][0];
            const std::uint32_t b = loop[e][1];
            ++directed_edges[pack_edge_u64(a, b)];
            ++undirected_edges[pack_edge_u64(std::min(a, b), std::max(a, b))];
        }
    }

    // 2. UNI-MESH-001: Oriented half-edge 2-manifoldness
    std::vector<std::pair<std::uint32_t, std::uint32_t>> boundary_edges;
    for (const auto& [ek, cnt] : directed_edges) {
        if (cnt > 1u) {
            ++report.non_manifold_edges;
            ++report.malformed_surface_faults;
        }
    }
    for (const auto& [ek, cnt] : undirected_edges) {
        if (cnt > 2u) {
            ++report.non_manifold_edges;
            ++report.malformed_surface_faults;
        } else if (cnt == 1u) {
            ++report.open_boundary_edges;
            boundary_edges.emplace_back(static_cast<std::uint32_t>(ek >> 32), static_cast<std::uint32_t>(ek));
        }
    }

    // 3. UNI-MESH-002: Cyclic single-fan vertex links
    std::vector<std::uint8_t> local_visited;
    for (std::size_t vi = 0; vi < wv_count; ++vi) {
        const auto& inc = vert_tris[vi];
        if (inc.size() <= 1u) continue;
        local_visited.assign(inc.size(), 0u);
        std::queue<std::size_t> q;
        q.push(0u);
        local_visited[0u] = 1u;
        std::size_t visited_cnt = 1u;
        while (!q.empty()) {
            const std::size_t cur_slot = q.front();
            q.pop();
            const ValidTri& tA = valid_tris[inc[cur_slot]];
            // Two other vertices on tA define the two edges incident to vi
            std::uint32_t a0 = 0xFFFFFFFFu, a1 = 0xFFFFFFFFu;
            for (int k = 0; k < 3; ++k) {
                if (tA.v[k] == static_cast<std::uint32_t>(vi)) {
                    a0 = tA.v[(k + 1) % 3];
                    a1 = tA.v[(k + 2) % 3];
                    break;
                }
            }
            for (std::size_t nxt_slot = 0; nxt_slot < inc.size(); ++nxt_slot) {
                if (local_visited[nxt_slot] != 0u) continue;
                const ValidTri& tB = valid_tris[inc[nxt_slot]];
                bool shares_incident_edge = false;
                for (int k = 0; k < 3; ++k) {
                    if (tB.v[k] != static_cast<std::uint32_t>(vi) && (tB.v[k] == a0 || tB.v[k] == a1)) {
                        shares_incident_edge = true;
                        break;
                    }
                }
                if (shares_incident_edge) {
                    local_visited[nxt_slot] = 1u;
                    ++visited_cnt;
                    q.push(nxt_slot);
                }
            }
        }
        if (visited_cnt != inc.size()) {
            ++report.non_manifold_vertices;
            ++report.malformed_surface_faults;
        }
    }

    // 4. UNI-MESH-003: Spatial-hashed triangle-triangle self-intersection check on non-adjacent triangles (unbounded
    // tri count)
    if (valid_tris.size() >= 2u) {
        double extent_sum = 0.0;
        for (const auto& vt : valid_tris) {
            const double dx = std::max({vt.p[0].x, vt.p[1].x, vt.p[2].x}) - std::min({vt.p[0].x, vt.p[1].x, vt.p[2].x});
            const double dy = std::max({vt.p[0].y, vt.p[1].y, vt.p[2].y}) - std::min({vt.p[0].y, vt.p[1].y, vt.p[2].y});
            const double dz = std::max({vt.p[0].z, vt.p[1].z, vt.p[2].z}) - std::min({vt.p[0].z, vt.p[1].z, vt.p[2].z});
            extent_sum += std::max({dx, dy, dz});
        }
        const double kCellSizeM = std::clamp((extent_sum / static_cast<double>(valid_tris.size())) * 1.5, 0.25, 4.0);
        std::unordered_map<std::array<std::int32_t, 3>, std::vector<std::uint32_t>, CellHash> grid;
        grid.reserve(valid_tris.size() * 2u);
        for (std::uint32_t ti = 0; ti < static_cast<std::uint32_t>(valid_tris.size()); ++ti) {
            const auto& p = valid_tris[ti].p;
            const double minx = std::min({p[0].x, p[1].x, p[2].x});
            const double miny = std::min({p[0].y, p[1].y, p[2].y});
            const double minz = std::min({p[0].z, p[1].z, p[2].z});
            const double maxx = std::max({p[0].x, p[1].x, p[2].x});
            const double maxy = std::max({p[0].y, p[1].y, p[2].y});
            const double maxz = std::max({p[0].z, p[1].z, p[2].z});
            const auto gx0 = static_cast<std::int32_t>(std::floor(minx / kCellSizeM));
            const auto gy0 = static_cast<std::int32_t>(std::floor(miny / kCellSizeM));
            const auto gz0 = static_cast<std::int32_t>(std::floor(minz / kCellSizeM));
            const auto gx1 = static_cast<std::int32_t>(std::floor(maxx / kCellSizeM));
            const auto gy1 = static_cast<std::int32_t>(std::floor(maxy / kCellSizeM));
            const auto gz1 = static_cast<std::int32_t>(std::floor(maxz / kCellSizeM));
            for (std::int32_t z = gz0; z <= gz1; ++z) {
                for (std::int32_t y = gy0; y <= gy1; ++y) {
                    for (std::int32_t x = gx0; x <= gx1; ++x) {
                        grid[{x, y, z}].push_back(ti);
                    }
                }
            }
        }
        std::vector<std::uint64_t> checked_pairs;
        for (const auto& [cell, list] : grid) {
            if (list.size() < 2u) continue;
            for (std::size_t a_i = 0; a_i < list.size(); ++a_i) {
                const auto ta_raw = list[a_i];
                const auto& A = valid_tris[ta_raw];
                const double ax0 = std::min({A.p[0].x, A.p[1].x, A.p[2].x});
                const double ay0 = std::min({A.p[0].y, A.p[1].y, A.p[2].y});
                const double az0 = std::min({A.p[0].z, A.p[1].z, A.p[2].z});
                const double ax1 = std::max({A.p[0].x, A.p[1].x, A.p[2].x});
                const double ay1 = std::max({A.p[0].y, A.p[1].y, A.p[2].y});
                const double az1 = std::max({A.p[0].z, A.p[1].z, A.p[2].z});
                for (std::size_t b_i = a_i + 1u; b_i < list.size(); ++b_i) {
                    const auto tb_raw = list[b_i];
                    const std::uint32_t ta = std::min(ta_raw, tb_raw);
                    const std::uint32_t tb = std::max(ta_raw, tb_raw);
                    if (ta == tb) continue;
                    const auto& B = valid_tris[tb_raw];
                    if (A.v[0] == B.v[0] || A.v[0] == B.v[1] || A.v[0] == B.v[2] || A.v[1] == B.v[0] ||
                        A.v[1] == B.v[1] || A.v[1] == B.v[2] || A.v[2] == B.v[0] || A.v[2] == B.v[1] ||
                        A.v[2] == B.v[2]) {
                        continue;
                    }
                    const double bx0 = std::min({B.p[0].x, B.p[1].x, B.p[2].x});
                    const double by0 = std::min({B.p[0].y, B.p[1].y, B.p[2].y});
                    const double bz0 = std::min({B.p[0].z, B.p[1].z, B.p[2].z});
                    const double bx1 = std::max({B.p[0].x, B.p[1].x, B.p[2].x});
                    const double by1 = std::max({B.p[0].y, B.p[1].y, B.p[2].y});
                    const double bz1 = std::max({B.p[0].z, B.p[1].z, B.p[2].z});
                    if (ax1 < bx0 - 1e-5 || ax0 > bx1 + 1e-5 || ay1 < by0 - 1e-5 || ay0 > by1 + 1e-5 ||
                        az1 < bz0 - 1e-5 || az0 > bz1 + 1e-5) {
                        continue;
                    }
                    checked_pairs.push_back(pack_edge_u64(ta, tb));
                }
            }
        }
        std::sort(checked_pairs.begin(), checked_pairs.end());
        checked_pairs.erase(std::unique(checked_pairs.begin(), checked_pairs.end()), checked_pairs.end());
        for (const std::uint64_t pk : checked_pairs) {
            const auto ta = static_cast<std::uint32_t>(pk >> 32);
            const auto tb = static_cast<std::uint32_t>(pk);
            if (tri_tri_intersect_strict(valid_tris[ta].p, valid_tris[tb].p)) {
                ++report.self_intersecting_pairs;
                ++report.malformed_surface_faults;
            }
        }
    }

    // 5. Classify connected boundary openings (AuthorizedPortal / StreamingBoundary / UnexpectedLeak)
    if (!boundary_edges.empty()) {
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> badj;
        for (const auto& [u, v] : boundary_edges) {
            badj[u].push_back(v);
            badj[v].push_back(u);
        }
        std::unordered_map<std::uint32_t, std::uint8_t> bvis;
        for (const auto& [start_v, _] : badj) {
            if (bvis[start_v] != 0u) continue;
            std::queue<std::uint32_t> q;
            q.push(start_v);
            bvis[start_v] = 1u;
            AabbMm comp_box{welded_mm[start_v], welded_mm[start_v]};
            bool all_on_domain_face = true;
            std::uint32_t vert_cnt = 0u;

            while (!q.empty()) {
                const std::uint32_t cur = q.front();
                q.pop();
                ++vert_cnt;
                const Vec3Mm pm = welded_mm[cur];
                comp_box.min.x = std::min(comp_box.min.x, pm.x);
                comp_box.min.y = std::min(comp_box.min.y, pm.y);
                comp_box.min.z = std::min(comp_box.min.z, pm.z);
                comp_box.max.x = std::max(comp_box.max.x, pm.x);
                comp_box.max.y = std::max(comp_box.max.y, pm.y);
                comp_box.max.z = std::max(comp_box.max.z, pm.z);
                if (!point_on_domain_boundary(pm, domain_mm, portal_tolerance_mm)) {
                    all_on_domain_face = false;
                }
                for (const std::uint32_t nb : badj[cur]) {
                    if (bvis[nb] == 0u) {
                        bvis[nb] = 1u;
                        q.push(nb);
                    }
                }
            }

            bool in_portal = false;
            for (const auto& ap : authorized_portals) {
                if (aabb_contains_box(ap.bounds_mm.expand(portal_tolerance_mm), comp_box)) {
                    in_portal = true;
                    break;
                }
            }

            OpeningClassification oc{};
            oc.bounds_mm = comp_box;
            oc.edge_or_voxel_count = vert_cnt;
            if (in_portal) {
                oc.kind = OpeningClass::AuthorizedPortal;
                ++report.authorized_portal_openings;
            } else if (allow_streaming_boundary && all_on_domain_face) {
                oc.kind = OpeningClass::StreamingBoundary;
                ++report.streaming_boundary_openings;
            } else {
                oc.kind = OpeningClass::UnexpectedLeak;
                ++report.unexpected_leaks;
            }
            report.openings.push_back(oc);
        }
    }

    return report;
}

void verify_conservative_voxel_enclosure(const AabbMm& domain_mm, std::int64_t voxel_mm, const SurfaceFieldFn& field_fn,
                                         Vec3Mm seed_void_mm, std::span<const AuthorizedPortalSpec> authorized_portals,
                                         bool allow_streaming_boundary, MeshVerificationReport& report,
                                         std::int64_t portal_tolerance_mm) {
    report.flood_fill_checked = true;
    if (!field_fn || voxel_mm <= 0LL) {
        report.flood_fill_agreed = false;
        return;
    }
    const std::int64_t sx = std::max<std::int64_t>(1LL, (domain_mm.max.x - domain_mm.min.x) / voxel_mm);
    const std::int64_t sy = std::max<std::int64_t>(1LL, (domain_mm.max.y - domain_mm.min.y) / voxel_mm);
    const std::int64_t sz = std::max<std::int64_t>(1LL, (domain_mm.max.z - domain_mm.min.z) / voxel_mm);
    if (sx <= 0 || sy <= 0 || sz <= 0 || sx > 1024 || sy > 1024 || sz > 1024) {
        report.flood_fill_agreed = false;
        return;
    }

    const int nx = static_cast<int>(sx);
    const int ny = static_cast<int>(sy);
    const int nz = static_cast<int>(sz);
    const std::uint64_t total_voxels =
        static_cast<std::uint64_t>(sx) * static_cast<std::uint64_t>(sy) * static_cast<std::uint64_t>(sz);
    const bool use_bitset = (total_voxels <= 16'777'216ull);
    auto vidx = [nx, ny](int i, int j, int k) noexcept -> std::uint64_t {
        return (static_cast<std::uint64_t>(k) * static_cast<std::uint64_t>(ny) + static_cast<std::uint64_t>(j)) *
                   static_cast<std::uint64_t>(nx) +
               static_cast<std::uint64_t>(i);
    };

    const int si = std::clamp(static_cast<int>(floor_div(seed_void_mm.x - domain_mm.min.x, voxel_mm)), 0, nx - 1);
    const int sj = std::clamp(static_cast<int>(floor_div(seed_void_mm.y - domain_mm.min.y, voxel_mm)), 0, ny - 1);
    const int sk = std::clamp(static_cast<int>(floor_div(seed_void_mm.z - domain_mm.min.z, voxel_mm)), 0, nz - 1);

    auto center_of = [&](int i, int j, int k) noexcept -> Vec3Mm {
        return Vec3Mm{domain_mm.min.x + static_cast<std::int64_t>(i) * voxel_mm + voxel_mm / 2LL,
                      domain_mm.min.y + static_cast<std::int64_t>(j) * voxel_mm + voxel_mm / 2LL,
                      domain_mm.min.z + static_cast<std::int64_t>(k) * voxel_mm + voxel_mm / 2LL};
    };

    if (field_fn(center_of(si, sj, sk)) <= 0.0f) {
        report.flood_fill_agreed = false;
        report.openings.push_back(
            OpeningClassification{OpeningClass::UnexpectedLeak, {seed_void_mm, seed_void_mm}, 1u});
        ++report.unexpected_leaks;
        return;
    }

    std::vector<std::uint64_t> visited_bits;
    std::unordered_set<std::uint64_t> visited_sparse;
    if (use_bitset) {
        visited_bits.assign(static_cast<std::size_t>((total_voxels + 63ull) / 64ull), 0ull);
    } else {
        visited_sparse.reserve(8192u);
    }
    auto mark_visited = [&](int i, int j, int k) -> bool {
        const std::uint64_t id = vidx(i, j, k);
        if (use_bitset) {
            const std::size_t word = static_cast<std::size_t>(id >> 6u);
            const std::uint64_t bit = 1ull << (id & 63ull);
            if ((visited_bits[word] & bit) != 0ull) return false;
            visited_bits[word] |= bit;
            return true;
        }
        return visited_sparse.insert(id).second;
    };

    std::queue<std::array<int, 3>> q;
    (void)mark_visited(si, sj, sk);
    q.push({si, sj, sk});

    std::uint32_t unauthorized_exits = 0u;
    std::uint64_t expanded = 0ull;
    AabbMm breach_box{};
    while (!q.empty()) {
        if (!use_bitset && ++expanded > 4'000'000ull) {
            report.flood_fill_agreed = false;
            return;
        }
        const auto cur = q.front();
        q.pop();
        const int ci = cur[0], cj = cur[1], ck = cur[2];
        const Vec3Mm pm = center_of(ci, cj, ck);

        if (ci == 0 || ci == nx - 1 || cj == 0 || cj == ny - 1 || ck == 0 || ck == nz - 1) {
            bool allowed = allow_streaming_boundary;
            if (!allowed) {
                for (const auto& ap : authorized_portals) {
                    if (ap.bounds_mm.expand(portal_tolerance_mm).contains(pm)) {
                        allowed = true;
                        break;
                    }
                }
            }
            if (!allowed) {
                if (unauthorized_exits == 0u) {
                    breach_box = AabbMm{pm, pm};
                } else {
                    breach_box.min.x = std::min(breach_box.min.x, pm.x);
                    breach_box.min.y = std::min(breach_box.min.y, pm.y);
                    breach_box.min.z = std::min(breach_box.min.z, pm.z);
                    breach_box.max.x = std::max(breach_box.max.x, pm.x);
                    breach_box.max.y = std::max(breach_box.max.y, pm.y);
                    breach_box.max.z = std::max(breach_box.max.z, pm.z);
                }
                ++unauthorized_exits;
            }
        }

        constexpr int kDirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        for (int d = 0; d < 6; ++d) {
            const int ni = ci + kDirs[d][0];
            const int nj = cj + kDirs[d][1];
            const int nk = ck + kDirs[d][2];
            if (ni < 0 || ni >= nx || nj < 0 || nj >= ny || nk < 0 || nk >= nz) continue;
            if (!mark_visited(ni, nj, nk)) continue;
            if (field_fn(center_of(ni, nj, nk)) > 0.0f) {
                q.push({ni, nj, nk});
            }
        }
    }

    if (unauthorized_exits > 0u) {
        report.flood_fill_agreed = false;
        report.unexpected_leaks += unauthorized_exits;
        report.openings.push_back(OpeningClassification{OpeningClass::UnexpectedLeak, breach_box, unauthorized_exits});
    }
}

} // namespace islwe::geometry
