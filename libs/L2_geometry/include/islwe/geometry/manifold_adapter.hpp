#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace islwe::geometry {

enum class ManifoldBoolOp : std::uint8_t {
    Union = 0,
    Difference = 1,
    Intersect = 2,
};

struct ManifoldVertexMm {
    double x_mm{};
    double y_mm{};
    double z_mm{};
};

struct ManifoldMesh {
    std::vector<ManifoldVertexMm> vertices;
    std::vector<std::uint32_t> indices; // Flat triangle index triples (CCW outward)
    std::int64_t volume_mm3{0};         // Exact quantized integer volume in mm^3 (1 mL = 1,000 mm^3)
    Vec3Mm centroid_mm{};               // Quantized center-of-mass / AABB midpoint in integer mm
    AabbMm bounds_mm{};
    bool watertight{false};
};

struct VoronoiFractureShard {
    std::uint32_t shard_index{0};
    ManifoldMesh mesh;
    Vec3Mm site_mm{};
};

struct VoronoiFractureResult {
    std::vector<VoronoiFractureShard> shards;
    std::int64_t source_volume_mm3{0};
    std::int64_t shard_volume_sum_mm3{0};
    bool all_watertight{false};
};

// Returns vendored Ring-1 Manifold version {major, minor, patch} (4.0.0; §1.4 #5).
[[nodiscard]] std::array<int, 3> manifold_library_version() noexcept;

// Builds a closed, watertight axis-aligned box solid covering [aabb.min, aabb.max] in mm.
[[nodiscard]] ManifoldMesh manifold_make_box_mm(AabbMm aabb);

// Builds a closed, watertight Y-axis cylinder centered at center_mm in mm.
[[nodiscard]] ManifoldMesh manifold_make_cylinder_mm(Vec3Mm center_mm, std::int64_t height_mm,
                                                     std::int64_t radius_bottom_mm, std::int64_t radius_top_mm,
                                                     std::uint32_t circular_segments = 16u);

// Executes a watertight solid Boolean CSG operation (MANIFOLD_PAR=-1, single-threaded deterministic).
[[nodiscard]] ManifoldMesh manifold_boolean_csg(const ManifoldMesh& a, const ManifoldMesh& b, ManifoldBoolOp op);

// Clips a solid mesh against half-space dot(p, normal_dir) <= dot(plane_point_mm, normal_dir) (exact plane trim).
[[nodiscard]] ManifoldMesh manifold_trim_by_plane_mm(const ManifoldMesh& solid, Vec3Mm plane_point_mm,
                                                     std::array<double, 3> outward_normal);

// Verifies closed 2-manifold watertightness and positive volume through Ring-1 Manifold (§9.3, §13.1).
[[nodiscard]] bool manifold_verify_watertight(const ManifoldMesh& mesh);

// Clips an integer-mm rock slab AABB against deterministic stress-aligned 3D Voronoi half-spaces using Ring-1
// Manifold, yielding <= 24 watertight non-overlapping fracture shards whose volumes sum to source_volume_mm3 (§9.3).
[[nodiscard]] VoronoiFractureResult manifold_voronoi_fracture_box(AabbMm slab_mm, std::span<const Vec3Mm> sites_mm,
                                                                  std::uint32_t max_shards = 24u);

// Deterministic BLAKE3-256 hash of quantized millimetre vertex positions and triangle indices.
[[nodiscard]] Blake3Hash hash_manifold_mesh(const ManifoldMesh& mesh);

} // namespace islwe::geometry
