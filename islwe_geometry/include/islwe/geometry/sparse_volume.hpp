#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace islwe::geometry {

inline constexpr int kBricksPerChunkAxis = 16; // 16 * 2048 mm = 32768 mm
inline constexpr int kVoxelsPerBrickAxis = 16; // 16 * 128 mm = 2048 mm
inline constexpr std::size_t kBricksPerChunk = 16u * 16u * 16u;
inline constexpr std::size_t kVoxelsPerBrick = 16u * 16u * 16u;

enum class BrickTag : std::uint8_t {
    HomogeneousSolid = 0,
    HomogeneousVoid = 1,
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

    SparseChunkVolume();

    // Unmodified bricks consume zero heap allocation beyond tag + pointer slot
    [[nodiscard]] BrickTag brick_tag(int bx, int by, int bz) const noexcept;
    [[nodiscard]] std::size_t materialized_brick_count() const noexcept { return materialized_count_; }

    // Appends delta and materializes only touched 2048 mm bricks
    void apply_edit(const SdfEditDelta& delta, const ProceduralEvalFn& base_eval);

    // Samples SDF with brick overrides (returns procedural_d_mm untouched for ProceduralImplicit bricks)
    [[nodiscard]] std::int64_t sample_mm(Vec3Mm local_mm, std::int64_t procedural_d_mm,
                                         std::uint16_t* mat_id_out = nullptr) const noexcept;

    [[nodiscard]] const std::vector<SdfEditDelta>& edit_log() const noexcept { return edit_log_; }
    [[nodiscard]] std::shared_ptr<SparseChunkVolume> clone() const;
    void clear();

private:
    static constexpr std::size_t brick_index(int bx, int by, int bz) noexcept {
        return static_cast<std::size_t>(bz * 256 + by * 16 + bx);
    }
    static constexpr std::size_t voxel_index(int vx, int vy, int vz) noexcept {
        return static_cast<std::size_t>(vz * 256 + vy * 16 + vx);
    }

    std::array<BrickTag, kBricksPerChunk> tags_{};
    std::array<std::unique_ptr<VoxelBrick>, kBricksPerChunk> bricks_{};
    std::size_t materialized_count_{0};
    std::vector<SdfEditDelta> edit_log_;
};

} // namespace islwe::geometry
