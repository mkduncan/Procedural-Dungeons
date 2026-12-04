#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/geometry/sdf_graph.hpp"
#include "islwe/world/channels.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace islwe::generation::speleogenesis {

enum class CaveProcess : std::uint8_t {
    VadoseKarst = 0,
    EpiphreaticKeyhole = 1,
    PhreaticConduit = 2,
    HypogeneSulfuric = 3,
    EvaporiteGeode = 4,
    TectonicFissure = 5,
    LavaTube = 6,
    TalusCollapse = 7,
};

struct CaveSample {
    CaveProcess process{CaveProcess::VadoseKarst};
    geometry::PassageProfile profile{geometry::PassageProfile::Canyon};
    const char* component_id{"ALG-CAVE-VADOSE-v2"};
    std::int64_t water_table_y_mm{-18'000};
    std::int64_t dy_water_mm{18'000};
    std::int32_t suggested_radius_mm{3200};
    bool is_megachamber{false};
};

// Continuous Q16.16 piezometric water-table elevation W(x, z) in mm (§7.1)
[[nodiscard]] std::int64_t sample_water_table_y_mm(const geology::GeologyContext& ctx,
                                                   const WorldPosition& pos) noexcept;

// Causal 8-process speleogenesis dispatcher ALG-CAVE-DISPATCH-v2 (§7.1)
[[nodiscard]] CaveSample sample_cave(const geology::GeologyContext& ctx,
                                     const WorldPosition& pos,
                                     const geology::GeologySample& geo) noexcept;

// Mathematically Proven Single-Component Z^3 Spanning Portal Lattice (§7.3)
// Exact verbatim function guaranteeing 100% reachability in Z^3 and on every horizontal plane cy in Z!
[[nodiscard]] constexpr bool is_forced_spanning_portal_3d(
    std::int64_t ix, std::int64_t iy, std::int64_t iz, int axis) noexcept
{
    const std::int64_t y_par = floor_mod(iy, 2LL);
    if (axis == 0) { // X-face between lx = ix - 1 and ix on plane iy
        if (iy == 0 && iz == 0 && (ix == 0 || ix == 1)) return true;
        const std::int64_t lx = ix - 1;
        const std::int64_t u  = (lx - iz) + y_par;
        if (floor_mod(u, 2LL) == 0) return true;
        const std::int64_t m  = floor_div(u, 2LL);
        return floor_mod(lx + iz + 2LL * m + iy, 4LL) == 1;
    }
    if (axis == 2) { // Z-face between tz = iz - 1 and iz on plane iy
        if (iy == 0 && ix == 0 && (iz == 0 || iz == 1)) return true;
        const std::int64_t tz = iz - 1;
        const std::int64_t u  = (ix - tz) + y_par;
        if (floor_mod(u, 2LL) != 0) return true;
        const std::int64_t m  = floor_div(u, 2LL);
        return floor_mod(ix + tz + 2LL * m + 3LL * iy, 8LL) == 2;
    }
    if (axis == 1) { // Y-face (vertical vadose shaft / stair / winze) between by = iy - 1 and iy
        if (ix == 0 && iz == 0 && (iy == 0 || iy == 1)) return true;
        const std::int64_t by = iy - 1;
        return (floor_mod(ix + 2LL * by, 4LL) == 0) && (floor_mod(iz + 3LL * by, 4LL) == 0);
    }
    return false;
}

struct SharedPortal3D {
    bool open{false};
    bool forced_spanning{false};
    int axis{0}; // 0=X, 1=Y, 2=Z
    std::int32_t offset_u_mm{16'384}; // Position along face tangent U in [4096..28672]
    std::int32_t offset_v_mm{16'384}; // Position along face tangent V in [4096..28672]
    std::int32_t radius_mm{3200};
};

// Purely boundary-keyed shared portal evaluation (zero inter-chunk communication) (§7.3)
[[nodiscard]] SharedPortal3D compute_shared_portal_3d(const WorldKey& world_key,
                                                      std::int64_t ix,
                                                      std::int64_t iy,
                                                      std::int64_t iz,
                                                      int axis) noexcept;

// 3D CaveSkeleton Weaving & Capability Graphs (§7.2)
struct CaveNode {
    std::uint32_t index{0};
    Vec3Mm pos_mm{};
    std::int32_t radius_mm{3000};
    bool is_junction{false};
    bool is_vertical_shaft{false};
};

struct CaveEdge {
    std::uint32_t from{0};
    std::uint32_t to{0};
    std::vector<Vec3Mm> control_points;
    std::int32_t radius_mm{2400};
    geometry::PassageProfile profile{geometry::PassageProfile::Canyon};
    std::uint8_t capability_mask{0}; // TraversalCapability bits: G_walk, G_traverse, G_fluid
    bool grade_separated_overpass{false};
};

struct CaveSkeleton {
    ChunkCoord3D chunk{};
    std::vector<CaveNode> nodes;
    std::vector<CaveEdge> edges;
    std::size_t g_walk_edges{0};
    std::size_t g_traverse_edges{0};
    std::size_t g_fluid_edges{0};
};

[[nodiscard]] CaveSkeleton generate_cave_skeleton(const WorldKey& world_key,
                                                  ChunkCoord3D chunk,
                                                  const CaveSample& cave_sample);

// Eight-Class Grounded Speleothem Mineralogy (§7.4)
enum class SpeleothemClass : std::uint8_t {
    Stalactite = 0,
    Stalagmite = 1,
    CalciteColumn = 2,
    CeilingDrapery = 3,
    FlowstoneCascade = 4,
    RimstoneDam = 5,
    Helictite = 6,
    SeleniteMegacrystal = 7,
};

struct SpeleothemInstance {
    SpeleothemClass kind{SpeleothemClass::Stalactite};
    Vec3Mm anchor_mm{};
    Vec3Mm tip_mm{};
    std::int32_t base_radius_mm{260};
    std::int32_t root_burial_mm{0}; // +1450 mm into ceiling / -650 mm into floor
    std::uint16_t mat_id{7};
    bool emits_drips{false};
    std::int32_t structural_support_mm{0}; // Joined columns contribute roof support to Rho!
};

// Generates grounded speleothems by ray-marching SDF and verifying solid overburden (§7.4)
[[nodiscard]] std::vector<SpeleothemInstance> generate_speleothems(
    const WorldKey& world_key,
    ChunkCoord3D chunk,
    Vec3Mm chunk_origin_mm,
    const CaveSample& cave_sample,
    const std::function<std::int64_t(Vec3Mm global_mm)>& sdf_mm_fn);

} // namespace islwe::generation::speleogenesis
