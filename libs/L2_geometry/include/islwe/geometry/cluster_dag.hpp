#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/geometry/surface_nets.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace islwe::geometry {

inline constexpr std::uint32_t kClusterMaxVertices = 64u;   // §7.3 #1
inline constexpr std::uint32_t kClusterMaxTriangles = 124u; // <= 128 so TriId fits in 7 bits (§7.3 #1)
inline constexpr std::uint32_t kVisBufferMaxVisibleClusters = (1u << 25u) - 1u; // 33,554,431 (25-bit ID, 0 reserved)
inline constexpr std::uint8_t kVisBufferMaxTriId = 127u;                        // 7-bit TriId [0..127]

inline constexpr float kDagErrorThresholdPxA0 = 2.0f; // §7.3 #2
inline constexpr float kDagErrorThresholdPxA1 = 1.5f;
inline constexpr float kDagErrorThresholdPxA2 = 1.0f;
inline constexpr float kDagErrorThresholdPxA3 = 1.0f;

// 64-bit Visibility-Buffer Bit Packing matching verbatim visbuffer_shade.comp (§14.2, §14.4, §16.4 Gate 2):
// bits [63..32]: depth32 (upper uint32_t, higher = closer in reversed-Z)
// bits [31..7]:  visible_cluster_id (25-bit index into VisibleClusterBuffer, 1..33,554,431, 0 = sky)
// bits [6..0]:   tri_id (7-bit triangle index within cluster, 0..127)
struct VisBufferSample {
    std::uint32_t depth32{0};
    std::uint32_t visible_cluster_id{0};
    std::uint8_t tri_id{0};
};

[[nodiscard]] constexpr std::uint64_t pack_visbuffer_u64(std::uint32_t depth32, std::uint32_t visible_cluster_id,
                                                         std::uint8_t tri_id) noexcept {
    const std::uint32_t low32 = ((visible_cluster_id & kVisBufferMaxVisibleClusters) << 7u) |
                                static_cast<std::uint32_t>(tri_id & kVisBufferMaxTriId);
    return (static_cast<std::uint64_t>(depth32) << 32u) | static_cast<std::uint64_t>(low32);
}

[[nodiscard]] constexpr VisBufferSample unpack_visbuffer_u64(std::uint64_t raw) noexcept {
    const auto high32 = static_cast<std::uint32_t>(raw >> 32u);
    const auto low32 = static_cast<std::uint32_t>(raw & 0xFFFFFFFFull);
    return VisBufferSample{high32, (low32 >> 7u) & kVisBufferMaxVisibleClusters,
                           static_cast<std::uint8_t>(low32 & kVisBufferMaxTriId)};
}

inline constexpr std::uint8_t kClusterVertexSeamLocked = 1u << 0u;

struct ClusterVertexQuantized {
    std::int32_t x_mm{0};
    std::int32_t y_mm{0};
    std::int32_t z_mm{0};
    float nx{0.0f};
    float ny{1.0f};
    float nz{0.0f};
    std::uint16_t mat_id{0};
    std::uint8_t ao_u8{255u};
    std::uint8_t flags{0u};
};

struct ClusterBounds {
    float center[3]{};
    float radius{0.0f};
    float aabb_min[3]{};
    float aabb_max[3]{};
    float cone_apex[3]{};
    float cone_axis[3]{};
    float cone_cutoff{1.0f};
};

struct ClusterNode {
    std::uint32_t cluster_id{0};
    std::uint32_t lod_level{0};
    std::uint32_t group_id{0xFFFFFFFFu};
    std::uint32_t vertex_offset{0};
    std::uint32_t vertex_count{0};
    std::uint32_t index_offset{0};
    std::uint32_t triangle_count{0};
    std::uint16_t mat_id{0};
    ClusterBounds bounds{};
    ClusterBounds self_cut_bounds{};
    ClusterBounds parent_cut_bounds{};
    float self_error_m{0.0f};
    float parent_error_m{1e30f};
    std::vector<std::uint32_t> child_cluster_ids;
    std::vector<std::uint32_t> parent_cluster_ids;
};

struct ClusterGroup {
    std::uint32_t group_id{0};
    std::uint32_t lod_level{0}; // Level of child_cluster_ids (parents sit at lod_level + 1)
    std::uint16_t mat_id{0};
    ClusterBounds group_bounds{};
    float group_error_m{0.0f};
    std::vector<std::uint32_t> child_cluster_ids;
    std::vector<std::uint32_t> parent_cluster_ids;
};

struct ClusterDagBuildOptions {
    float seam_boundary_m{32.768f};
    float seam_eps_m{0.05f};
    std::uint32_t target_group_size{6u}; // Partition target ~6 clusters => 4..8 sibling groups (§7.3 #1)
    std::uint32_t max_lod_levels{8u};
    bool lock_chunk_seams{true};
};

struct ClusterDag {
    ChunkCoord3D origin_coord{};
    std::vector<ClusterVertexQuantized> vertices;
    std::vector<std::uint8_t> local_indices; // Packed meshlet local triangle indices [3 * triangle_count]
    std::vector<std::uint32_t> meshlet_vertices;
    std::vector<ClusterNode> clusters;
    std::vector<ClusterGroup> groups;
    std::uint32_t max_lod_level{0};
    std::uint32_t leaf_cluster_count{0};
    std::uint32_t root_cluster_count{0};
    Blake3Hash dag_hash{};
};

struct DagCutView {
    double cam_x{0.0};
    double cam_y{0.0};
    double cam_z{0.0};
    double proj_scale_px{900.0}; // 0.5 * viewport_height / tan(fov_y / 2)
    float threshold_px{kDagErrorThresholdPxA1};
    bool enable_backface_cull{false};
};

struct DagCutResult {
    std::vector<std::uint32_t> visible_cluster_ids;
    std::uint32_t total_triangles{0};
    std::uint32_t backface_culled_count{0};
    std::uint32_t min_lod_selected{0};
    std::uint32_t max_lod_selected{0};
};

struct DagCutVerification {
    bool ok{true};
    std::uint32_t uncovered_leaves{0};
    std::uint32_t overlapping_leaves{0};
    std::uint32_t monotonicity_violations{0};
    std::uint32_t limit_violations{0};
};

// Build hierarchical Cluster DAG from SurfaceNetMesh using Ring-1 meshoptimizer (§7.3)
[[nodiscard]] ClusterDag build_cluster_dag(const SurfaceNetMesh& mesh, const ClusterDagBuildOptions& opts = {});

// Merge adjacent chunk Cluster DAGs into a Region-scale macro Cluster DAG unlocking interior inter-chunk seams (§7.3)
[[nodiscard]] ClusterDag merge_chunk_dags_to_region_dag(std::span<const ClusterDag> chunk_dags,
                                                        const ClusterDagBuildOptions& opts = {});

// Select unique crack-free LOD cut for view & pixel threshold (§7.3 #2)
[[nodiscard]] DagCutResult select_cluster_dag_cut(const ClusterDag& dag, const DagCutView& view);

// Verify error monotonicity, cluster limits (<= 64 verts / <= 124 tris), and exact 1x leaf coverage
[[nodiscard]] DagCutVerification verify_cluster_dag_cut(const ClusterDag& dag, const DagCutResult& cut);

// Compute deterministic BLAKE3-256 hash of canonical Cluster DAG structure
[[nodiscard]] Blake3Hash compute_cluster_dag_hash(const ClusterDag& dag);

} // namespace islwe::geometry
