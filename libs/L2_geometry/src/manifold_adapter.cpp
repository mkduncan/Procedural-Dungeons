#include "islwe/geometry/manifold_adapter.hpp"

#include "islwe/core/crypto.hpp"

#include <manifold/manifold.h>
#include <manifold/version.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace islwe::geometry {
namespace {

[[nodiscard]] std::int64_t round_to_i64(double v) noexcept {
    if (!std::isfinite(v)) {
        return 0;
    }
    const double clamped = std::clamp(v, -4.0e15, 4.0e15);
    return static_cast<std::int64_t>(std::llround(clamped));
}

[[nodiscard]] manifold::Manifold to_manifold(const ManifoldMesh& mesh) {
    if (mesh.vertices.empty() || mesh.indices.size() < 3u || (mesh.indices.size() % 3u) != 0u) {
        return manifold::Manifold();
    }
    manifold::MeshGL64 gl;
    gl.numProp = 3u;
    gl.vertProperties.resize(mesh.vertices.size() * 3u);
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        gl.vertProperties[i * 3u + 0u] = mesh.vertices[i].x_mm;
        gl.vertProperties[i * 3u + 1u] = mesh.vertices[i].y_mm;
        gl.vertProperties[i * 3u + 2u] = mesh.vertices[i].z_mm;
    }
    gl.triVerts.resize(mesh.indices.size());
    for (std::size_t i = 0; i < mesh.indices.size(); ++i) {
        gl.triVerts[i] = static_cast<std::uint64_t>(mesh.indices[i]);
    }
    return manifold::Manifold(gl);
}

[[nodiscard]] ManifoldMesh from_manifold(const manifold::Manifold& m) {
    ManifoldMesh out;
    if (m.Status() != manifold::Manifold::Error::NoError || m.IsEmpty()) {
        return out;
    }
    const manifold::MeshGL64 gl = m.GetMeshGL64();
    const std::size_t n_verts = static_cast<std::size_t>(gl.NumVert());
    const std::size_t n_tris = static_cast<std::size_t>(gl.NumTri());
    if (n_verts == 0u || n_tris == 0u || gl.numProp < 3u) {
        return out;
    }

    out.vertices.resize(n_verts);
    const std::size_t stride = static_cast<std::size_t>(gl.numProp);
    double sum_x = 0.0;
    double sum_y = 0.0;
    double sum_z = 0.0;
    std::int64_t min_x = std::numeric_limits<std::int64_t>::max();
    std::int64_t min_y = std::numeric_limits<std::int64_t>::max();
    std::int64_t min_z = std::numeric_limits<std::int64_t>::max();
    std::int64_t max_x = std::numeric_limits<std::int64_t>::min();
    std::int64_t max_y = std::numeric_limits<std::int64_t>::min();
    std::int64_t max_z = std::numeric_limits<std::int64_t>::min();

    for (std::size_t i = 0; i < n_verts; ++i) {
        const double x = gl.vertProperties[i * stride + 0u];
        const double y = gl.vertProperties[i * stride + 1u];
        const double z = gl.vertProperties[i * stride + 2u];
        out.vertices[i] = ManifoldVertexMm{x, y, z};
        sum_x += x;
        sum_y += y;
        sum_z += z;
        const std::int64_t ix = round_to_i64(x);
        const std::int64_t iy = round_to_i64(y);
        const std::int64_t iz = round_to_i64(z);
        min_x = std::min<std::int64_t>(min_x, ix);
        min_y = std::min<std::int64_t>(min_y, iy);
        min_z = std::min<std::int64_t>(min_z, iz);
        max_x = std::max<std::int64_t>(max_x, ix);
        max_y = std::max<std::int64_t>(max_y, iy);
        max_z = std::max<std::int64_t>(max_z, iz);
    }

    out.indices.resize(n_tris * 3u);
    for (std::size_t i = 0; i < n_tris * 3u; ++i) {
        out.indices[i] = static_cast<std::uint32_t>(gl.triVerts[i]);
    }

    const double vol = m.Volume();
    out.volume_mm3 = (std::isfinite(vol) && vol > 0.0) ? round_to_i64(vol) : 0;
    const double inv_n = 1.0 / static_cast<double>(n_verts);
    out.centroid_mm = Vec3Mm{round_to_i64(sum_x * inv_n), round_to_i64(sum_y * inv_n), round_to_i64(sum_z * inv_n)};
    out.bounds_mm = AabbMm{Vec3Mm{min_x, min_y, min_z}, Vec3Mm{max_x, max_y, max_z}};
    out.watertight = (m.Status() == manifold::Manifold::Error::NoError && !m.IsEmpty() && out.volume_mm3 > 0);
    return out;
}

} // namespace

