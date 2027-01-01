#include "infinite_world_geom_helpers.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

// What a measuring walk asks about the picture. Nothing here changes the world or what is drawn.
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

} // namespace islwe::runtime
