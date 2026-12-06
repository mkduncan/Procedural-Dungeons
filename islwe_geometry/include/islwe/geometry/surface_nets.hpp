#pragma once

#include "islwe/core/spatial.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace islwe::geometry {

struct SurfaceNetVertex {
    float x{}, y{}, z{};                          // Chunk-local meters (origin_mm subtracted)
    float nx{}, ny{}, nz{};                       // Unit inward-pointing normal (into f < 0 void)
    float ao{1.0f};                               // 4-ray hemispherical SDF ambient occlusion in [0.18, 1.0]
    std::uint16_t mat_id{0};                      // Surface material tag
    float r{0.55f}, g{0.52f}, b{0.48f}, a{0.25f}; // Base RGB + wetness/SSS
};

struct SurfaceNetMesh {
    std::vector<SurfaceNetVertex> vertices;
    std::vector<std::uint32_t> indices;
    ChunkCoord3D chunk{};
    std::uint8_t lod{0};
};

struct SurfaceMaterialSample {
    std::uint16_t mat_id{0};
    float r{0.55f}, g{0.52f}, b{0.48f}, a{0.25f};
};

// 6-Face Haloed QEF-Regularized Dual-Feature Surface Nets (§4.4)
// Evaluates field_fn(global_mm) in metres (<0 void, 0 surface, >0 solid) on exact integer
// millimetre corners p_{i,j,k} = chunk_origin_mm + ((i-1)*delta, (j-1)*delta, (k-1)*delta).
// Produces 100% watertight, crack-free meshes across all 6 faces (±X, ±Y, ±Z) of adjacent chunks.
[[nodiscard]] SurfaceNetMesh extract_chunk_surface(
    ChunkCoord3D chunk, Vec3Mm chunk_origin_mm,
    std::uint8_t lod, // 0 -> N=32 (1.024m), 1 -> N=16 (2.048m), 2 -> N=8 (4.096m)
    const std::function<float(Vec3Mm global_mm)>& field_fn,
    const std::function<SurfaceMaterialSample(Vec3Mm global_mm, float nx, float ny, float nz)>& mat_fn = {});

} // namespace islwe::geometry