std::array<int, 3> manifold_library_version() noexcept {
    return {MANIFOLD_VERSION_MAJOR, MANIFOLD_VERSION_MINOR, MANIFOLD_VERSION_PATCH};
}

ManifoldMesh manifold_make_box_mm(AabbMm aabb) {
    const ScopedDeterministicFp fp_guard;
    const std::int64_t dx = aabb.max.x - aabb.min.x;
    const std::int64_t dy = aabb.max.y - aabb.min.y;
    const std::int64_t dz = aabb.max.z - aabb.min.z;
    if (dx <= 0 || dy <= 0 || dz <= 0) {
        return {};
    }
    const manifold::Manifold box =
        manifold::Manifold::Cube(
            manifold::vec3(static_cast<double>(dx), static_cast<double>(dy), static_cast<double>(dz)), false)
            .Translate(manifold::vec3(static_cast<double>(aabb.min.x), static_cast<double>(aabb.min.y),
                                      static_cast<double>(aabb.min.z)));
    return from_manifold(box);
}

ManifoldMesh manifold_make_cylinder_mm(Vec3Mm center_mm, std::int64_t height_mm, std::int64_t radius_bottom_mm,
                                       std::int64_t radius_top_mm, std::uint32_t circular_segments) {
    const ScopedDeterministicFp fp_guard;
    if (height_mm <= 0 || radius_bottom_mm <= 0 || radius_top_mm < 0) {
        return {};
    }
    const std::uint32_t segs = std::clamp<std::uint32_t>(circular_segments, 3u, 128u);
    manifold::CircularQuality q;
    q.segments = static_cast<int>(segs);
    // Manifold::Cylinder aligns along +Z; rotate -90 deg around X so cylinder axis maps to +Y.
    const manifold::Manifold cyl =
        manifold::Manifold::Cylinder(static_cast<double>(height_mm), static_cast<double>(radius_bottom_mm),
                                     static_cast<double>(radius_top_mm), q, true)
            .Rotate(-90.0, 0.0, 0.0)
            .Translate(manifold::vec3(static_cast<double>(center_mm.x), static_cast<double>(center_mm.y),
                                      static_cast<double>(center_mm.z)));
    return from_manifold(cyl);
}

ManifoldMesh manifold_boolean_csg(const ManifoldMesh& a, const ManifoldMesh& b, ManifoldBoolOp op) {
    const ScopedDeterministicFp fp_guard;
    const manifold::Manifold ma = to_manifold(a);
    const manifold::Manifold mb = to_manifold(b);
    if (ma.Status() != manifold::Manifold::Error::NoError || mb.Status() != manifold::Manifold::Error::NoError) {
        return {};
    }
    manifold::OpType mop = manifold::OpType::Add;
    if (op == ManifoldBoolOp::Difference) {
        mop = manifold::OpType::Subtract;
    } else if (op == ManifoldBoolOp::Intersect) {
        mop = manifold::OpType::Intersect;
    }
    return from_manifold(ma.Boolean(mb, mop));
}

ManifoldMesh manifold_trim_by_plane_mm(const ManifoldMesh& solid, Vec3Mm plane_point_mm,
                                       std::array<double, 3> outward_normal) {
    const ScopedDeterministicFp fp_guard;
    const manifold::Manifold m = to_manifold(solid);
    if (m.Status() != manifold::Manifold::Error::NoError || m.IsEmpty()) {
        return {};
    }
    const double len_sq = outward_normal[0] * outward_normal[0] + outward_normal[1] * outward_normal[1] +
                          outward_normal[2] * outward_normal[2];
    if (!(len_sq > 0.0) || !std::isfinite(len_sq)) {
        return {};
    }
    const double inv_len = 1.0 / std::sqrt(len_sq);
    // Manifold::TrimByPlane(n, originOffset) keeps points where dot(p, n) >= originOffset.
    // To keep the half-space dot(p - plane_point, outward_normal) <= 0, negate the normal.
    const manifold::vec3 keep_n(-outward_normal[0] * inv_len, -outward_normal[1] * inv_len,
                                -outward_normal[2] * inv_len);
    const double offset = keep_n.x * static_cast<double>(plane_point_mm.x) +
                          keep_n.y * static_cast<double>(plane_point_mm.y) +
                          keep_n.z * static_cast<double>(plane_point_mm.z);
    return from_manifold(m.TrimByPlane(keep_n, offset));
}

bool manifold_verify_watertight(const ManifoldMesh& mesh) {
    const ScopedDeterministicFp fp_guard;
    const manifold::Manifold m = to_manifold(mesh);
    if (m.Status() != manifold::Manifold::Error::NoError || m.IsEmpty()) {
        return false;
    }
    const double vol = m.Volume();
    return std::isfinite(vol) && vol > 0.0;
}

