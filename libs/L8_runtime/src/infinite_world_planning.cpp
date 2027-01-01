#include "infinite_world_internal.hpp"
#include "infinite_world_places.hpp"
#include "infinite_world_roofs.hpp"
#include "islwe/math/predicates.hpp"
#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/text/text_shaper.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace islwe::runtime {

using namespace detail;

const char* chunk_archetype_name(ChunkArchetype a) noexcept {
    switch (a) {
    case ChunkArchetype::NaturalCavern:
        return "NaturalCavern";
    case ChunkArchetype::AncientDungeon:
        return "AncientDungeon";
    case ChunkArchetype::DelverMine:
        return "DelverMine";
    case ChunkArchetype::CrystalRift:
        return "CrystalRift";
    case ChunkArchetype::SeleniteGeode:
        return "SeleniteGeode";
    case ChunkArchetype::FloodedGrotto:
        return "FloodedGrotto";
    case ChunkArchetype::LavaTubeGallery:
        return "LavaTubeGallery";
    case ChunkArchetype::AbyssalVentChamber:
        return "AbyssalVentChamber";
    case ChunkArchetype::SubterraneanSettlement:
        return "SubterraneanSettlement";
    }
    return "NaturalCavern";
}

std::string_view chunk_archetype_l10n_key(ChunkArchetype a) noexcept {
    switch (a) {
    case ChunkArchetype::NaturalCavern:
        return "archetype.natural_cavern";
    case ChunkArchetype::AncientDungeon:
        return "archetype.ancient_dungeon";
    case ChunkArchetype::DelverMine:
        return "archetype.delver_mine";
    case ChunkArchetype::CrystalRift:
        return "archetype.crystal_rift";
    case ChunkArchetype::SeleniteGeode:
        return "archetype.selenite_geode";
    case ChunkArchetype::FloodedGrotto:
        return "archetype.flooded_grotto";
    case ChunkArchetype::LavaTubeGallery:
        return "archetype.lava_tube_gallery";
    case ChunkArchetype::AbyssalVentChamber:
        return "archetype.abyssal_vent_chamber";
    case ChunkArchetype::SubterraneanSettlement:
        return "archetype.subterranean_settlement";
    }
    return "archetype.natural_cavern";
}

std::string_view chunk_archetype_display_name(ChunkArchetype a, std::string_view locale) noexcept {
    return text::localize_string(locale, chunk_archetype_l10n_key(a));
}

InfiniteWorldStreamer::InfiniteWorldStreamer(const WorldSource& source, std::uint32_t worker_threads,
                                             std::size_t max_cached_meshes, std::size_t max_cached_plans)
    : source_(source), world_key_(derive_world_key(source.seed)), jobs_(worker_threads, true),
      director_(max_cached_meshes, max_cached_plans), max_cached_meshes_(max_cached_meshes),
      max_cached_plans_(max_cached_plans) {
    geo_ctx_.world_key = world_key_;
}

InfiniteWorldStreamer::~InfiniteWorldStreamer() {
    forget_walk_tiles();
    {
        std::lock_guard<std::mutex> lk(walk_mtx_);
        walk_stop_ = true;
    }
    walk_cv_.notify_all();
    for (WalkLane& lane : walk_lanes_)
        if (lane.worker.joinable()) lane.worker.join();
    if (cancel_token_) cancel_token_->request_stop();
    jobs_.wait_idle();
}

void InfiniteWorldStreamer::init_subject_templates() {
    std::call_once(subject_tpl_once_, [this]() {
        using TemplateArray = std::array<SubjectGpuTemplate, 27>;
        struct CachedTemplates {
            std::array<std::uint8_t, 32> key{};
            std::shared_ptr<const TemplateArray> templates;
        };
        static std::mutex g_tpl_cache_mtx;
        static std::vector<CachedTemplates> g_tpl_cache;

        std::shared_ptr<const TemplateArray> found;
        {
            std::lock_guard<std::mutex> lk(g_tpl_cache_mtx);
            for (const auto& entry : g_tpl_cache) {
                if (entry.key == world_key_) {
                    found = entry.templates;
                    break;
                }
            }
        }
        if (found) {
            subject_templates_.ptr = std::move(found);
            return;
        }

        auto built = std::make_shared<TemplateArray>();
        const auto& catalog = media::geometry::canonical_subject_recipes();
        const std::size_t n = std::min<std::size_t>(catalog.size(), built->size());
        auto build_one_recipe = [&](std::size_t ri) {
            const auto& r = catalog[ri];
            SubjectGpuTemplate out{};
            const auto res = media::geometry::compile_subject_mesh(world_key_, r.family, r.subject_id, 0u);
            if (!res) return;

            out.indices = res->indices;
            out.material_class = static_cast<std::uint8_t>(res->default_material_class);
            // Map real LSCM+Skyline UVs [0, 1]^2 into the 4x4 13-class synthesized PBR texture atlas (AP6-D28, 5.2-R2c)
            const std::uint8_t mc = static_cast<std::uint8_t>(out.material_class % 12u);
            const std::uint8_t col_idx = static_cast<std::uint8_t>(mc % 4u);
            const std::uint8_t row_idx = static_cast<std::uint8_t>(mc / 4u);
            const float tile_col = static_cast<float>(col_idx);
            const float tile_row = static_cast<float>(row_idx);

            out.verts.reserve(res->vertices.size());
            out.bone_idx.reserve(res->vertices.size());
            out.bone_w.reserve(res->vertices.size());
            for (const auto& v : res->vertices) {
                const float em = 1.0f + v.emissive * 1.4f;
                const float u01 = std::clamp(static_cast<float>(v.u_q16) / 65536.0f, 0.0f, 1.0f);
                const float v01 = std::clamp(static_cast<float>(v.v_q16) / 65536.0f, 0.0f, 1.0f);
                const float atlas_u = (tile_col + 0.02f + 0.96f * u01) * 0.25f;
                const float atlas_v = (tile_row + 0.02f + 0.96f * v01) * 0.25f;
                out.verts.push_back(render::GpuPresentationVertex{
                    static_cast<float>(v.p.x) * 0.001f, static_cast<float>(v.p.y) * 0.001f,
                    static_cast<float>(v.p.z) * 0.001f, static_cast<float>(v.nx_q16) / 65536.0f,
                    static_cast<float>(v.ny_q16) / 65536.0f, static_cast<float>(v.nz_q16) / 65536.0f, atlas_u, atlas_v,
                    v.r * em, v.g * em, v.b * em, 0.35f});
                out.bone_idx.push_back(v.bone_idx);
                out.bone_w.push_back(
                    {static_cast<float>(v.bone_w_u16[0]) / 65535.0f, static_cast<float>(v.bone_w_u16[1]) / 65535.0f,
                     static_cast<float>(v.bone_w_u16[2]) / 65535.0f, static_cast<float>(v.bone_w_u16[3]) / 65535.0f});
            }
            for (const auto& anc : res->anchors) {
                out.anchors_m[anc.name] = {static_cast<float>(anc.pos_mm.x) * 0.001f,
                                           static_cast<float>(anc.pos_mm.y) * 0.001f,
                                           static_cast<float>(anc.pos_mm.z) * 0.001f};
            }
            // Compute semantic bone pivots for live 4-bone linear-blend skinning (AP6-D30)
            if (ri == kTplCaveBat) {
                out.bone_pivots_m = {
                    {{0.0f, 0.03f, 0.0f}, {-0.07f, 0.03f, 0.0f}, {0.07f, 0.03f, 0.0f}, {0.0f, 0.02f, -0.08f}}};
            } else if (ri == kTplXpbdBanner) {
                out.bone_pivots_m = {
                    {{0.0f, 1.85f, 0.0f}, {0.0f, 1.30f, 0.0f}, {0.0f, 0.72f, 0.0f}, {0.0f, 0.16f, 0.0f}}};
            } else if (ri == kTplBlindCavefish || ri == kTplCaveSalamander) {
                out.bone_pivots_m = {
                    {{0.0f, 0.06f, 0.08f}, {0.0f, 0.06f, 0.0f}, {0.0f, 0.06f, -0.10f}, {0.0f, 0.06f, -0.22f}}};
            } else {
                out.bone_pivots_m = {
                    {{0.0f, 0.0f, 0.0f}, {0.0f, 0.25f, 0.0f}, {0.0f, 0.50f, 0.0f}, {0.0f, 0.75f, 0.0f}}};
            }
            (*built)[ri] = std::move(out);
        };
        if (!detail::g_in_async_job_dispatch && jobs_.worker_count() > 1u && n > 1u) {
            jobs_.parallel_for_deterministic(n, build_one_recipe);
        } else {
            for (std::size_t ri = 0; ri < n; ++ri) {
                build_one_recipe(ri);
            }
        }

        subject_templates_.ptr = built;
        {
            std::lock_guard<std::mutex> lk(g_tpl_cache_mtx);
            bool present = false;
            for (const auto& entry : g_tpl_cache) {
                if (entry.key == world_key_) {
                    present = true;
                    break;
                }
            }
            if (!present) {
                if (g_tpl_cache.size() >= 8u) g_tpl_cache.erase(g_tpl_cache.begin());
                g_tpl_cache.push_back(CachedTemplates{world_key_, std::move(built)});
            }
        }
    });
}

std::array<std::uint32_t, 27> InfiniteWorldStreamer::snapshot_template_instance_counts() const noexcept {
    std::array<std::uint32_t, 27> counts{};
    for (std::size_t i = 0; i < 27u; ++i) {
        counts[i] = template_inst_counts_[i].load(std::memory_order_relaxed);
    }
    return counts;
}

void InfiniteWorldStreamer::reset_template_instance_counts() noexcept {
    for (auto& c : template_inst_counts_)
        c.store(0u, std::memory_order_relaxed);
    last_scene_template_mask_ = 0u;
}

std::uint8_t select_active_ambience_mask(const ChunkPlan& plan, const LocalEnvironmentSample& env) noexcept {
    std::uint8_t mask = 0u;
    // Bit 1: Airflow — always active across subterranean drafts
    mask |= static_cast<std::uint8_t>(1u << 1u);
    // Bit 0: Hydrology — standing water, rivers, drips, or waterfalls
    if (plan.has_water || plan.hydro.has_river_channel || env.near_waterfall ||
        plan.archetype == ChunkArchetype::FloodedGrotto) {
        mask |= static_cast<std::uint8_t>(1u << 0u);
    }
    // Bit 2: Ecology — caverns with living troglomorphic fauna / glow-flora
    if (plan.archetype == ChunkArchetype::NaturalCavern || plan.archetype == ChunkArchetype::FloodedGrotto ||
        plan.archetype == ChunkArchetype::CrystalRift || plan.archetype == ChunkArchetype::SeleniteGeode ||
        !plan.mycelial_webs.empty()) {
        mask |= static_cast<std::uint8_t>(1u << 2u);
    }
    // Bit 3: Settlement — inhabited holds & ancient sanctuaries
    if (plan.archetype == ChunkArchetype::SubterraneanSettlement || plan.archetype == ChunkArchetype::AncientDungeon) {
        mask |= static_cast<std::uint8_t>(1u << 3u);
    }
    // Bit 4: Machinery — delver mines (hoists/minecarts) & settlement waterwheel/trip-hammer forge
    if (plan.archetype == ChunkArchetype::DelverMine ||
        (plan.archetype == ChunkArchetype::SubterraneanSettlement && plan.settlement_district_role == 0u)) {
        mask |= static_cast<std::uint8_t>(1u << 4u);
    }
    // Bit 5: Fire — braziers, coal forges, lava tubes & thermal vents
    if (env.radiant_heat_kw > 0.35f || plan.archetype == ChunkArchetype::LavaTubeGallery ||
        plan.archetype == ChunkArchetype::AbyssalVentChamber ||
        plan.archetype == ChunkArchetype::SubterraneanSettlement) {
        mask |= static_cast<std::uint8_t>(1u << 5u);
    }
    // Bit 6: Geology — deep overburden, faulted stress zones, or low roof SF
    if (env.safety_factor < 1.95f || plan.coord.y < 0 || plan.geo.fault.in_damage_zone ||
        plan.archetype == ChunkArchetype::CrystalRift || plan.archetype == ChunkArchetype::DelverMine) {
        mask |= static_cast<std::uint8_t>(1u << 6u);
    }
    return mask;
}

StalactiteDripAudioSpec compute_stalactite_drip_audio(const world::World& w, ChunkCoord3D chunk, const ChunkPlan* plan,
                                                      std::uint32_t ordinal, float u01_jitter,
                                                      std::int32_t fallback_drip_tips) noexcept {
    StalactiteDripAudioSpec spec{};
    float rate_hz = 0.0f;
    if (const auto it = w.Psi.chunks.find(chunk); it != w.Psi.chunks.end()) {
        rate_hz = it->second.last_drip_rate_hz;
    }
    if (rate_hz <= 0.0f && fallback_drip_tips > 0) {
        rate_hz = static_cast<float>(fallback_drip_tips) * 0.25f;
    }
    if (rate_hz <= 0.0f) {
        spec.next_interval_s = 1.5f;
        return spec;
    }
    const float u = std::clamp(u01_jitter, 0.0f, 1.0f);
    spec.active = true;
    spec.rate_hz = rate_hz;
    const float mean_dt = std::clamp(1.0f / std::max(0.25f, rate_hz), 0.22f, 4.0f);
    spec.next_interval_s = mean_dt * (0.65f + 0.70f * u);
    spec.gain = std::clamp(0.16f + 0.08f * rate_hz + 0.08f * u, 0.16f, 0.42f);
    spec.bubble_clip_index = static_cast<std::size_t>(ordinal & 3u);
    if (plan != nullptr) {
        std::size_t tip_count = 0u;
        for (const auto& sp : plan->speleothems) {
            if (sp.kind == generation::speleogenesis::SpeleothemClass::Stalactite && sp.emits_drips) {
                ++tip_count;
            }
        }
        if (tip_count > 0u) {
            const std::size_t target = static_cast<std::size_t>(ordinal) % tip_count;
            std::size_t seen = 0u;
            for (const auto& sp : plan->speleothems) {
                if (sp.kind == generation::speleogenesis::SpeleothemClass::Stalactite && sp.emits_drips) {
                    if (seen == target) {
                        spec.has_tip_pos = true;
                        spec.tip_pos_mm = sp.tip_mm;
                        break;
                    }
                    ++seen;
                }
            }
        }
    }
    return spec;
}

std::int32_t InfiniteWorldStreamer::chunk_stalactite_drip_tips(ChunkCoord3D c) const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (const auto it = meshes_.find(MeshKey{c, 0u}); it != meshes_.end() && it->second != nullptr) {
        return it->second->stalactite_drip_tips;
    }
    return 0;
}

WorldPosition InfiniteWorldStreamer::chunk_world_position(std::int64_t cx, std::int64_t cy, std::int64_t cz) const {
    auto res = chunk_to_world_center(macro_shift_, ChunkCoord3D{cx, cy, cz});
    return res ? *res : WorldPosition{};
}

