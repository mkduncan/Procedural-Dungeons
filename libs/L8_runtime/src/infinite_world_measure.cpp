#include "infinite_world_geom_helpers.hpp"
#include "infinite_world_internal.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

// What a measuring walk asks about the picture, and a census about the rock. Only put_mesh() changes what is drawn.
namespace islwe::runtime {

using namespace detail;

MeshPresence InfiniteWorldStreamer::mesh_presence(ChunkCoord3D c) const {
    MeshPresence out;
    std::lock_guard<std::mutex> lk(cache_mtx_);
    for (std::uint8_t lod = 0; lod < 3u; ++lod) {
        const auto bit = static_cast<std::uint8_t>(1u << lod);
        if (meshes_.count(MeshKey{c, lod}) > 0u) out.resident |= bit;
        if (in_flight_.count(MeshKey{c, lod}) > 0u) out.in_work |= bit;
    }
    return out;
}

std::shared_ptr<const ChunkMeshEntry> InfiniteWorldStreamer::resident_mesh(ChunkCoord3D c, std::uint8_t lod) const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    const auto it = meshes_.find(MeshKey{c, lod});
    return it == meshes_.end() ? nullptr : it->second;
}

void InfiniteWorldStreamer::put_mesh(std::shared_ptr<ChunkMeshEntry> mesh) {
    const MeshKey key{mesh->coord, mesh->lod};
    std::lock_guard<std::mutex> lk(cache_mtx_);
    meshes_[key] = std::move(mesh);
}

std::vector<world::RubbleHeap> InfiniteWorldStreamer::snapshot_rubble_heaps() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return population().heaps;
}

std::vector<render::GpuPresentationVertex> InfiniteWorldStreamer::body_at_rest(InteractiveKind kind,
                                                                               std::uint8_t subtype) {
    init_subject_templates();
    std::vector<render::GpuPresentationVertex> verts;
    std::vector<std::uint32_t> indices;
    if (kind == InteractiveKind::NpcExplorer) {
        const auto& lamp = subject_templates_[kTplSafetyLamp];
        const auto& hammer = subject_templates_[kTplSurveyHammer];
        append_npc_explorer(verts, indices, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, subtype, lamp.verts, lamp.indices,
                            hammer.verts, hammer.indices);
    } else if (kind == InteractiveKind::HostilePredator) {
        if (subtype == 0u) {
            append_echo_stalker(verts, indices, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
        } else {
            append_abyssal_lurker(verts, indices, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
        }
    } else if (kind == InteractiveKind::FaunaCreature) {
        static constexpr std::array<std::size_t, 6> kTemplates = {
            kTplBlindCavefish, kTplCaveSalamander, kTplCaveIsopod, kTplCaveCricket, kTplCaveBat, kTplSnareGlowworm};
        const auto& tpl = subject_templates_[kTemplates[std::min<std::size_t>(subtype, 5u)]];
        append_transformed_template(verts, indices, tpl.verts, tpl.indices, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f);
    }
    return verts;
}

RockCells InfiniteWorldStreamer::rock_cells(ChunkCoord3D c) {
    ScopedDeterministicFp fp;
    constexpr std::int64_t kCellMm = kChunkExtentMm / RockCells::kAcross, kCellUpMm = kChunkExtentMm / RockCells::kUp;
    const Vec3Mm low{c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
    const AabbMm domain{low, {low.x + kChunkExtentMm, low.y + kChunkExtentMm, low.z + kChunkExtentMm}};
    const auto plans = gather_neighbors_3x3x3_for_domain(c.x, c.y, c.z, &domain, true);
    ChunkEvalAccelerator accel;
    accel.build(world_key_, macro_shift_, plans, domain);
    ReliefAxisMemo memo;
    RockCells rock;
    rock.open_m.resize(std::size_t{RockCells::kAcross} * RockCells::kAcross * RockCells::kUp);
    for (std::int64_t z = 0; z < RockCells::kAcross; ++z)
        for (std::int64_t x = 0; x < RockCells::kAcross; ++x)
            for (std::int64_t y = 0; y < RockCells::kUp; ++y) {
                const Vec3Mm middle{low.x + x * kCellMm + kCellMm / 2, low.y + y * kCellUpMm + kCellUpMm / 2,
                                    low.z + z * kCellMm + kCellMm / 2};
                rock.open_m[static_cast<std::size_t>((y * RockCells::kAcross + z) * RockCells::kAcross + x)] =
                    static_cast<float>(accel.eval_mm_d_ray(middle, &memo) * 0.001);
            }
    if (const auto& plan = plans[13]; plan && plan->has_water) rock.water_ly_m = plan->water_ly;
    return rock;
}

std::vector<WorldInteractiveEntity> InfiniteWorldStreamer::planned_inhabitants(ChunkCoord3D c) {
    auto plan = ensure_plan(c.x, c.y, c.z);
    std::lock_guard<std::mutex> lk(cache_mtx_);
    origin_chunk_ = c;
    spawned_entity_chunks_.erase(c);
    auto& all = population().inhabitants;
    const auto lives_there = [c](const WorldInteractiveEntity& e) { return e.home_chunk == c; };
    std::erase_if(all, lives_there);
    spawn_chunk_entities_locked(plan);
    std::vector<WorldInteractiveEntity> there;
    std::ranges::copy_if(all, std::back_inserter(there), lives_there);
    return there;
}

} // namespace islwe::runtime
