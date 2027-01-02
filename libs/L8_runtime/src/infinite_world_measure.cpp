#include "infinite_world_geom_helpers.hpp"
#include "infinite_world_internal.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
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
        append_npc_explorer(verts, indices, 0.0f, subtype, lamp.verts, lamp.indices, hammer.verts, hammer.indices);
    } else if (kind == InteractiveKind::HostilePredator) {
        if (subtype == 0u) {
            append_echo_stalker(verts, indices, 0.0f, 0.0f);
        } else {
            append_abyssal_lurker(verts, indices, 0.0f, 0.0f);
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

namespace {

void add_shine(std::vector<LightSource>& out, const Shine& shine, Vec3Mm at) {
    out.push_back({shine, {at.x, at.y + std::llround(static_cast<double>(shine.up_m) * 1000.0), at.z}});
}

void add_lights_of_plan(std::vector<LightSource>& out, const ChunkPlan& plan) {
    for (const auto& l : plan.lights)
        out.push_back({shine_of_place(l), chunk_local_f_to_mm(plan.coord, l.lx, l.ly, l.lz)});
}

} // namespace

std::optional<LightSource> light_of_sparks(const std::vector<SparkBurstParticle>& sparks) {
    const auto most = std::ranges::max_element(sparks, {}, &SparkBurstParticle::glow);
    if (most == sparks.end()) return std::nullopt;
    const float over = std::max({most->r, most->g, most->b}) * most->glow() - 1.05f; // Less does not shine.
    if (over <= 0.0f) return std::nullopt;
    LightSource light{kShineOfSparks, most->pos_mm};
    light.shine.candela *= most->glow();
    return light;
}

std::vector<LightSource> InfiniteWorldStreamer::planned_lights(ChunkCoord3D c) {
    std::vector<LightSource> out;
    add_lights_of_plan(out, *ensure_plan(c.x, c.y, c.z));
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        std::erase_if(population().things, [c](const auto& thing) { return thing.home_chunk == c; });
    }
    for (const auto& e : planned_inhabitants(c))
        if (const auto shine = shine_of(e.kind, e.subtype); shine && e.active) add_shine(out, *shine, e.pos_mm);
    std::lock_guard<std::mutex> lk(cache_mtx_);
    for (const auto& thing : population().things)
        if (thing.home_chunk == c && thing.lit && thing.kind == PhysicsPropKind::HangingLantern)
            add_shine(out, kShineOfLantern, thing.body.pos_mm);
    return out;
}

std::vector<LightSource> InfiniteWorldStreamer::light_sources() const {
    std::vector<LightSource> out;
    std::lock_guard<std::mutex> lk(cache_mtx_);
    for (const auto& [c, cached] : plans_)
        if (cached.plan && std::max({std::llabs(c.x - origin_chunk_.x), std::llabs(c.y - origin_chunk_.y),
                                     std::llabs(c.z - origin_chunk_.z)}) <= 3)
            add_lights_of_plan(out, *cached.plan);
    for (const auto& e : population().inhabitants)
        if (const auto shine = shine_of(e.kind, e.subtype); shine && e.active && is_to_be_seen(e.level, true))
            add_shine(out, *shine, e.pos_mm);
    for (const auto& thing : population().things)
        if (thing.active && thing.lit && thing.kind == PhysicsPropKind::HangingLantern &&
            is_to_be_seen(thing.level, true))
            add_shine(out, kShineOfLantern, thing.body.pos_mm);
    for (const auto& thrown : projectiles_)
        if (thrown.is_flare) add_shine(out, kShineOfFlare, thrown.pos_mm);
    if (const auto sparks = light_of_sparks(spark_particles_)) out.push_back(*sparks);
    if (has_breadcrumb_)
        add_shine(out, beacon_active_ ? kShineOfBeacon : kShineOfWaystone,
                  {breadcrumb_mm_.x, breadcrumb_mm_.y - 300, breadcrumb_mm_.z});
    return out;
}

} // namespace islwe::runtime