namespace {

struct GlobalRegionKey {
    WorldKey wk{};
    config::WorldGenerator generator{};
    std::int32_t geothermal_bias_mK_per_m{0};
    std::uint16_t karst_solubility_scale_u16{32'768u};
    std::uint16_t ore_richness_u16{32'768u};
    generation::speleogenesis::RegionCoord region{};
    std::uint32_t profile_id{2u};
    auto operator<=>(const GlobalRegionKey&) const noexcept = default;
};

struct CachedGlobalRegionEntry {
    std::shared_ptr<const generation::speleogenesis::RegionCaveNetwork> net;
    std::shared_ptr<const generation::speleogenesis::ConnectivityGraphView> gamma_g;
    std::size_t gamma_s_edges{0};
    std::size_t gamma_g_edges{0};
    std::size_t gamma_n_walk_edges{0};
};

struct GlobalRegionCache {
    std::mutex mtx;
    std::map<GlobalRegionKey, CachedGlobalRegionEntry> map;
    std::vector<GlobalRegionKey> lru;
};

struct GlobalDistrictKey {
    WorldKey wk{};
    config::WorldGenerator generator{};
    DistrictCoord3D district{};
    std::uint32_t profile_id{2u};
    auto operator<=>(const GlobalDistrictKey&) const noexcept = default;
};

struct GlobalDistrictCache {
    std::mutex mtx;
    std::map<GlobalDistrictKey, std::shared_ptr<const generation::speleogenesis::DistrictCaveNetwork>> map;
    std::vector<GlobalDistrictKey> lru;
};

} // namespace

std::shared_ptr<const generation::speleogenesis::RegionCaveNetwork>
InfiniteWorldStreamer::ensure_region_network(generation::speleogenesis::RegionCoord region,
                                             std::uint32_t vertical_profile_id) {
    std::size_t gs = 0, gg = 0, gn = 0;
    return ensure_region_network_with_counts(region, vertical_profile_id, gs, gg, gn);
}

std::shared_ptr<const generation::speleogenesis::RegionCaveNetwork>
InfiniteWorldStreamer::ensure_region_network_with_counts(generation::speleogenesis::RegionCoord region,
                                                         std::uint32_t vertical_profile_id,
                                                         std::size_t& gamma_s_edges_out, std::size_t& gamma_g_edges_out,
                                                         std::size_t& gamma_n_walk_edges_out) {
    static GlobalRegionCache g_reg_cache;

    const std::pair<generation::speleogenesis::RegionCoord, std::uint32_t> local_key{region, vertical_profile_id};
    const bool on_main = !detail::g_in_async_job_dispatch;
    {
        std::lock_guard<std::mutex> lk(region_net_mtx_);
        if (auto it = region_net_cache_.find(local_key); it != region_net_cache_.end()) {
            if (on_main) it->second.main_thread_visible = true;
            gamma_s_edges_out = it->second.gamma_s_edges;
            gamma_g_edges_out = it->second.gamma_g_edges;
            gamma_n_walk_edges_out = it->second.gamma_n_walk_edges;
            return it->second.net;
        }
    }

    const GlobalRegionKey gk{world_key_,
                             generator(),
                             geo_ctx_.geothermal_bias_mK_per_m,
                             geo_ctx_.karst_solubility_scale_u16,
                             geo_ctx_.ore_richness_u16,
                             region,
                             vertical_profile_id};
    CachedGlobalRegionEntry shared_entry{};
    {
        std::lock_guard<std::mutex> glk(g_reg_cache.mtx);
        if (auto git = g_reg_cache.map.find(gk); git != g_reg_cache.map.end()) {
            shared_entry = git->second;
        }
    }
    if (!shared_entry.net) {
        auto built = generation::speleogenesis::generate_regional_cave_network(geo_ctx_, region, vertical_profile_id);
        if (!built) return nullptr;
        CachedGlobalRegionEntry candidate{};
        candidate.gamma_s_edges = generation::speleogenesis::extract_semantic_graph_gamma_s(*built).edges.size();
        auto gg = std::make_shared<const generation::speleogenesis::ConnectivityGraphView>(
            generation::speleogenesis::extract_geometric_graph_gamma_g(*built));
        candidate.gamma_g_edges = gg->edges.size();
        candidate.gamma_g = std::move(gg);
        candidate.gamma_n_walk_edges = generation::speleogenesis::extract_nav_graph_gamma_n(
                                           *built, static_cast<std::uint16_t>(world::TraversalCapability::Walk))
                                           .edges.size();
        candidate.net = std::make_shared<const generation::speleogenesis::RegionCaveNetwork>(std::move(*built));
        std::shared_ptr<const generation::speleogenesis::RegionCaveNetwork> retired;
        {
            std::lock_guard<std::mutex> glk(g_reg_cache.mtx);
            if (auto git = g_reg_cache.map.find(gk); git != g_reg_cache.map.end()) {
                shared_entry = git->second;
            } else {
                shared_entry = std::move(candidate);
                g_reg_cache.map[gk] = shared_entry;
                g_reg_cache.lru.push_back(gk);
                if (g_reg_cache.lru.size() > 32u) {
                    const GlobalRegionKey vic = g_reg_cache.lru.front();
                    g_reg_cache.lru.erase(g_reg_cache.lru.begin());
                    if (auto vit = g_reg_cache.map.find(vic); vit != g_reg_cache.map.end()) {
                        retired = std::move(vit->second.net);
                        g_reg_cache.map.erase(vit);
                    }
                }
            }
        }
    }

    std::shared_ptr<const generation::speleogenesis::RegionCaveNetwork> local_retired;
    {
        std::lock_guard<std::mutex> lk(region_net_mtx_);
        auto [it, inserted] = region_net_cache_.emplace(
            local_key, CachedRegionEntry{shared_entry.net, shared_entry.gamma_g, shared_entry.gamma_s_edges,
                                         shared_entry.gamma_g_edges, shared_entry.gamma_n_walk_edges, on_main});
        if (!inserted && on_main) {
            it->second.main_thread_visible = true;
        }
        if (inserted) {
            region_net_lru_.push_back(local_key);
            if (region_net_lru_.size() > 16u) {
                const auto vic = region_net_lru_.front();
                region_net_lru_.erase(region_net_lru_.begin());
                if (auto vit = region_net_cache_.find(vic); vit != region_net_cache_.end()) {
                    local_retired = std::move(vit->second.net);
                    region_net_cache_.erase(vit);
                }
            }
        }
        gamma_s_edges_out = it->second.gamma_s_edges;
        gamma_g_edges_out = it->second.gamma_g_edges;
        gamma_n_walk_edges_out = it->second.gamma_n_walk_edges;
        return it->second.net;
    }
}

std::shared_ptr<const generation::speleogenesis::DistrictCaveNetwork>
InfiniteWorldStreamer::ensure_district_network(DistrictCoord3D district,
                                               const generation::speleogenesis::RegionCaveNetwork& region_net) {
    static GlobalDistrictCache g_dist_cache;

    const std::pair<DistrictCoord3D, std::uint32_t> key{district, region_net.profile_id};
    {
        std::lock_guard<std::mutex> lk(district_net_mtx_);
        if (auto it = district_net_cache_.find(key); it != district_net_cache_.end()) {
            return it->second;
        }
    }

    const GlobalDistrictKey gk{world_key_, generator(), district, region_net.profile_id};
    std::shared_ptr<const generation::speleogenesis::DistrictCaveNetwork> shared_net;
    {
        std::lock_guard<std::mutex> glk(g_dist_cache.mtx);
        if (auto git = g_dist_cache.map.find(gk); git != g_dist_cache.map.end()) {
            shared_net = git->second;
        }
    }
    if (!shared_net) {
        auto candidate = std::make_shared<const generation::speleogenesis::DistrictCaveNetwork>(
            generation::speleogenesis::synthesize_district_network(world_key_, region_net, district));
        std::shared_ptr<const generation::speleogenesis::DistrictCaveNetwork> global_retired;
        {
            std::lock_guard<std::mutex> glk(g_dist_cache.mtx);
            if (auto git = g_dist_cache.map.find(gk); git != g_dist_cache.map.end()) {
                shared_net = git->second;
            } else {
                shared_net = std::move(candidate);
                g_dist_cache.map[gk] = shared_net;
                g_dist_cache.lru.push_back(gk);
                if (g_dist_cache.lru.size() > 32u) {
                    const GlobalDistrictKey vic = g_dist_cache.lru.front();
                    g_dist_cache.lru.erase(g_dist_cache.lru.begin());
                    if (auto vit = g_dist_cache.map.find(vic); vit != g_dist_cache.map.end()) {
                        global_retired = std::move(vit->second);
                        g_dist_cache.map.erase(vit);
                    }
                }
            }
        }
    }

    std::shared_ptr<const generation::speleogenesis::DistrictCaveNetwork> retired;
    std::lock_guard<std::mutex> lk(district_net_mtx_);
    auto [it, inserted] = district_net_cache_.emplace(key, std::move(shared_net));
    if (inserted) {
        district_net_lru_.push_back(key);
        if (district_net_lru_.size() > 32u) {
            const auto vic = district_net_lru_.front();
            district_net_lru_.erase(district_net_lru_.begin());
            if (auto vit = district_net_cache_.find(vic); vit != district_net_cache_.end()) {
                retired = std::move(vit->second);
                district_net_cache_.erase(vit);
            }
        }
    }
    return it->second;
}

namespace {

[[nodiscard]] bool speleo_domain_intersects(const ChunkPlan& plan, const AabbMm* domain_mm) noexcept {
    if (domain_mm == nullptr) return true;
    const AabbMm& b = plan.speleothem_bounds_mm;
    if (b.min.x > b.max.x || b.min.y > b.max.y || b.min.z > b.max.z) return false;
    if (domain_mm->min.x > domain_mm->max.x || domain_mm->min.y > domain_mm->max.y ||
        domain_mm->min.z > domain_mm->max.z) {
        return false;
    }
    return b.intersects(*domain_mm);
}

[[nodiscard]] AabbMm compute_conservative_speleothem_bounds_mm(const ChunkPlan& plan) noexcept {
    const AabbMm empty{Vec3Mm{1, 1, 1}, Vec3Mm{0, 0, 0}};
    if (plan.archetype == ChunkArchetype::AncientDungeon || plan.archetype == ChunkArchetype::SubterraneanSettlement) {
        return empty;
    }
    const Vec3Mm orig{plan.coord.x * kChunkExtentMm, plan.coord.y * kChunkExtentMm, plan.coord.z * kChunkExtentMm};
    // Exact outer local bounds of every accepted SpeleothemInstance + r_pad <= 0.85 m under speleo_socket_safe().
    std::int64_t lx0 = std::int64_t{3'300};
    std::int64_t ly0 = std::int64_t{2'350};
    std::int64_t lz0 = std::int64_t{3'300};
    std::int64_t lx1 = std::int64_t{30'750};
    std::int64_t ly1 = std::int64_t{30'400};
    std::int64_t lz1 = std::int64_t{29'750};
    if (!plan.mega_vault.active) {
        const auto local_ch = ChunkEvalAccelerator::make_tagged_chamber(&plan, orig, AabbMm{});
        const double ch_pad = (local_ch.shell_lb_bias + 2.5) / std::max(local_ch.shell_lb_slope, 0.1) + 4.0;
        double vx0 = local_ch.shell_min_x - ch_pad;
        double vy0 = local_ch.shell_min_y - ch_pad;
        double vz0 = local_ch.shell_min_z - ch_pad;
        double vx1 = local_ch.shell_max_x + ch_pad;
        double vy1 = local_ch.shell_max_y + ch_pad;
        double vz1 = local_ch.shell_max_z + ch_pad;
        auto include_cap = [&](const SdfCapsule3f& c) noexcept {
            vx0 = std::min(vx0, static_cast<double>(c.bounds.min_x) - 5.0);
            vy0 = std::min(vy0, static_cast<double>(c.bounds.min_y) - 5.0);
            vz0 = std::min(vz0, static_cast<double>(c.bounds.min_z) - 5.0);
            vx1 = std::max(vx1, static_cast<double>(c.bounds.max_x) + 5.0);
            vy1 = std::max(vy1, static_cast<double>(c.bounds.max_y) + 5.0);
            vz1 = std::max(vz1, static_cast<double>(c.bounds.max_z) + 5.0);
        };
        for (const auto& c : plan.horiz_capsules)
            include_cap(c);
        for (const auto& c : plan.spiral_ramps)
            include_cap(c);
        for (const auto& c : plan.vertical_shafts)
            include_cap(c);
        if (plan.csg_graph && plan.csg_root != geometry::SdfGraph::kInvalidNode) {
            vx0 = std::min(vx0, static_cast<double>(plan.csg_bounds_mm.min.x) * 0.001 - 5.0);
            vy0 = std::min(vy0, static_cast<double>(plan.csg_bounds_mm.min.y) * 0.001 - 5.0);
            vz0 = std::min(vz0, static_cast<double>(plan.csg_bounds_mm.min.z) * 0.001 - 5.0);
            vx1 = std::max(vx1, static_cast<double>(plan.csg_bounds_mm.max.x) * 0.001 + 5.0);
            vy1 = std::max(vy1, static_cast<double>(plan.csg_bounds_mm.max.y) * 0.001 + 5.0);
            vz1 = std::max(vz1, static_cast<double>(plan.csg_bounds_mm.max.z) * 0.001 + 5.0);
        }
        lx0 = std::max<std::int64_t>(lx0, math::fast_floor_i64(vx0 * 1000.0));
        ly0 = std::max<std::int64_t>(ly0, math::fast_floor_i64(vy0 * 1000.0));
        lz0 = std::max<std::int64_t>(lz0, math::fast_floor_i64(vz0 * 1000.0));
        lx1 = std::min<std::int64_t>(lx1, math::fast_ceil_i64(vx1 * 1000.0));
        ly1 = std::min<std::int64_t>(ly1, math::fast_ceil_i64(vy1 * 1000.0));
        lz1 = std::min<std::int64_t>(lz1, math::fast_ceil_i64(vz1 * 1000.0));
    }
    bool have = (lx0 <= lx1 && ly0 <= ly1 && lz0 <= lz1);
    if (plan.cave.process == generation::speleogenesis::CaveProcess::TalusCollapse) {
        const std::int64_t ty0 = math::fast_floor_i64((static_cast<double>(plan.floor_ly) - 2.0) * 1000.0);
        const std::int64_t ty1 = math::fast_ceil_i64(
            (std::clamp(static_cast<double>(plan.floor_ly) + 1.25, 2.0, static_cast<double>(kChunkM) - 2.0) + 1.8) *
            1000.0);
        if (!have) {
            lx0 = std::int64_t{3'700};
            ly0 = ty0;
            lz0 = std::int64_t{3'700};
            lx1 = std::int64_t{29'100};
            ly1 = ty1;
            lz1 = std::int64_t{29'100};
            have = true;
        } else {
            lx0 = std::min<std::int64_t>(lx0, 3'700);
            ly0 = std::min<std::int64_t>(ly0, ty0);
            lz0 = std::min<std::int64_t>(lz0, 3'700);
            lx1 = std::max<std::int64_t>(lx1, 29'100);
            ly1 = std::max<std::int64_t>(ly1, ty1);
            lz1 = std::max<std::int64_t>(lz1, 29'100);
        }
    }
    for (const SdfCapsule3f& c : roof_care_capsules(plan)) {
        if (!have) {
            lx0 = ly0 = lz0 = kChunkExtentMm;
            lx1 = ly1 = lz1 = 0;
            have = true;
        }
        const auto low = [](float m) { return math::fast_floor_i64(static_cast<double>(m) * 1000.0); };
        const auto high = [](float m) { return math::fast_ceil_i64(static_cast<double>(m) * 1000.0); };
        lx0 = std::min(lx0, low(c.bounds.min_x));
        ly0 = std::min(ly0, low(c.bounds.min_y));
        lz0 = std::min(lz0, low(c.bounds.min_z));
        lx1 = std::max(lx1, high(c.bounds.max_x));
        ly1 = std::max(ly1, high(c.bounds.max_y));
        lz1 = std::max(lz1, high(c.bounds.max_z));
    }
    if (!have) return empty;
    return AabbMm{Vec3Mm{orig.x + lx0, orig.y + ly0, orig.z + lz0}, Vec3Mm{orig.x + lx1, orig.y + ly1, orig.z + lz1}};
}

} // namespace

std::shared_ptr<const ChunkPlan> InfiniteWorldStreamer::ensure_plan(std::int64_t cx, std::int64_t cy, std::int64_t cz) {
    return ensure_plan_impl(cx, cy, cz, nullptr, true);
}

std::shared_ptr<const ChunkPlan> InfiniteWorldStreamer::ensure_plan_impl(std::int64_t cx, std::int64_t cy,
                                                                         std::int64_t cz,
                                                                         const AabbMm* speleo_domain_mm,
                                                                         bool register_pending_spawn) {
    const ChunkCoord3D key{cx, cy, cz};
    const std::uint64_t cur_frame = frame_counter_.load(std::memory_order_relaxed);
    std::shared_ptr<const ChunkPlan> base_plan;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = plans_.find(key); it != plans_.end() && it->second.plan) {
            it->second.last_used_frame = cur_frame;
            it->second.last_access_seq = ++plan_access_seq_;
            if (register_pending_spawn) pend_room_looked_at_locked(key);
            if (it->second.plan->speleothems_ready || !speleo_domain_intersects(*it->second.plan, speleo_domain_mm)) {
                return it->second.plan;
            }
            // Published ChunkPlans are immutable; hold a refcount copy and deep-copy outside cache_mtx_.
            base_plan = it->second.plan;
        }
    }
    if (base_plan) {
        auto upgraded = std::make_shared<ChunkPlan>(*base_plan);
        populate_plan_speleothems(*upgraded);
        std::shared_ptr<const ChunkPlan> prev_plan;
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (macro_shift_ != upgraded->macro_shift) {
            return upgraded;
        }
        auto& slot = plans_[key];
        if (slot.plan && slot.plan->speleothems_ready) {
            return slot.plan;
        }
        slot.last_used_frame = frame_counter_.load(std::memory_order_relaxed);
        slot.last_access_seq = ++plan_access_seq_;
        prev_plan = std::move(slot.plan);
        slot.plan = upgraded;
        plan_state_epoch_.fetch_add(1u, std::memory_order_release);
        return upgraded;
    }
    if (in_async_frame_loop_.load(std::memory_order_relaxed) && !detail::g_in_async_job_dispatch &&
        std::this_thread::get_id() == owner_thread_id_) {
        main_thread_plan_stalls_.fetch_add(1u, std::memory_order_relaxed);
    }

    auto plan = build_plan_core(cx, cy, cz, speleo_domain_mm, true);

    {
        std::shared_ptr<const ChunkPlan> prev_plan;
        std::vector<std::shared_ptr<ChunkMeshEntry>> evicted_meshes;
        std::vector<std::shared_ptr<const ChunkPlan>> evicted_plans;
        std::lock_guard<std::mutex> lk(cache_mtx_);
        const std::uint64_t pub_frame = frame_counter_.load(std::memory_order_relaxed);
        const std::uint64_t pub_seq = ++plan_access_seq_;
        auto& slot = plans_[key];
        if (slot.plan && slot.plan->speleothems_ready && !plan->speleothems_ready) {
            slot.last_used_frame = pub_frame;
            slot.last_access_seq = pub_seq;
            return slot.plan;
        }
        slot.last_used_frame = pub_frame;
        slot.last_access_seq = pub_seq;
        prev_plan = std::move(slot.plan);
        slot.plan = plan;
        plan_state_epoch_.fetch_add(1u, std::memory_order_release);
        const std::int64_t r = std::max({std::llabs(key.x - origin_chunk_.x), std::llabs(key.y - origin_chunk_.y),
                                         std::llabs(key.z - origin_chunk_.z)});
        if (register_pending_spawn) pend_room_looked_at_locked(key);
        total_chunks_generated_.fetch_add(1u, std::memory_order_relaxed);
        if (!detail::g_in_async_job_dispatch) {
            const world::streaming::StreamItemKey plan_skey{world::streaming::StreamableKind::ChunkPlan, StableId{},
                                                            key, 0u};
            const auto pst = director_.state_of(plan_skey);
            if (pst != world::streaming::StreamState::Loading && pst != world::streaming::StreamState::ReadyToCommit) {
                director_.mark_resident(plan_skey, sizeof(ChunkPlan), r <= 1);
            }
            evict_lru_locked(&evicted_meshes, &evicted_plans);
        }
    }
    return plan;
}

namespace {

// The evaluated floor under `near_floor`, searched from one metre above it to 0.9 m below, if a thing can stand there.
template <typename RockFn, typename FreeFn>
std::optional<Vec3Mm> free_floor_mm(Vec3Mm near_floor, RockFn&& rock_mm, FreeFn&& stands_free) {
    Vec3Mm at{near_floor.x, near_floor.y + 1'000LL, near_floor.z};
    std::int64_t open_y = at.y;
    double d = rock_mm(at);
    while (d > 0.0 && at.y > near_floor.y - 900LL) {
        open_y = at.y;
        at.y -= std::max<std::int64_t>(20LL, static_cast<std::int64_t>(d * 0.4));
        d = rock_mm(at);
    }
    if (d > 0.0 || open_y == near_floor.y + 1'000LL) return std::nullopt; // No floor, or it starts inside the rock
    while (open_y - at.y > 1LL) {
        const Vec3Mm mid{at.x, (open_y + at.y) / 2LL, at.z};
        if (rock_mm(mid) > 0.0)
            open_y = mid.y;
        else
            at.y = mid.y;
    }
    const Vec3Mm floor{at.x, open_y, at.z};
    if (rock_mm(Vec3Mm{at.x, open_y - 200LL, at.z}) > -60.0) return std::nullopt; // A thin lip over a pit
    if (!stands_free(floor)) return std::nullopt;
    return floor;
}

// Where the lever of a portcullis stands on one side of it (§10.2): beside the way through the passage `way`, free on
// the evaluated floor, and in reach of a player who has walked up to the gate. `toward` is +1 south of the gate and -1
// north of it, `way_z_mm` the origin of the chunk that the passage belongs to.
template <typename RockFn, typename FreeFn>
Vec3Mm place_gate_lever_mm(const SdfCapsule3f& way, std::int64_t way_z_mm, std::int64_t toward, RockFn&& rock_mm,
                           FreeFn&& stands_free) {
    constexpr std::int64_t kGateZMm = 3'200LL;
    auto on_way = [&](std::int64_t z_mm) -> Vec3Mm {
        const double az = static_cast<double>(way.az) * 1000.0, bz = static_cast<double>(way.bz) * 1000.0;
        const double t = std::clamp((static_cast<double>(z_mm - way_z_mm) - az) / (bz - az), 0.0, 1.0);
        const double x = static_cast<double>(way.ax) + static_cast<double>(way.bx - way.ax) * t;
        const double y = static_cast<double>(way.floor_a) + static_cast<double>(way.floor_b - way.floor_a) * t;
        return {std::llround(x * 1000.0), std::llround(y * 1000.0), z_mm};
    };
    for (const std::int64_t apart_mm : {1'800LL, 1'500LL, 2'100LL, 2'400LL, 1'200LL, 900LL, 600LL}) {
        const Vec3Mm way_mm = on_way(kGateZMm + toward * apart_mm);
        for (const std::int64_t aside_mm : {1'900LL, 1'600LL, 1'300LL, 1'000LL, 700LL}) {
            for (const std::int64_t side : {-1LL, 1LL}) {
                const Vec3Mm beside{way_mm.x + side * aside_mm, way_mm.y, way_mm.z};
                if (const auto floor = free_floor_mm(beside, rock_mm, stands_free)) return *floor;
            }
        }
    }
    return on_way(kGateZMm + toward * 1'800LL);
}

struct CarvedRoom {
    std::uint32_t id{0};
    Vec3Mm center_mm{}, half_mm{};
    std::int64_t lowest_mm{0}; // Nothing is carved below it
    [[nodiscard]] std::int64_t floor_mm() const { return std::max(lowest_mm, center_mm.y - half_mm.y); }
};

// Whether a point is so near to the end of a passage of a neighbouring chunk that this passage shapes the rock there.
bool beside_neighbours_passage(const ChunkPlan& plan, float lx, float ly, float lz) {
    auto beside = [&](bool open, float px, float py, float pz, float pr) -> bool {
        if (!open) return false;
        const float r_use = std::max(3.3f, pr);
        const float end_y = std::max(plan.floor_ly + 2.2f, py);
        if (ly < plan.floor_ly - 1.5f || ly > end_y + r_use + 2.5f) return false;
        return det_hypot_f(lx - px, lz - pz) < (r_use + 3.5f);
    };
    return beside(plan.portal_w, 3.2f, plan.portal_w_v, plan.portal_w_u, plan.portal_w_r) ||
           beside(plan.portal_e, kChunkM - 3.2f, plan.portal_e_v, plan.portal_e_u, plan.portal_e_r) ||
           beside(plan.portal_n, plan.portal_n_u, plan.portal_n_v, 3.2f, plan.portal_n_r) ||
           beside(plan.portal_s, plan.portal_s_u, plan.portal_s_v, kChunkM - 3.2f, plan.portal_s_r);
}

// Gives every thing of the lock plan a free place of its own on the evaluated floor of its room, or of the hall when
// the room was not carved (§10.2).
template <typename RockFn, typename FreeFn>
void place_lock_plan_mm(ChunkPlan& plan, const std::vector<CarvedRoom>& rooms, RockFn&& rock_mm, FreeFn&& stands_free) {
    constexpr std::int64_t kStepMm = 1'500LL;
    auto in_hall = [&](float dx, float dz) -> Vec3Mm {
        return {std::llround(static_cast<double>(plan.hub_lx + dx) * 1000.0),
                std::llround(static_cast<double>(plan.floor_ly) * 1000.0),
                std::llround(static_cast<double>(plan.hub_lz + dz) * 1000.0)};
    };
    // What stands in the hall already: the relief, a trap, the grove, the crates, the sentinel and a predator
    std::vector<Vec3Mm> taken{in_hall(3.4f, -3.2f),   in_hall(-2.8f, 3.6f), in_hall(-5.8f, -4.6f),
                              in_hall(-5.15f, 2.15f), in_hall(2.6f, -2.4f), in_hall(-1.6f, -1.4f),
                              in_hall(4.5f, 4.2f)};
    if (plan.has_portcullis_gate) taken.insert(taken.end(), plan.gate_levers_mm.begin(), plan.gate_levers_mm.end());
    auto try_at = [&](Vec3Mm near_floor) -> std::optional<Vec3Mm> {
        const auto floor = free_floor_mm(near_floor, rock_mm, stands_free);
        if (!floor) return std::nullopt;
        // The rock is known here without the neighbours, and must not change with them
        if (beside_neighbours_passage(plan, static_cast<float>(floor->x) * 0.001f,
                                      static_cast<float>(floor->y) * 0.001f, static_cast<float>(floor->z) * 0.001f))
            return std::nullopt;
        for (const Vec3Mm& t : taken) {
            const std::int64_t dx = t.x - floor->x, dz = t.z - floor->z;
            if (dx * dx + dz * dz < kStepMm * kStepMm && std::llabs(t.y - floor->y) < 2'500LL) return std::nullopt;
        }
        return floor;
    };
    // The places of a square ring around `center`, `ring` steps out
    auto ring_of = [&](Vec3Mm center, Vec3Mm half, std::int64_t ring) -> std::optional<Vec3Mm> {
        for (std::int64_t iz = -ring; iz <= ring; ++iz) {
            for (std::int64_t ix = -ring; ix <= ring; ++ix) {
                if (std::max(std::llabs(ix), std::llabs(iz)) != ring) continue;
                const std::int64_t dx = ix * kStepMm, dz = iz * kStepMm;
                if (std::llabs(dx) > half.x - 600LL || std::llabs(dz) > half.z - 600LL) continue;
                if (const auto floor = try_at(Vec3Mm{center.x + dx, center.y, center.z + dz})) return floor;
            }
        }
        return std::nullopt;
    };
    auto place_in = [&](std::uint32_t room_id) -> Vec3Mm {
        std::optional<Vec3Mm> found;
        for (const CarvedRoom& room : rooms) {
            if (room.id != room_id) continue;
            for (std::int64_t ring = 0; ring <= 2 && !found; ++ring)
                found = ring_of(Vec3Mm{room.center_mm.x, room.floor_mm(), room.center_mm.z}, room.half_mm, ring);
        }
        for (std::int64_t ring = 2; ring <= 5 && !found; ++ring)
            found = ring_of(in_hall(0.0f, 0.0f), Vec3Mm{8'200LL, 0LL, 8'200LL}, ring);
        const Vec3Mm place = found.value_or(in_hall(0.0f, 2.2f));
        taken.push_back(place);
        return place;
    };
    const auto& locks = plan.dungeon_plan.lock_plan;
    if (locks.has_water_puzzle) plan.sluice_wheel_mm = place_in(locks.sluice_wheel_room);
    for (const auto& thing : locks.placements)
        plan.lock_things_mm.push_back(place_in(thing.placed_in_room));
    for (const auto& room : plan.dungeon_plan.rooms) {
        if (room.has_fair_trap && plan.room_traps_mm.size() < 4u) plan.room_traps_mm.push_back(place_in(room.id));
    }
}

} // namespace

std::shared_ptr<const ChunkPlan> InfiniteWorldStreamer::build_plan_core(std::int64_t cx, std::int64_t cy,
                                                                        std::int64_t cz, const AabbMm* speleo_domain_mm,
                                                                        bool size_gate) {
    const ChunkCoord3D key{cx, cy, cz};
    auto plan = std::make_shared<ChunkPlan>();
    plan->coord = key;
    plan->macro_shift = macro_shift_;

    const WorldPosition wp = chunk_world_position(cx, cy, cz);
    const auto prov = generation::geology::sample_province(geo_ctx_, wp);
    const auto plutons = generation::geology::sample_intrusions_multi(geo_ctx_, wp);
    const auto faults = generation::geology::sample_faults_multi(geo_ctx_, wp);
    plan->geo =
        generation::geology::sample_geology_with_macro(geo_ctx_, wp, prov, plutons.span(), faults.span(), false);
    plan->province_dominant_regime = plan->geo.province.dominant_crustal_regime;
    plan->province_neighbor_count = plan->geo.province.neighbor_edge_count;
    plan->nearest_province_boundary_mm =
        (plan->geo.province.neighbor_edge_count > 0u) ? plan->geo.province.neighbor_edges[0].boundary_dist_mm : 0LL;
    plan->stratum_thickness_mm = plan->geo.stratum_thickness_mm;
    plan->stratum_layer_rank = plan->geo.stratum_layer_rank;
    plan->cave = generation::speleogenesis::sample_cave(geo_ctx_, wp, plan->geo);
    plan->hydro = generation::hydrology::sample_hydrology(geo_ctx_, wp, plan->geo, plan->cave);
    // Re-evaluate ore dispatcher with real hydro.has_river_channel and full pluton/fault candidates (AP3-D6, ALG-03)
    if (plan->hydro.has_river_channel && !plan->geo.ore.present) {
        plan->geo.ore = generation::geology::dispatch_ore_multi(geo_ctx_, wp, plan->geo.regime,
                                                                generation::geology::rock_unit_by_id(plan->geo.rock_id),
                                                                plutons.span(), faults.span(), true);
    }

    const std::int64_t gcx = cx + macro_shift_.x * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const std::int64_t gcy = cy + macro_shift_.y * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const std::int64_t gcz = cz + macro_shift_.z * static_cast<std::int64_t>(kChunksPerMacroAxis);

    const auto pw = generation::speleogenesis::compute_shared_portal_3d(world_key_, gcx, gcy, gcz, 0);
    const auto pe = generation::speleogenesis::compute_shared_portal_3d(world_key_, gcx + 1, gcy, gcz, 0);
    const auto pd = generation::speleogenesis::compute_shared_portal_3d(world_key_, gcx, gcy, gcz, 1);
    const auto pu = generation::speleogenesis::compute_shared_portal_3d(world_key_, gcx, gcy + 1, gcz, 1);
    const auto pn = generation::speleogenesis::compute_shared_portal_3d(world_key_, gcx, gcy, gcz, 2);
    const auto ps = generation::speleogenesis::compute_shared_portal_3d(world_key_, gcx, gcy, gcz + 1, 2);

    plan->portal_w = pw.open;
    plan->portal_e = pe.open;
    plan->portal_down = pd.open;
    plan->portal_up = pu.open;
    plan->portal_n = pn.open;
    plan->portal_s = ps.open;

    plan->portal_w_u = static_cast<float>(pw.offset_u_mm) * 0.001f;
    plan->portal_w_v = static_cast<float>(pw.offset_v_mm) * 0.001f;
    plan->portal_w_r = static_cast<float>(pw.radius_mm) * 0.001f;
    plan->portal_e_u = static_cast<float>(pe.offset_u_mm) * 0.001f;
    plan->portal_e_v = static_cast<float>(pe.offset_v_mm) * 0.001f;
    plan->portal_e_r = static_cast<float>(pe.radius_mm) * 0.001f;
    plan->portal_n_u = static_cast<float>(pn.offset_u_mm) * 0.001f;
    plan->portal_n_v = static_cast<float>(pn.offset_v_mm) * 0.001f;
    plan->portal_n_r = static_cast<float>(pn.radius_mm) * 0.001f;
    plan->portal_s_u = static_cast<float>(ps.offset_u_mm) * 0.001f;
    plan->portal_s_v = static_cast<float>(ps.offset_v_mm) * 0.001f;
    plan->portal_s_r = static_cast<float>(ps.radius_mm) * 0.001f;

    const int open_horiz_portals =
        (plan->portal_w ? 1 : 0) + (plan->portal_e ? 1 : 0) + (plan->portal_n ? 1 : 0) + (plan->portal_s ? 1 : 0);
    const std::uint32_t roll_settle = keyed_u24(world_key_, macro_shift_, cx, cy, cz, 909u) % 100u;
    const std::uint32_t roll_arch = keyed_u24(world_key_, macro_shift_, cx, cy, cz, 913u) % 100u;
    const bool settlement_causal =
        open_horiz_portals >= 3 && (plan->hydro.has_river_channel || plan->geo.ore.present) && roll_settle < 24u;
    auto is_raw_settlement_core = [&](std::int64_t ncx, std::int64_t ncy, std::int64_t ncz) -> bool {
        if ((keyed_u24(world_key_, macro_shift_, ncx, ncy, ncz, 909u) % 100u) >= 24u) return false;
        if (((keyed_u24(world_key_, macro_shift_, ncx, ncy, ncz, 913u) % 100u) % 3u) != 0u) return false;
        const std::int64_t ngcx = ncx + macro_shift_.x * static_cast<std::int64_t>(kChunksPerMacroAxis);
        const std::int64_t ngcy = ncy + macro_shift_.y * static_cast<std::int64_t>(kChunksPerMacroAxis);
        const std::int64_t ngcz = ncz + macro_shift_.z * static_cast<std::int64_t>(kChunksPerMacroAxis);
        const int n_open =
            (generation::speleogenesis::compute_shared_portal_3d(world_key_, ngcx, ngcy, ngcz, 0).open ? 1 : 0) +
            (generation::speleogenesis::compute_shared_portal_3d(world_key_, ngcx + 1, ngcy, ngcz, 0).open ? 1 : 0) +
            (generation::speleogenesis::compute_shared_portal_3d(world_key_, ngcx, ngcy, ngcz, 2).open ? 1 : 0) +
            (generation::speleogenesis::compute_shared_portal_3d(world_key_, ngcx, ngcy, ngcz + 1, 2).open ? 1 : 0);
        if (n_open < 3) return false;
        const WorldPosition nwp = chunk_world_position(ncx, ncy, ncz);
        const auto ngeo = generation::geology::sample_geology(geo_ctx_, nwp, false);
        if (ngeo.ore.present) return true;
        const auto ncave = generation::speleogenesis::sample_cave(geo_ctx_, nwp, ngeo);
        const auto nhydro = generation::hydrology::sample_hydrology(geo_ctx_, nwp, ngeo, ncave);
        return nhydro.has_river_channel;
    };
    int run_w = 0;
    for (std::int64_t k = cx; run_w < 16; --k) {
        const std::int64_t kgcx = k + macro_shift_.x * static_cast<std::int64_t>(kChunksPerMacroAxis);
        if (!generation::speleogenesis::compute_shared_portal_3d(world_key_, kgcx, gcy, gcz, 0).open ||
            !is_raw_settlement_core(k - 1, cy, cz)) {
            break;
        }
        ++run_w;
    }
    const bool west_is_core = (run_w > 0) && ((run_w % 2) == 1);
    const bool self_is_core = settlement_causal && ((roll_arch % 3u) == 0u) && !west_is_core;

    if (self_is_core) {
        plan->archetype = ChunkArchetype::SubterraneanSettlement;
        plan->settlement_district_role = 0u;
    } else if (west_is_core) {
        plan->archetype = ChunkArchetype::SubterraneanSettlement;
        plan->settlement_district_role = 1u;
    } else if (settlement_causal) {
        plan->archetype = ChunkArchetype::SubterraneanSettlement;
        plan->settlement_district_role = 2u;
    } else if (open_horiz_portals >= 2 && roll_arch < 18u) {
        plan->archetype = ChunkArchetype::AncientDungeon;
    } else if (plan->geo.ore.present) {
        plan->archetype = ChunkArchetype::DelverMine;
    } else if (plan->geo.regime == generation::geology::DepthRegime::AbyssalUltramafic || plan->geo.h2s_upwelling ||
               plan->geo.temperature_mK >= 335'000) {
        plan->archetype = ChunkArchetype::AbyssalVentChamber;
    } else if (plan->cave.process == generation::speleogenesis::CaveProcess::EvaporiteGeode ||
               (!plan->geo.ore.present && roll_arch >= 18u && roll_arch < 26u)) {
        plan->archetype = ChunkArchetype::SeleniteGeode;
    } else if (plan->cave.process == generation::speleogenesis::CaveProcess::LavaTube ||
               (plan->geo.intrusion.present && plan->geo.intrusion.intrusive_rock_id == 7u && roll_arch < 55u)) {
        plan->archetype = ChunkArchetype::LavaTubeGallery;
    } else if (plan->geo.piezo_active || (plan->geo.fault.present && roll_arch >= 26u && roll_arch < 52u) ||
               (roll_arch >= 26u && roll_arch < 38u)) {
        plan->archetype = ChunkArchetype::CrystalRift;
    } else if (plan->hydro.has_standing_water || (gcy < 0 && plan->hydro.has_river_channel)) {
        plan->archetype = ChunkArchetype::FloodedGrotto;
    } else {
        plan->archetype = ChunkArchetype::NaturalCavern;
    }

    const bool structured_hub = (plan->archetype == ChunkArchetype::AncientDungeon ||
                                 plan->archetype == ChunkArchetype::SubterraneanSettlement);
    const float jx = structured_hub ? 0.0f : (keyed_unit(world_key_, macro_shift_, cx, cy, cz, 11u) - 0.5f) * 3.0f;
    const float jz = structured_hub ? 0.0f : (keyed_unit(world_key_, macro_shift_, cx, cy, cz, 12u) - 0.5f) * 3.0f;

    plan->hub_lx = 16.384f + jx;
    plan->hub_ly = 14.400f;
    plan->hub_lz = 16.384f + jz;
    if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        plan->hub_rx = 13.8f;
        plan->hub_ry = 8.8f;
        plan->hub_rz = 13.8f;
    } else {
        plan->hub_rx = (plan->cave.is_megachamber ? 13.4f : 11.2f);
        plan->hub_ry = (plan->cave.is_megachamber ? 8.8f : 6.8f);
        plan->hub_rz = (plan->cave.is_megachamber ? 13.4f : 11.2f);
    }
    plan->floor_ly = 10.600f;
    if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        const bool settle_has_river = plan->hydro.has_river_channel;
        const std::int32_t settle_river_w =
            settle_has_river ? std::max<std::int32_t>(3'200, plan->hydro.river_width_mm) : 0;
        // The canal is cut along x (eval_chamber_floor_ly_d). Before 3.7.0 the plan had it along z where there is no
        // passage in the west and the east, and its bridge lay along the water.
        const bool along_x = generator() >= config::WorldGenerator::V370 || (plan->portal_w && plan->portal_e);
        const Vec3Mm river_dir_q16 = along_x ? Vec3Mm{65536, 0, 0} : Vec3Mm{0, 0, 65536};
        plan->has_water = settle_has_river;
        plan->water_ly = settle_has_river ? (plan->floor_ly - 0.28f) : -40.0f;
        plan->has_settlement = true;
        world::SpatialAnchorChannel local_anchors;
        const auto cult = (static_cast<std::uint64_t>(keyed_u24(world_key_, macro_shift_, cx, cy, cz, 911u)) * 100ull <
                           55ull * 16777215ull)
                              ? world::CultureId::Delver
                              : world::CultureId::Deepfolk;
        const std::int64_t ox_mm = gcx * kChunkExtentMm;
        const std::int64_t oy_mm = gcy * kChunkExtentMm;
        const std::int64_t oz_mm = gcz * kChunkExtentMm;
        const std::int64_t floor_mm =
            oy_mm + static_cast<std::int64_t>(std::llround(static_cast<double>(plan->floor_ly) * 1000.0));
        generation::constructed::SettlementGrowthContext gctx{};
        gctx.district_envelope_mm = AabbMm{Vec3Mm{ox_mm + 4'200LL, floor_mm, oz_mm + 4'200LL},
                                           Vec3Mm{ox_mm + 28'568LL, floor_mm + 9'600LL, oz_mm + 28'568LL}};
        gctx.walk_nodes_mm.push_back(Vec3Mm{ox_mm + 16'384LL, floor_mm, oz_mm + 16'384LL});
        if (plan->portal_w) gctx.walk_nodes_mm.push_back(Vec3Mm{ox_mm + 4'800LL, floor_mm, oz_mm + 16'384LL});
        if (plan->portal_e) gctx.walk_nodes_mm.push_back(Vec3Mm{ox_mm + 27'968LL, floor_mm, oz_mm + 16'384LL});
        if (plan->portal_n) gctx.walk_nodes_mm.push_back(Vec3Mm{ox_mm + 16'384LL, floor_mm, oz_mm + 4'800LL});
        if (plan->portal_s) gctx.walk_nodes_mm.push_back(Vec3Mm{ox_mm + 16'384LL, floor_mm, oz_mm + 27'968LL});
        if (settle_has_river) {
            for (std::int64_t s = -2; s <= 2; ++s) {
                gctx.river_arcs_mm.push_back(Vec3Mm{ox_mm + 16'384LL + (s * 4'800LL * river_dir_q16.x) / 65'536LL,
                                                    floor_mm,
                                                    oz_mm + 16'384LL + (s * 4'800LL * river_dir_q16.z) / 65'536LL});
            }
        }
        gctx.enable_terracing = true;
        plan->city_plan_v3 = generation::constructed::grow_settlement_epochs(
            world_key_, derive_stable_id(world_key_, "ISLWE/WORLD", {}, 0u), ChunkCoord3D{gcx, gcy, gcz},
            Vec3Mm{ox_mm, oy_mm, oz_mm}, cult, local_anchors, 8u, settle_has_river, settle_river_w, river_dir_q16,
            &gctx);
        if (plan->settlement_district_role == 2u &&
            (keyed_u24(world_key_, macro_shift_, cx, cy, cz, 912u) & 3u) == 0u) {
            const auto reocc_cult = static_cast<world::CultureId>((static_cast<std::uint8_t>(cult) + 1u) % 3u);
            (void)generation::constructed::reoccupy_settlement_epoch(plan->city_plan_v3, world_key_, reocc_cult, 9u);
        }
    } else {
        plan->has_water =
            (gcy < 0) && ((plan->archetype == ChunkArchetype::FloodedGrotto) ||
                          (plan->hydro.has_river_channel && plan->archetype != ChunkArchetype::AncientDungeon));
        plan->water_ly = plan->has_water ? (plan->floor_ly + 0.58f) : -40.0f;
    }
    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        const AabbMm chunk_box{
            Vec3Mm{gcx * kChunkExtentMm, gcy * kChunkExtentMm, gcz * kChunkExtentMm},
            Vec3Mm{(gcx + 1) * kChunkExtentMm, (gcy + 1) * kChunkExtentMm, (gcz + 1) * kChunkExtentMm}};
        const auto dng_culture =
            static_cast<world::CultureId>(keyed_u24(world_key_, macro_shift_, cx, cy, cz, 540u) % 3u);
        plan->dungeon_plan = generation::constructed::generate_dungeon(world_key_, ChunkCoord3D{gcx, gcy, gcz},
                                                                       chunk_box, dng_culture, 4u);
        plan->has_dungeon_plan = plan->dungeon_plan.verified_no_softlock;
    } else if (plan->archetype == ChunkArchetype::DelverMine) {
        const std::uint8_t mine_tech_tier =
            static_cast<std::uint8_t>(std::clamp<std::int64_t>(1LL + (-gcy) / 3LL, 0LL, 2LL));
        const std::uint16_t mine_hydro_risk = static_cast<std::uint16_t>(std::clamp<std::int32_t>(
            24'000 + (plan->hydro.has_standing_water ? 16'000 : 0) + (plan->hydro.is_phreatic_siphon ? 20'000 : 0) +
                (plan->geo.permeability_u16 / 4),
            8'000, 65'535));
        plan->mine_plan_v3 = generation::constructed::plan_historical_mine_v3(geo_ctx_, ChunkCoord3D{gcx, gcy, gcz}, wp,
                                                                              mine_tech_tier, mine_hydro_risk);
        plan->has_mine_plan = !plan->mine_plan_v3.base.blocks.empty();
    }

    if (plan->archetype == ChunkArchetype::AncientDungeon || plan->archetype == ChunkArchetype::DelverMine ||
        plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        using namespace generation::constructed;
        GrammarSiteContext gsite{};
        gsite.world_key = world_key_;
        gsite.world_id =
            derive_stable_id_v3(world_key_, "ISLWE/WORLD-ID/v3", 1u,
                                std::span<const std::uint8_t, 16>(master_seed().data(), master_seed().size()), 0ull);
        gsite.chunk = ChunkCoord3D{gcx, gcy, gcz};
        gsite.origin_mm =
            Vec3Mm{gcx * kChunkExtentMm + 16'384LL, gcy * kChunkExtentMm + 22'000LL, gcz * kChunkExtentMm + 16'384LL};
        gsite.culture = plan->has_settlement
                            ? plan->city_plan_v3.culture
                            : (plan->has_dungeon_plan ? plan->dungeon_plan.builder_culture : world::CultureId::Delver);
        gsite.depth_regime =
            static_cast<generation::geology::DepthRegime>(std::clamp<int>(static_cast<int>(plan->geo.regime), 0, 5));
        gsite.rock_id = static_cast<std::uint8_t>(std::clamp<std::int32_t>(plan->geo.rock_id, 1, 12));
        gsite.rock_gsi = std::clamp<std::int32_t>(plan->geo.effective_gsi, 15, 90);
        gsite.slope_q16 = 12'000;
        gsite.water_state = plan->has_water ? 0x02u : 0x01u;
        gsite.has_ventilation = true;
        gsite.tech_tier = 3u;
        gsite.epoch = 1u;

        CulturalProgramKind prog = CulturalProgramKind::MiningColony;
        if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
            prog = CulturalProgramKind::SubterraneanHold;
        } else if (plan->archetype == ChunkArchetype::AncientDungeon) {
            prog = (plan->geo.effective_gsi >= 55) ? CulturalProgramKind::WardenFortress
                                                   : CulturalProgramKind::BurialCatacomb;
        }
        world::SpatialAnchorChannel local_grammar_anchors{};
        world::LockChannel empty_locks{};
        auto gr = expand_attributed_grammar(gsite, prog, builtin_motif_catalog(), empty_locks, local_grammar_anchors,
                                            gsite.epoch, gsite.epoch, SolveBudget{});
        if (gr.has_value() && !gr->nodes.empty()) {
            const auto& catalog = builtin_motif_catalog();
            const MotifDefinition* root_def = &catalog[0];
            for (const auto& def : catalog) {
                if (def.id == gr->nodes[0].motif.motif_id) {
                    root_def = &def;
                    break;
                }
            }
            HistoricalMotifEvent hev = HistoricalMotifEvent::Abandonment;
            if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
                hev = HistoricalMotifEvent::SettlementGrowth;
            } else if (plan->archetype == ChunkArchetype::AncientDungeon && plan->has_water) {
                hev = HistoricalMotifEvent::Flood;
            } else if (plan->archetype == ChunkArchetype::DelverMine && plan->mine_plan_v3.base.abandoned) {
                hev = HistoricalMotifEvent::RoofCollapse;
            }
            // Worker-thread deferral: ensure_plan_impl runs without World& so planning stays pure and lock-free.
            // Passing nullptr mutates only gr->nodes[0].motif (epoch, transform mask, deposits); sync_chunk_to_world
            // packs (has_grammar_expansion, grammar_historical_event, culture) into RecordedCommand("sync_chunk")
            // flags bits 14..19, and run_sync_grammar (living_world.cpp) replays apply_historical_motif_event with &w.
            (void)apply_historical_motif_event(gr->nodes[0].motif, *root_def, hev, gsite.epoch + 1u, nullptr,
                                               gsite.chunk);
            plan->has_grammar_expansion = true;
            plan->grammar_historical_event = hev;
            plan->grammar_historical_epoch = gsite.epoch + 1u;
            plan->constraint_outcome = gr->constraint_report.outcome;
            plan->grammar_plan = std::move(*gr);
        } else if (!gr.has_value()) {
            plan->constraint_outcome = SolveOutcome::Unsatisfiable;
        }
    }

    // (csg_graph is constructed below after secret vault & shaft placement so room carvings preserve the 0.85 m secret
    // wall.)
    plan->gas_hazard = (plan->archetype != ChunkArchetype::SubterraneanSettlement) &&
                       (plan->geo.ore.emits_ch4 || plan->geo.h2s_upwelling);
    // Operable portcullis gate on AncientDungeon chunks with open North portal
    plan->has_portcullis_gate = (plan->archetype == ChunkArchetype::AncientDungeon && plan->portal_n);

    // Sabine acoustic geometry metrics + 3D Barometric/Thermal Chimney Cave Wind + Magnetite Compass Deviation.
    plan->chamber_volume_m3 = (4.188f * plan->hub_rx * plan->hub_ry * plan->hub_rz) * 0.55f;
    plan->chamber_surface_m2 = 4.0f * kPiF * plan->hub_rx * plan->hub_ry * 0.85f;
    plan->rock_absorption =
        (plan->archetype == ChunkArchetype::FloodedGrotto || plan->archetype == ChunkArchetype::CrystalRift)
            ? 0.032f
            : ((plan->archetype == ChunkArchetype::DelverMine) ? 0.14f : 0.065f);

    const float draft_x = (plan->portal_e ? 0.55f : 0.0f) - (plan->portal_w ? 0.42f : 0.0f) +
                          (keyed_unit(world_key_, macro_shift_, cx, cy, cz, 51u) - 0.5f) * 0.45f;
    const float draft_z = (plan->portal_s ? 0.50f : 0.0f) - (plan->portal_n ? 0.58f : 0.0f) +
                          (keyed_unit(world_key_, macro_shift_, cx, cy, cz, 52u) - 0.5f) * 0.45f;
    const float draft_y =
        (plan->archetype == ChunkArchetype::AbyssalVentChamber || plan->archetype == ChunkArchetype::LavaTubeGallery)
            ? 0.75f
            : ((plan->portal_up ? 0.35f : 0.0f) - (plan->portal_down ? 0.25f : 0.0f));
    plan->wind_vx = draft_x;
    plan->wind_vy = draft_y;
    plan->wind_vz = draft_z;
    if (plan->archetype == ChunkArchetype::DelverMine && plan->has_mine_plan &&
        plan->mine_plan_v3.base.has_ventilation_brattices && !plan->mine_plan_v3.base.abandoned) {
        plan->wind_vz += (plan->wind_vz >= 0.0f) ? 0.45f : -0.45f;
    }
    plan->compass_deviation_deg = static_cast<float>(plan->geo.magnetic_deflection_mdeg) * 0.001f;

    if (plan->archetype != ChunkArchetype::AncientDungeon && plan->archetype != ChunkArchetype::DelverMine &&
        plan->archetype != ChunkArchetype::SubterraneanSettlement) {
        using generation::speleogenesis::CaveProcess;
        using generation::speleogenesis::RegionCoord;
        constexpr std::int64_t kRegionsPerMacro = kRegionsPerMacroAxis;
        constexpr std::int64_t kCellsPerRegion = kRegionExtentMm / kCellExtentMm;
        constexpr std::int64_t kChunksPerRegion = kRegionExtentMm / kChunkExtentMm;
        const RegionCoord parent_region{macro_shift_.x * kRegionsPerMacro + floor_div(cx, kChunksPerRegion),
                                        macro_shift_.y * kRegionsPerMacro + floor_div(cy, kChunksPerRegion),
                                        macro_shift_.z * kRegionsPerMacro + floor_div(cz, kChunksPerRegion)};
        std::uint32_t reg_profile = 0u;
        {
            std::lock_guard<std::mutex> lk(region_net_mtx_);
            if (auto pit = region_profile_cache_.find(parent_region); pit != region_profile_cache_.end()) {
                reg_profile = pit->second.profile;
                if (!detail::g_in_async_job_dispatch) pit->second.main_thread_visible = true;
            }
        }
        if (reg_profile == 0u) {
            const WorldPosition reg_base_wp{
                MacroCoord{floor_div(parent_region.x, kRegionsPerMacro), floor_div(parent_region.y, kRegionsPerMacro),
                           floor_div(parent_region.z, kRegionsPerMacro)},
                CellCoord{static_cast<std::int32_t>(floor_mod(parent_region.x, kRegionsPerMacro) * kCellsPerRegion),
                          static_cast<std::int32_t>(floor_mod(parent_region.y, kRegionsPerMacro) * kCellsPerRegion),
                          static_cast<std::int32_t>(floor_mod(parent_region.z, kRegionsPerMacro) * kCellsPerRegion)},
                LocalMillimeters{0, 0, 0}};
            const auto reg_center_res = offset_world_position(
                reg_base_wp, Vec3Mm{kRegionExtentMm / 2LL, kRegionExtentMm / 2LL, kRegionExtentMm / 2LL});
            const WorldPosition reg_center_wp = reg_center_res ? *reg_center_res : reg_base_wp;
            const auto rgeo = generation::geology::sample_geology(geo_ctx_, reg_center_wp, false);
            const auto rcave = generation::speleogenesis::sample_cave(geo_ctx_, reg_center_wp, rgeo);
            reg_profile = 2u;
            if (rgeo.regime == generation::geology::DepthRegime::AbyssalUltramafic || rgeo.fault.in_damage_zone) {
                reg_profile = 3u;
            } else if (rcave.process == CaveProcess::HypogeneSulfuric || rcave.process == CaveProcess::EvaporiteGeode) {
                reg_profile = 5u;
            } else if (rgeo.rock_id == 3u || rgeo.rock_id == 4u || rgeo.rock_id == 5u) {
                reg_profile = 1u;
            } else if (rgeo.ore.present) {
                reg_profile = 4u;
            }
            std::lock_guard<std::mutex> lk(region_net_mtx_);
            if (region_profile_cache_.size() >= 64u) region_profile_cache_.clear();
            auto [pit, ins] = region_profile_cache_.emplace(
                parent_region, RegionProfileEntry{reg_profile, !detail::g_in_async_job_dispatch});
            if (!ins && !detail::g_in_async_job_dispatch) {
                pit->second.main_thread_visible = true;
            }
        }
        plan->region_profile_id = reg_profile;
        std::size_t gs_cnt = 0u, gg_cnt = 0u, gn_cnt = 0u;
        if (const auto reg_net =
                ensure_region_network_with_counts(parent_region, reg_profile, gs_cnt, gg_cnt, gn_cnt)) {
            plan->gamma_s_edges = gs_cnt;
            plan->gamma_g_edges = gg_cnt;
            plan->gamma_n_walk_edges = gn_cnt;

            constexpr std::int64_t kChunksPerDistrict = kDistrictExtentMm / kChunkExtentMm; // 16
            constexpr std::int64_t kDistrictsPerMacro = kMacroExtentMm / kDistrictExtentMm; // 2,048
            const DistrictCoord3D parent_district{
                macro_shift_.x * kDistrictsPerMacro + floor_div(cx, kChunksPerDistrict),
                macro_shift_.y * kDistrictsPerMacro + floor_div(cy, kChunksPerDistrict),
                macro_shift_.z * kDistrictsPerMacro + floor_div(cz, kChunksPerDistrict)};
            const auto dist_net = ensure_district_network(parent_district, *reg_net);
            const auto reg_bc =
                generation::speleogenesis::slice_boundary_contract(*reg_net, ChunkCoord3D{gcx, gcy, gcz});
            if (dist_net) {
                plan->boundary_contract =
                    generation::speleogenesis::slice_boundary_contract(*dist_net, ChunkCoord3D{gcx, gcy, gcz});
                for (const auto& rbp : reg_bc.portals) {
                    if ((rbp.source_feature_id >> 32) == 0x52464143ull) {
                        plan->boundary_contract.portals.push_back(rbp);
                    }
                }
            } else {
                plan->boundary_contract = reg_bc;
            }
            plan->has_boundary_contract = !plan->boundary_contract.portals.empty();
            plan->encounter_resolutions = plan->boundary_contract.encounters;
            plan->encounters_converged = reg_net->encounters_converged;
            if (dist_net) {
                plan->encounters_converged = plan->encounters_converged && dist_net->encounters_converged;
            }
            if (const auto profiled_sk = generation::speleogenesis::generate_cave_skeleton_with_profile(
                    world_key_, ChunkCoord3D{gcx, gcy, gcz}, plan->cave,
                    generation::speleogenesis::canonical_vertical_profile(reg_profile),
                    generation::speleogenesis::kMaxProfileRetries, &plan->boundary_contract)) {
                plan->cave_skeleton = *profiled_sk;
                plan->has_cave_skeleton = !plan->cave_skeleton.edges.empty();
            }

            const std::int64_t ch_x0 = cx * kChunkExtentMm, ch_x1 = (cx + 1) * kChunkExtentMm;
            const std::int64_t ch_y0 = cy * kChunkExtentMm, ch_y1 = (cy + 1) * kChunkExtentMm;
            const std::int64_t ch_z0 = cz * kChunkExtentMm, ch_z1 = (cz + 1) * kChunkExtentMm;
            for (const auto& mc : reg_net->mega_caverns) {
                const std::int64_t rel_mx = mc.center.macro.x - macro_shift_.x;
                const std::int64_t rel_my = mc.center.macro.y - macro_shift_.y;
                const std::int64_t rel_mz = mc.center.macro.z - macro_shift_.z;
                if (std::llabs(rel_mx) > 4LL || std::llabs(rel_my) > 4LL || std::llabs(rel_mz) > 4LL) continue;
                const Vec3Mm mc_rel_mm{
                    rel_mx * kMacroExtentMm + static_cast<std::int64_t>(mc.center.cell.x) * kCellExtentMm +
                        mc.center.local_mm.x,
                    rel_my * kMacroExtentMm + static_cast<std::int64_t>(mc.center.cell.y) * kCellExtentMm +
                        mc.center.local_mm.y,
                    rel_mz * kMacroExtentMm + static_cast<std::int64_t>(mc.center.cell.z) * kCellExtentMm +
                        mc.center.local_mm.z};
                const std::int64_t rx = mc.span_x_mm / 2LL;
                const std::int64_t ry = mc.vault_height_mm / 2LL;
                const std::int64_t rz = mc.span_z_mm / 2LL;
                constexpr std::int64_t kMargin = 16'000LL;
                if (mc_rel_mm.x + rx + kMargin >= ch_x0 && mc_rel_mm.x - rx - kMargin <= ch_x1 &&
                    mc_rel_mm.y + ry + kMargin >= ch_y0 && mc_rel_mm.y - ry - kMargin <= ch_y1 &&
                    mc_rel_mm.z + rz + kMargin >= ch_z0 && mc_rel_mm.z - rz - kMargin <= ch_z1) {
                    plan->in_mega_cavern = true;
                    plan->mega_vault.active = true;
                    plan->mega_vault.center_mm = mc_rel_mm;
                    plan->mega_vault.rx_mm = rx;
                    plan->mega_vault.ry_mm = ry;
                    plan->mega_vault.rz_mm = rz;
                    plan->mega_vault.floor_y_mm = mc_rel_mm.y - ry + 6'000LL;
                    plan->mega_vault.ceiling_y_mm = mc_rel_mm.y + ry;
                    std::int64_t shift_y_mm = 0;
                    plan->mega_vault.lake_level_mm = checked_mul(macro_shift_.y, kMacroExtentMm, &shift_y_mm)
                                                         ? (mc.lake_level_mm - shift_y_mm)
                                                         : (mc_rel_mm.y - ry + 4'500LL);
                    plan->mega_vault.waterfall_drop_mm = mc.waterfall_drop_mm;
                    plan->mega_vault.arch_safety_factor_q16 = mc.arch_safety_factor_q16;
                    plan->mega_vault.has_internal_watershed = mc.has_internal_watershed;
                    plan->mega_vault.arch_support_envelope_mm = mc.arch_support_envelope_mm;
                    plan->mega_vault.waterfall_origin_mm = mc.waterfall_origin_mm;
                    plan->mega_vault.watershed_discharge_mL_s = mc.watershed_discharge_mL_s;
                    plan->mega_vault.mist_layer_top_y_mm = mc.mist_layer_top_y_mm;
                    plan->mega_vault.mist_density_u16 = mc.mist_density_u16;
                    if (mc.has_internal_watershed && plan->mega_vault.lake_level_mm >= ch_y0 - 4'000LL &&
                        plan->mega_vault.lake_level_mm <= ch_y1) {
                        plan->has_water = true;
                        plan->water_ly = std::clamp(static_cast<float>(plan->mega_vault.lake_level_mm - ch_y0) * 0.001f,
                                                    0.5f, 31.5f);
                    }
                    break;
                }
            }
            if (plan->archetype == ChunkArchetype::NaturalCavern && !plan->in_mega_cavern) {
                const std::int64_t landmark_thresh =
                    static_cast<std::int64_t>(reg_net->pacing.landmark_content_density_q16);
                const std::int64_t roll_q16 =
                    (static_cast<std::int64_t>(keyed_u24(world_key_, macro_shift_, cx, cy, cz, 610u)) * 65'536LL) /
                    16'777'215LL;
                if (roll_q16 >= landmark_thresh) {
                    plan->is_quiet_transit = true;
                    plan->hub_rx *= 0.80f;
                    plan->hub_ry *= 0.85f;
                    plan->hub_rz *= 0.80f;
                }
            }
        }
        if (!plan->has_cave_skeleton) {
            plan->cave_skeleton =
                generation::speleogenesis::generate_cave_skeleton(world_key_, ChunkCoord3D{gcx, gcy, gcz}, plan->cave);
            plan->has_cave_skeleton = !plan->cave_skeleton.edges.empty();
        }
    }

    if (plan->archetype != ChunkArchetype::AncientDungeon &&
        plan->archetype != ChunkArchetype::SubterraneanSettlement && !plan->is_quiet_transit) {
        for (std::uint32_t li = 0; li < 2u; ++li) {
            const float ang = keyed_unit(world_key_, macro_shift_, cx, cy, cz, 20u + li) * 2.0f * kPiF;
            const float dist = 5.5f + keyed_unit(world_key_, macro_shift_, cx, cy, cz, 30u + li) * 3.5f;
            SdfLobe3f lobe{};
            lobe.cx = plan->hub_lx + det_cos_f(ang) * dist;
            lobe.cy = plan->hub_ly + (keyed_unit(world_key_, macro_shift_, cx, cy, cz, 40u + li) - 0.4f) * 2.0f;
            lobe.cz = plan->hub_lz + det_sin_f(ang) * dist;
            lobe.rx = 4.6f + keyed_unit(world_key_, macro_shift_, cx, cy, cz, 50u + li) * 3.2f;
            lobe.ry = 3.8f + keyed_unit(world_key_, macro_shift_, cx, cy, cz, 60u + li) * 2.4f;
            lobe.rz = 4.6f + keyed_unit(world_key_, macro_shift_, cx, cy, cz, 70u + li) * 3.2f;
            const float pad = 3.2f;
            lobe.bounds = {lobe.cx - lobe.rx - pad, lobe.cy - lobe.ry - pad, lobe.cz - lobe.rz - pad,
                           lobe.cx + lobe.rx + pad, lobe.cy + lobe.ry + pad, lobe.cz + lobe.rz + pad};
            plan->secondary_lobes.push_back(lobe);
        }
    }

    // Derive rock appearance (albedo, wetness, material) causally from ALL 12 RockUnits & CaveProcess (§5.2, AP2-B14)
    static constexpr std::array<std::array<float, 4>, 12> kRockPalettes = {{
        {0.56f, 0.54f, 0.56f, 0.16f}, // 1: rock.granite (speckled pale grey)
        {0.62f, 0.58f, 0.50f, 0.34f}, // 2: rock.limestone (warm buff karst)
        {0.34f, 0.36f, 0.40f, 0.30f}, // 3: rock.shale (dark blue-slate)
        {0.68f, 0.54f, 0.38f, 0.24f}, // 4: rock.sandstone (warm iron ochre)
        {0.32f, 0.30f, 0.26f, 0.36f}, // 5: rock.organic_mudstone (charcoal umber)
        {0.44f, 0.52f, 0.40f, 0.28f}, // 6: rock.hydrothermal_skarn (olive-bronze magnetite)
        {0.26f, 0.25f, 0.29f, 0.16f}, // 7: rock.basalt (dark vesicular basalt)
        {0.64f, 0.60f, 0.55f, 0.30f}, // 8: rock.dolostone (creamy tan)
        {0.74f, 0.72f, 0.78f, 0.54f}, // 9: rock.evaporite_gypsum (pearly alabaster)
        {0.18f, 0.18f, 0.20f, 0.14f}, // 10: rock.anthracite_coal (glossy black coal)
        {0.66f, 0.64f, 0.68f, 0.26f}, // 11: rock.marble_schist (banded pale metamorphic)
        {0.28f, 0.38f, 0.30f, 0.38f}, // 12: rock.peridotite_serpentinite (serpentine green)
    }};
    const std::size_t r_idx =
        (plan->geo.rock_id >= 1u && plan->geo.rock_id <= 12u) ? static_cast<std::size_t>(plan->geo.rock_id - 1u) : 1u;
    plan->rock_r = kRockPalettes[r_idx][0];
    plan->rock_g = kRockPalettes[r_idx][1];
    plan->rock_b = kRockPalettes[r_idx][2];
    plan->rock_wet = kRockPalettes[r_idx][3];
    plan->primary_mat_id = 0u;

    if (plan->cave.process == generation::speleogenesis::CaveProcess::PhreaticConduit ||
        plan->cave.process == generation::speleogenesis::CaveProcess::EpiphreaticKeyhole ||
        plan->cave.process == generation::speleogenesis::CaveProcess::HypogeneSulfuric) {
        plan->primary_mat_id = 7u; // Wet lustrous calcite / travertine flowstone
        plan->rock_wet = std::max(plan->rock_wet, 0.62f);
    } else if (plan->cave.process == generation::speleogenesis::CaveProcess::EvaporiteGeode) {
        plan->primary_mat_id = 7u;
        plan->rock_wet = std::max(plan->rock_wet, 0.58f);
    } else if (plan->cave.process == generation::speleogenesis::CaveProcess::IceCave) {
        plan->primary_mat_id = 12u; // Phase-coupled mat.glacial_ice (IOR 1.310, mu=0.08, §5.2)
        plan->rock_r = 0.68f;
        plan->rock_g = 0.88f;
        plan->rock_b = 0.96f;
        plan->rock_wet = 0.72f;
        plan->rock_absorption = 0.028f;
    }

    switch (plan->archetype) {
    case ChunkArchetype::AncientDungeon:
        plan->primary_mat_id = 1u;
        plan->rock_r = plan->rock_r * 0.45f + 0.34f;
        plan->rock_g = plan->rock_g * 0.45f + 0.32f;
        plan->rock_b = plan->rock_b * 0.45f + 0.28f;
        plan->rock_wet = std::clamp(plan->rock_wet * 0.7f, 0.15f, 0.45f);
        break;
    case ChunkArchetype::SubterraneanSettlement:
        plan->primary_mat_id = 1u;
        plan->rock_r = plan->rock_r * 0.40f + 0.38f;
        plan->rock_g = plan->rock_g * 0.40f + 0.35f;
        plan->rock_b = plan->rock_b * 0.40f + 0.31f;
        plan->rock_wet = std::clamp(plan->rock_wet * 0.8f, 0.20f, 0.50f);
        break;
    case ChunkArchetype::DelverMine:
        plan->primary_mat_id = 8u;
        break;
    case ChunkArchetype::CrystalRift:
    case ChunkArchetype::SeleniteGeode:
        if (plan->cave.process != generation::speleogenesis::CaveProcess::IceCave) {
            plan->primary_mat_id = 7u;
        }
        plan->rock_b = std::min(0.86f, plan->rock_b + 0.14f);
        plan->rock_wet = std::max(plan->rock_wet, 0.58f);
        break;
    case ChunkArchetype::FloodedGrotto:
        if (plan->cave.process != generation::speleogenesis::CaveProcess::IceCave) {
            plan->primary_mat_id = 7u;
        }
        plan->rock_wet = 0.85f;
        break;
    case ChunkArchetype::LavaTubeGallery:
        plan->primary_mat_id = 0u;
        plan->rock_wet = 0.16f;
        break;
    case ChunkArchetype::AbyssalVentChamber:
        plan->primary_mat_id = 0u;
        plan->rock_r = std::min(0.75f, plan->rock_r + 0.10f);
        plan->rock_wet = std::max(plan->rock_wet, 0.38f);
        break;
    default:
        break;
    }

    const bool arch_style =
        (plan->archetype == ChunkArchetype::AncientDungeon || plan->archetype == ChunkArchetype::DelverMine ||
         plan->archetype == ChunkArchetype::SubterraneanSettlement);

    auto push_capsule = [&](std::vector<SdfCapsule3f>& dst, float ax, float ay, float az, float bx, float by, float bz,
                            float ra, float rb, bool has_fl, float fl_a, float fl_b, bool is_arch) {
        SdfCapsule3f c{};
        c.ax = ax;
        c.ay = ay;
        c.az = az;
        c.bx = bx;
        c.by = by;
        c.bz = bz;
        c.ra = ra;
        c.rb = rb;
        c.has_floor = has_fl;
        c.floor_a = fl_a;
        c.floor_b = fl_b;
        c.is_arch_vault = is_arch;
        const float pad = std::max(ra, rb) + 2.6f;
        c.bounds = {std::min(ax, bx) - pad, std::min(ay, by) - pad, std::min(az, bz) - pad,
                    std::max(ax, bx) + pad, std::max(ay, by) + pad, std::max(az, bz) + pad};
        dst.push_back(c);
    };

    auto add_horiz_tunnel = [&](float tx, float ty, float tz, float r_portal, std::uint32_t salt) {
        const float r_use = std::max(3.3f, r_portal);
        const float start_x = plan->hub_lx, start_y = plan->floor_ly + 2.4f, start_z = plan->hub_lz;
        const float end_y = std::max(plan->floor_ly + 2.2f, ty);
        const float end_fl = std::max(plan->floor_ly, end_y - r_use * 0.62f);

        if (plan->archetype == ChunkArchetype::AncientDungeon ||
            plan->archetype == ChunkArchetype::SubterraneanSettlement) {
            push_capsule(plan->horiz_capsules, start_x, start_y, start_z, tx, end_y, tz, r_use, r_use, true,
                         plan->floor_ly, end_fl, true);
        } else {
            const float dx = tx - start_x, dz = tz - start_z;
            const float len = std::max(std::sqrt(dx * dx + dz * dz), 1.0f);
            const float px = -dz / len, pz = dx / len;
            const float bend = (keyed_unit(world_key_, macro_shift_, cx, cy, cz, salt) - 0.5f) * 5.2f;
            const float mx = (start_x + tx) * 0.5f + px * bend;
            const float mz = (start_z + tz) * 0.5f + pz * bend;
            const float my =
                (start_y + end_y) * 0.5f + (keyed_unit(world_key_, macro_shift_, cx, cy, cz, salt + 1u) - 0.5f) * 0.9f;
            const float mfl = (plan->floor_ly + end_fl) * 0.5f;
            push_capsule(plan->horiz_capsules, start_x, start_y, start_z, mx, my, mz, r_use * 1.04f, r_use * 0.96f,
                         true, plan->floor_ly, mfl, arch_style);
            push_capsule(plan->horiz_capsules, mx, my, mz, tx, end_y, tz, r_use * 0.96f, r_use, true, mfl, end_fl,
                         arch_style);
        }
    };

    if (plan->portal_w) add_horiz_tunnel(-3.2f, plan->portal_w_v, plan->portal_w_u, plan->portal_w_r, 101u);
    if (plan->portal_e) add_horiz_tunnel(kChunkM + 3.2f, plan->portal_e_v, plan->portal_e_u, plan->portal_e_r, 103u);
    if (plan->portal_n) add_horiz_tunnel(plan->portal_n_u, plan->portal_n_v, -3.2f, plan->portal_n_r, 105u);
    if (plan->portal_s) add_horiz_tunnel(plan->portal_s_u, plan->portal_s_v, kChunkM + 3.2f, plan->portal_s_r, 107u);

    auto add_shared_vertical_connection = [&](const generation::speleogenesis::SharedPortal3D& port, float seam_ly,
                                              bool is_upper_owner) {
        const float sx = static_cast<float>(port.offset_u_mm) * 0.001f;
        const float sz = static_cast<float>(port.offset_v_mm) * 0.001f;
        const float r_drop = std::clamp(static_cast<float>(port.radius_mm) * 0.001f * 0.76f, 2.15f, 2.35f);
        const float floor_up = seam_ly + 10.600f;
        const float floor_dn = (seam_ly - kChunkM) + 10.600f;

        if (is_upper_owner) {
            plan->down_shaft_lx = sx;
            plan->down_shaft_lz = sz;
            plan->down_shaft_r = r_drop;
            push_capsule(plan->vertical_shafts, sx, seam_ly, sz, sx, floor_up + 2.6f, sz, r_drop, r_drop, false, 0.0f,
                         0.0f, false);
            push_capsule(plan->horiz_capsules, plan->hub_lx, floor_up + 2.4f, plan->hub_lz, sx, floor_up + 2.4f, sz,
                         3.1f, 2.9f, true, floor_up, floor_up, arch_style);
            // Climbable wooden/iron shaft ladder mounted flush on +X wall of drop shaft.
            plan->prop_colliders.push_back(SolidColliderMm::from_local_meters(
                ColliderShape::Box, sx + r_drop - 0.16f, 0.5f * (seam_ly + floor_up + 1.2f), sz, 0.28f,
                0.5f * (floor_up + 1.2f - seam_ly), 0.36f, 2u, true, false));
        } else {
            plan->up_shaft_lx = sx;
            plan->up_shaft_lz = sz;
            plan->up_shaft_r = r_drop;
            push_capsule(plan->vertical_shafts, sx, floor_dn + r_drop + 0.35f, sz, sx, seam_ly, sz, r_drop, r_drop,
                         false, 0.0f, 0.0f, false);
            push_capsule(plan->horiz_capsules, plan->hub_lx, floor_dn + 2.4f, plan->hub_lz, sx, floor_dn + 2.4f, sz,
                         3.1f, 2.9f, true, floor_dn, floor_dn, arch_style);
            plan->prop_colliders.push_back(
                SolidColliderMm::from_local_meters(ColliderShape::Box, sx + r_drop - 0.16f, 0.5f * (floor_dn + seam_ly),
                                                   sz, 0.28f, 0.5f * (seam_ly - floor_dn), 0.36f, 2u, true, false));
        }

        static constexpr int kSteps = 24;
        static constexpr float kTowerR = 3.2f;
        static constexpr float kRampRad = 1.95f;
        const float hc_x = 16.384f;
        const float hc_z = 16.384f;
        const float cx_sign = (sx >= hc_x) ? -1.0f : +1.0f;
        const float cz_sign = (sz >= hc_z) ? -1.0f : +1.0f;
        const float tx = hc_x + cx_sign * 9.8f;
        const float tz = hc_z + cz_sign * 9.8f;
        const float theta0 = det_atan2_f(hc_z - tz, hc_x - tx);

        auto helix_pt = [&](int k) -> std::array<float, 3> {
            const float t = static_cast<float>(k) / static_cast<float>(kSteps);
            const float ang = theta0 + t * 6.0f * kPiF;
            const float fl_y = floor_dn + t * kChunkM;
            return {tx + det_cos_f(ang) * kTowerR, fl_y, tz + det_sin_f(ang) * kTowerR};
        };

        for (int k = 0; k < kSteps; ++k) {
            const auto p0 = helix_pt(k);
            const auto p1 = helix_pt(k + 1);
            const float y_mid = 0.5f * (p0[1] + p1[1]);
            const bool owned_by_upper = (y_mid >= seam_ly);
            if (owned_by_upper != is_upper_owner) continue;
            push_capsule(plan->spiral_ramps, p0[0], p0[1] + 1.9f, p0[2], p1[0], p1[1] + 1.9f, p1[2], kRampRad, kRampRad,
                         true, p0[1], p1[1], true);
        }

        const float door_in_x = hc_x + cx_sign * 5.0f;
        const float door_in_z = hc_z + cz_sign * 5.0f;
        if (is_upper_owner) {
            const auto top_pt = helix_pt(kSteps);
            push_capsule(plan->spiral_ramps, door_in_x, floor_up + 2.0f, door_in_z, top_pt[0], top_pt[1] + 1.9f,
                         top_pt[2], 2.45f, kRampRad, true, floor_up, top_pt[1], true);
            plan->lights.push_back({top_pt[0], top_pt[1] + 2.5f, top_pt[2], 14.0f, 1.00f, 0.64f, 0.28f, 1.95f});
            const auto mid_u = helix_pt(20);
            plan->lights.push_back({mid_u[0], mid_u[1] + 2.4f, mid_u[2], 13.0f, 1.00f, 0.60f, 0.24f, 1.85f});
        } else {
            const auto bot_pt = helix_pt(0);
            push_capsule(plan->spiral_ramps, door_in_x, floor_dn + 2.0f, door_in_z, bot_pt[0], bot_pt[1] + 1.9f,
                         bot_pt[2], 2.45f, kRampRad, true, floor_dn, bot_pt[1], true);
            plan->lights.push_back({bot_pt[0], bot_pt[1] + 2.5f, bot_pt[2], 14.0f, 0.42f, 0.84f, 1.00f, 1.85f});
            const auto mid_l = helix_pt(8);
            plan->lights.push_back({mid_l[0], mid_l[1] + 2.4f, mid_l[2], 13.0f, 0.42f, 0.82f, 1.00f, 1.75f});
        }
    };

    if (pd.open) add_shared_vertical_connection(pd, 0.0f, true);
    if (pu.open) add_shared_vertical_connection(pu, kChunkM, false);

    // Concealed SecretHollowVault behind exact 0.85 m ashlar wall from DungeonPlan (§10.2, AP3-B6)
    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        const float wall_hx = plan->hub_rx * 0.78f;
        const float sv_r = 1.75f;
        const std::int32_t plan_thick_mm =
            (plan->has_dungeon_plan && plan->dungeon_plan.secret_vault_room < plan->dungeon_plan.rooms.size() &&
             plan->dungeon_plan.rooms[plan->dungeon_plan.secret_vault_room].secret_wall_thickness_mm > 0)
                ? plan->dungeon_plan.rooms[plan->dungeon_plan.secret_vault_room].secret_wall_thickness_mm
                : 850;
        const float wall_thick = static_cast<float>(plan_thick_mm) * 0.001f; // Exact 0.85 m ashlar wall
        const float out_d = wall_hx + wall_thick + sv_r;
        const std::array<std::pair<float, float>, 8> cands = {{{-out_d, 5.8f},
                                                               {out_d, 5.8f},
                                                               {-out_d, -5.8f},
                                                               {out_d, -5.8f},
                                                               {5.8f, -out_d},
                                                               {-5.8f, -out_d},
                                                               {5.8f, out_d},
                                                               {-5.8f, out_d}}};
        for (std::size_t ci = 0; ci < cands.size(); ++ci) {
            const float vx = plan->hub_lx + cands[ci].first;
            const float vz = plan->hub_lz + cands[ci].second;
            bool clear = true;
            if (ci < 4u) {
                if (cands[ci].first < 0.0f && plan->portal_w &&
                    std::fabs(vz - plan->portal_w_u) < plan->portal_w_r + 2.4f)
                    clear = false;
                if (cands[ci].first > 0.0f && plan->portal_e &&
                    std::fabs(vz - plan->portal_e_u) < plan->portal_e_r + 2.4f)
                    clear = false;
            } else {
                if (cands[ci].second < 0.0f && plan->portal_n &&
                    std::fabs(vx - plan->portal_n_u) < plan->portal_n_r + 2.4f)
                    clear = false;
                if (cands[ci].second > 0.0f && plan->portal_s &&
                    std::fabs(vx - plan->portal_s_u) < plan->portal_s_r + 2.4f)
                    clear = false;
            }
            if (plan->portal_down && det_hypot_f(vx - plan->down_shaft_lx, vz - plan->down_shaft_lz) < 5.6f)
                clear = false;
            if (plan->portal_up && det_hypot_f(vx - plan->up_shaft_lx, vz - plan->up_shaft_lz) < 5.6f) clear = false;
            for (const auto& r : plan->spiral_ramps) {
                if (det_hypot_f(vx - 0.5f * (r.ax + r.bx), vz - 0.5f * (r.az + r.bz)) < 5.2f) clear = false;
            }
            if (clear) {
                plan->has_secret_vault = true;
                plan->secret_vault_lx = vx;
                plan->secret_vault_ly = plan->floor_ly + 1.85f;
                plan->secret_vault_lz = vz;
                plan->secret_vault_r = sv_r;
                plan->lights.push_back({vx, plan->floor_ly + 1.8f, vz, 8.5f, 1.00f, 0.78f, 0.28f, 1.9f});
                break;
            }
        }
    }

    std::vector<CarvedRoom> carved_rooms;
    // Build chunk-local AABB-pruned SdfGraph CSG geometry driven directly by the active planner (§7.1, AP2-D22,
    // AP3-D1..D4)
    {
        auto sg = std::make_shared<geometry::SdfGraph>();
        std::vector<geometry::SdfGraph::NodeId> csg_items;
        AabbMm csg_box{Vec3Mm{kChunkExtentMm, kChunkExtentMm, kChunkExtentMm}, Vec3Mm{0, 0, 0}};
        auto unite_node = [&](geometry::SdfGraph::NodeId nid, const AabbMm& nb) {
            if (nid == geometry::SdfGraph::kInvalidNode) return;
            csg_box = csg_items.empty() ? nb : AabbMm::unite(csg_box, nb);
            csg_items.push_back(nid);
        };
        const std::int64_t floor_mm =
            static_cast<std::int64_t>(std::llround(static_cast<double>(plan->floor_ly) * 1000.0));
        auto conflicts_with_vertical_access = [&](Vec3Mm ctr_mm, std::int64_t rad_xz_mm) -> bool {
            const float cx_m = static_cast<float>(ctr_mm.x) * 0.001f;
            const float cz_m = static_cast<float>(ctr_mm.z) * 0.001f;
            const float pad_m = static_cast<float>(rad_xz_mm) * 0.001f;
            if (plan->portal_down && det_hypot_f(cx_m - plan->down_shaft_lx, cz_m - plan->down_shaft_lz) <
                                         plan->down_shaft_r + pad_m + 1.8f) {
                return true;
            }
            if (plan->portal_up &&
                det_hypot_f(cx_m - plan->up_shaft_lx, cz_m - plan->up_shaft_lz) < plan->up_shaft_r + pad_m + 1.8f) {
                return true;
            }
            for (const auto& r : plan->spiral_ramps) {
                const float mx = 0.5f * (r.ax + r.bx);
                const float mz = 0.5f * (r.az + r.bz);
                if (det_hypot_f(cx_m - mx, cz_m - mz) < pad_m + 2.8f) return true;
            }
            return false;
        };

        if (plan->archetype == ChunkArchetype::AncientDungeon ||
            plan->archetype == ChunkArchetype::SubterraneanSettlement) {
            // Carve ALL planned DungeonPlan non-secret chambers at their multi-elevation bounds & open edges
            // directly into SdfGraph (§10.2, AP3-D1, AP2-D22), strictly preserving the 0.85 m sealed ashlar wall
            // around SecretHollowVault & spiral ramp floors.
            if (plan->archetype == ChunkArchetype::AncientDungeon && plan->has_dungeon_plan) {
                const std::int64_t ox_g = gcx * kChunkExtentMm;
                const std::int64_t oy_g = gcy * kChunkExtentMm;
                const std::int64_t oz_g = gcz * kChunkExtentMm;
                const std::int64_t hub_x_mm =
                    static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_lx) * 1000.0));
                const std::int64_t hub_z_mm =
                    static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_lz) * 1000.0));
                const std::int64_t svx_mm =
                    static_cast<std::int64_t>(std::llround(static_cast<double>(plan->secret_vault_lx) * 1000.0));
                const std::int64_t svz_mm =
                    static_cast<std::int64_t>(std::llround(static_cast<double>(plan->secret_vault_lz) * 1000.0));
                carved_rooms.reserve(plan->dungeon_plan.rooms.size());
                // The floor of the way from the hall to the portcullis, every 200 mm: no room and no door that crosses
                // the way may cut it lower, or nobody could walk up to the gate. A door that climbed through it would
                // leave a pit, so the rooms of such a door are raised to the way.
                std::vector<Vec3Mm> gate_way_mm;
                if (plan->has_portcullis_gate) {
                    const auto way = std::find_if(plan->horiz_capsules.begin(), plan->horiz_capsules.end(),
                                                  [](const SdfCapsule3f& c) { return c.bz == -3.2f; });
                    if (way != plan->horiz_capsules.end()) {
                        const Vec3Mm end{std::llround(static_cast<double>(way->bx) * 1000.0),
                                         std::llround(static_cast<double>(way->floor_b) * 1000.0),
                                         std::llround(static_cast<double>(way->bz) * 1000.0)};
                        const std::int64_t long_mm = hub_z_mm - end.z;
                        for (std::int64_t on = 0; on <= long_mm; on += 200LL) {
                            gate_way_mm.push_back(Vec3Mm{hub_x_mm + (end.x - hub_x_mm) * on / long_mm,
                                                         floor_mm + (end.y - floor_mm) * on / long_mm, hub_z_mm - on});
                        }
                    }
                }
                constexpr std::int64_t kGateWayHalfMm = 1'500LL;
                for (std::size_t ri = 0; ri < plan->dungeon_plan.rooms.size(); ++ri) {
                    const auto& rm = plan->dungeon_plan.rooms[ri];
                    if (rm.id == plan->dungeon_plan.secret_vault_room ||
                        rm.role == generation::constructed::DungeonRoomRole::SecretHollowVault) {
                        continue;
                    }
                    const std::int64_t raw_min_x =
                        std::clamp<std::int64_t>(rm.bounds.min.x - ox_g, 4'200LL, kChunkExtentMm - 7'200LL);
                    const std::int64_t raw_max_x =
                        std::clamp<std::int64_t>(rm.bounds.max.x - ox_g, raw_min_x + 2'600LL, kChunkExtentMm - 4'200LL);
                    const std::int64_t raw_min_z =
                        std::clamp<std::int64_t>(rm.bounds.min.z - oz_g, 4'200LL, kChunkExtentMm - 7'200LL);
                    const std::int64_t raw_max_z =
                        std::clamp<std::int64_t>(rm.bounds.max.z - oz_g, raw_min_z + 2'600LL, kChunkExtentMm - 4'200LL);
                    const std::int64_t mid_x = (raw_min_x + raw_max_x) / 2;
                    const std::int64_t mid_z = (raw_min_z + raw_max_z) / 2;
                    const std::int64_t hx = std::min<std::int64_t>(3'000LL, (raw_max_x - raw_min_x) / 2);
                    const std::int64_t hz = std::min<std::int64_t>(3'000LL, (raw_max_z - raw_min_z) / 2);
                    const bool overlaps_hub =
                        (std::llabs(mid_x - hub_x_mm) < hx + 7'500LL) && (std::llabs(mid_z - hub_z_mm) < hz + 7'500LL);
                    const std::int64_t min_y_clamp = overlaps_hub ? floor_mm : 2'600LL;
                    const std::int64_t max_y_clamp =
                        overlaps_hub ? std::min<std::int64_t>(kChunkExtentMm - 3'000LL, floor_mm + 5'800LL)
                                     : (kChunkExtentMm - 3'000LL);
                    const std::int64_t max_y_lo = overlaps_hub ? floor_mm : (kChunkExtentMm - 6'400LL);
                    Vec3Mm rmin{raw_min_x, std::clamp<std::int64_t>(rm.bounds.min.y - oy_g, min_y_clamp, max_y_lo),
                                raw_min_z};
                    Vec3Mm rmax{raw_max_x,
                                std::clamp<std::int64_t>(rm.bounds.max.y - oy_g, rmin.y + 3'200LL, max_y_clamp),
                                raw_max_z};
                    Vec3Mm ctr{(rmin.x + rmax.x) / 2, (rmin.y + rmax.y) / 2, (rmin.z + rmax.z) / 2};
                    Vec3Mm he{hx, std::min<std::int64_t>(2'200LL, (rmax.y - rmin.y) / 2), hz};
                    std::int64_t way_high_mm = rmin.y;
                    for (const Vec3Mm& w : gate_way_mm) {
                        if (std::llabs(w.x - ctr.x) < he.x + kGateWayHalfMm &&
                            std::llabs(w.z - ctr.z) < he.z + kGateWayHalfMm && ctr.y + he.y > w.y - 600LL)
                            way_high_mm = std::max(way_high_mm, w.y);
                    }
                    if (way_high_mm > rmin.y) {
                        rmin.y = way_high_mm;
                        rmax.y = std::max<std::int64_t>(rmax.y, rmin.y + 3'200LL);
                        ctr.y = (rmin.y + rmax.y) / 2;
                        he.y = std::min<std::int64_t>(2'200LL, (rmax.y - rmin.y) / 2);
                    }
                    if (plan->has_secret_vault) {
                        const std::int64_t dx_sv = std::llabs(ctr.x - svx_mm);
                        const std::int64_t dz_sv = std::llabs(ctr.z - svz_mm);
                        if (dx_sv < he.x + 4'200LL && dz_sv < he.z + 4'200LL) continue;
                    }
                    if (conflicts_with_vertical_access(ctr, std::max(he.x, he.z))) continue;
                    const std::int64_t room_floor = std::max<std::int64_t>(overlaps_hub ? floor_mm : 2'400LL, rmin.y);
                    carved_rooms.push_back(CarvedRoom{rm.id, ctr, he, room_floor});
                }
                struct Door {
                    CarvedRoom *from{nullptr}, *to{nullptr};
                    bool overlaps_hub{false};
                };
                auto door_of = [&](const auto& ed) -> std::optional<Door> {
                    if (ed.concealed_secret_wall) return std::nullopt;
                    Door door;
                    for (CarvedRoom& room : carved_rooms) {
                        if (room.id == ed.from) door.from = &room;
                        if (room.id == ed.to) door.to = &room;
                    }
                    if (door.from == nullptr || door.to == nullptr) return std::nullopt;
                    const Vec3Mm a = door.from->center_mm, b = door.to->center_mm;
                    const Vec3Mm mid{(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2};
                    if (plan->has_secret_vault && std::llabs(mid.x - svx_mm) < 4'500LL &&
                        std::llabs(mid.z - svz_mm) < 4'500LL) {
                        return std::nullopt;
                    }
                    door.overlaps_hub =
                        (std::llabs(mid.x - hub_x_mm) < 6'500LL) && (std::llabs(mid.z - hub_z_mm) < 6'500LL);
                    if (door.overlaps_hub && (mid.y > floor_mm + 5'400LL || mid.y < floor_mm + 600LL)) {
                        return std::nullopt;
                    }
                    if (conflicts_with_vertical_access(mid, 1'800LL)) return std::nullopt;
                    return door;
                };
                for (bool raised = !gate_way_mm.empty(); raised;) {
                    raised = false;
                    for (const auto& ed : plan->dungeon_plan.edges) {
                        const auto door = door_of(ed);
                        if (!door) continue;
                        const Vec3Mm a = door->from->center_mm, b = door->to->center_mm;
                        const std::int64_t run_x = b.x - a.x, run_z = b.z - a.z;
                        const std::int64_t run2 = std::max<std::int64_t>(run_x * run_x + run_z * run_z, 1LL);
                        std::int64_t way_high_mm = 0LL;
                        for (const Vec3Mm& w : gate_way_mm) {
                            const std::int64_t along =
                                std::clamp<std::int64_t>((w.x - a.x) * run_x + (w.z - a.z) * run_z, 0LL, run2);
                            const std::int64_t aside_x = a.x + run_x * along / run2 - w.x;
                            const std::int64_t aside_z = a.z + run_z * along / run2 - w.z;
                            constexpr std::int64_t kApartMm = 1'450LL + kGateWayHalfMm;
                            if (aside_x * aside_x + aside_z * aside_z < kApartMm * kApartMm &&
                                std::max(a.y, b.y) + 1'450LL > w.y - 600LL)
                                way_high_mm = std::max(way_high_mm, w.y);
                        }
                        for (CarvedRoom* room : {door->from, door->to}) {
                            const std::int64_t up_mm = way_high_mm - room->floor_mm();
                            if (up_mm <= 0LL) continue;
                            room->center_mm.y += up_mm;
                            room->lowest_mm += up_mm;
                            raised = true;
                        }
                    }
                }
                for (const CarvedRoom& room : carved_rooms) {
                    const Vec3Mm ctr = room.center_mm, he = room.half_mm;
                    const auto rbox = sg->add_scoped_floor(sg->add_box(ctr, he), room.lowest_mm);
                    unite_node(rbox, AabbMm{Vec3Mm{ctr.x - he.x - 800, room.lowest_mm - 1200, ctr.z - he.z - 800},
                                            Vec3Mm{ctr.x + he.x + 800, ctr.y + he.y + 800, ctr.z + he.z + 800}});
                }
                for (const auto& ed : plan->dungeon_plan.edges) {
                    const auto ends = door_of(ed);
                    if (!ends) continue;
                    const Vec3Mm a = ends->from->center_mm, b = ends->to->center_mm;
                    const std::int64_t min_df = ends->overlaps_hub ? floor_mm : 2'400LL;
                    const auto door =
                        sg->add_capsule(a, b, 1'450LL, 1'450LL, true, std::max<std::int64_t>(min_df, a.y - 1'450LL),
                                        std::max<std::int64_t>(min_df, b.y - 1'450LL));
                    unite_node(door, AabbMm{Vec3Mm{std::min(a.x, b.x) - 2'000, std::min(a.y, b.y) - 2'000,
                                                   std::min(a.z, b.z) - 2'000},
                                            Vec3Mm{std::max(a.x, b.x) + 2'000, std::max(a.y, b.y) + 2'000,
                                                   std::max(a.z, b.z) + 2'000}});
                }
            }
        } else if (plan->archetype == ChunkArchetype::DelverMine && plan->has_mine_plan) {
            // Carve mined MineExtractionBlocks, haulage drifts & exploratory crosscuts into SdfGraph (AP3-D2, AP2-D22)
            for (const auto& blk : plan->mine_plan_v3.base.blocks) {
                if (!blk.mined) continue;
                const Vec3Mm c_mm{
                    std::clamp<std::int64_t>(blk.center_mm.x, 4'500LL, kChunkExtentMm - 4'500LL),
                    std::clamp<std::int64_t>(blk.center_mm.y, floor_mm + 2'000LL, kChunkExtentMm - 4'500LL),
                    std::clamp<std::int64_t>(blk.center_mm.z, 4'500LL, kChunkExtentMm - 4'500LL)};
                if (conflicts_with_vertical_access(c_mm, 3'000LL)) continue;
                const auto stope = sg->add_scoped_floor(sg->add_box(c_mm, Vec3Mm{2'800, 2'000, 2'800}),
                                                        std::max<std::int64_t>(floor_mm, c_mm.y - 1'800LL));
                unite_node(stope, AabbMm{Vec3Mm{c_mm.x - 3'400, floor_mm - 1'200, c_mm.z - 3'400},
                                         Vec3Mm{c_mm.x + 3'400, c_mm.y + 2'600, c_mm.z + 3'400}});
            }
            std::size_t carved_drifts = 0u;
            for (const auto& [a, b] : plan->mine_plan_v3.base.haulage_drifts) {
                if (carved_drifts >= 16u) break;
                const Vec3Mm pa{std::clamp<std::int64_t>(a.x, 4'500LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(a.y, floor_mm + 1'800LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(a.z, 4'500LL, kChunkExtentMm - 4'500LL)};
                const Vec3Mm pb{std::clamp<std::int64_t>(b.x, 4'500LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(b.y, floor_mm + 1'800LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(b.z, 4'500LL, kChunkExtentMm - 4'500LL)};
                if (conflicts_with_vertical_access(Vec3Mm{(pa.x + pb.x) / 2, (pa.y + pb.y) / 2, (pa.z + pb.z) / 2},
                                                   1'800LL))
                    continue;
                const auto drift =
                    sg->add_capsule(pa, pb, 1'650LL, 1'650LL, true, std::max<std::int64_t>(floor_mm, pa.y - 1'500LL),
                                    std::max<std::int64_t>(floor_mm, pb.y - 1'500LL));
                unite_node(drift,
                           AabbMm{Vec3Mm{std::min(pa.x, pb.x) - 2'200, floor_mm - 1'200, std::min(pa.z, pb.z) - 2'200},
                                  Vec3Mm{std::max(pa.x, pb.x) + 2'200, std::max(pa.y, pb.y) + 2'200,
                                         std::max(pa.z, pb.z) + 2'200}});
                ++carved_drifts;
            }
            const std::int64_t m_hub_x =
                static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_lx) * 1000.0));
            const std::int64_t m_hub_z =
                static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_lz) * 1000.0));
            std::size_t carved_soughs = 0u;
            for (const auto& [sa, sb] : plan->mine_plan_v3.base.drainage_soughs) {
                if (carved_soughs >= 2u) break;
                const Vec3Mm pa{std::clamp<std::int64_t>(sa.x, 4'500LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(sa.y, floor_mm + 900LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(sa.z, 4'500LL, kChunkExtentMm - 4'500LL)};
                const Vec3Mm pb{std::clamp<std::int64_t>(sb.x, 4'500LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(sb.y, floor_mm + 900LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(sb.z, 4'500LL, kChunkExtentMm - 4'500LL)};
                const Vec3Mm smid{(pa.x + pb.x) / 2, (pa.y + pb.y) / 2, (pa.z + pb.z) / 2};
                if (conflicts_with_vertical_access(smid, 1'200LL)) continue;
                const bool near_hub =
                    (std::llabs(smid.x - m_hub_x) < 5'000LL) && (std::llabs(smid.z - m_hub_z) < 5'000LL);
                const std::int64_t sfloor = near_hub ? floor_mm : 2'400LL;
                const auto sough =
                    sg->add_capsule(pa, pb, 850LL, 850LL, true, std::max<std::int64_t>(sfloor, pa.y - 850LL),
                                    std::max<std::int64_t>(sfloor, pb.y - 850LL));
                unite_node(sough,
                           AabbMm{Vec3Mm{std::min(pa.x, pb.x) - 1'400, sfloor - 1'000, std::min(pa.z, pb.z) - 1'400},
                                  Vec3Mm{std::max(pa.x, pb.x) + 1'400, std::max(pa.y, pb.y) + 1'400,
                                         std::max(pa.z, pb.z) + 1'400}});
                ++carved_soughs;
            }
            for (const auto& [a, b] : plan->mine_plan_v3.base.exploratory_crosscuts) {
                const Vec3Mm pa{std::clamp<std::int64_t>(a.x, 4'500LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(a.y, floor_mm + 1'600LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(a.z, 4'500LL, kChunkExtentMm - 4'500LL)};
                const Vec3Mm pb{std::clamp<std::int64_t>(b.x, 4'500LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(b.y, floor_mm + 1'600LL, kChunkExtentMm - 4'500LL),
                                std::clamp<std::int64_t>(b.z, 4'500LL, kChunkExtentMm - 4'500LL)};
                if (conflicts_with_vertical_access(Vec3Mm{(pa.x + pb.x) / 2, (pa.y + pb.y) / 2, (pa.z + pb.z) / 2},
                                                   1'400LL))
                    continue;
                const auto xcut =
                    sg->add_capsule(pa, pb, 1'250LL, 1'150LL, true, std::max<std::int64_t>(floor_mm, pa.y - 1'150LL),
                                    std::max<std::int64_t>(floor_mm, pb.y - 1'150LL));
                unite_node(xcut,
                           AabbMm{Vec3Mm{std::min(pa.x, pb.x) - 1'800, floor_mm - 1'200, std::min(pa.z, pb.z) - 1'800},
                                  Vec3Mm{std::max(pa.x, pb.x) + 1'800, std::max(pa.y, pb.y) + 1'800,
                                         std::max(pa.z, pb.z) + 1'800}});
            }
        } else if (plan->has_cave_skeleton) {
            // Sweep CaveSkeleton B-spline passages resolved by incremental ALG-ENCOUNTER-NWAY-v3 admission (§6.2)
            // alongside chunk-level River features, strictly floored at floor_mm and clear of vertical access.
            const std::size_t max_edges = std::min<std::size_t>(6u, plan->cave_skeleton.edges.size());
            struct PendingSweep {
                std::size_t feat_idx{};
                std::int32_t r_clamped{};
                geometry::PassageProfile profile{};
            };
            std::vector<PendingSweep> admitted_sweeps;
            std::vector<generation::speleogenesis::PassageFeature3D> admitted_feats;
            std::array<std::uint8_t, 24> cscope{};
            encode_i64_le(cscope.data() + 0, gcx);
            encode_i64_le(cscope.data() + 8, gcy);
            encode_i64_le(cscope.data() + 16, gcz);

            if (plan->has_water) {
                generation::speleogenesis::PassageFeature3D rf{};
                rf.feature_id = 0x52495645ull << 32;
                rf.local_ordinal = 0u;
                rf.p0_mm = Vec3Mm{4'800LL, std::max<std::int64_t>(floor_mm + 1'200LL, 8'000LL), 16'384LL};
                rf.p1_mm =
                    Vec3Mm{kChunkExtentMm - 4'800LL, std::max<std::int64_t>(floor_mm + 1'200LL, 8'000LL), 16'384LL};
                rf.radius_mm = 1'600;
                rf.hydro_committed = true;
                rf.res_priority = 4u;
                rf.history_age = 10ull;
                rf.allows_intersection = true;
                rf.rock_gsi = plan->geo.effective_gsi;
                rf.stable_feature_id = derive_stable_id(world_key_, "ISLWE/CAVE/SKELETON", cscope, 100u);
                rf.kind = generation::speleogenesis::PassageFeatureKind::River;
                admitted_feats.push_back(rf);
            }

            const AabbMm chunk_env{
                Vec3Mm{4'800LL, std::min<std::int64_t>(floor_mm, kChunkExtentMm - 8'000LL), 4'800LL},
                Vec3Mm{kChunkExtentMm - 4'800LL, kChunkExtentMm - 4'800LL, kChunkExtentMm - 4'800LL}};
            const std::int32_t hyd_head_m = plan->has_water ? 8 : 0;
            const auto prof = generation::speleogenesis::canonical_vertical_profile(plan->region_profile_id);
            generation::speleogenesis::NWayEncounterResult final_nway{};
            final_nway.converged = true;

            for (std::size_t ei = 0; ei < max_edges && admitted_sweeps.size() < 3u; ++ei) {
                const auto& e = plan->cave_skeleton.edges[ei];
                if (e.control_points.size() < 2u) continue;
                std::vector<Vec3Mm> clamped_pts;
                clamped_pts.reserve(e.control_points.size());
                const std::int32_t r_clamped = std::clamp<std::int32_t>(e.radius_mm, 1'600, 2'800);
                bool hit_vertical = false;
                for (const auto& pt : e.control_points) {
                    const Vec3Mm cp{std::clamp<std::int64_t>(pt.x, 4'800LL, kChunkExtentMm - 4'800LL),
                                    std::clamp<std::int64_t>(pt.y, floor_mm + r_clamped, kChunkExtentMm - 4'800LL),
                                    std::clamp<std::int64_t>(pt.z, 4'800LL, kChunkExtentMm - 4'800LL)};
                    if (conflicts_with_vertical_access(cp, r_clamped)) {
                        hit_vertical = true;
                        break;
                    }
                    clamped_pts.push_back(cp);
                }
                if (hit_vertical || clamped_pts.size() < 2u) continue;
                generation::speleogenesis::PassageFeature3D pf{};
                pf.feature_id = (0x43415645ull << 32) | static_cast<std::uint64_t>(ei);
                pf.p0_mm = clamped_pts.front();
                pf.p1_mm = clamped_pts.back();
                pf.radius_mm = r_clamped;
                pf.res_priority = 1u;
                pf.history_age = 100ull + ei;
                pf.allows_intersection = (e.profile == geometry::PassageProfile::Canyon) || e.is_jumpable_chasm;
                pf.rock_gsi = plan->geo.effective_gsi;
                pf.historical_breach_candidate = (plan->geo.effective_gsi < 55 && ei >= 1u);
                pf.stable_feature_id = derive_stable_id(world_key_, "ISLWE/CAVE/SKELETON", cscope, ei);
                pf.kind = generation::speleogenesis::PassageFeatureKind::Cave;
                pf.node_a = e.from;
                pf.node_b = e.to;
                if (clamped_pts.size() >= 4u) {
                    pf.spline_cps = {clamped_pts[0], clamped_pts[1], clamped_pts[2], clamped_pts[3]};
                } else {
                    pf.spline_cps = {clamped_pts.front(), clamped_pts.front(), clamped_pts.back(), clamped_pts.back()};
                }
                pf.has_spline = true;

                auto trial = admitted_feats;
                trial.push_back(pf);
                for (std::size_t k = 0; k < trial.size(); ++k) {
                    trial[k].local_ordinal = static_cast<std::uint32_t>(k);
                }
                if (trial.size() >= 2u) {
                    const auto trial_nway = generation::speleogenesis::resolve_nway_encounters(
                        world_key_, trial, chunk_env, prof, kBrickVoxelMm, hyd_head_m, 8u, 0u);
                    // Strictly honour converged: never admit or carve an un-converged candidate sweep (§6.2).
                    if (!trial_nway.converged) continue;
                    for (const auto& rf : trial_nway.resolved_features) {
                        if (rf.local_ordinal < trial.size()) {
                            trial[rf.local_ordinal] = rf;
                        }
                    }
                    final_nway = trial_nway;
                }
                admitted_sweeps.push_back(PendingSweep{trial.size() - 1u, r_clamped, e.profile});
                admitted_feats = std::move(trial);
            }

            plan->encounters_converged = plan->encounters_converged && final_nway.converged;
            for (const auto& er : final_nway.resolutions) {
                plan->encounter_resolutions.push_back(er);
                if (er.disposition == generation::speleogenesis::EncounterDisposition::Intersect) {
                    plan->encounter_junction_lobes_mm.push_back(er.encounter_pos_mm);
                    const Vec3Mm jp{
                        std::clamp<std::int64_t>(er.encounter_pos_mm.x, 4'800LL, kChunkExtentMm - 4'800LL),
                        std::clamp<std::int64_t>(er.encounter_pos_mm.y, floor_mm + 1'600LL, kChunkExtentMm - 4'800LL),
                        std::clamp<std::int64_t>(er.encounter_pos_mm.z, 4'800LL, kChunkExtentMm - 4'800LL)};
                    if (!conflicts_with_vertical_access(jp, 1'600LL)) {
                        const auto jcap = sg->add_capsule(jp, Vec3Mm{jp.x, jp.y + 400LL, jp.z}, 1'600LL, 1'600LL, true,
                                                          std::max<std::int64_t>(floor_mm, jp.y - 1'600LL),
                                                          std::max<std::int64_t>(floor_mm, jp.y - 1'600LL));
                        unite_node(jcap, AabbMm{Vec3Mm{jp.x - 2'000LL, floor_mm - 1'200LL, jp.z - 2'000LL},
                                                Vec3Mm{jp.x + 2'000LL, jp.y + 2'400LL, jp.z + 2'000LL}});
                    }
                } else if (er.disposition ==
                           generation::speleogenesis::EncounterDisposition::ReserveForHistoricalBreach) {
                    // Preserve solid septum without breaching; record locus for Gamma/Theta (§6.2).
                    plan->reserved_breach_loci_mm.push_back(er.encounter_pos_mm);
                }
            }

            std::vector<std::pair<Vec3Mm, std::int32_t>> accepted_mids;
            for (const auto& psw : admitted_sweeps) {
                const auto& f = admitted_feats[psw.feat_idx];
                std::vector<Vec3Mm> resolved_pts = {f.spline_cps[0], f.spline_cps[1], f.spline_cps[2], f.spline_cps[3]};
                std::vector<std::int32_t> rads(4u, psw.r_clamped);
                AabbMm eb{Vec3Mm{kChunkExtentMm, kChunkExtentMm, kChunkExtentMm}, Vec3Mm{0, 0, 0}};
                for (const auto& cp : resolved_pts) {
                    eb.min.x = std::min(eb.min.x, cp.x - psw.r_clamped * 2);
                    eb.min.y = std::min<std::int64_t>(eb.min.y, floor_mm - 1'200LL);
                    eb.min.z = std::min(eb.min.z, cp.z - psw.r_clamped * 2);
                    eb.max.x = std::max(eb.max.x, cp.x + psw.r_clamped * 2);
                    eb.max.y = std::max(eb.max.y, cp.y + psw.r_clamped * 2);
                    eb.max.z = std::max(eb.max.z, cp.z + psw.r_clamped * 2);
                }
                const Vec3Mm mid{(resolved_pts.front().x + resolved_pts.back().x) / 2,
                                 (resolved_pts.front().y + resolved_pts.back().y) / 2,
                                 (resolved_pts.front().z + resolved_pts.back().z) / 2};
                bool overlaps_existing = false;
                for (const auto& [am, ar] : accepted_mids) {
                    const std::int64_t dx = mid.x - am.x, dy = mid.y - am.y, dz = mid.z - am.z;
                    const std::int64_t min_d = static_cast<std::int64_t>(psw.r_clamped) + 1'600LL;
                    if (dx * dx + dy * dy + dz * dz < min_d * min_d) {
                        overlaps_existing = true;
                        break;
                    }
                    (void)ar;
                }
                if (overlaps_existing) continue;
                accepted_mids.emplace_back(mid, psw.r_clamped);
                const auto raw_sw =
                    sg->add_scoped_floor(sg->add_sweep(resolved_pts, rads, psw.profile, false, 0LL), floor_mm);
                const auto sw = sg->add_warp(raw_sw, 180LL, 2'400LL, 701u);
                unite_node(sw, eb.expand(320LL));
            }
        }

        // Incremental ALG-ENCOUNTER-NWAY-v3 (§6.2) admission for constructed archetypes (Mine / Dungeon / Settlement
        // Road) interacting with chunk-local River and CaveSkeleton features without moving hard_lock corridors or
        // breaching SecretHollowVault.
        if (plan->archetype == ChunkArchetype::AncientDungeon || plan->archetype == ChunkArchetype::DelverMine ||
            plan->archetype == ChunkArchetype::SubterraneanSettlement) {
            std::vector<generation::speleogenesis::PassageFeature3D> admitted_arch;
            std::array<std::uint8_t, 24> cscope{};
            encode_i64_le(cscope.data() + 0, gcx);
            encode_i64_le(cscope.data() + 8, gcy);
            encode_i64_le(cscope.data() + 16, gcz);

            generation::speleogenesis::PassageFeature3D af{};
            af.feature_id = 0x41524348ull << 32;
            af.local_ordinal = 0u;
            af.p0_mm = Vec3Mm{16'384LL, std::max<std::int64_t>(floor_mm + 1'800LL, 9'000LL), 4'800LL};
            af.p1_mm = Vec3Mm{16'384LL, std::max<std::int64_t>(floor_mm + 1'800LL, 9'000LL), kChunkExtentMm - 4'800LL};
            if (plan->archetype == ChunkArchetype::DelverMine && plan->has_mine_plan &&
                !plan->mine_plan_v3.base.haulage_drifts.empty()) {
                const auto& [da, db] = plan->mine_plan_v3.base.haulage_drifts.front();
                af.p0_mm = Vec3Mm{std::clamp<std::int64_t>(da.x, 4'800LL, kChunkExtentMm - 4'800LL),
                                  std::clamp<std::int64_t>(da.y, floor_mm + 1'800LL, kChunkExtentMm - 4'800LL),
                                  std::clamp<std::int64_t>(da.z, 4'800LL, kChunkExtentMm - 4'800LL)};
                af.p1_mm = Vec3Mm{std::clamp<std::int64_t>(db.x, 4'800LL, kChunkExtentMm - 4'800LL),
                                  std::clamp<std::int64_t>(db.y, floor_mm + 1'800LL, kChunkExtentMm - 4'800LL),
                                  std::clamp<std::int64_t>(db.z, 4'800LL, kChunkExtentMm - 4'800LL)};
            } else if (plan->archetype == ChunkArchetype::AncientDungeon && plan->has_dungeon_plan &&
                       !plan->dungeon_plan.rooms.empty()) {
                const auto& r0 = plan->dungeon_plan.rooms.front();
                const std::int64_t ox_g = gcx * kChunkExtentMm;
                const std::int64_t oz_g = gcz * kChunkExtentMm;
                const std::int64_t rx = std::clamp<std::int64_t>((r0.bounds.min.x + r0.bounds.max.x) / 2 - ox_g,
                                                                 4'800LL, kChunkExtentMm - 4'800LL);
                const std::int64_t rz = std::clamp<std::int64_t>((r0.bounds.min.z + r0.bounds.max.z) / 2 - oz_g,
                                                                 4'800LL, kChunkExtentMm - 4'800LL);
                const std::int64_t ry = std::max<std::int64_t>(floor_mm + 1'800LL, 9'000LL);
                af.p0_mm = Vec3Mm{rx, ry, 4'800LL};
                af.p1_mm = Vec3Mm{rx, ry, std::max<std::int64_t>(rz, kChunkExtentMm - 4'800LL)};
            }
            af.radius_mm = 1'600;
            af.hard_lock = true;
            af.res_priority = 2u;
            af.history_age = 500ull;
            af.allows_intersection = true;
            af.rock_gsi = plan->geo.effective_gsi;
            af.stable_feature_id = derive_stable_id(world_key_, "ISLWE/CAVE/SKELETON", cscope, 101u);
            af.kind = (plan->archetype == ChunkArchetype::DelverMine)
                          ? generation::speleogenesis::PassageFeatureKind::Mine
                          : (plan->archetype == ChunkArchetype::AncientDungeon
                                 ? generation::speleogenesis::PassageFeatureKind::Dungeon
                                 : generation::speleogenesis::PassageFeatureKind::Road);
            admitted_arch.push_back(af);

            const AabbMm chunk_env{
                Vec3Mm{4'800LL, std::min<std::int64_t>(floor_mm, kChunkExtentMm - 8'000LL), 4'800LL},
                Vec3Mm{kChunkExtentMm - 4'800LL, kChunkExtentMm - 4'800LL, kChunkExtentMm - 4'800LL}};
            const std::int32_t hyd_head_m = plan->has_water ? 8 : 0;
            const auto prof = generation::speleogenesis::canonical_vertical_profile(plan->region_profile_id);
            generation::speleogenesis::NWayEncounterResult final_arch_nway{};
            final_arch_nway.converged = true;

            auto try_admit_arch = [&](const generation::speleogenesis::PassageFeature3D& cand) -> bool {
                auto trial = admitted_arch;
                trial.push_back(cand);
                for (std::size_t k = 0; k < trial.size(); ++k) {
                    trial[k].local_ordinal = static_cast<std::uint32_t>(k);
                }
                const auto trial_nway = generation::speleogenesis::resolve_nway_encounters(
                    world_key_, trial, chunk_env, prof, kBrickVoxelMm, hyd_head_m, 8u, 0u);
                if (!trial_nway.converged) return false;
                for (const auto& rf : trial_nway.resolved_features) {
                    if (rf.local_ordinal < trial.size()) {
                        trial[rf.local_ordinal] = rf;
                    }
                }
                final_arch_nway = trial_nway;
                admitted_arch = std::move(trial);
                return true;
            };

            if (plan->has_water) {
                generation::speleogenesis::PassageFeature3D rf{};
                rf.feature_id = 0x52495645ull << 32;
                rf.p0_mm = Vec3Mm{4'800LL, std::max<std::int64_t>(floor_mm + 1'200LL, 8'000LL), 16'384LL};
                rf.p1_mm =
                    Vec3Mm{kChunkExtentMm - 4'800LL, std::max<std::int64_t>(floor_mm + 1'200LL, 8'000LL), 16'384LL};
                rf.radius_mm = 1'600;
                rf.hydro_committed = true;
                rf.res_priority = 4u;
                rf.history_age = 10ull;
                rf.allows_intersection = true;
                rf.rock_gsi = plan->geo.effective_gsi;
                rf.stable_feature_id = derive_stable_id(world_key_, "ISLWE/CAVE/SKELETON", cscope, 100u);
                rf.kind = generation::speleogenesis::PassageFeatureKind::River;
                (void)try_admit_arch(rf);
            }
            if (plan->has_cave_skeleton) {
                const std::size_t max_ce = std::min<std::size_t>(3u, plan->cave_skeleton.edges.size());
                for (std::size_t ei = 0; ei < max_ce; ++ei) {
                    const auto& e = plan->cave_skeleton.edges[ei];
                    if (e.control_points.size() < 2u) continue;
                    const std::int32_t r_clamped = std::clamp<std::int32_t>(e.radius_mm, 1'600, 2'800);
                    auto clamp_cp = [&](Vec3Mm pt) noexcept -> Vec3Mm {
                        return Vec3Mm{std::clamp<std::int64_t>(pt.x, 4'800LL, kChunkExtentMm - 4'800LL),
                                      std::clamp<std::int64_t>(pt.y, floor_mm + r_clamped, kChunkExtentMm - 4'800LL),
                                      std::clamp<std::int64_t>(pt.z, 4'800LL, kChunkExtentMm - 4'800LL)};
                    };
                    generation::speleogenesis::PassageFeature3D pf{};
                    pf.feature_id = (0x43415645ull << 32) | static_cast<std::uint64_t>(ei);
                    pf.p0_mm = clamp_cp(e.control_points.front());
                    pf.p1_mm = clamp_cp(e.control_points.back());
                    pf.radius_mm = r_clamped;
                    pf.res_priority = 1u;
                    pf.history_age = 100ull + ei;
                    pf.allows_intersection = (e.profile == geometry::PassageProfile::Canyon) || e.is_jumpable_chasm;
                    pf.rock_gsi = plan->geo.effective_gsi;
                    pf.historical_breach_candidate = (plan->geo.effective_gsi < 55 && ei >= 1u);
                    pf.stable_feature_id = derive_stable_id(world_key_, "ISLWE/CAVE/SKELETON", cscope, ei);
                    pf.kind = generation::speleogenesis::PassageFeatureKind::Cave;
                    pf.node_a = e.from;
                    pf.node_b = e.to;
                    if (e.control_points.size() >= 4u) {
                        pf.spline_cps = {clamp_cp(e.control_points[0]), clamp_cp(e.control_points[1]),
                                         clamp_cp(e.control_points[2]), clamp_cp(e.control_points[3])};
                    } else {
                        pf.spline_cps = {pf.p0_mm, pf.p0_mm, pf.p1_mm, pf.p1_mm};
                    }
                    pf.has_spline = true;
                    (void)try_admit_arch(pf);
                }
            }
            if (!final_arch_nway.resolutions.empty()) {
                plan->encounters_converged = plan->encounters_converged && final_arch_nway.converged;
                const std::int64_t svx_mm =
                    static_cast<std::int64_t>(std::llround(static_cast<double>(plan->secret_vault_lx) * 1000.0));
                const std::int64_t svz_mm =
                    static_cast<std::int64_t>(std::llround(static_cast<double>(plan->secret_vault_lz) * 1000.0));
                for (const auto& er : final_arch_nway.resolutions) {
                    plan->encounter_resolutions.push_back(er);
                    if (er.disposition == generation::speleogenesis::EncounterDisposition::Intersect) {
                        plan->encounter_junction_lobes_mm.push_back(er.encounter_pos_mm);
                        const Vec3Mm jp{
                            std::clamp<std::int64_t>(er.encounter_pos_mm.x, 4'800LL, kChunkExtentMm - 4'800LL),
                            std::clamp<std::int64_t>(er.encounter_pos_mm.y, floor_mm + 1'600LL,
                                                     kChunkExtentMm - 4'800LL),
                            std::clamp<std::int64_t>(er.encounter_pos_mm.z, 4'800LL, kChunkExtentMm - 4'800LL)};
                        const bool near_secret = plan->has_secret_vault && std::llabs(jp.x - svx_mm) < 4'500LL &&
                                                 std::llabs(jp.z - svz_mm) < 4'500LL;
                        if (!near_secret && !conflicts_with_vertical_access(jp, 1'600LL)) {
                            const auto jcap = sg->add_capsule(jp, Vec3Mm{jp.x, jp.y + 400LL, jp.z}, 1'600LL, 1'600LL,
                                                              true, std::max<std::int64_t>(floor_mm, jp.y - 1'600LL),
                                                              std::max<std::int64_t>(floor_mm, jp.y - 1'600LL));
                            unite_node(jcap, AabbMm{Vec3Mm{jp.x - 2'000LL, floor_mm - 1'200LL, jp.z - 2'000LL},
                                                    Vec3Mm{jp.x + 2'000LL, jp.y + 2'400LL, jp.z + 2'000LL}});
                        }
                    } else if (er.disposition ==
                               generation::speleogenesis::EncounterDisposition::ReserveForHistoricalBreach) {
                        plan->reserved_breach_loci_mm.push_back(er.encounter_pos_mm);
                    }
                }
            }
        }

        // Combine items into a spatially sorted balanced binary Union BVH for O(log N) AABB pruning!
        if (!csg_items.empty()) {
            std::sort(csg_items.begin(), csg_items.end(),
                      [&](geometry::SdfGraph::NodeId a, geometry::SdfGraph::NodeId b) {
                          const auto& ba = sg->node(a).bounds;
                          const auto& bb = sg->node(b).bounds;
                          const std::int64_t ax = ba.min.x + ba.max.x;
                          const std::int64_t bx = bb.min.x + bb.max.x;
                          if (ax != bx) return ax < bx;
                          return (ba.min.z + ba.max.z) < (bb.min.z + bb.max.z);
                      });
            while (csg_items.size() > 1u) {
                std::vector<geometry::SdfGraph::NodeId> next;
                next.reserve((csg_items.size() + 1u) / 2u);
                for (std::size_t i = 0; i < csg_items.size(); i += 2u) {
                    if (i + 1u < csg_items.size()) {
                        next.push_back(sg->add_union(csg_items[i], csg_items[i + 1u]));
                    } else {
                        next.push_back(csg_items[i]);
                    }
                }
                csg_items = std::move(next);
            }
            plan->csg_root = csg_items.front();
            plan->csg_graph = std::move(sg);
            plan->csg_bounds_mm = csg_box;
        }
    }

    // Register conductive floor species.mycelial_cord webs (§11.2 #4: stepping transmits 20m alert vibration)
    if (!plan->has_water) {
        for (int mw = 0; mw < 2; ++mw) {
            const float ang =
                keyed_unit(world_key_, macro_shift_, cx, cy, cz, 510u + static_cast<std::uint32_t>(mw)) * 2.0f * kPiF;
            const float dist =
                2.6f + keyed_unit(world_key_, macro_shift_, cx, cy, cz, 520u + static_cast<std::uint32_t>(mw)) * 3.8f;
            const float wx = plan->hub_lx + det_cos_f(ang) * dist;
            const float wz = plan->hub_lz + det_sin_f(ang) * dist;
            if ((!plan->portal_down ||
                 det_hypot_f(wx - plan->down_shaft_lx, wz - plan->down_shaft_lz) > plan->down_shaft_r + 1.8f)) {
                plan->mycelial_webs.push_back({wx, plan->floor_ly, wz});
            }
        }
    }

    plan->expanded_bounds_3d = {-10.5f, -10.5f, -10.5f, kChunkM + 10.5f, kChunkM + 10.5f, kChunkM + 10.5f};
    plan->expanded_bounds_mm =
        AabbMm{Vec3Mm{-10'500LL, -10'500LL, -10'500LL},
               Vec3Mm{kChunkExtentMm + 10'500LL, kChunkExtentMm + 10'500LL, kChunkExtentMm + 10'500LL}};

    if (generator() >= config::WorldGenerator::V370) plan_roof_care(*plan);

    // =========================================================================
    // Register Solid Physical Colliders for All Props, Columns, Timbers & Gates.
    // =========================================================================
    auto near_shaft_plan = [&](float lx_p, float lz_p, float margin) -> bool {
        if (plan->portal_down) {
            const float dx = lx_p - plan->down_shaft_lx, dz = lz_p - plan->down_shaft_lz;
            if (dx * dx + dz * dz < (plan->down_shaft_r + margin) * (plan->down_shaft_r + margin)) return true;
        }
        if (plan->portal_up) {
            const float dx = lx_p - plan->up_shaft_lx, dz = lz_p - plan->up_shaft_lz;
            if (dx * dx + dz * dz < (plan->up_shaft_r + margin) * (plan->up_shaft_r + margin)) return true;
        }
        return false;
    };

    // Lays a ready-made thing beside the shafts. One that is larger than a mug has a body, half as wide as `half` on
    // each side in metres, and lies along the axes as its body does.
    const auto lay = [&](std::size_t tpl, float lx, float up, float lz, float yaw, float scale,
                         std::array<float, 3> half = {}) {
        if (near_shaft_plan(lx, lz, 0.6f)) return;
        plan->laid_things.push_back({tpl, lx, plan->floor_ly + up, lz, yaw, scale});
        if (half[1] == 0.0f) return;
        plan->prop_colliders.push_back(
            SolidColliderMm::from_local_meters(ColliderShape::Box, lx, plan->floor_ly + up + half[1], lz, half[0],
                                               half[1], half[2], (tpl == kTplDamagedMetal) ? 3u : 1u));
    };
    constexpr std::array<float, 3> kSlabHalfM = {0.48f, 0.18f, 0.37f};
    constexpr std::array<float, 3> kBlockHalfM = {0.38f, 0.20f, 0.25f};
    constexpr std::array<float, 3> kPlateHalfM = {0.37f, 0.35f, 0.04f};
    const bool as_drawn = generator() >= config::WorldGenerator::V370;
    const bool places_as_drawn = as_drawn && (plan->archetype == ChunkArchetype::DelverMine ||
                                              plan->archetype == ChunkArchetype::SubterraneanSettlement);
    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        for (float px : {-4.4f, 4.4f}) {
            for (float pz : {-4.4f, 4.4f}) {
                const float lx_p = plan->hub_lx + px, lz_p = plan->hub_lz + pz;
                if (!near_shaft_plan(lx_p, lz_p, 1.4f)) {
                    // Plinth box + fluted column cylinder
                    plan->prop_colliders.push_back(SolidColliderMm::from_local_meters(
                        ColliderShape::Box, lx_p, plan->floor_ly + 0.26f, lz_p, 0.88f, 0.30f, 0.88f, 1u, false, false));
                    plan->prop_colliders.push_back(
                        SolidColliderMm::from_local_meters(ColliderShape::CylinderY, lx_p, plan->floor_ly + 3.2f, lz_p,
                                                           0.56f, 3.2f, 0.56f, 1u, false, false));
                }
            }
        }
        for (auto [bx_off, bz_off] : std::array<std::pair<float, float>, 2>{{{-3.4f, -3.2f}, {3.4f, 3.2f}}}) {
            const float lx_p = plan->hub_lx + bx_off, lz_p = plan->hub_lz + bz_off;
            if (!as_drawn && !near_shaft_plan(lx_p, lz_p, 1.2f)) {
                plan->prop_colliders.push_back(SolidColliderMm::from_local_meters(ColliderShape::CylinderY, lx_p,
                                                                                  plan->floor_ly + 0.72f, lz_p, 0.58f,
                                                                                  0.72f, 0.58f, 3u, false, false));
            }
        }
        if (as_drawn) {
            lay(kTplSandstone, plan->hub_lx - 4.8f, 0.0f, plan->hub_lz + 2.6f, 0.0f, 1.1f, kSlabHalfM);
            lay(kTplDamagedLimestone, plan->hub_lx + 5.2f, 0.0f, plan->hub_lz + 4.4f, 0.0f, 1.0f, kBlockHalfM);
            lay(kTplDamagedMetal, plan->hub_lx - 5.2f, 0.0f, plan->hub_lz - 4.4f, 0.0f, 1.0f, kPlateHalfM);
        }
        // Stone sanctum pedestal dais for artifact/map
        if (as_drawn && !near_shaft_plan(plan->hub_lx + 3.4f, plan->hub_lz - 3.2f, 1.0f)) {
            // The three steps of append_octagonal_stepped_dais()
            for (const auto& [radius, top] :
                 std::array<std::pair<float, float>, 3>{{{1.10f, 0.16f}, {0.88f, 0.34f}, {0.67f, 0.52f}}}) {
                plan->prop_colliders.push_back(SolidColliderMm::from_local_meters(
                    ColliderShape::CylinderY, plan->hub_lx + 3.4f, plan->floor_ly + 0.5f * top, plan->hub_lz - 3.2f,
                    radius, 0.5f * top, radius, 1u));
            }
        } else if (!near_shaft_plan(plan->hub_lx + 3.4f, plan->hub_lz - 3.2f, 1.0f)) {
            plan->prop_colliders.push_back(
                SolidColliderMm::from_local_meters(ColliderShape::Box, plan->hub_lx + 3.4f, plan->floor_ly + 0.25f,
                                                   plan->hub_lz - 3.2f, 0.65f, 0.26f, 0.65f, 1u, false, false));
        }
        if (plan->has_portcullis_gate) {
            plan->prop_colliders.push_back(SolidColliderMm::from_local_meters(
                ColliderShape::Box, plan->portal_n_u, plan->floor_ly + 2.2f, 3.2f, 3.2f, 2.4f, 0.22f, 3u, false, true));
        }
    } else if (places_as_drawn) {
        // build_places() below
    } else if (plan->archetype == ChunkArchetype::DelverMine) {
        for (float dz : {-4.6f, 0.0f, 4.6f}) {
            const float lz_p = plan->hub_lz + dz;
            if (!near_shaft_plan(plan->hub_lx, lz_p, 1.5f)) {
                plan->prop_colliders.push_back(
                    SolidColliderMm::from_local_meters(ColliderShape::Box, plan->hub_lx - 3.5f, plan->floor_ly + 2.4f,
                                                       lz_p, 0.22f, 2.5f, 0.22f, 2u, false, false));
                plan->prop_colliders.push_back(
                    SolidColliderMm::from_local_meters(ColliderShape::Box, plan->hub_lx + 3.5f, plan->floor_ly + 2.4f,
                                                       lz_p, 0.22f, 2.5f, 0.22f, 2u, false, false));
            }
        }
    } else if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        // Walkable masonry risers (<= 340 mm each, well within §12.1 450 mm step-up) from plaza apron across arch crown
        const std::array<std::pair<float, float>, 7> bridge_steps = {{{-3.65f, -0.16f},
                                                                      {-2.70f, 0.18f},
                                                                      {-1.35f, 0.40f},
                                                                      {0.0f, 0.56f},
                                                                      {1.35f, 0.40f},
                                                                      {2.70f, 0.18f},
                                                                      {3.65f, -0.16f}}};
        for (const auto& [bz_off, top_rise] : bridge_steps) {
            const float cy_box = plan->floor_ly + 0.5f * (top_rise - 1.20f);
            const float hy_box = 0.5f * (top_rise + 1.20f);
            plan->prop_colliders.push_back(SolidColliderMm::from_local_meters(ColliderShape::Box, plan->hub_lx, cy_box,
                                                                              plan->hub_lz + bz_off, 1.62f, hy_box,
                                                                              0.72f, 1u, false, false));
        }
        for (float sx : {-1.62f, 1.62f}) {
            plan->prop_colliders.push_back(SolidColliderMm::from_local_meters(ColliderShape::Box, plan->hub_lx + sx,
                                                                              plan->floor_ly + 0.72f, plan->hub_lz,
                                                                              0.18f, 0.46f, 3.45f, 1u, false, false));
        }
        const float hx = plan->hub_lx - 6.0f, hz = plan->hub_lz - 5.8f;
        if (!near_shaft_plan(hx, hz, 2.6f)) {
            for (float sx : {-1.95f, 1.95f}) {
                for (float sz : {-1.75f, 1.75f}) {
                    plan->prop_colliders.push_back(
                        SolidColliderMm::from_local_meters(ColliderShape::Box, hx + sx, plan->floor_ly + 1.55f, hz + sz,
                                                           0.28f, 1.45f, 0.28f, 1u, false, false));
                }
            }
        }
        const float fx = plan->hub_lx + 5.8f, fz = plan->hub_lz + 3.8f;
        if (!near_shaft_plan(fx, fz, 2.2f)) {
            plan->prop_colliders.push_back(SolidColliderMm::from_local_meters(ColliderShape::Box, fx + 0.95f,
                                                                              plan->floor_ly + 1.35f, fz + 0.85f, 0.72f,
                                                                              1.35f, 0.66f, 1u, false, false));
            plan->prop_colliders.push_back(SolidColliderMm::from_local_meters(
                ColliderShape::Box, fx, plan->floor_ly + 0.58f, fz + 0.32f, 0.32f, 0.58f, 0.44f, 3u, false, false));
        }
        const float kx = plan->hub_lx + 5.8f, kz = plan->hub_lz - 5.6f;
        if (!near_shaft_plan(kx, kz, 2.0f)) {
            plan->prop_colliders.push_back(SolidColliderMm::from_local_meters(
                ColliderShape::Box, kx, plan->floor_ly + 0.45f, kz, 1.65f, 0.52f, 1.65f, 1u, false, false));
        }
        const float bx = plan->hub_lx + 6.3f, bz = plan->hub_lz + 7.2f;
        if (!near_shaft_plan(bx, bz, 1.8f)) {
            plan->prop_colliders.push_back(SolidColliderMm::from_local_meters(
                ColliderShape::Box, bx, plan->floor_ly + 0.75f, bz, 1.35f, 0.78f, 1.35f, 1u, false, false));
        }
    } else if (plan->archetype == ChunkArchetype::CrystalRift || plan->archetype == ChunkArchetype::SeleniteGeode) {
        const std::array<std::array<float, 3>, 4> cpos = {
            {{3.0f, -2.5f, 1.25f}, {-3.8f, 2.8f, 1.10f}, {1.2f, 4.2f, 0.85f}, {-4.5f, -3.6f, 0.95f}}};
        for (const auto& cp : cpos) {
            const float lx_p = plan->hub_lx + cp[0], lz_p = plan->hub_lz + cp[1];
            if (!near_shaft_plan(lx_p, lz_p, 1.2f)) {
                const float fy = eval_chamber_floor_ly(*plan, lx_p, lz_p);
                plan->prop_colliders.push_back(
                    SolidColliderMm::from_local_meters(ColliderShape::CylinderY, lx_p, fy + 1.3f * cp[2], lz_p,
                                                       0.62f * cp[2], 1.5f * cp[2], 0.62f * cp[2], 4u, false, false));
            }
        }
    }

    if (places_as_drawn || (as_drawn && plan->archetype == ChunkArchetype::AncientDungeon)) {
        std::array<std::shared_ptr<const ChunkPlan>, 27> only_this{};
        only_this[13] = plan;
        const RockMm rock_mm = [&](double lx, double ly, double lz) {
            const auto mm = [](std::int64_t chunk, double m) {
                return chunk * kChunkExtentMm + std::llround(m * 1000.0);
            };
            return ChunkEvalAccelerator::eval_plans_mm_d(
                world_key_, macro_shift_, Vec3Mm{mm(cx, lx), mm(cy, ly), mm(cz, lz)}, only_this, nullptr, {}, false);
        };
        build_places(*plan, rock_mm);
        const float hx = plan->hub_lx, hz = plan->hub_lz;
        if (plan->archetype == ChunkArchetype::DelverMine && stands(*plan, kMineRails)) {
            const auto lay_on_rock = [&](std::size_t tpl, float lx, float lz, float yaw, float scale,
                                         std::array<float, 3> half = {}) {
                const auto floor = rock_from(rock_mm, lx, plan->floor_ly + 1.5f, lz, -1.0, 3.0);
                if (floor) lay(tpl, lx, *floor - plan->floor_ly, lz, yaw, scale, half);
            };
            lay_on_rock(kTplDamagedMetal, mine_rail_x(*plan) + 2.3f, hz - 3.3f, 0.0f, 1.0f, kPlateHalfM);
            lay_on_rock(kTplLampOil, mine_rail_x(*plan) - 2.1f, hz + 1.8f, 0.3f, 1.35f);
        } else if (plan->has_settlement && plan->settlement_district_role == 0u) {
            const auto& hall = plan->hold_shift_m[kHoldHall];
            const auto& bastion = plan->hold_shift_m[kHoldBastion];
            if (stands(*plan, kHoldBastion))
                lay(kTplSurveyTransit, hx + 4.15f + bastion[0], 1.26f, hz + 7.2f + bastion[1], 0.45f, 1.25f);
            if (stands(*plan, kHoldHall)) {
                lay(kTplCeramicMug, hx - 5.4f + hall[0], 0.34f, hz - 5.2f + hall[1], 0.9f, 1.4f);
                lay(kTplLampOil, hx - 5.0f + hall[0], 0.34f, hz - 5.2f + hall[1], 0.2f, 1.3f);
                lay(kTplDamagedLimestone, hx - 3.2f + hall[0], 0.0f, hz - 5.8f + hall[1], 0.0f, 1.0f, kBlockHalfM);
            }
        }
    }

    if (plan->archetype == ChunkArchetype::AncientDungeon && size_gate) {
        std::shared_ptr<const ChunkPlan> north_plan;
        const ChunkCoord3D north_key{cx, cy, cz - 1};
        if (plan->has_portcullis_gate) {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            if (const auto it = plans_.find(north_key); it != plans_.end() && it->second.plan) {
                north_plan = it->second.plan;
            }
        }
        if (plan->has_portcullis_gate && !north_plan) {
            const AabbMm no_speleo{Vec3Mm{1, 1, 1}, Vec3Mm{0, 0, 0}};
            north_plan = build_plan_core(cx, cy, cz - 1, &no_speleo, false);
        }
        std::array<std::shared_ptr<const ChunkPlan>, 27> gate_nb{};
        gate_nb[4] = north_plan;
        gate_nb[13] = plan;
        const Vec3Mm gate_orig_mm{cx * kChunkExtentMm, cy * kChunkExtentMm, cz * kChunkExtentMm};
        // Size the shut portcullis from the evaluated rock in its plane (z = 3.2 m), including the north neighbour's
        // south passage that ends in the same plane.
        if (plan->has_portcullis_gate) {
            auto rock_open_in_plane = [&](std::int64_t lx_mm, std::int64_t ly_mm) noexcept -> bool {
                const double d_mid = ChunkEvalAccelerator::eval_plans_mm_d(
                    world_key_, macro_shift_,
                    Vec3Mm{gate_orig_mm.x + lx_mm, gate_orig_mm.y + ly_mm, gate_orig_mm.z + 3'200LL}, gate_nb, nullptr,
                    {}, false);
                if (d_mid > -200.0) return true;
                if (d_mid <= -650.0) return false;
                const double d_n = ChunkEvalAccelerator::eval_plans_mm_d(
                    world_key_, macro_shift_,
                    Vec3Mm{gate_orig_mm.x + lx_mm, gate_orig_mm.y + ly_mm, gate_orig_mm.z + 2'980LL}, gate_nb, nullptr,
                    {}, false);
                if (d_n > -200.0) return true;
                const double d_s = ChunkEvalAccelerator::eval_plans_mm_d(
                    world_key_, macro_shift_,
                    Vec3Mm{gate_orig_mm.x + lx_mm, gate_orig_mm.y + ly_mm, gate_orig_mm.z + 3'420LL}, gate_nb, nullptr,
                    {}, false);
                return d_s > -200.0;
            };
            constexpr std::int64_t kGateStepMm = 200LL;
            constexpr int kGateNx = static_cast<int>(kChunkExtentMm / kGateStepMm) + 1;
            constexpr int kGateNy = static_cast<int>(kChunkExtentMm / kGateStepMm) + 1;
            std::vector<std::uint8_t> gate_seen(static_cast<std::size_t>(kGateNx) * static_cast<std::size_t>(kGateNy),
                                                0u);
            std::vector<std::pair<int, int>> gate_queue;
            auto push_open_cell = [&](int ix, int iy) {
                if (ix < 0 || ix >= kGateNx || iy < 0 || iy >= kGateNy) return;
                const std::size_t idx =
                    static_cast<std::size_t>(iy) * static_cast<std::size_t>(kGateNx) + static_cast<std::size_t>(ix);
                if (gate_seen[idx] != 0u) return;
                if (rock_open_in_plane(static_cast<std::int64_t>(ix) * kGateStepMm,
                                       static_cast<std::int64_t>(iy) * kGateStepMm)) {
                    gate_seen[idx] = 1u;
                    gate_queue.emplace_back(ix, iy);
                }
            };
            const double here_x = static_cast<double>(plan->hub_lx) +
                                  (static_cast<double>(plan->portal_n_u) - static_cast<double>(plan->hub_lx)) *
                                      (static_cast<double>(plan->hub_lz) - 3.2) /
                                      (static_cast<double>(plan->hub_lz) + 3.2);
            const double min_sx = std::max(0.0, std::min(here_x, static_cast<double>(plan->portal_n_u)) - 6.0);
            const double max_sx =
                std::min(static_cast<double>(kChunkM), std::max(here_x, static_cast<double>(plan->portal_n_u)) + 6.0);
            const double max_sy =
                std::min(static_cast<double>(kChunkM),
                         std::max({static_cast<double>(plan->floor_ly + 10.5f),
                                   static_cast<double>(north_plan->floor_ly + 10.5f),
                                   static_cast<double>(plan->portal_n_v) +
                                       static_cast<double>(std::max(3.3f, plan->portal_n_r)) * 1.3 + 2.0}));
            const double min_sy =
                std::max(0.0, static_cast<double>(std::min(plan->floor_ly, north_plan->floor_ly)) - 1.5);
            const int ix0 =
                std::clamp(static_cast<int>(min_sx * 1000.0 / static_cast<double>(kGateStepMm)), 0, kGateNx - 1);
            const int ix1 =
                std::clamp(static_cast<int>(max_sx * 1000.0 / static_cast<double>(kGateStepMm)), 0, kGateNx - 1);
            const int iy0 =
                std::clamp(static_cast<int>(min_sy * 1000.0 / static_cast<double>(kGateStepMm)), 0, kGateNy - 1);
            const int iy1 =
                std::clamp(static_cast<int>(max_sy * 1000.0 / static_cast<double>(kGateStepMm)), 0, kGateNy - 1);
            for (int iy = iy0; iy <= iy1; iy += 2) {
                for (int ix = ix0; ix <= ix1; ix += 2) {
                    push_open_cell(ix, iy);
                }
            }
            std::int64_t g_min_x_mm = kChunkExtentMm;
            std::int64_t g_max_x_mm = 0LL;
            std::int64_t g_min_y_mm = kChunkExtentMm;
            std::int64_t g_max_y_mm = 0LL;
            for (std::size_t qi = 0; qi < gate_queue.size(); ++qi) {
                const auto [gix, giy] = gate_queue[qi];
                const std::int64_t lx_mm = static_cast<std::int64_t>(gix) * kGateStepMm;
                const std::int64_t ly_mm = static_cast<std::int64_t>(giy) * kGateStepMm;
                g_min_x_mm = std::min(g_min_x_mm, lx_mm);
                g_max_x_mm = std::max(g_max_x_mm, lx_mm);
                g_min_y_mm = std::min(g_min_y_mm, ly_mm);
                g_max_y_mm = std::max(g_max_y_mm, ly_mm);
                static constexpr std::array<std::pair<int, int>, 4> kGateDirs = {{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
                for (const auto& [gd_x, gd_y] : kGateDirs) {
                    push_open_cell(gix + gd_x, giy + gd_y);
                }
            }
            if (!gate_queue.empty()) {
                constexpr std::int64_t kGatePadMm = 400LL;
                const std::int64_t gx_mm = (g_min_x_mm + g_max_x_mm) / 2LL;
                const std::int64_t gy_mm = (g_min_y_mm + g_max_y_mm) / 2LL;
                const std::int64_t hx_mm =
                    std::max<std::int64_t>(3'200LL, (g_max_x_mm - g_min_x_mm + 1LL) / 2LL + kGatePadMm);
                const std::int64_t hy_mm =
                    std::max<std::int64_t>(2'400LL, (g_max_y_mm - g_min_y_mm + 1LL) / 2LL + kGatePadMm);
                for (auto& col : plan->prop_colliders) {
                    if (col.is_gate) {
                        col.local_mm = Vec3Mm{gx_mm, gy_mm, 3'200LL};
                        col.half_extents_mm = Vec3Mm{hx_mm, hy_mm, 220LL};
                        break;
                    }
                }
            }
        }

        auto rock_mm = [&](Vec3Mm at) noexcept -> double {
            return ChunkEvalAccelerator::eval_plans_mm_d(
                world_key_, macro_shift_, Vec3Mm{gate_orig_mm.x + at.x, gate_orig_mm.y + at.y, gate_orig_mm.z + at.z},
                gate_nb, nullptr, {}, false);
        };
        auto stands_free = [&](Vec3Mm floor) -> bool {
            for (const std::int64_t up_mm : {450LL, 900LL, 1'250LL}) {
                const Vec3Mm at{floor.x, floor.y + up_mm, floor.z};
                if (rock_mm(at) < 300.0) return false;
                for (const ChunkPlan* p : {static_cast<const ChunkPlan*>(plan.get()), north_plan.get()}) {
                    if (p == nullptr) continue;
                    const Vec3Mm rel{at.x, at.y, at.z + ((p == plan.get()) ? 0LL : kChunkExtentMm)};
                    for (const auto& col : p->prop_colliders)
                        if (eval_collider_mm_d(col, rel) < 300.0) return false;
                }
            }
            return true;
        };
        const std::array<std::pair<const ChunkPlan*, float>, 2> ways = {
            {{plan.get(), -3.2f}, {north_plan.get(), kChunkM + 3.2f}}};
        for (std::size_t side = 0; plan->has_portcullis_gate && side < ways.size(); ++side) {
            const auto& capsules = ways[side].first->horiz_capsules;
            const auto way = std::find_if(capsules.begin(), capsules.end(),
                                          [&](const SdfCapsule3f& c) { return c.bz == ways[side].second; });
            if (way == capsules.end()) continue;
            plan->gate_levers_mm[side] = place_gate_lever_mm(*way, (side == 0u) ? 0LL : -kChunkExtentMm,
                                                             (side == 0u) ? 1LL : -1LL, rock_mm, stands_free);
        }
        if (plan->has_dungeon_plan) place_lock_plan_mm(*plan, carved_rooms, rock_mm, stands_free);
    }

    plan->speleothem_bounds_mm = compute_conservative_speleothem_bounds_mm(*plan);
    const bool has_speleo_env = (plan->speleothem_bounds_mm.min.x <= plan->speleothem_bounds_mm.max.x &&
                                 plan->speleothem_bounds_mm.min.y <= plan->speleothem_bounds_mm.max.y &&
                                 plan->speleothem_bounds_mm.min.z <= plan->speleothem_bounds_mm.max.z);
    if (!has_speleo_env) {
        plan->speleothems_ready = true;
    } else if (speleo_domain_intersects(*plan, speleo_domain_mm)) {
        populate_plan_speleothems(*plan);
    } else {
        plan->speleothems_ready = false;
    }

    if (as_drawn && plan->archetype == ChunkArchetype::AncientDungeon) {
        // build_places() has put a light where something burns
    } else if (plan->archetype == ChunkArchetype::AncientDungeon) {
        plan->lights.push_back(
            {plan->hub_lx - 3.4f, plan->floor_ly + 2.2f, plan->hub_lz - 3.2f, 18.0f, 1.00f, 0.56f, 0.22f, 2.5f, true});
        plan->lights.push_back(
            {plan->hub_lx + 3.4f, plan->floor_ly + 2.2f, plan->hub_lz + 3.2f, 18.0f, 1.00f, 0.52f, 0.20f, 2.3f, true});
    } else if (plan->archetype == ChunkArchetype::SubterraneanSettlement && places_as_drawn) {
        // build_places() has put a light where something burns
    } else if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        plan->lights.push_back(
            {plan->hub_lx - 6.0f, plan->floor_ly + 2.1f, plan->hub_lz - 5.8f, 18.0f, 1.00f, 0.62f, 0.26f, 2.35f, true});
        plan->lights.push_back(
            {plan->hub_lx + 5.8f, plan->floor_ly + 2.0f, plan->hub_lz + 3.8f, 18.0f, 1.00f, 0.48f, 0.18f, 2.45f, true});
        plan->lights.push_back({plan->hub_lx, plan->floor_ly + 2.6f, plan->hub_lz, 17.0f, 0.98f, 0.78f, 0.46f, 2.05f});
        plan->lights.push_back(
            {plan->hub_lx - 6.0f, plan->floor_ly + 2.0f, plan->hub_lz + 5.8f, 15.0f, 0.22f, 0.96f, 0.80f, 1.95f});
    } else if (plan->archetype == ChunkArchetype::CrystalRift || plan->archetype == ChunkArchetype::SeleniteGeode) {
        plan->lights.push_back(
            {plan->hub_lx + 3.0f, plan->floor_ly + 2.4f, plan->hub_lz - 2.5f, 19.0f, 0.30f, 0.80f, 1.00f, 2.5f});
        plan->lights.push_back(
            {plan->hub_lx - 3.8f, plan->floor_ly + 2.8f, plan->hub_lz + 2.8f, 16.0f, 0.62f, 0.44f, 1.00f, 2.0f});
    } else if (plan->archetype == ChunkArchetype::DelverMine) {
        plan->lights.push_back(
            {plan->hub_lx, plan->floor_ly + 3.4f, plan->hub_lz - 3.2f, 17.0f, 1.00f, 0.66f, 0.28f, 2.2f});
        plan->lights.push_back(
            {plan->hub_lx, plan->floor_ly + 3.4f, plan->hub_lz + 4.0f, 15.0f, 0.96f, 0.62f, 0.26f, 1.8f});
    } else if (plan->archetype == ChunkArchetype::AbyssalVentChamber) {
        plan->lights.push_back({plan->hub_lx, plan->floor_ly + 2.0f, plan->hub_lz, 19.0f, 1.00f, 0.34f, 0.12f, 2.7f});
    } else {
        plan->lights.push_back(
            {plan->hub_lx + 3.2f, plan->floor_ly + 2.0f, plan->hub_lz + 2.4f, 16.0f, 0.18f, 0.94f, 0.76f, 2.0f});
    }

    return plan;
}

void InfiniteWorldStreamer::populate_plan_speleothems(ChunkPlan& plan_ref) const {
    ChunkPlan* plan = &plan_ref;
    const ChunkCoord3D key = plan->coord;
    const std::int64_t cx = key.x;
    const std::int64_t cy = key.y;
    const std::int64_t cz = key.z;
    auto near_shaft_plan = [&](float lx_p, float lz_p, float margin) -> bool {
        if (plan->portal_down) {
            const float dx = lx_p - plan->down_shaft_lx, dz = lz_p - plan->down_shaft_lz;
            if (dx * dx + dz * dz < (plan->down_shaft_r + margin) * (plan->down_shaft_r + margin)) return true;
        }
        if (plan->portal_up) {
            const float dx = lx_p - plan->up_shaft_lx, dz = lz_p - plan->up_shaft_lz;
            if (dx * dx + dz * dz < (plan->up_shaft_r + margin) * (plan->up_shaft_r + margin)) return true;
        }
        return false;
    };
    // Grounded eight-class speleothems & world SDF union D_world <- min(D_world, D_spel) (§6.3, §7.4 #2)
    if (plan->archetype != ChunkArchetype::AncientDungeon &&
        plan->archetype != ChunkArchetype::SubterraneanSettlement) {
        const Vec3Mm local_origin_mm{cx * kChunkExtentMm, cy * kChunkExtentMm, cz * kChunkExtentMm};
        const Vec3Mm macro_off_mm{plan->macro_shift.x * kMacroExtentMm, plan->macro_shift.y * kMacroExtentMm,
                                  plan->macro_shift.z * kMacroExtentMm};
        const auto local_ch = ChunkEvalAccelerator::make_tagged_chamber(plan, local_origin_mm, AabbMm{});
        std::vector<ChunkEvalAccelerator::TaggedCapsule> local_hz;
        local_hz.reserve(plan->horiz_capsules.size());
        for (const SdfCapsule3f& cap : plan->horiz_capsules) {
            local_hz.push_back(ChunkEvalAccelerator::make_tagged_capsule(key, cap, AabbMm{}, plan->primary_mat_id));
        }
        std::vector<ChunkEvalAccelerator::TaggedCapsule> local_rmp;
        local_rmp.reserve(plan->spiral_ramps.size());
        for (const SdfCapsule3f& ramp : plan->spiral_ramps) {
            local_rmp.push_back(ChunkEvalAccelerator::make_tagged_capsule(key, ramp, AabbMm{}, plan->primary_mat_id));
        }
        std::vector<ChunkEvalAccelerator::TaggedCapsule> local_sh;
        local_sh.reserve(plan->vertical_shafts.size());
        for (const SdfCapsule3f& sh : plan->vertical_shafts) {
            local_sh.push_back(ChunkEvalAccelerator::make_tagged_capsule(key, sh, AabbMm{}, plan->primary_mat_id));
        }
        struct LocalSpeleoSdfCtx {
            const WorldKey& world_key;
            MacroCoord macro_shift{};
            Vec3Mm local_origin_mm{};
            Vec3Mm macro_off_mm{};
            const ChunkEvalAccelerator::TaggedChamber& local_ch;
            const std::vector<ChunkEvalAccelerator::TaggedCapsule>& local_hz;
            const std::vector<ChunkEvalAccelerator::TaggedCapsule>& local_rmp;
            const std::vector<ChunkEvalAccelerator::TaggedCapsule>& local_sh;
            const ChunkPlan* plan{nullptr};
            math::CachedGradNoise3 local_relief_grad{};
            math::CachedValueNoise3 local_relief_val{};
            ReliefAxisMemo relief_memo;
            bool relief_caches_ready{false};
            bool has_col{false};
            std::int64_t col_gx{0};
            std::int64_t col_gz{0};
            double col_lx{0.0};
            double col_lz{0.0};
            double col_y_fl{0.0};
            std::uint64_t col_hz_mask{0ull};
            std::uint64_t col_rmp_mask{0ull};
            std::uint32_t col_sh_mask{0u};
            std::uint8_t col_lobe_mask{0u};
            double col_dx2{0.0};
            double col_dz2{0.0};
            double col_gx2{0.0};
            double col_gz2{0.0};

            LocalSpeleoSdfCtx(const WorldKey& wk, MacroCoord ms, Vec3Mm lorg, Vec3Mm moff,
                              const ChunkEvalAccelerator::TaggedChamber& ch,
                              const std::vector<ChunkEvalAccelerator::TaggedCapsule>& hz,
                              const std::vector<ChunkEvalAccelerator::TaggedCapsule>& rmp,
                              const std::vector<ChunkEvalAccelerator::TaggedCapsule>& sh, const ChunkPlan* p) noexcept
                : world_key(wk), macro_shift(ms), local_origin_mm(lorg), macro_off_mm(moff), local_ch(ch), local_hz(hz),
                  local_rmp(rmp), local_sh(sh), plan(p) {}

            void ensure_col(std::int64_t gx, std::int64_t gz) noexcept {
                if (has_col && gx == col_gx && gz == col_gz) return;
                has_col = true;
                col_gx = gx;
                col_gz = gz;
                col_lx = static_cast<double>(gx - local_origin_mm.x) * 0.001;
                col_lz = static_cast<double>(gz - local_origin_mm.z) * 0.001;
                col_y_fl = ChunkEvalAccelerator::eval_chamber_floor_precomp_d(local_ch, col_lx, col_lz);
                if (local_ch.shell_kind == 0u && !local_ch.has_extra_lobes) {
                    const double dx = (col_lx - local_ch.hub_lx) * local_ch.ell_irx;
                    const double dz = (col_lz - local_ch.hub_lz) * local_ch.ell_irz;
                    col_dx2 = dx * dx;
                    col_dz2 = dz * dz;
                    const double gxo = dx * local_ch.ell_irx;
                    const double gzo = dz * local_ch.ell_irz;
                    col_gx2 = gxo * gxo;
                    col_gz2 = gzo * gzo;
                    col_lobe_mask = 0u;
                    for (std::uint8_t li = 0u; li < local_ch.num_lobes; ++li) {
                        const auto& lb = local_ch.lobes[li];
                        if (col_lx >= lb.bmin_x && col_lx <= lb.bmax_x && col_lz >= lb.bmin_z && col_lz <= lb.bmax_z) {
                            col_lobe_mask |= static_cast<std::uint8_t>(1u << li);
                        }
                    }
                }
                col_hz_mask = 0ull;
                if (local_hz.size() <= 64u) {
                    for (std::size_t i = 0; i < local_hz.size(); ++i) {
                        const auto& tc = local_hz[i];
                        if (col_lx >= tc.bmin_x && col_lx <= tc.bmax_x && col_lz >= tc.bmin_z && col_lz <= tc.bmax_z) {
                            col_hz_mask |= (1ull << i);
                        }
                    }
                }
                col_rmp_mask = 0ull;
                if (local_rmp.size() <= 64u) {
                    for (std::size_t i = 0; i < local_rmp.size(); ++i) {
                        const auto& tr = local_rmp[i];
                        if (col_lx >= tr.bmin_x && col_lx <= tr.bmax_x && col_lz >= tr.bmin_z && col_lz <= tr.bmax_z) {
                            col_rmp_mask |= (1ull << i);
                        }
                    }
                }
                col_sh_mask = 0u;
                if (local_sh.size() <= 32u) {
                    for (std::size_t i = 0; i < local_sh.size(); ++i) {
                        const auto& ts = local_sh[i];
                        if (col_lx >= ts.bmin_x && col_lx <= ts.bmax_x && col_lz >= ts.bmin_z && col_lz <= ts.bmax_z) {
                            col_sh_mask |= (1u << i);
                        }
                    }
                }
            }

            std::int64_t eval_pt(Vec3Mm g_mm) noexcept {
                ensure_col(g_mm.x, g_mm.z);
                const double lx = col_lx;
                const double ly = static_cast<double>(g_mm.y - local_origin_mm.y) * 0.001;
                const double lz = col_lz;
                double d_ch = 0.0;
                if (local_ch.shell_kind == 0u && !local_ch.has_extra_lobes) {
                    const double dy = (ly - local_ch.hub_ly) * local_ch.ell_iry;
                    const double k0 = math::fast_sqrt_d((col_dx2 + dy * dy) + col_dz2);
                    double d_shell = -local_ch.ell_min_r;
                    if (k0 >= 1e-9) {
                        const double gy = dy * local_ch.ell_iry;
                        const double k1 = std::max(math::fast_sqrt_d((col_gx2 + gy * gy) + col_gz2), 1e-9);
                        d_shell = k0 * (k0 - 1.0) / k1;
                    }
                    for (std::uint8_t lm = col_lobe_mask; lm != 0u; lm &= static_cast<std::uint8_t>(lm - 1u)) {
                        const auto& lb = local_ch.lobes[static_cast<std::uint8_t>(std::countr_zero(lm))];
                        if (ly < lb.bmin_y || ly > lb.bmax_y) continue;
                        const double dl =
                            eval_ellipsoid_precomp_d(lx, ly, lz, lb.cx, lb.cy, lb.cz, lb.irx, lb.iry, lb.irz, lb.min_r);
                        d_shell = smin_pos_d(d_shell, dl, 2.2);
                    }
                    if (local_ch.has_secret_vault) {
                        const double sv_qx = math::fast_fabs_d(lx - local_ch.sv_lx) - local_ch.sv_r;
                        if (sv_qx < d_shell) {
                            const double sv_qy = math::fast_fabs_d(ly - local_ch.sv_ly) - 1.95;
                            if (sv_qy < d_shell) {
                                const double sv_qz = math::fast_fabs_d(lz - local_ch.sv_lz) - local_ch.sv_r;
                                if (sv_qz < d_shell) {
                                    const double qmax = std::max({sv_qx, sv_qy, sv_qz});
                                    double d_sv = qmax;
                                    if (qmax == 0.0) {
                                        d_sv = 0.0;
                                    } else if (qmax > 0.0) {
                                        const double ox = std::max(sv_qx, 0.0), oy = std::max(sv_qy, 0.0),
                                                     oz = std::max(sv_qz, 0.0);
                                        d_sv = math::fast_sqrt_d(ox * ox + oy * oy + oz * oz);
                                    }
                                    d_shell = std::min(d_shell, d_sv);
                                }
                            }
                        }
                    }
                    d_ch = -d_shell;
                } else {
                    d_ch = -ChunkEvalAccelerator::eval_chamber_shell_precomp_d(local_ch, lx, ly, lz);
                }
                const double d_fl = ly - col_y_fl;
                double local_damp = 1.0;
                if (d_fl < d_ch + 0.6 && d_ch > -1.2) {
                    local_damp = 0.22;
                }
                if (plan->has_secret_vault) {
                    const double svdx = lx - static_cast<double>(plan->secret_vault_lx);
                    const double svdz = lz - static_cast<double>(plan->secret_vault_lz);
                    const double svr = static_cast<double>(plan->secret_vault_r) + 1.5;
                    if (svdx * svdx + svdz * svdz < svr * svr) {
                        local_damp = std::min(local_damp, 0.08);
                    }
                }
                if (plan->has_water && plan->portal_down) {
                    const double fdx = lx - static_cast<double>(plan->down_shaft_lx);
                    const double fdz = lz - static_cast<double>(plan->down_shaft_lz);
                    const double fr = static_cast<double>(plan->down_shaft_r) + 2.4;
                    if (fdx * fdx + fdz * fdz < fr * fr) {
                        local_damp = std::min(local_damp, 0.05);
                    }
                }
                if (plan->has_water && plan->portal_up) {
                    const double fdx = lx - static_cast<double>(plan->up_shaft_lx);
                    const double fdz = lz - static_cast<double>(plan->up_shaft_lz);
                    const double fr = static_cast<double>(plan->up_shaft_r) + 1.8;
                    if (fdx * fdx + fdz * fdz < fr * fr) {
                        local_damp = std::min(local_damp, 0.05);
                    }
                }
                d_ch = std::min(d_ch, d_fl);
                double d_field = smax_pos_d(-16.384, d_ch, 1.25);

                auto eval_hz = [&](const ChunkEvalAccelerator::TaggedCapsule& tc) noexcept {
                    const bool can_damp = tc.has_floor && (ly < tc.max_fl + tc.r_max + 0.6 + 1e-4);
                    const double need = can_damp ? std::min(d_field - 1.15, -1.2) : (d_field - 1.15);
                    double hp = 0.0;
                    double dc = 0.0;
                    if (!ChunkEvalAccelerator::eval_tagged_capsule_if_above_d(tc, lx, ly, lz, need, hp, dc)) return;
                    if (tc.has_floor) {
                        const double cfl_d = ly - (tc.floor_a + (tc.floor_b - tc.floor_a) * hp);
                        if (cfl_d < dc + 0.6 && dc > -1.2) local_damp = std::min(local_damp, 0.18);
                        dc = std::min(dc, cfl_d);
                    }
                    d_field = smax_pos_d(d_field, dc, 1.15);
                };
                if (local_hz.size() <= 64u) {
                    for (std::uint64_t m = col_hz_mask; m != 0ull; m &= (m - 1ull)) {
                        const auto& tc = local_hz[static_cast<std::size_t>(std::countr_zero(m))];
                        if (ly >= tc.bmin_y && ly <= tc.bmax_y) eval_hz(tc);
                    }
                } else {
                    for (const auto& tc : local_hz) {
                        if (ChunkEvalAccelerator::capsule_aabb_contains(tc, lx, ly, lz)) eval_hz(tc);
                    }
                }

                for (const SdfCapsule3f& ramp : plan->spiral_ramps) {
                    if (!ramp.has_floor || std::fabs(ramp.floor_b - ramp.floor_a) <= 0.05f) continue;
                    if (!aabb3f_contains_d(ramp.bounds, lx, ly, lz)) continue;
                    const double rax = static_cast<double>(ramp.ax), raz = static_cast<double>(ramp.az);
                    const double rbx = static_cast<double>(ramp.bx), rbz = static_cast<double>(ramp.bz);
                    const double bax = rbx - rax, baz = rbz - raz;
                    const double seg_len = math::fast_sqrt_d(bax * bax + baz * baz);
                    if (seg_len <= 1e-3) continue;
                    const double tx = bax / seg_len, tz = baz / seg_len;
                    const double pax = lx - rax, paz = lz - raz;
                    const double along = pax * tx + paz * tz;
                    const double perp = math::fast_fabs_d(pax * (-tz) + paz * tx);
                    const double h2 = std::clamp(along / seg_len, 0.0, 1.0);
                    const double fa = static_cast<double>(ramp.floor_a), fb = static_cast<double>(ramp.floor_b);
                    const double rfl = fa + (fb - fa) * h2;
                    const double ra = static_cast<double>(ramp.ra), rb = static_cast<double>(ramp.rb);
                    const double r_use = ra + (rb - ra) * h2;
                    const double qa = math::fast_fabs_d(along - seg_len * 0.5) - (seg_len * 0.5 + 0.45);
                    const double qp = perp - (r_use * 0.94);
                    const double qv = math::fast_fabs_d(ly - (rfl - 0.72)) - 0.72;
                    const double oa = std::max(qa, 0.0), op = std::max(qp, 0.0), ov = std::max(qv, 0.0);
                    const double d_deck =
                        math::fast_sqrt_d(oa * oa + op * op + ov * ov) + std::min(std::max({qa, qp, qv}), 0.0);
                    if (d_deck < d_field) d_field = d_deck;
                    if (math::fast_fabs_d(d_deck) < 0.60) local_damp = std::min(local_damp, 0.10);
                }

                auto eval_rmp = [&](const ChunkEvalAccelerator::TaggedCapsule& tr) noexcept {
                    const bool can_damp = tr.has_floor && (ly < tr.max_fl + tr.r_max + 0.7 + 1e-4);
                    const double need = can_damp ? std::min(d_field - 0.50, -1.2) : (d_field - 0.50);
                    double hp = 0.0;
                    double dr = 0.0;
                    if (!ChunkEvalAccelerator::eval_tagged_capsule_if_above_d(tr, lx, ly, lz, need, hp, dr)) return;
                    if (tr.has_floor) {
                        const double rfl_d = ly - (tr.floor_a + (tr.floor_b - tr.floor_a) * hp);
                        if (rfl_d < dr + 0.7 && dr > -1.2) local_damp = std::min(local_damp, 0.10);
                        dr = std::min(dr, rfl_d);
                    }
                    d_field = smax_050_d(d_field, dr);
                };
                if (local_rmp.size() <= 64u) {
                    for (std::uint64_t m = col_rmp_mask; m != 0ull; m &= (m - 1ull)) {
                        const auto& tr = local_rmp[static_cast<std::size_t>(std::countr_zero(m))];
                        if (ly >= tr.bmin_y && ly <= tr.bmax_y) eval_rmp(tr);
                    }
                } else {
                    for (const auto& tr : local_rmp) {
                        if (ChunkEvalAccelerator::capsule_aabb_contains(tr, lx, ly, lz)) eval_rmp(tr);
                    }
                }

                auto eval_sh = [&](const ChunkEvalAccelerator::TaggedCapsule& ts) noexcept {
                    double hp = 0.0;
                    double ds = 0.0;
                    if (!ChunkEvalAccelerator::eval_tagged_capsule_if_above_d(ts, lx, ly, lz, d_field - 0.85, hp, ds))
                        return;
                    d_field = smax_pos_d(d_field, ds, 0.85);
                };
                if (local_sh.size() <= 32u) {
                    for (std::uint32_t m = col_sh_mask; m != 0u; m &= (m - 1u)) {
                        const auto& ts = local_sh[static_cast<std::size_t>(std::countr_zero(m))];
                        if (ly >= ts.bmin_y && ly <= ts.bmax_y) eval_sh(ts);
                    }
                } else {
                    for (const auto& ts : local_sh) {
                        if (ChunkEvalAccelerator::capsule_aabb_contains(ts, lx, ly, lz)) eval_sh(ts);
                    }
                }

                if (plan->csg_graph && plan->csg_root != geometry::SdfGraph::kInvalidNode) {
                    const Vec3Mm rel_mm{g_mm.x - local_origin_mm.x, g_mm.y - local_origin_mm.y,
                                        g_mm.z - local_origin_mm.z};
                    if (plan->csg_bounds_mm.contains(rel_mm)) {
                        const std::int64_t lb_mm = math::fast_floor_i64(d_field * 1000.0) - 2LL;
                        const double d_csg = static_cast<double>(plan->csg_graph->evaluate_mm(
                                                 plan->csg_root, rel_mm, &world_key, nullptr, lb_mm)) *
                                             0.001;
                        d_field = std::max(d_field, d_csg);
                    }
                }

                if (plan->mega_vault.active) {
                    d_field =
                        std::max(d_field, ChunkEvalAccelerator::eval_mega_cavern_vault_m_d(plan->mega_vault, g_mm));
                }
                if (d_field >= -2.4 && d_field <= 3.2) {
                    if (!relief_caches_ready) {
                        const std::int64_t y_min_l = std::clamp<std::int64_t>(
                            math::fast_floor_i64(static_cast<double>(plan->floor_ly - 2.5f) * 1000.0), 0LL,
                            kChunkExtentMm - 4'000LL);
                        const std::int64_t y_max_l = std::clamp<std::int64_t>(
                            math::fast_ceil_i64(static_cast<double>(plan->hub_ly + plan->hub_ry + 4.5f) * 1000.0),
                            y_min_l + 4'000LL, kChunkExtentMm);
                        const AabbMm grad_dom_w_mm{Vec3Mm{local_origin_mm.x + macro_off_mm.x + 3'500LL,
                                                          local_origin_mm.y + macro_off_mm.y + y_min_l,
                                                          local_origin_mm.z + macro_off_mm.z + 3'500LL},
                                                   Vec3Mm{local_origin_mm.x + macro_off_mm.x + 29'268LL,
                                                          local_origin_mm.y + macro_off_mm.y + y_max_l,
                                                          local_origin_mm.z + macro_off_mm.z + 29'268LL}};
                        local_relief_grad.init_lazy(world_key, 101u, 7142LL, grad_dom_w_mm);
                        const AabbMm val_dom_w_mm{Vec3Mm{grad_dom_w_mm.min.x - 4400LL, grad_dom_w_mm.min.y - 1800LL,
                                                         grad_dom_w_mm.min.z - 4400LL},
                                                  Vec3Mm{grad_dom_w_mm.max.x + 4400LL, grad_dom_w_mm.max.y + 1800LL,
                                                         grad_dom_w_mm.max.z + 4400LL}};
                        local_relief_val.init_lazy(world_key, 202u, 3226LL, val_dom_w_mm);
                        relief_caches_ready = true;
                    }
                    d_field -= rock_geological_relief_lazy_memo_m_d(local_relief_grad, local_relief_val, macro_shift,
                                                                    g_mm, plan->primary_mat_id, relief_memo) *
                               local_damp;
                }
                return math::fast_llround_i64(d_field * 1000.0);
            }

            static std::int64_t eval(void* ctx, Vec3Mm g_mm) {
                return static_cast<LocalSpeleoSdfCtx*>(ctx)->eval_pt(g_mm);
            }
        };
        LocalSpeleoSdfCtx sdf_ctx(world_key_, plan->macro_shift, local_origin_mm, macro_off_mm, local_ch, local_hz,
                                  local_rmp, local_sh, plan);

        generation::speleogenesis::SpeleothemGrowthContext gctx{};
        const auto& rock = generation::geology::rock_unit_by_id(plan->geo.rock_id);
        gctx.saturation_ratio_q16 =
            (rock.soluble_for_karst || plan->cave.process == generation::speleogenesis::CaveProcess::EvaporiteGeode)
                ? 114'688
                : ((plan->has_water || plan->hydro.has_river_channel) ? 98'304 : 85'197);
        gctx.kinetic_rate_q16 = rock.soluble_for_karst ? 16'384 : 11'469;
        gctx.hydrological_age_kyr = plan->in_mega_cavern ? 20 : 12;
        gctx.temperature_mK = (plan->cave.process == generation::speleogenesis::CaveProcess::IceCave)
                                  ? std::min<std::int32_t>(plan->geo.temperature_mK, 268'150)
                                  : plan->geo.temperature_mK;
        const float wind_spd = math::fast_sqrt_f(plan->wind_vx * plan->wind_vx + plan->wind_vy * plan->wind_vy +
                                                 plan->wind_vz * plan->wind_vz);
        const std::int32_t raw_draft_mm_s =
            static_cast<std::int32_t>(math::fast_llround_i64(static_cast<double>(wind_spd) * 1000.0));
        const int portal_cnt =
            (plan->portal_n ? 1 : 0) + (plan->portal_s ? 1 : 0) + (plan->portal_e ? 1 : 0) + (plan->portal_w ? 1 : 0);
        const bool sheltered = (plan->cave.process == generation::speleogenesis::CaveProcess::IceCave) ||
                               portal_cnt <= 2 || plan->is_quiet_transit ||
                               ((keyed_u24(world_key_, plan->macro_shift, cx, cy, cz, 731u) & 1u) == 0u);
        gctx.draft_speed_mm_s = sheltered ? std::min<std::int32_t>(raw_draft_mm_s, 320) : std::max(raw_draft_mm_s, 220);
        gctx.has_gentle_stream = plan->has_water || plan->hydro.has_river_channel ||
                                 plan->cave.process == generation::speleogenesis::CaveProcess::VadoseKarst ||
                                 plan->cave.process == generation::speleogenesis::CaveProcess::EpiphreaticKeyhole ||
                                 plan->cave.process == generation::speleogenesis::CaveProcess::PhreaticConduit;
        gctx.walk_clearance_mm = 1'600;
        for (const SdfCapsule3f& hc : plan->horiz_capsules) {
            const Vec3Mm a_mm{local_origin_mm.x + math::fast_llround_i64(static_cast<double>(hc.ax) * 1000.0),
                              local_origin_mm.y + math::fast_llround_i64(static_cast<double>(hc.ay) * 1000.0),
                              local_origin_mm.z + math::fast_llround_i64(static_cast<double>(hc.az) * 1000.0)};
            const Vec3Mm b_mm{local_origin_mm.x + math::fast_llround_i64(static_cast<double>(hc.bx) * 1000.0),
                              local_origin_mm.y + math::fast_llround_i64(static_cast<double>(hc.by) * 1000.0),
                              local_origin_mm.z + math::fast_llround_i64(static_cast<double>(hc.bz) * 1000.0)};
            gctx.walk_corridor_segments_mm.emplace_back(a_mm, b_mm);
        }

        generation::speleogenesis::CaveSample speleo_cave = plan->cave;
        if (plan->archetype == ChunkArchetype::SeleniteGeode) {
            speleo_cave.process = generation::speleogenesis::CaveProcess::EvaporiteGeode;
        }
        const auto speleos = generation::speleogenesis::generate_speleothems(
            world_key_, key, local_origin_mm, speleo_cave, &LocalSpeleoSdfCtx::eval, &sdf_ctx, &gctx);
        auto speleo_socket_safe = [&](Vec3Mm pt_mm) -> bool {
            const float lx = static_cast<float>(pt_mm.x - local_origin_mm.x) * 0.001f;
            const float ly = static_cast<float>(pt_mm.y - local_origin_mm.y) * 0.001f;
            const float lz = static_cast<float>(pt_mm.z - local_origin_mm.z) * 0.001f;
            if (near_shaft_plan(lx, lz, 1.5f)) return false;
            if (lx < 4.5f || lx > kChunkM - 4.5f || lz < 4.5f || lz > kChunkM - 4.5f || ly < 3.5f ||
                ly > kChunkM - 3.5f) {
                return false;
            }
            return !beside_neighbours_passage(*plan, lx, ly, lz);
        };
        for (const auto& sp : speleos) {
            if (!speleo_socket_safe(sp.anchor_mm)) continue;
            if (sp.dual_socket_grounded && !speleo_socket_safe(sp.far_socket_mm)) continue;
            plan->speleothems.push_back(sp);
        }

        // First pass adds one representative per present class, second pass fills up to 12 capsules
        // (keeps 27-neighbor speleothems <= 64u in ChunkEvalAccelerator for grid-accelerated <= 85 ms meshing).
        auto push_solid_speleo = [&](const generation::speleogenesis::SpeleothemInstance& sp) {
            const float lx0 = static_cast<float>(sp.anchor_mm.x - local_origin_mm.x) * 0.001f;
            const float ly0 = static_cast<float>(sp.anchor_mm.y - local_origin_mm.y) * 0.001f;
            const float lz0 = static_cast<float>(sp.anchor_mm.z - local_origin_mm.z) * 0.001f;
            const Vec3Mm target_mm = sp.dual_socket_grounded ? sp.far_socket_mm : sp.tip_mm;
            const float lx1 = static_cast<float>(target_mm.x - local_origin_mm.x) * 0.001f;
            const float ly1 = static_cast<float>(target_mm.y - local_origin_mm.y) * 0.001f;
            const float lz1 = static_cast<float>(target_mm.z - local_origin_mm.z) * 0.001f;

            float ra = 0.22f, rb = 0.14f;
            if (sp.kind == generation::speleogenesis::SpeleothemClass::CalciteColumn) {
                ra = std::clamp(static_cast<float>(sp.base_radius_mm) * 0.001f, 0.28f, 0.65f);
                rb = ra * 0.85f;
            } else if (sp.kind == generation::speleogenesis::SpeleothemClass::SeleniteMegacrystal) {
                ra = std::clamp(static_cast<float>(sp.base_radius_mm) * 0.001f, 0.24f, 0.55f);
                rb = ra * 0.92f;
            } else if (sp.kind == generation::speleogenesis::SpeleothemClass::CeilingDrapery) {
                ra = 0.16f;
                rb = 0.14f;
            } else if (sp.kind == generation::speleogenesis::SpeleothemClass::Helictite) {
                ra = 0.14f;
                rb = 0.12f;
            } else if (sp.kind == generation::speleogenesis::SpeleothemClass::RimstoneDam) {
                ra = std::clamp(static_cast<float>(sp.base_radius_mm) * 0.001f, 0.28f, 0.65f);
                rb = ra * 0.65f;
            } else {
                ra = std::clamp(static_cast<float>(sp.base_radius_mm) * 0.001f, 0.22f, 0.65f);
                rb = 0.14f;
            }
            const float r_pad = std::max(ra, rb) + 0.20f;
            SdfCapsule3f sc{};
            sc.ax = lx0;
            sc.ay = ly0;
            sc.az = lz0;
            sc.bx = std::clamp(lx1, -2.0f, kChunkM + 2.0f);
            sc.by = std::clamp(ly1, -2.0f, kChunkM + 2.0f);
            sc.bz = std::clamp(lz1, -2.0f, kChunkM + 2.0f);
            sc.ra = ra;
            sc.rb = rb;
            sc.has_floor = false;
            sc.is_arch_vault = false;
            sc.mat_id = sp.mat_id;
            sc.bounds =
                Aabb3f{std::min(sc.ax, sc.bx) - r_pad, std::min(sc.ay, sc.by) - r_pad, std::min(sc.az, sc.bz) - r_pad,
                       std::max(sc.ax, sc.bx) + r_pad, std::max(sc.ay, sc.by) + r_pad, std::max(sc.az, sc.bz) + r_pad};
            plan->solid_speleothems.push_back(sc);
        };
        plan->solid_speleothems = roof_care_capsules(*plan);
        std::array<bool, 8> class_covered{};
        std::vector<std::size_t> pushed_indices;
        for (std::size_t si = 0; si < plan->speleothems.size() && plan->solid_speleothems.size() < 12u; ++si) {
            const auto kidx = static_cast<std::size_t>(plan->speleothems[si].kind);
            if (!class_covered[kidx]) {
                class_covered[kidx] = true;
                pushed_indices.push_back(si);
                push_solid_speleo(plan->speleothems[si]);
            }
        }
        for (std::size_t si = 0; si < plan->speleothems.size() && plan->solid_speleothems.size() < 12u; ++si) {
            if (std::find(pushed_indices.begin(), pushed_indices.end(), si) != pushed_indices.end()) continue;
            push_solid_speleo(plan->speleothems[si]);
        }

        // Unify geological CaveProcess::TalusCollapse breakdown talus mounds into world SDF (§7.4 #3, 7.4-R9)
        if (plan->cave.process == generation::speleogenesis::CaveProcess::TalusCollapse) {
            constexpr std::size_t kMaxTalus = 3u;
            if (plan->solid_speleothems.size() > 12u - kMaxTalus) {
                plan->solid_speleothems.resize(12u - kMaxTalus);
            }
            const float fl_m = plan->floor_ly;
            const MacroCoord ms = plan->macro_shift;
            for (std::size_t ti = 0; ti < kMaxTalus && plan->solid_speleothems.size() < 12u; ++ti) {
                const std::uint32_t ti_u = static_cast<std::uint32_t>(ti);
                const float ang = keyed_unit(world_key_, ms, cx, cy, cz, 810u + ti_u) * 2.0f * kPiF;
                const float rad = 4.2f + keyed_unit(world_key_, ms, cx, cy, cz, 820u + ti_u) * 3.4f;
                const float tx = std::clamp(plan->hub_lx + det_cos_f(ang) * rad, 5.5f, kChunkM - 5.5f);
                const float tz = std::clamp(plan->hub_lz + det_sin_f(ang) * rad, 5.5f, kChunkM - 5.5f);
                const Vec3Mm anchor_mm{local_origin_mm.x + math::fast_llround_i64(static_cast<double>(tx) * 1000.0),
                                       local_origin_mm.y + math::fast_llround_i64(static_cast<double>(fl_m) * 1000.0),
                                       local_origin_mm.z + math::fast_llround_i64(static_cast<double>(tz) * 1000.0)};
                if (!speleo_socket_safe(anchor_mm) || near_shaft_plan(tx, tz, 2.0f)) continue;
                const float ra = 1.15f + keyed_unit(world_key_, ms, cx, cy, cz, 830u + ti_u) * 0.40f;
                const float rb = 0.45f + keyed_unit(world_key_, ms, cx, cy, cz, 840u + ti_u) * 0.25f;
                const float top_h = 0.85f + keyed_unit(world_key_, ms, cx, cy, cz, 850u + ti_u) * 0.40f;
                const float r_pad = std::max(ra, rb) + 0.20f;
                SdfCapsule3f tc{};
                tc.ax = tx;
                tc.ay = fl_m - 0.15f;
                tc.az = tz;
                tc.bx = tx;
                tc.by = std::clamp(fl_m + top_h, 2.0f, kChunkM - 2.0f);
                tc.bz = tz;
                tc.ra = ra;
                tc.rb = rb;
                tc.has_floor = false;
                tc.is_arch_vault = false;
                tc.mat_id = plan->primary_mat_id;
                tc.bounds = Aabb3f{tx - r_pad, tc.ay - r_pad, tz - r_pad, tx + r_pad, tc.by + r_pad, tz + r_pad};
                plan->solid_speleothems.push_back(tc);
                ++plan->geological_talus_count;
            }
        }
    }
    plan->speleothems_ready = true;
}

namespace {

// What can pass an open passage between two chunks (§6.2.1): a shaft must be climbed or flown.
std::uint16_t portal_capabilities(bool shaft, bool has_water) noexcept {
    using TC = world::TraversalCapability;
    auto bits = [](auto... c) { return static_cast<std::uint16_t>((static_cast<unsigned>(c) | ...)); };
    const std::uint16_t dry =
        shaft ? bits(TC::Climb, TC::Fly, TC::Fluid) : bits(TC::Walk, TC::Crawl, TC::Fly, TC::Fluid);
    return has_water ? static_cast<std::uint16_t>(dry | bits(TC::Swim, TC::Dive)) : dry;
}

} // namespace

std::uint16_t InfiniteWorldStreamer::planned_portal_mask(ChunkCoord3D from, int axis, int dir) {
    const auto p = ensure_plan(from.x, from.y, from.z);
    const std::array<bool, 6> open = {p->portal_w, p->portal_e, p->portal_down, p->portal_up, p->portal_n, p->portal_s};
    if (!open[static_cast<std::size_t>(axis) * 2u + ((dir > 0) ? 1u : 0u)]) return 0u;
    if (axis == 2) { // A portcullis stands in the north passage of its chunk
        const ChunkCoord3D gate_chunk{from.x, from.y, from.z + ((dir > 0) ? 1 : 0)};
        if (ensure_plan(gate_chunk.x, gate_chunk.y, gate_chunk.z)->has_portcullis_gate) {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            if (gate_way_us_locked(gate_chunk) < kGateWayUs) return 0u;
        }
    }
    return portal_capabilities(axis == 1, p->has_water);
}

void InfiniteWorldStreamer::refresh_route_graph(world::World& w) {
    std::map<ChunkCoord3D, bool> gates;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        gates = fully_open_gates_locked();
    }
    if (gates != gates_in_gamma_ || gates_seen_version_ != w.N.version) {
        for (auto& e : w.Gamma.edges) {
            if (!e.realized || !e.has_door || e.blocked) continue; // A seized or buried gate stays shut
            const ChunkCoord3D a = w.Gamma.nodes[e.from].chunk;
            const ChunkCoord3D b = w.Gamma.nodes[e.to].chunk;
            const auto it = gates.find((a.z > b.z) ? a : b);
            const bool open = it != gates.end() && it->second;
            if (e.door_open == open) continue;
            e.door_open = open;
            ++w.N.version;
        }
        gates_in_gamma_ = std::move(gates);
        gates_seen_version_ = w.N.version;
    }
    route_graph_.refresh(w);
}

void InfiniteWorldStreamer::sync_chunk_to_world(world::World& w, ChunkCoord3D c) {
    const auto plan = ensure_plan(c.x, c.y, c.z);
    if (!history_lies_) {
        history_lies_ = true;
        std::vector<ChunkCoord3D> rooms;
        for (const auto& [room, edits] : w.Dcal.sdf_edits)
            if (std::ranges::any_of(edits, [](const auto& e) {
                    return e.kind == geometry::SdfEditKind::DepositTalus && e.tick < 0 &&
                           (e.flags & simulation::kHeapLies) == 0u;
                }))
                rooms.push_back(room);
        bool built = false; // With a heap where it was before
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            built = std::ranges::any_of(rooms, [&](const auto& room) { return applied_dcal_counts_.contains(room); });
        }
        for (const ChunkCoord3D& room : rooms)
            lay_heaps_down(w, room, 0u);
        if (built) sync_world_edits_from_dcal(w, true);
    }

    // 1. Gcal — Geology & Crust Cache
    world::GeologySummaryEntry g{};
    g.chunk = c;
    g.primary_rock_id = plan->geo.rock_id;
    g.depth_regime = static_cast<std::uint8_t>(plan->geo.regime);
    g.dominant_crustal_regime = static_cast<std::uint8_t>(plan->province_dominant_regime);
    g.province_neighbor_count = plan->province_neighbor_count;
    g.nearest_province_boundary_mm = plan->nearest_province_boundary_mm;
    g.stratum_thickness_mm = plan->stratum_thickness_mm;
    g.stratum_layer_rank = plan->stratum_layer_rank;
    g.has_intrusion = plan->geo.intrusion.is_intrusion;
    g.has_fault = plan->geo.fault.present || plan->geo.fault.in_damage_zone;
    g.has_ore = plan->geo.ore.present;
    g.mag_deflection_mdeg = plan->geo.magnetic_deflection_mdeg;
    w.Gcal.chunk_cache[c] = g;

    // 2. Phi — Implicit Fields
    world::ChunkSdfLayers phi{};
    phi.chunk = c;
    phi.geology_root = 0u;
    phi.natural_void_root = 1u;
    phi.constructed_void_root = plan->csg_root;
    phi.water_surface_y_mm = effective_chunk_water_mm(*plan);
    w.Phi.chunks[c] = phi;

    auto chunk_scope_bytes = [](ChunkCoord3D nc) noexcept -> std::array<std::uint8_t, 24> {
        std::array<std::uint8_t, 24> buf{};
        encode_u64_le(buf.data() + 0, static_cast<std::uint64_t>(nc.x));
        encode_u64_le(buf.data() + 8, static_cast<std::uint64_t>(nc.y));
        encode_u64_le(buf.data() + 16, static_cast<std::uint64_t>(nc.z));
        return buf;
    };

    // 3. Gamma & N — Topology Graph + Navigation Cache
    auto find_or_add_node = [&](ChunkCoord3D nc, const ChunkPlan& np) -> std::uint32_t {
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(w.Gamma.nodes.size()); ++i) {
            if (w.Gamma.nodes[i].chunk == nc && (w.Gamma.nodes[i].kind == 0u || w.Gamma.nodes[i].kind == 2u)) return i;
        }
        world::TopologyNode tn{};
        const auto scope = chunk_scope_bytes(nc);
        tn.id = derive_stable_id(world_key_, "GAMMA_NODE", scope, 0u);
        tn.chunk = nc;
        tn.pos_mm = chunk_local_f_to_mm(nc, np.hub_lx, np.floor_ly + 1.5f, np.hub_lz);
        tn.radius_mm = static_cast<std::int32_t>(std::llround(static_cast<double>(np.hub_rx) * 1000.0));
        tn.kind = (np.portal_up || np.portal_down) ? 2u : 0u;
        const auto idx = static_cast<std::uint32_t>(w.Gamma.nodes.size());
        w.Gamma.nodes.push_back(tn);
        return idx;
    };
    const std::uint32_t u_idx = find_or_add_node(c, *plan);
    if (!w.Gamma.nodes[u_idx].joined) {
        w.Gamma.nodes[u_idx].joined = true;
        ++w.N.version;
    }
    const std::array<std::pair<bool, ChunkCoord3D>, 6> portal_links = {{
        {plan->portal_w, ChunkCoord3D{c.x - 1, c.y, c.z}},
        {plan->portal_e, ChunkCoord3D{c.x + 1, c.y, c.z}},
        {plan->portal_down, ChunkCoord3D{c.x, c.y - 1, c.z}},
        {plan->portal_up, ChunkCoord3D{c.x, c.y + 1, c.z}},
        {plan->portal_n, ChunkCoord3D{c.x, c.y, c.z - 1}},
        {plan->portal_s, ChunkCoord3D{c.x, c.y, c.z + 1}},
    }};
    for (std::size_t pi = 0; pi < portal_links.size(); ++pi) {
        if (!portal_links[pi].first) continue;
        const ChunkCoord3D nc = portal_links[pi].second;
        std::uint32_t v_idx = 0xFFFFFFFFu;
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(w.Gamma.nodes.size()); ++i) {
            if (w.Gamma.nodes[i].chunk == nc) {
                v_idx = i;
                break;
            }
        }
        if (v_idx == 0xFFFFFFFFu) continue;
        // The passage is the same whichever chunk joins first: both plans count as soon as both chunks have joined.
        const auto np = w.Gamma.nodes[v_idx].joined ? ensure_plan(nc.x, nc.y, nc.z) : nullptr;
        const ChunkPlan* gate_plan = (pi == 4u) ? plan.get() : ((pi == 5u) ? np.get() : nullptr);
        const bool has_gate = gate_plan != nullptr && gate_plan->has_portcullis_gate;
        const std::uint16_t caps =
            portal_capabilities(pi == 2u || pi == 3u, plan->has_water || (np != nullptr && np->has_water));
        const auto known = std::find_if(w.Gamma.edges.begin(), w.Gamma.edges.end(), [&](const auto& ed) {
            return (ed.from == u_idx && ed.to == v_idx) || (ed.from == v_idx && ed.to == u_idx);
        });
        constexpr std::uint16_t kWet = static_cast<std::uint16_t>(world::TraversalCapability::Swim);
        if (known != w.Gamma.edges.end() && known->realized && known->has_door == has_gate &&
            (known->capabilities & kWet) == (caps & kWet)) {
            continue;
        }
        world::TopologyEdge ed{};
        ed.from = u_idx;
        ed.to = v_idx;
        ed.length_mm = static_cast<std::int32_t>(kChunkExtentMm);
        ed.min_width_mm = 2400;
        ed.min_height_mm = 2800;
        ed.capabilities = caps;
        ed.has_door = has_gate;
        ed.realized = true;
        if (has_gate) {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            ed.door_open = gate_way_us_locked(gate_plan->coord) == kGateWayUs;
        }
        if (known != w.Gamma.edges.end()) {
            ed.blocked = known->blocked;
            *known = ed; // An intended route becomes the passage that it stood for
        } else {
            w.Gamma.edges.push_back(ed);
        }
        ++w.N.version;
    }
    // Commit §10.1 / ALG-07 structural grammar nodes & edges into derivable World::Gamma (kind == 3u)
    if (plan->has_grammar_expansion && !plan->grammar_plan.nodes.empty()) {
        std::vector<std::uint32_t> gnode_indices;
        gnode_indices.reserve(plan->grammar_plan.nodes.size());
        for (const auto& gn : plan->grammar_plan.nodes) {
            std::uint32_t found_idx = 0xFFFFFFFFu;
            for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(w.Gamma.nodes.size()); ++i) {
                if (w.Gamma.nodes[i].id == gn.motif.instance_id) {
                    found_idx = i;
                    break;
                }
            }
            if (found_idx == 0xFFFFFFFFu) {
                world::TopologyNode tn{};
                tn.id = gn.motif.instance_id;
                tn.chunk = c;
                tn.pos_mm = gn.motif.origin_mm;
                const std::int64_t half_x = (gn.motif.world_bounds.max.x - gn.motif.world_bounds.min.x) / 2LL;
                tn.radius_mm = static_cast<std::int32_t>(std::clamp<std::int64_t>(half_x, 500LL, 8'000LL));
                tn.kind = 3u;
                found_idx = static_cast<std::uint32_t>(w.Gamma.nodes.size());
                w.Gamma.nodes.push_back(tn);
                ++w.N.version;
            }
            gnode_indices.push_back(found_idx);
        }
        bool root_secondary_blocked = false;
        for (const auto& sk : plan->grammar_plan.nodes[0].motif.sockets) {
            if (!sk.socket.mandatory && sk.blocked) {
                root_secondary_blocked = true;
                break;
            }
        }
        for (const auto& ge : plan->grammar_plan.edges) {
            if (ge.from >= gnode_indices.size() || ge.to >= gnode_indices.size()) continue;
            const std::uint32_t gu = gnode_indices[ge.from];
            const std::uint32_t gv = gnode_indices[ge.to];
            bool exists = false;
            for (const auto& ed : w.Gamma.edges) {
                if ((ed.from == gu && ed.to == gv) || (ed.from == gv && ed.to == gu)) {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                const auto& pa = plan->grammar_plan.nodes[ge.from].motif.origin_mm;
                const auto& pb = plan->grammar_plan.nodes[ge.to].motif.origin_mm;
                const std::int64_t dx = pb.x - pa.x;
                const std::int64_t dy = pb.y - pa.y;
                const std::int64_t dz = pb.z - pa.z;
                const WideInt128 d2 =
                    wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz));
                const std::int64_t dist = static_cast<std::int64_t>(isqrt128(d2));
                const bool blocked = root_secondary_blocked && (ge.socket_id >= 2u);
                world::TopologyEdge ed{};
                ed.from = gu;
                ed.to = gv;
                ed.length_mm = static_cast<std::int32_t>(std::clamp<std::int64_t>(dist, 1'000LL, 65'536LL));
                ed.min_width_mm = 1'600;
                ed.min_height_mm = 2'600;
                ed.capabilities = blocked ? std::uint16_t{0u} : static_cast<std::uint16_t>(ge.required_capabilities);
                ed.has_door = blocked;
                ed.door_open = !blocked;
                w.Gamma.edges.push_back(ed);
                ++w.N.version;
            }
        }
    }
    // Commit §6.2 / ALG-ENCOUNTER-NWAY-v3 encounter resolutions into Gamma and Theta
    if (!plan->encounter_resolutions.empty()) {
        const auto escope = chunk_scope_bytes(c);
        for (std::size_t ei = 0; ei < plan->encounter_resolutions.size(); ++ei) {
            const auto& er = plan->encounter_resolutions[ei];
            const bool is_intersect = (er.disposition == generation::speleogenesis::EncounterDisposition::Intersect);
            const bool is_breach =
                (er.disposition == generation::speleogenesis::EncounterDisposition::ReserveForHistoricalBreach);
            if (!is_intersect && !is_breach) continue;

            const StableId eid =
                derive_stable_id(world_key_, "ISLWE/CAVE/SKELETON", escope,
                                 (er.winner_feature_id ^ (er.loser_feature_id * 0x9E3779B97F4A7C15ull)) +
                                     static_cast<std::uint64_t>(ei));
            std::uint32_t e_idx = 0xFFFFFFFFu;
            for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(w.Gamma.nodes.size()); ++i) {
                if (w.Gamma.nodes[i].id == eid) {
                    e_idx = i;
                    break;
                }
            }
            if (e_idx == 0xFFFFFFFFu) {
                world::TopologyNode tn{};
                tn.id = eid;
                tn.chunk = c;
                tn.pos_mm = er.encounter_pos_mm;
                tn.radius_mm = 2'400;
                tn.kind = is_intersect ? std::uint8_t{3u} : std::uint8_t{1u};
                e_idx = static_cast<std::uint32_t>(w.Gamma.nodes.size());
                w.Gamma.nodes.push_back(tn);
                ++w.N.version;
            }
            bool edge_exists = false;
            for (const auto& ed : w.Gamma.edges) {
                if ((ed.from == u_idx && ed.to == e_idx) || (ed.from == e_idx && ed.to == u_idx)) {
                    edge_exists = true;
                    break;
                }
            }
            if (!edge_exists) {
                world::TopologyEdge ed{};
                ed.from = u_idx;
                ed.to = e_idx;
                ed.length_mm = 2'400;
                ed.min_width_mm = 2'400;
                ed.min_height_mm = 2'400;
                if (is_intersect) {
                    ed.capabilities = static_cast<std::uint16_t>(world::TraversalCapability::Walk) |
                                      static_cast<std::uint16_t>(world::TraversalCapability::Fluid);
                    ed.blocked = false;
                    ed.has_door = false;
                    ed.door_open = true;
                } else {
                    ed.capabilities = 0u;
                    ed.blocked = true;
                    ed.has_door = true;
                    ed.door_open = false;
                }
                w.Gamma.edges.push_back(ed);
                ++w.N.version;
            }
            if (is_intersect) {
                bool ev_exists = false;
                for (const auto& ev : w.Theta.events) {
                    if (ev.actor_id == er.winner_stable_id && ev.target_id == er.loser_stable_id &&
                        ev.location_chunk == c) {
                        ev_exists = true;
                        break;
                    }
                }
                if (!ev_exists) {
                    using PFK = generation::speleogenesis::PassageFeatureKind;
                    world::WorldEventType et = world::WorldEventType::RoofCollapse;
                    if (er.winner_kind == PFK::River || er.loser_kind == PFK::River) {
                        et = world::WorldEventType::AquiferFlood;
                    } else if (er.winner_kind == PFK::Mine || er.loser_kind == PFK::Mine ||
                               er.winner_kind == PFK::Dungeon || er.loser_kind == PFK::Dungeon ||
                               er.winner_kind == PFK::Road || er.loser_kind == PFK::Road) {
                        et = world::WorldEventType::MineExcavated;
                    }
                    simulation::RecordedCommand ecmd{};
                    ecmd.command_type = "encounter_event";
                    ecmd.chunk = c;
                    ecmd.arg0 = static_cast<std::int64_t>(er.winner_stable_id.hi);
                    ecmd.arg1 = static_cast<std::int64_t>(er.winner_stable_id.lo);
                    ecmd.arg2 = static_cast<std::int64_t>(er.loser_stable_id.hi);
                    ecmd.arg3 = static_cast<std::int64_t>(er.loser_stable_id.lo);
                    ecmd.tag = std::to_string(static_cast<unsigned>(et)) + "," + std::to_string(er.encounter_pos_mm.x) +
                               "," + std::to_string(er.encounter_pos_mm.y) + "," +
                               std::to_string(er.encounter_pos_mm.z);
                    dispatch_world_command(w, std::move(ecmd));
                }
            }
        }
    }
    w.N.cached_portal_edges = w.Gamma.edges.size();

    // 4. V — Sparse Volumes (compact overflowing Dcal chains before syncing; never mirror live uncompacted deltas
    // into W.V so W.Dcal + W.V never double-apply on reload, §7.1 #2 / 7.1-R6)
    auto dit_v = w.Dcal.sdf_edits.find(c);
    if (dit_v != w.Dcal.sdf_edits.end() && dit_v->second.size() > geometry::kMaxDeltaChainLength) {
        (void)compact_chunk_deltas(w, c);
        dit_v = w.Dcal.sdf_edits.find(c);
    }
    const bool has_live_dcal = (dit_v != w.Dcal.sdf_edits.end() && !dit_v->second.empty());
    {
        std::shared_ptr<const geometry::SparseChunkVolume> vol_to_clone;
        if (!has_live_dcal) {
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                if (auto sit = sparse_edits_.find(c); sit != sparse_edits_.end() && sit->second) {
                    vol_to_clone = sit->second;
                } else if (auto cit = certified_volumes_.find(c); cit != certified_volumes_.end() && cit->second) {
                    vol_to_clone = cit->second;
                }
            }
            if (vol_to_clone) {
                w.V.chunks[c] = vol_to_clone->clone();
            }
        } else if (w.V.chunks.find(c) == w.V.chunks.end()) {
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                if (auto cit = certified_volumes_.find(c); cit != certified_volumes_.end() && cit->second) {
                    vol_to_clone = cit->second;
                }
            }
            if (vol_to_clone) {
                w.V.chunks[c] = vol_to_clone->clone();
            }
        }
    }

    // 5. M — Surface State (non-destructive merge preserving historical floods/soot/AMD ochre marks, 2.10)
    const std::uint16_t base_wet = static_cast<std::uint16_t>(std::clamp(plan->rock_wet * 65535.0f, 0.0f, 65535.0f));
    const std::uint16_t base_ochre = (plan->geo.ore.present && plan->has_water) ? 28672u : 0u;
    const std::uint16_t base_soot =
        (plan->archetype == ChunkArchetype::AncientDungeon || plan->archetype == ChunkArchetype::SubterraneanSettlement)
            ? 12288u
            : 0u;
    const std::uint16_t base_oxid = (plan->archetype == ChunkArchetype::DelverMine) ? 16384u : 4096u;
    const std::uint16_t base_flow =
        (plan->archetype == ChunkArchetype::FloodedGrotto || plan->archetype == ChunkArchetype::NaturalCavern) ? 24576u
                                                                                                               : 6144u;
    auto& dst_m = w.M.chunks[c];
    dst_m.chunk = c;
    dst_m.wetness_u16 = std::max(dst_m.wetness_u16, base_wet);
    dst_m.yellowboy_ochre_u16 = std::max(dst_m.yellowboy_ochre_u16, base_ochre);
    dst_m.soot_u16 = std::max(dst_m.soot_u16, base_soot);
    dst_m.oxidation_u16 = std::max(dst_m.oxidation_u16, base_oxid);
    dst_m.flowstone_sheen_u16 = std::max(dst_m.flowstone_sheen_u16, base_flow);
    if (plan->has_grammar_expansion && !plan->grammar_plan.nodes.empty()) {
        for (const auto& gn : plan->grammar_plan.nodes) {
            const auto& gm = gn.motif;
            dst_m.wetness_u16 = std::max(dst_m.wetness_u16, gm.wetness_deposit_u16);
            dst_m.soot_u16 = std::max(dst_m.soot_u16, gm.soot_deposit_u16);
            dst_m.oxidation_u16 = std::max(dst_m.oxidation_u16, gm.corrosion_deposit_u16);
            dst_m.flowstone_sheen_u16 =
                std::max<std::uint16_t>(dst_m.flowstone_sheen_u16, static_cast<std::uint16_t>(gm.overgrowth_u16 / 2u));
        }
    }

    // 6. Psi — Sabine Cavern Acoustics (preserve transient impulse/drip fields when already populated)
    auto& dst_psi = w.Psi.chunks[c];
    dst_psi.chunk = c;
    dst_psi.volume_m3 = plan->chamber_volume_m3;
    dst_psi.surface_area_m2 = plan->chamber_surface_m2;
    dst_psi.mean_absorption = plan->rock_absorption;
    const float denom = std::max(1.0f, dst_psi.surface_area_m2 * dst_psi.mean_absorption);
    dst_psi.rt60_s = std::clamp(0.161f * dst_psi.volume_m3 / denom, 0.35f, 8.5f);

    // 7. S — Cultural Style
    world::CulturalStyleEntry cs{};
    cs.chunk = c;
    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        cs.culture = plan->has_dungeon_plan ? plan->dungeon_plan.builder_culture : world::CultureId::Wardens;
        cs.masonry_motif = 2u;
        cs.musical_mode = 2u;
    } else if (plan->archetype == ChunkArchetype::DelverMine) {
        cs.culture = world::CultureId::Delver;
        cs.masonry_motif = 0u;
        cs.musical_mode = 0u;
    } else if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        cs.culture = plan->city_plan_v3.culture;
        cs.masonry_motif = static_cast<std::uint8_t>(cs.culture);
        cs.musical_mode = static_cast<std::uint8_t>(cs.culture);
    } else {
        cs.culture = world::CultureId::Deepfolk;
        cs.masonry_motif = 1u;
        cs.musical_mode = 1u;
    }
    if (plan->has_grammar_expansion && !plan->grammar_plan.nodes.empty()) {
        cs.culture = plan->grammar_plan.nodes[0].motif.culture;
    }
    w.S.chunks[c] = cs;

    // 8..10. Authoritative A (Anchors), Hcal (Chambers & Conduits), and Rho (Spans & Braziers)
    // Routed through deterministic RecordedCommand ("sync_chunk") so live play and replay stay bit-identical (AP4-D1,
    // AP8-B3)
    const auto scope_chk = chunk_scope_bytes(c);
    bool need_auth_sync = false;
    const std::uint32_t anchor_kind =
        plan->has_settlement ? 1u : (plan->has_dungeon_plan ? 2u : (plan->has_mine_plan ? 3u : 0u));
    if (anchor_kind != 0u) {
        const StableId aid = derive_stable_id(world_key_, "ANCHOR_CHUNK", scope_chk, 0u);
        const AabbMm anc_box{
            Vec3Mm{c.x * kChunkExtentMm + 2000LL, c.y * kChunkExtentMm + 2000LL, c.z * kChunkExtentMm + 2000LL},
            Vec3Mm{(c.x + 1) * kChunkExtentMm - 2000LL, (c.y + 1) * kChunkExtentMm - 2000LL,
                   (c.z + 1) * kChunkExtentMm - 2000LL}};
        bool present = w.A.intersects_any(anc_box);
        for (const auto& a : w.A.anchors) {
            if (a.id == aid) {
                present = true;
                break;
            }
        }
        if (!present) need_auth_sync = true;
    }
    bool has_ch = false;
    for (const auto& ch : w.Hcal.chambers) {
        if (ch.chunk == c) {
            has_ch = true;
            break;
        }
    }
    if (!has_ch) need_auth_sync = true;
    bool has_sp = false;
    for (const auto& sp : w.Rho.spans) {
        if (sp.chunk == c) {
            has_sp = true;
            break;
        }
    }
    if (!has_sp) need_auth_sync = true;
    const bool has_brazier = (plan->archetype == ChunkArchetype::AncientDungeon ||
                              plan->archetype == ChunkArchetype::SubterraneanSettlement);
    if (has_brazier) {
        const StableId fid = derive_stable_id(world_key_, "RHO_BRAZIER", scope_chk, 0u);
        bool has_fire = false;
        for (const auto& f : w.Rho.fires) {
            if (f.id == fid) {
                has_fire = true;
                break;
            }
        }
        if (!has_fire) need_auth_sync = true;
    }

    if (need_auth_sync) {
        const std::int64_t floor_mm =
            c.y * kChunkExtentMm +
            static_cast<std::int64_t>(std::llround(static_cast<double>(plan->floor_ly) * 1000.0));
        const std::int64_t ceil_mm =
            floor_mm +
            static_cast<std::int64_t>(std::llround(std::max(4.5, static_cast<double>(plan->hub_ry) * 2.0) * 1000.0));
        const std::uint64_t rad_mm = static_cast<std::uint64_t>(
            std::clamp(std::llround(static_cast<double>(plan->hub_rx) * 1000.0), 4000LL, 14000LL));
        const std::uint64_t span_mm = static_cast<std::uint64_t>(room_span_mm(*plan));
        const std::uint64_t hub_lx_cm = static_cast<std::uint64_t>(
            std::clamp(std::llround(static_cast<double>(plan->hub_lx) * 100.0), 0LL, 3276LL));
        const std::uint64_t hub_lz_cm = static_cast<std::uint64_t>(
            std::clamp(std::llround(static_cast<double>(plan->hub_lz) * 100.0), 0LL, 3276LL));

        std::uint64_t flags = 0u;
        if (plan->portal_w) flags |= (1ull << 0u);
        if (plan->portal_e) flags |= (1ull << 1u);
        if (plan->portal_down) flags |= (1ull << 2u);
        if (plan->portal_up) flags |= (1ull << 3u);
        if (plan->portal_n) flags |= (1ull << 4u);
        if (plan->portal_s) flags |= (1ull << 5u);
        if (plan->has_water) flags |= (1ull << 6u);
        if (plan->hydro.is_phreatic_siphon && !plan->portal_up) flags |= (1ull << 7u);
        if (plan->gas_hazard) flags |= (1ull << 8u);
        if (plan->archetype == ChunkArchetype::DelverMine) flags |= (1ull << 9u);
        if (has_brazier) flags |= (1ull << 10u);
        flags |= (static_cast<std::uint64_t>(anchor_kind) << 11u);
        if (plan->has_settlement && plan->settlement_district_role == 2u) flags |= (1ull << 13u);
        if (plan->has_grammar_expansion && !plan->grammar_plan.nodes.empty()) {
            flags |= (1ull << 14u);
            flags |= (static_cast<std::uint64_t>(plan->grammar_historical_event) & 0x7ull) << 15u;
            flags |= (static_cast<std::uint64_t>(plan->grammar_plan.nodes[0].motif.culture) & 0x3ull) << 18u;
        }
        if (w.Rho.rooms_take_falls) flags |= (1ull << 20u);
        flags |= (static_cast<std::uint64_t>(hub_lx_cm & 0xFFFFu) << 29u);
        flags |= (static_cast<std::uint64_t>(hub_lz_cm & 0xFFFFu) << 45u);

        simulation::RecordedCommand scmd{};
        scmd.command_type = "sync_chunk";
        scmd.chunk = c;
        scmd.arg0 = floor_mm;
        scmd.arg1 = ceil_mm;
        scmd.arg2 = static_cast<std::int64_t>(rad_mm | (span_mm << 32u));
        scmd.arg3 = static_cast<std::int64_t>(flags);
        const std::size_t dcal_before = w.Dcal.sdf_edits.contains(c) ? w.Dcal.sdf_edits.at(c).size() : 0u;
        dispatch_world_command(w, std::move(scmd));
        lay_heaps_down(w, c, dcal_before);
        const std::size_t dcal_after = w.Dcal.sdf_edits.contains(c) ? w.Dcal.sdf_edits.at(c).size() : 0u;
        if (dcal_after > dcal_before) {
            bool defer_dcal = false;
            if (in_async_frame_loop_.load(std::memory_order_relaxed)) {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                defer_dcal = !(c == origin_chunk_);
            }
            if (!defer_dcal) {
                sync_world_edits_from_dcal(w, false);
            }
        }
    }

    // Emit speleothem roof support & active stalactite drip events into Rho/Psi/Hcal (§6.3, AP3-A10)
    // Computed deterministically from ChunkPlan + world SDF (zero dependence on background mesher cache timing; 2.18).
    if (plan->archetype != ChunkArchetype::AncientDungeon &&
        plan->archetype != ChunkArchetype::SubterraneanSettlement) {
        bool already_synced = false;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            already_synced = (synced_speleothem_chunks_.count(c) != 0u);
        }
        const auto psi_it = w.Psi.chunks.find(c);
        const bool psi_has_drips = (psi_it != w.Psi.chunks.end() && psi_it->second.last_drip_rate_hz > 0.0f);
        if (!already_synced && !psi_has_drips) {
            std::int32_t col_sup = 0;
            std::int32_t drips = 0;
            for (const auto& sp : plan->speleothems) {
                if (sp.kind == generation::speleogenesis::SpeleothemClass::Stalactite && sp.emits_drips) {
                    ++drips;
                } else if (sp.kind == generation::speleogenesis::SpeleothemClass::CalciteColumn) {
                    col_sup = std::max(col_sup, sp.structural_support_mm);
                }
            }
            if (plan->in_mega_cavern && plan->mega_vault.active) {
                col_sup = std::max(col_sup, plan->mega_vault.arch_support_envelope_mm);
            }
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                synced_speleothem_chunks_.insert(c);
            }
            if (col_sup > 0 || drips > 0) {
                simulation::RecordedCommand spcmd{};
                spcmd.command_type = "speleothem_sync";
                spcmd.chunk = c;
                spcmd.arg0 = col_sup;
                spcmd.arg1 = drips;
                dispatch_world_command(w, std::move(spcmd));
            }
        }
    }
}

bool InfiniteWorldStreamer::should_trigger_piezo_flash(const world::World& w, ChunkCoord3D c) {
    bool piezo_ok = false;
    if (auto git = w.Gcal.chunk_cache.find(c); git != w.Gcal.chunk_cache.end() && git->second.primary_rock_id != 0u) {
        piezo_ok = generation::geology::rock_unit_by_id(git->second.primary_rock_id).piezo_quartz;
    } else {
        const auto cp = ensure_plan(c.x, c.y, c.z);
        piezo_ok = cp && (cp->geo.piezo_active || generation::geology::rock_unit_by_id(cp->geo.rock_id).piezo_quartz);
    }
    if (!piezo_ok) return false;
    // Trigger ONLY on transient per-tick seismic/rockburst impulse in Psi (never latching permanently on collapsed
    // spans, 2.6)
    if (auto pit = w.Psi.chunks.find(c);
        pit != w.Psi.chunks.end() && (pit->second.last_tremor_active || pit->second.rockburst_this_tick)) {
        return true;
    }
    return false;
}

} // namespace islwe::runtime