VoronoiFractureResult manifold_voronoi_fracture_box(AabbMm slab_mm, std::span<const Vec3Mm> sites_mm,
                                                    std::uint32_t max_shards) {
    const ScopedDeterministicFp fp_guard;
    VoronoiFractureResult res;
    const std::int64_t dx = slab_mm.max.x - slab_mm.min.x;
    const std::int64_t dy = slab_mm.max.y - slab_mm.min.y;
    const std::int64_t dz = slab_mm.max.z - slab_mm.min.z;
    if (dx <= 0 || dy <= 0 || dz <= 0 || sites_mm.empty() || max_shards == 0u) {
        return res;
    }

    const std::size_t capped_count = std::min<std::size_t>(sites_mm.size(), std::min<std::uint32_t>(max_shards, 24u));
    const manifold::Manifold base_box =
        manifold::Manifold::Cube(
            manifold::vec3(static_cast<double>(dx), static_cast<double>(dy), static_cast<double>(dz)), false)
            .Translate(manifold::vec3(static_cast<double>(slab_mm.min.x), static_cast<double>(slab_mm.min.y),
                                      static_cast<double>(slab_mm.min.z)));
    if (base_box.Status() != manifold::Manifold::Error::NoError || base_box.IsEmpty()) {
        return res;
    }
    res.source_volume_mm3 = round_to_i64(base_box.Volume());
    res.all_watertight = true;

    for (std::size_t i = 0; i < capped_count; ++i) {
        manifold::Manifold cell = base_box;
        const Vec3Mm si = sites_mm[i];
        for (std::size_t j = 0; j < capped_count; ++j) {
            if (i == j) {
                continue;
            }
            const Vec3Mm sj = sites_mm[j];
            // Keep half-space closer to si than sj: dot(p - mid, si - sj) >= 0.
            const double nx = static_cast<double>(si.x - sj.x);
            const double ny = static_cast<double>(si.y - sj.y);
            const double nz = static_cast<double>(si.z - sj.z);
            const double len_sq = nx * nx + ny * ny + nz * nz;
            if (!(len_sq > 0.0)) {
                // Coincident site tie-break: lower index wins so shards never overlap.
                if (j < i) {
                    cell = manifold::Manifold();
                    break;
                }
                continue;
            }
            const double inv_len = 1.0 / std::sqrt(len_sq);
            const manifold::vec3 keep_n(nx * inv_len, ny * inv_len, nz * inv_len);
            const double mid_x = 0.5 * static_cast<double>(si.x + sj.x);
            const double mid_y = 0.5 * static_cast<double>(si.y + sj.y);
            const double mid_z = 0.5 * static_cast<double>(si.z + sj.z);
            const double offset = keep_n.x * mid_x + keep_n.y * mid_y + keep_n.z * mid_z;
            cell = cell.TrimByPlane(keep_n, offset);
            if (cell.IsEmpty() || cell.Status() != manifold::Manifold::Error::NoError) {
                break;
            }
        }
        if (cell.IsEmpty()) {
            continue;
        }
        ManifoldMesh mesh = from_manifold(cell);
        if (!mesh.watertight || mesh.volume_mm3 <= 0) {
            res.all_watertight = false;
            continue;
        }
        res.shard_volume_sum_mm3 += mesh.volume_mm3;
        VoronoiFractureShard shard{static_cast<std::uint32_t>(res.shards.size()), std::move(mesh), si};
        res.shards.push_back(std::move(shard));
    }
    if (res.shards.empty()) {
        res.all_watertight = false;
    }
    return res;
}

Blake3Hash hash_manifold_mesh(const ManifoldMesh& mesh) {
    std::vector<std::uint8_t> buf;
    buf.reserve(32u + mesh.vertices.size() * 24u + mesh.indices.size() * 4u);
    auto push_u32 = [&](std::uint32_t v) {
        for (int s = 0; s < 32; s += 8) {
            buf.push_back(static_cast<std::uint8_t>((v >> s) & 0xFFu));
        }
    };
    auto push_i64 = [&](std::int64_t v) {
        const auto u = static_cast<std::uint64_t>(v);
        for (int s = 0; s < 64; s += 8) {
            buf.push_back(static_cast<std::uint8_t>((u >> s) & 0xFFu));
        }
    };
    push_u32(static_cast<std::uint32_t>(mesh.vertices.size()));
    push_u32(static_cast<std::uint32_t>(mesh.indices.size()));
    push_i64(mesh.volume_mm3);
    push_u32(mesh.watertight ? 1u : 0u);
    for (const auto& v : mesh.vertices) {
        push_i64(round_to_i64(v.x_mm));
        push_i64(round_to_i64(v.y_mm));
        push_i64(round_to_i64(v.z_mm));
    }
    for (const std::uint32_t idx : mesh.indices) {
        push_u32(idx);
    }
    return blake3_hash(buf);
}

} // namespace islwe::geometry
