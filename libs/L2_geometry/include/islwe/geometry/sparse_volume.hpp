#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/job_system.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace islwe::geometry {

using islwe::kBricksPerChunkAxis;              // 16 * 2048 mm = 32768 mm
inline constexpr int kVoxelsPerBrickAxis = 16; // 16 * 128 mm = 2048 mm
inline constexpr std::size_t kBricksPerChunk = 16u * 16u * 16u;
inline constexpr std::size_t kVoxelsPerBrick = 16u * 16u * 16u;
inline constexpr std::size_t kMaxDeltaChainLength = 64u;     // §7.1 #2 compact edit chain once length > 64
inline constexpr std::int64_t kBrickHalfDiagCeilMm = 1774LL; // ceil((sqrt(3)/2) * 2048 mm)

enum class BrickTag : std::uint8_t {
    HomogeneousSolid = 0,
    ConstantSolid = 0,
    HomogeneousVoid = 1,
    ConstantVoid = 1,
    ProceduralImplicit = 2,
    Materialized = 3,
};

struct VoxelBrick {
    std::array<std::int16_t, kVoxelsPerBrick> dist_mm{};
    std::array<std::uint16_t, kVoxelsPerBrick> mat_id{};
};

enum class SdfEditKind : std::uint8_t {
    CarveSphere = 0,
    CarveBox = 1,
    DepositTalus = 2,
    PlaceMasonry = 3,
    ChalkBlaze = 4,
};

struct SdfEditDelta {
    SdfEditKind kind{SdfEditKind::CarveSphere};
    Vec3Mm local_center_mm{}; // Relative to chunk origin [0, 32768)^3
    Vec3Mm half_extents_mm{};
    std::int32_t radius_mm{512};
    std::uint16_t mat_id{0};
    std::uint32_t flags{0};
    std::int64_t tick{0};
};

// Sparse Volumetric Page Table (16x16x16 bricks of 16^3 128mm voxels) (§7.1)
class SparseChunkVolume {
public:
    using ProceduralEvalFn = std::function<std::int64_t(Vec3Mm local_mm)>;
    using BrickIntervalFn = std::function<std::pair<std::int64_t, std::int64_t>(const AabbMm& brick_bounds_mm)>;

    SparseChunkVolume();

    // Unmodified bricks consume zero heap allocation beyond tag + pointer slot
    [[nodiscard]] BrickTag brick_tag(int bx, int by, int bz) const noexcept;
    [[nodiscard]] std::size_t materialized_brick_count() const noexcept { return materialized_count_; }
    [[nodiscard]] std::size_t certified_solid_brick_count() const noexcept;
    [[nodiscard]] std::size_t certified_void_brick_count() const noexcept;
    [[nodiscard]] std::size_t procedural_brick_count() const noexcept;
    [[nodiscard]] std::uint32_t compaction_count() const noexcept { return compaction_count_; }
    [[nodiscard]] std::size_t compacted_edit_count() const noexcept { return compacted_edit_count_; }
    [[nodiscard]] std::size_t active_delta_chain_length() const noexcept { return edit_log_.size(); }

    // Certify untouched bricks using Lipschitz center bound |D_c| > L * (sqrt(3)/2 * 2048 mm) (§7.1 #2)
    void certify_bricks(const ProceduralEvalFn& base_eval, std::int64_t lipschitz_q16 = 65536LL);
    // Certify untouched bricks using conservative interval bounds [d_min, d_max] over each brick AABB
    void certify_bricks_interval(const BrickIntervalFn& interval_fn);
    // Hierarchical 8192 mm -> 4096 mm -> 2048 mm interval certification for callbacks honoring arbitrary AabbMm bounds
    void certify_bricks_interval_hierarchical(const BrickIntervalFn& interval_fn);
    [[nodiscard]] bool is_brick_certified_constant(Vec3Mm local_mm,
                                                   std::int64_t* certified_dist_mm = nullptr) const noexcept;

    // Appends delta and materializes only touched 2048 mm bricks; compacts chain when length > 64 (§7.1 #2).
    // With `jobs`, several threads call base_eval at once.
    void apply_edit(const SdfEditDelta& delta, const ProceduralEvalFn& base_eval, JobSystem* jobs = nullptr);
    void compact_delta_chain();

    // Samples SDF with brick overrides (returns procedural_d_mm untouched for ProceduralImplicit bricks)
    [[nodiscard]] std::int64_t sample_mm(Vec3Mm local_mm, std::int64_t procedural_d_mm,
                                         std::uint16_t* mat_id_out = nullptr) const noexcept;

    // Fast pre-check before evaluating procedural SDF: returns true iff this voxel's distance is fully determined
    // by a materialized or edit-touched brick override (so procedural evaluation can be skipped bit-identically).
    [[nodiscard]] inline bool try_sample_override_mm(Vec3Mm local_mm, std::int64_t& out_d_mm,
                                                     std::uint16_t* mat_id_out = nullptr) const noexcept {
        if (local_mm.x < 0 || local_mm.x >= kChunkExtentMm || local_mm.y < 0 || local_mm.y >= kChunkExtentMm ||
            local_mm.z < 0 || local_mm.z >= kChunkExtentMm) {
            return false;
        }
        static_assert(kChunkExtentMm == 32768 && kBricksPerChunkAxis == 16 && kVoxelsPerBrickAxis == 16);
        const int bx = static_cast<int>(local_mm.x >> 11);
        const int by = static_cast<int>(local_mm.y >> 11);
        const int bz = static_cast<int>(local_mm.z >> 11);
        const std::size_t bi = brick_index(bx, by, bz);
        switch (tags_[bi]) {
        case BrickTag::ProceduralImplicit:
            return false;
        case BrickTag::HomogeneousSolid:
            if (edit_touched_[bi] == 0u) return false;
            out_d_mm = -16'384LL;
            return true;
        case BrickTag::HomogeneousVoid:
            if (edit_touched_[bi] == 0u) return false;
            out_d_mm = 16'384LL;
            return true;
        case BrickTag::Materialized: {
            const int vx = static_cast<int>((local_mm.x & 2047LL) >> 7);
            const int vy = static_cast<int>((local_mm.y & 2047LL) >> 7);
            const int vz = static_cast<int>((local_mm.z & 2047LL) >> 7);
            const std::size_t vi = voxel_index(vx, vy, vz);
            if (mat_id_out) {
                const std::uint16_t m = bricks_[bi]->mat_id[vi];
                if (m == 0u) return false;
                *mat_id_out = m;
            }
            out_d_mm = static_cast<std::int64_t>(bricks_[bi]->dist_mm[vi]);
            return true;
        }
        }
        return false;
    }

    // Whether edits say the same about the ground of a brick in both volumes, or nothing in both
    [[nodiscard]] bool same_edited_ground(const SparseChunkVolume& other, int bx, int by, int bz) const noexcept;

    [[nodiscard]] const std::vector<SdfEditDelta>& edit_log() const noexcept { return edit_log_; }
    [[nodiscard]] std::shared_ptr<SparseChunkVolume> clone() const;
    // All of it in a form that compresses well (one byte or two for a voxel, most of them near 0), and back again
    [[nodiscard]] std::vector<std::uint8_t> pack() const;
    [[nodiscard]] static std::shared_ptr<SparseChunkVolume> unpack(std::span<const std::uint8_t> packed);
    [[nodiscard]] std::vector<std::uint8_t> serialize_compacted_bricks(ChunkCoord3D chunk) const;
    [[nodiscard]] static Result<std::pair<ChunkCoord3D, std::shared_ptr<SparseChunkVolume>>>
    deserialize_compacted_bricks(std::span<const std::uint8_t> bytes);
    [[nodiscard]] Blake3Hash compute_compacted_hash() const;
    void clear();

private:
    static constexpr std::size_t brick_index(int bx, int by, int bz) noexcept {
        return static_cast<std::size_t>(bz * 256 + by * 16 + bx);
    }
    static constexpr std::size_t voxel_index(int vx, int vy, int vz) noexcept {
        return static_cast<std::size_t>(vz * 256 + vy * 16 + vx);
    }
    void try_collapse_brick(std::size_t bi) noexcept;

    std::array<BrickTag, kBricksPerChunk> tags_{};
    std::array<std::uint8_t, kBricksPerChunk> edit_touched_{};
    std::array<std::unique_ptr<VoxelBrick>, kBricksPerChunk> bricks_{};
    std::size_t materialized_count_{0};
    std::uint32_t compaction_count_{0};
    std::size_t compacted_edit_count_{0};
    std::vector<SdfEditDelta> edit_log_;
    // What compute_compacted_hash made the last time, as long as no edit has come since
    mutable std::mutex hash_mutex_;
    mutable std::optional<Blake3Hash> compacted_hash_;
};

} // namespace islwe::geometry
