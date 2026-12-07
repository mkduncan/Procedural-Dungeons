#include "infinite_world_internal.hpp"
#include "islwe/math/predicates.hpp"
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

InfiniteWorldStreamer::InfiniteWorldStreamer(const Seed128& seed, std::uint32_t worker_threads,
                                             std::size_t max_cached_meshes, std::size_t max_cached_plans)
    : master_seed_(seed), world_key_(derive_world_key(seed)), jobs_(worker_threads),
      director_(max_cached_meshes, max_cached_plans), max_cached_meshes_(max_cached_meshes),
      max_cached_plans_(max_cached_plans) {
    geo_ctx_.world_key = world_key_;
    init_subject_templates();
}

InfiniteWorldStreamer::~InfiniteWorldStreamer() {
    if (cancel_token_) cancel_token_->request_stop();
    jobs_.wait_idle();
}

void InfiniteWorldStreamer::init_subject_templates() {
    if (!tpl_safety_lamp_.verts.empty()) return;
    auto convert = [&](media::geometry::AssetFamily fam, std::string_view sid,
                       std::uint16_t mat_tag) -> SubjectGpuTemplate {
        SubjectGpuTemplate out{};
        const auto res = media::geometry::compile_subject_mesh(world_key_, fam, sid);
        if (!res) return out;
        out.indices = res->indices;
        out.verts.reserve(res->vertices.size());
        const float u_tag = 100.0f + static_cast<float>(mat_tag);
        for (const auto& v : res->vertices) {
            const float em = 1.0f + v.emissive * 1.4f;
            out.verts.push_back(render::GpuPresentationVertex{
                static_cast<float>(v.p.x) * 0.001f, static_cast<float>(v.p.y) * 0.001f,
                static_cast<float>(v.p.z) * 0.001f, static_cast<float>(v.nx_q16) / 65536.0f,
                static_cast<float>(v.ny_q16) / 65536.0f, static_cast<float>(v.nz_q16) / 65536.0f, u_tag, 0.88f,
                v.r * em, v.g * em, v.b * em, 0.35f});
        }
        return out;
    };

    tpl_safety_lamp_ = convert(media::geometry::AssetFamily::Manufactured, "item.miners_safety_lamp", 3u);
    tpl_survey_hammer_ = convert(media::geometry::AssetFamily::Manufactured, "item.survey_hammer", 3u);
    tpl_minecart_ = convert(media::geometry::AssetFamily::Manufactured, "structure.minecart", 3u);
    tpl_sluice_wheel_ = convert(media::geometry::AssetFamily::Manufactured, "structure.sluice_wheel", 3u);
    tpl_votive_amulet_ = convert(media::geometry::AssetFamily::Manufactured, "item.votive_amulet", 4u);
    tpl_parchment_map_ = convert(media::geometry::AssetFamily::Manufactured, "item.parchment_map", 2u);
    tpl_ore_lump_ = convert(media::geometry::AssetFamily::Geological, "good.ore_lump", 8u);
    tpl_lamp_oil_ = convert(media::geometry::AssetFamily::Manufactured, "good.lamp_oil", 4u);
    tpl_glow_flora_ = convert(media::geometry::AssetFamily::Plant, "", 6u);
    tpl_mycelial_cord_ = convert(media::geometry::AssetFamily::Plant, "species.mycelial_cord", 6u);
    tpl_selenite_beam_ = convert(media::geometry::AssetFamily::Geological, "material.selenite_beam", 4u);
    tpl_climb_piton_ = convert(media::geometry::AssetFamily::Manufactured, "good.climb_piton", 3u);
    tpl_survey_transit_ = convert(media::geometry::AssetFamily::Manufactured, "item.survey_transit", 3u);
    tpl_xpbd_banner_ = convert(media::geometry::AssetFamily::Cloth, "", 1u);

    tpl_fauna_[0] = convert(media::geometry::AssetFamily::Creature, "species.blind_cavefish", 9u);
    tpl_fauna_[1] = convert(media::geometry::AssetFamily::Creature, "species.cave_salamander", 9u);
    tpl_fauna_[2] = convert(media::geometry::AssetFamily::Creature, "species.cave_isopod", 9u);
    tpl_fauna_[3] = convert(media::geometry::AssetFamily::Creature, "species.cave_cricket", 9u);
    tpl_fauna_[4] = convert(media::geometry::AssetFamily::Creature, "species.cave_bat", 9u);
    tpl_fauna_[5] = convert(media::geometry::AssetFamily::Creature, "species.snare_glowworm", 6u);
}

WorldPosition InfiniteWorldStreamer::chunk_world_position(std::int64_t cx, std::int64_t cy, std::int64_t cz) const {
    auto res = chunk_to_world_center(macro_shift_, ChunkCoord3D{cx, cy, cz});
    return res ? *res : WorldPosition{};
}

std::shared_ptr<const ChunkPlan> InfiniteWorldStreamer::ensure_plan(std::int64_t cx, std::int64_t cy, std::int64_t cz) {
    const ChunkCoord3D key{cx, cy, cz};
    const std::uint64_t cur_frame = frame_counter_.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = plans_.find(key); it != plans_.end()) {
            it->second->last_used_frame = cur_frame;
            return it->second;
        }
    }

    auto plan = std::make_shared<ChunkPlan>();
    plan->coord = key;
    plan->macro_shift = macro_shift_;
    plan->last_used_frame = cur_frame;

    const WorldPosition wp = chunk_world_position(cx, cy, cz);
    plan->geo = generation::geology::sample_geology(geo_ctx_, wp);
    plan->cave = generation::speleogenesis::sample_cave(geo_ctx_, wp, plan->geo);
    plan->hydro = generation::hydrology::sample_hydrology(geo_ctx_, wp, plan->geo, plan->cave);

    const auto pw = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx, cy, cz, 0);
    const auto pe = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx + 1, cy, cz, 0);
    const auto pd = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx, cy, cz, 1);
    const auto pu = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx, cy + 1, cz, 1);
    const auto pn = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx, cy, cz, 2);
    const auto ps = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx, cy, cz + 1, 2);

    plan->portal_w = pw.open;
    plan->portal_e = pe.open;
    plan->portal_down = pd.open;
    plan->portal_up = pu.open;
    plan->portal_n = pn.open;
    plan->portal_s = ps.open;

    // Force wide vaulted canal/arcade portal linking multi-chunk Subterranean Settlement (0,0,1) <-> (1,0,1) (§9.3)
    plan->portal_w_u = static_cast<float>(pw.offset_u_mm) * 0.001f;
    plan->portal_w_v = static_cast<float>(pw.offset_v_mm) * 0.001f;
    plan->portal_w_r = static_cast<float>(pw.radius_mm) * 0.001f;
    plan->portal_e_u = static_cast<float>(pe.offset_u_mm) * 0.001f;
    plan->portal_e_v = static_cast<float>(pe.offset_v_mm) * 0.001f;
    plan->portal_e_r = static_cast<float>(pe.radius_mm) * 0.001f;
    if (cy == 0 && cz == 1 && cx == 0) {
        plan->portal_e = true;
        plan->portal_e_u = 16.384f;
        plan->portal_e_v = 13.000f;
        plan->portal_e_r = 3.800f;
    }
    if (cy == 0 && cz == 1 && cx == 1) {
        plan->portal_w = true;
        plan->portal_w_u = 16.384f;
        plan->portal_w_v = 13.000f;
        plan->portal_w_r = 3.800f;
    }
    plan->portal_n_u = static_cast<float>(pn.offset_u_mm) * 0.001f;
    plan->portal_n_v = static_cast<float>(pn.offset_v_mm) * 0.001f;
    plan->portal_n_r = static_cast<float>(pn.radius_mm) * 0.001f;
    plan->portal_s_u = static_cast<float>(ps.offset_u_mm) * 0.001f;
    plan->portal_s_v = static_cast<float>(ps.offset_v_mm) * 0.001f;
    plan->portal_s_r = static_cast<float>(ps.radius_mm) * 0.001f;

    if (cx == 0 && cy == 0 && (cz == 0 || cz == -1)) {
        plan->archetype = ChunkArchetype::AncientDungeon;
    } else if ((cx == 0 || cx == 1) && cy == 0 && cz == 1) {
        plan->archetype = ChunkArchetype::SubterraneanSettlement;
        plan->settlement_district_role = (cx == 1) ? 1u : 0u;
    } else if ((cx == 1 && cy == 0 && cz == 0) || (cx == 2 && cy == 0 && cz == 3)) {
        plan->archetype = ChunkArchetype::DelverMine;
    } else if (cx == -1 && cy == 0 && cz == 0) {
        plan->archetype = ChunkArchetype::CrystalRift;
    } else if (cx == 0 && cy == -1 && cz == 0) {
        plan->archetype = ChunkArchetype::FloodedGrotto;
    } else if ((std::llabs(cx) >= 2 || std::llabs(cz) >= 2) && cy <= 0 &&
               deterministic_unit(cx, cy, cz, 909u) < 0.12f) {
        plan->archetype = ChunkArchetype::SubterraneanSettlement;
    } else if (plan->geo.ore.present) {
        plan->archetype = ChunkArchetype::DelverMine;
    } else if (plan->geo.regime == generation::geology::DepthRegime::AbyssalUltramafic) {
        plan->archetype = ChunkArchetype::AbyssalVentChamber;
    } else if (plan->cave.process == generation::speleogenesis::CaveProcess::EvaporiteGeode) {
        plan->archetype = ChunkArchetype::SeleniteGeode;
    } else if (plan->cave.process == generation::speleogenesis::CaveProcess::LavaTube) {
        plan->archetype = ChunkArchetype::LavaTubeGallery;
    } else if (plan->hydro.has_standing_water && cy < 0) {
        plan->archetype = ChunkArchetype::FloodedGrotto;
    } else {
        plan->archetype = ChunkArchetype::NaturalCavern;
    }

    const float ox = static_cast<float>(cx) * kChunkM;
    const float oy = static_cast<float>(cy) * kChunkM;
    const float oz = static_cast<float>(cz) * kChunkM;

    const bool structured_hub = (plan->archetype == ChunkArchetype::AncientDungeon ||
                                 plan->archetype == ChunkArchetype::SubterraneanSettlement);
    const float jx = structured_hub ? 0.0f : (deterministic_unit(cx, cy, cz, 11u) - 0.5f) * 3.0f;
    const float jz = structured_hub ? 0.0f : (deterministic_unit(cx, cy, cz, 12u) - 0.5f) * 3.0f;

    plan->hub_cx = ox + 16.384f + jx;
    plan->hub_cy = oy + 14.400f;
    plan->hub_cz = oz + 16.384f + jz;
    if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        plan->hub_rx = 13.8f;
        plan->hub_ry = 8.8f;
        plan->hub_rz = 13.8f;
    } else {
        plan->hub_rx = (plan->cave.is_megachamber ? 13.4f : 11.2f);
        plan->hub_ry = (plan->cave.is_megachamber ? 8.8f : 6.8f);
        plan->hub_rz = (plan->cave.is_megachamber ? 13.4f : 11.2f);
    }
    plan->floor_y = oy + 10.600f;
    if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        plan->has_water = true;
        plan->water_y = plan->floor_y - 0.28f;
        plan->has_settlement = true;
        world::SpatialAnchorChannel local_anchors;
        const auto cult =
            (deterministic_unit(cx, cy, cz, 911u) < 0.55f) ? world::CultureId::Delver : world::CultureId::Deepfolk;
        plan->settlement = generation::constructed::plan_settlement(
            world_key_, key, Vec3Mm{cx * kChunkExtentMm, cy * kChunkExtentMm, cz * kChunkExtentMm}, cult,
            local_anchors);
        plan->settlement.hydraulics = generation::constructed::plan_hydraulic_works(world_key_, key, true, 4'500);
        // Verify exact 2D millimeter bridge-vs-river half-space orientation via orient2d_mm (§3.7, §9.3)
        const std::int64_t hx_mm = static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_cx) * 1000.0));
        const std::int64_t hz_mm = static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_cz) * 1000.0));
        plan->settlement.hydraulics.bridge_perpendicular_to_river =
            (math::orient2d_mm(hx_mm - 4000LL, hz_mm, hx_mm + 4000LL, hz_mm, hx_mm, hz_mm + 3500LL) > 0);
    } else {
        plan->has_water =
            (cy < 0) && ((plan->archetype == ChunkArchetype::FloodedGrotto) ||
                         (plan->hydro.has_river_channel && plan->archetype != ChunkArchetype::AncientDungeon));
        plan->water_y = plan->has_water ? (plan->floor_y + 0.58f) : (oy - 40.0f);
    }
    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        const AabbMm chunk_box{Vec3Mm{cx * kChunkExtentMm, cy * kChunkExtentMm, cz * kChunkExtentMm},
                               Vec3Mm{(cx + 1) * kChunkExtentMm, (cy + 1) * kChunkExtentMm, (cz + 1) * kChunkExtentMm}};
        plan->dungeon_plan = generation::constructed::generate_dungeon(world_key_, key, chunk_box);
        plan->has_dungeon_plan = plan->dungeon_plan.verified_no_softlock;
    } else if (plan->archetype == ChunkArchetype::DelverMine) {
        plan->mine_plan = generation::constructed::plan_mine(geo_ctx_, key, wp);
        plan->has_mine_plan = !plan->mine_plan.blocks.empty();
    }

    // Construct an evaluable AABB-pruned SdfGraph CSG alcove on constructed/settlement chunks (§4.2)
    if (plan->archetype == ChunkArchetype::AncientDungeon ||
        plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        auto sg = std::make_shared<geometry::SdfGraph>();
        const std::int64_t ax =
            static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_cx - 7.8f) * 1000.0));
        const std::int64_t ay =
            static_cast<std::int64_t>(std::llround(static_cast<double>(plan->floor_y + 1.85f) * 1000.0));
        const std::int64_t az =
            static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_cz + 7.6f) * 1000.0));
        const std::array<Vec3Mm, 3> pts = {Vec3Mm{ax, ay, az - 1400LL}, Vec3Mm{ax - 600LL, ay + 150LL, az},
                                           Vec3Mm{ax, ay, az + 1400LL}};
        const std::array<std::int32_t, 3> rads = {1300, 1450, 1300};
        const auto sw =
            sg->add_sweep(pts, rads, geometry::PassageProfile::AshlarVault, true,
                          static_cast<std::int64_t>(std::llround(static_cast<double>(plan->floor_y) * 1000.0)));
        const auto dome = sg->add_sphere(Vec3Mm{ax - 300LL, ay + 400LL, az}, 1550);
        plan->csg_root = sg->add_union(sw, dome);
        plan->csg_graph = std::move(sg);
        plan->csg_bounds_mm =
            AabbMm{Vec3Mm{ax - 3200LL, ay - 2600LL, az - 3600LL}, Vec3Mm{ax + 3200LL, ay + 3200LL, az + 3600LL}};
    }
    plan->gas_hazard = (plan->archetype != ChunkArchetype::SubterraneanSettlement) &&
                       (plan->geo.ore.emits_ch4 || plan->geo.h2s_upwelling);
    // Operable portcullis gate on AncientDungeon chunks (other than (0,0,0) smoke-walk doorway, or openable at
    // (0,0,-1))
    plan->has_portcullis_gate =
        (plan->archetype == ChunkArchetype::AncientDungeon && plan->portal_n && !(cx == 0 && cy == 0 && cz == 0));

    // Sabine acoustic geometry metrics + 3D Barometric/Thermal Chimney Cave Wind + Magnetite Compass Deviation.
    plan->chamber_volume_m3 = (4.188f * plan->hub_rx * plan->hub_ry * plan->hub_rz) * 0.55f;
    plan->chamber_surface_m2 = 4.0f * kPiF * plan->hub_rx * plan->hub_ry * 0.85f;
    plan->rock_absorption =
        (plan->archetype == ChunkArchetype::FloodedGrotto || plan->archetype == ChunkArchetype::CrystalRift)
            ? 0.032f
            : ((plan->archetype == ChunkArchetype::DelverMine) ? 0.14f : 0.065f);

    const float draft_x = (plan->portal_e ? 0.55f : 0.0f) - (plan->portal_w ? 0.42f : 0.0f) +
                          (deterministic_unit(cx, cy, cz, 51u) - 0.5f) * 0.45f;
    const float draft_z = (plan->portal_s ? 0.50f : 0.0f) - (plan->portal_n ? 0.58f : 0.0f) +
                          (deterministic_unit(cx, cy, cz, 52u) - 0.5f) * 0.45f;
    const float draft_y =
        (plan->archetype == ChunkArchetype::AbyssalVentChamber || plan->archetype == ChunkArchetype::LavaTubeGallery)
            ? 0.75f
            : ((plan->portal_up ? 0.35f : 0.0f) - (plan->portal_down ? 0.25f : 0.0f));
    plan->wind_vx = draft_x;
    plan->wind_vy = draft_y;
    plan->wind_vz = draft_z;
    plan->compass_deviation_deg = static_cast<float>(plan->geo.magnetic_deflection_mdeg) * 0.001f;

    if (plan->archetype != ChunkArchetype::AncientDungeon &&
        plan->archetype != ChunkArchetype::SubterraneanSettlement) {
        for (std::uint32_t li = 0; li < 2u; ++li) {
            const float ang = deterministic_unit(cx, cy, cz, 20u + li) * 2.0f * kPiF;
            const float dist = 5.5f + deterministic_unit(cx, cy, cz, 30u + li) * 3.5f;
            SdfLobe3f lobe{};
            lobe.cx = plan->hub_cx + det_cos_f(ang) * dist;
            lobe.cy = plan->hub_cy + (deterministic_unit(cx, cy, cz, 40u + li) - 0.4f) * 2.0f;
            lobe.cz = plan->hub_cz + det_sin_f(ang) * dist;
            lobe.rx = 4.6f + deterministic_unit(cx, cy, cz, 50u + li) * 3.2f;
            lobe.ry = 3.8f + deterministic_unit(cx, cy, cz, 60u + li) * 2.4f;
            lobe.rz = 4.6f + deterministic_unit(cx, cy, cz, 70u + li) * 3.2f;
            const float pad = 3.2f;
            lobe.bounds = {lobe.cx - lobe.rx - pad, lobe.cy - lobe.ry - pad, lobe.cz - lobe.rz - pad,
                           lobe.cx + lobe.rx + pad, lobe.cy + lobe.ry + pad, lobe.cz + lobe.rz + pad};
            plan->secondary_lobes.push_back(lobe);
        }
    }

    switch (plan->archetype) {
    case ChunkArchetype::AncientDungeon:
        plan->primary_mat_id = 1;
        plan->rock_r = 0.62f;
        plan->rock_g = 0.58f;
        plan->rock_b = 0.51f;
        plan->rock_wet = 0.25f;
        break;
    case ChunkArchetype::SubterraneanSettlement:
        plan->primary_mat_id = 1;
        plan->rock_r = 0.64f;
        plan->rock_g = 0.59f;
        plan->rock_b = 0.52f;
        plan->rock_wet = 0.28f;
        break;
    case ChunkArchetype::DelverMine:
        plan->primary_mat_id = 8;
        plan->rock_r = 0.50f;
        plan->rock_g = 0.45f;
        plan->rock_b = 0.40f;
        plan->rock_wet = 0.22f;
        break;
    case ChunkArchetype::CrystalRift:
    case ChunkArchetype::SeleniteGeode:
        plan->primary_mat_id = 7;
        plan->rock_r = 0.44f;
        plan->rock_g = 0.55f;
        plan->rock_b = 0.68f;
        plan->rock_wet = 0.58f;
        break;
    case ChunkArchetype::FloodedGrotto:
        plan->primary_mat_id = 7;
        plan->rock_r = 0.42f;
        plan->rock_g = 0.51f;
        plan->rock_b = 0.53f;
        plan->rock_wet = 0.85f;
        break;
    case ChunkArchetype::LavaTubeGallery:
        plan->primary_mat_id = 0;
        plan->rock_r = 0.30f;
        plan->rock_g = 0.28f;
        plan->rock_b = 0.32f;
        plan->rock_wet = 0.16f;
        break;
    case ChunkArchetype::AbyssalVentChamber:
        plan->primary_mat_id = 0;
        plan->rock_r = 0.34f;
        plan->rock_g = 0.26f;
        plan->rock_b = 0.24f;
        plan->rock_wet = 0.38f;
        break;
    default:
        plan->primary_mat_id = 0;
        plan->rock_r = 0.55f;
        plan->rock_g = 0.51f;
        plan->rock_b = 0.45f;
        plan->rock_wet = 0.34f;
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
        const float start_x = plan->hub_cx, start_y = plan->floor_y + 2.4f, start_z = plan->hub_cz;
        const float end_y = std::max(plan->floor_y + 2.2f, ty);
        const float end_fl = std::max(plan->floor_y, end_y - r_use * 0.62f);

        if (plan->archetype == ChunkArchetype::AncientDungeon ||
            plan->archetype == ChunkArchetype::SubterraneanSettlement) {
            push_capsule(plan->horiz_capsules, start_x, start_y, start_z, tx, end_y, tz, r_use, r_use, true,
                         plan->floor_y, end_fl, true);
        } else {
            const float dx = tx - start_x, dz = tz - start_z;
            const float len = std::max(std::sqrt(dx * dx + dz * dz), 1.0f);
            const float px = -dz / len, pz = dx / len;
            const float bend = (deterministic_unit(cx, cy, cz, salt) - 0.5f) * 5.2f;
            const float mx = (start_x + tx) * 0.5f + px * bend;
            const float mz = (start_z + tz) * 0.5f + pz * bend;
            const float my = (start_y + end_y) * 0.5f + (deterministic_unit(cx, cy, cz, salt + 1u) - 0.5f) * 0.9f;
            const float mfl = (plan->floor_y + end_fl) * 0.5f;
            push_capsule(plan->horiz_capsules, start_x, start_y, start_z, mx, my, mz, r_use * 1.04f, r_use * 0.96f,
                         true, plan->floor_y, mfl, arch_style);
            push_capsule(plan->horiz_capsules, mx, my, mz, tx, end_y, tz, r_use * 0.96f, r_use, true, mfl, end_fl,
                         arch_style);
        }
    };

    if (plan->portal_w)
        add_horiz_tunnel(ox - 3.4f, oy + plan->portal_w_v, oz + plan->portal_w_u, plan->portal_w_r, 101u);
    if (plan->portal_e)
        add_horiz_tunnel(ox + kChunkM + 3.4f, oy + plan->portal_e_v, oz + plan->portal_e_u, plan->portal_e_r, 103u);
    if (plan->portal_n)
        add_horiz_tunnel(ox + plan->portal_n_u, oy + plan->portal_n_v, oz - 3.4f, plan->portal_n_r, 105u);
    if (plan->portal_s)
        add_horiz_tunnel(ox + plan->portal_s_u, oy + plan->portal_s_v, oz + kChunkM + 3.4f, plan->portal_s_r, 107u);

    auto add_shared_vertical_connection = [&](const generation::speleogenesis::SharedPortal3D& port, float oy_seam,
                                              bool is_upper_owner) {
        const float sx = ox + static_cast<float>(port.offset_u_mm) * 0.001f;
        const float sz = oz + static_cast<float>(port.offset_v_mm) * 0.001f;
        const float r_drop = std::clamp(static_cast<float>(port.radius_mm) * 0.001f * 0.76f, 2.15f, 2.35f);
        const float floor_up = oy_seam + 10.600f;
        const float floor_dn = (oy_seam - kChunkM) + 10.600f;

        if (is_upper_owner) {
            plan->down_shaft_x = sx;
            plan->down_shaft_z = sz;
            plan->down_shaft_r = r_drop;
            push_capsule(plan->vertical_shafts, sx, oy_seam, sz, sx, floor_up + 2.6f, sz, r_drop, r_drop, false, 0.0f,
                         0.0f, false);
            push_capsule(plan->horiz_capsules, plan->hub_cx, floor_up + 2.4f, plan->hub_cz, sx, floor_up + 2.4f, sz,
                         3.1f, 2.9f, true, floor_up, floor_up, arch_style);
            // Climbable wooden/iron shaft ladder mounted flush on +X wall of drop shaft.
            plan->prop_colliders.push_back(SolidCollider3f{ColliderShape::Box, sx + r_drop - 0.16f,
                                                           0.5f * (oy_seam + floor_up + 1.2f), sz, 0.28f,
                                                           0.5f * (floor_up + 1.2f - oy_seam), 0.36f, 2u, true, false});
        } else {
            plan->up_shaft_x = sx;
            plan->up_shaft_z = sz;
            plan->up_shaft_r = r_drop;
            push_capsule(plan->vertical_shafts, sx, floor_dn + r_drop, sz, sx, oy_seam, sz, r_drop, r_drop, false, 0.0f,
                         0.0f, false);
            push_capsule(plan->horiz_capsules, plan->hub_cx, floor_dn + 2.4f, plan->hub_cz, sx, floor_dn + 2.4f, sz,
                         3.1f, 2.9f, true, floor_dn, floor_dn, arch_style);
            plan->prop_colliders.push_back(SolidCollider3f{ColliderShape::Box, sx + r_drop - 0.16f,
                                                           0.5f * (floor_dn + oy_seam), sz, 0.28f,
                                                           0.5f * (oy_seam - floor_dn), 0.36f, 2u, true, false});
        }

        static constexpr int kSteps = 24;
        static constexpr float kTowerR = 3.2f;
        static constexpr float kRampRad = 1.95f;
        const float hc_x = ox + 16.384f;
        const float hc_z = oz + 16.384f;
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
            const bool owned_by_upper = (y_mid >= oy_seam);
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

    if (pd.open) add_shared_vertical_connection(pd, oy, true);
    if (pu.open) add_shared_vertical_connection(pu, oy + kChunkM, false);

    // Concealed SecretHollowVault behind ~0.88m ashlar wall in AncientDungeon chunks (§9.1, §14.1).
    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        // Place off the ±X or ±Z ashlar wall (at hub_rx * 0.78f + 0.88m + 1.75m), offset away from
        // portals/shafts/ramps.
        const float wall_hx = plan->hub_rx * 0.78f;
        const float sv_r = 1.75f;
        const float wall_thick = 0.88f;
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
            const float vx = plan->hub_cx + cands[ci].first;
            const float vz = plan->hub_cz + cands[ci].second;
            bool clear = true;
            if (ci < 4u) {
                if (cands[ci].first < 0.0f && plan->portal_w &&
                    std::fabs((vz - oz) - plan->portal_w_u) < plan->portal_w_r + 2.4f)
                    clear = false;
                if (cands[ci].first > 0.0f && plan->portal_e &&
                    std::fabs((vz - oz) - plan->portal_e_u) < plan->portal_e_r + 2.4f)
                    clear = false;
            } else {
                if (cands[ci].second < 0.0f && plan->portal_n &&
                    std::fabs((vx - ox) - plan->portal_n_u) < plan->portal_n_r + 2.4f)
                    clear = false;
                if (cands[ci].second > 0.0f && plan->portal_s &&
                    std::fabs((vx - ox) - plan->portal_s_u) < plan->portal_s_r + 2.4f)
                    clear = false;
            }
            if (plan->portal_down && std::hypot(vx - plan->down_shaft_x, vz - plan->down_shaft_z) < 5.6f) clear = false;
            if (plan->portal_up && std::hypot(vx - plan->up_shaft_x, vz - plan->up_shaft_z) < 5.6f) clear = false;
            for (const auto& r : plan->spiral_ramps) {
                if (std::hypot(vx - 0.5f * (r.ax + r.bx), vz - 0.5f * (r.az + r.bz)) < 5.2f) clear = false;
            }
            if (clear) {
                plan->has_secret_vault = true;
                plan->secret_vault_x = vx;
                plan->secret_vault_y = plan->floor_y + 1.85f;
                plan->secret_vault_z = vz;
                plan->secret_vault_r = sv_r;
                plan->lights.push_back({vx, plan->floor_y + 1.8f, vz, 8.5f, 1.00f, 0.78f, 0.28f, 1.9f});
                break;
            }
        }
    }

    // Register conductive floor species.mycelial_cord webs (§10.2 #4: stepping transmits 20m alert vibration)
    if (!plan->has_water) {
        for (int mw = 0; mw < 2; ++mw) {
            const float ang = deterministic_unit(cx, cy, cz, 510u + static_cast<std::uint32_t>(mw)) * 2.0f * kPiF;
            const float dist = 2.6f + deterministic_unit(cx, cy, cz, 520u + static_cast<std::uint32_t>(mw)) * 3.8f;
            const float wx = plan->hub_cx + det_cos_f(ang) * dist;
            const float wz = plan->hub_cz + det_sin_f(ang) * dist;
            if ((!plan->portal_down ||
                 std::hypot(wx - plan->down_shaft_x, wz - plan->down_shaft_z) > plan->down_shaft_r + 1.8f)) {
                plan->mycelial_webs.push_back({wx, plan->floor_y, wz});
            }
        }
    }

    // =========================================================================
    // Register Solid Physical Colliders for All Props, Columns, Timbers & Gates.
    // =========================================================================
    auto near_shaft_plan = [&](float gx, float gz, float margin) -> bool {
        if (plan->portal_down) {
            const float dx = gx - plan->down_shaft_x, dz = gz - plan->down_shaft_z;
            if (dx * dx + dz * dz < (plan->down_shaft_r + margin) * (plan->down_shaft_r + margin)) return true;
        }
        if (plan->portal_up) {
            const float dx = gx - plan->up_shaft_x, dz = gz - plan->up_shaft_z;
            if (dx * dx + dz * dz < (plan->up_shaft_r + margin) * (plan->up_shaft_r + margin)) return true;
        }
        return false;
    };

    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        for (float px : {-4.4f, 4.4f}) {
            for (float pz : {-4.4f, 4.4f}) {
                const float gx = plan->hub_cx + px, gz = plan->hub_cz + pz;
                if (!near_shaft_plan(gx, gz, 1.4f)) {
                    // Plinth box + fluted column cylinder
                    plan->prop_colliders.push_back(
                        {ColliderShape::Box, gx, plan->floor_y + 0.26f, gz, 0.88f, 0.30f, 0.88f, 1u, false, false});
                    plan->prop_colliders.push_back(
                        {ColliderShape::CylinderY, gx, plan->floor_y + 3.2f, gz, 0.56f, 3.2f, 0.56f, 1u, false, false});
                }
            }
        }
        for (auto [bx_off, bz_off] : std::array<std::pair<float, float>, 2>{{{-3.4f, -3.2f}, {3.4f, 3.2f}}}) {
            const float gx = plan->hub_cx + bx_off, gz = plan->hub_cz + bz_off;
            if (!near_shaft_plan(gx, gz, 1.2f)) {
                plan->prop_colliders.push_back(
                    {ColliderShape::CylinderY, gx, plan->floor_y + 0.72f, gz, 0.58f, 0.72f, 0.58f, 3u, false, false});
            }
        }
        // Stone sanctum pedestal dais for artifact/map
        if (!near_shaft_plan(plan->hub_cx + 3.4f, plan->hub_cz - 3.2f, 1.0f)) {
            plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx + 3.4f, plan->floor_y + 0.25f,
                                            plan->hub_cz - 3.2f, 0.65f, 0.26f, 0.65f, 1u, false, false});
        }
        if (plan->has_portcullis_gate) {
            plan->prop_colliders.push_back({ColliderShape::Box, ox + plan->portal_n_u, plan->floor_y + 2.2f, oz + 3.2f,
                                            3.2f, 2.4f, 0.22f, 3u, false, true});
        }
    } else if (plan->archetype == ChunkArchetype::DelverMine) {
        for (float dz : {-4.6f, 0.0f, 4.6f}) {
            const float gz = plan->hub_cz + dz;
            if (!near_shaft_plan(plan->hub_cx, gz, 1.5f)) {
                plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx - 3.5f, plan->floor_y + 2.4f, gz,
                                                0.22f, 2.5f, 0.22f, 2u, false, false});
                plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx + 3.5f, plan->floor_y + 2.4f, gz,
                                                0.22f, 2.5f, 0.22f, 2u, false, false});
            }
        }
    } else if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        const std::array<std::pair<float, float>, 5> bridge_steps = {
            {{-2.70f, 0.18f}, {-1.35f, 0.40f}, {0.0f, 0.56f}, {1.35f, 0.40f}, {2.70f, 0.18f}}};
        for (const auto& [bz_off, top_rise] : bridge_steps) {
            const float cy_box = plan->floor_y + 0.5f * (top_rise - 1.20f);
            const float hy_box = 0.5f * (top_rise + 1.20f);
            plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx, cy_box, plan->hub_cz + bz_off, 1.62f,
                                            hy_box, 0.72f, 1u, false, false});
        }
        for (float sx : {-1.62f, 1.62f}) {
            plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx + sx, plan->floor_y + 0.72f, plan->hub_cz,
                                            0.18f, 0.46f, 3.45f, 1u, false, false});
        }
        const float hx = plan->hub_cx - 6.0f, hz = plan->hub_cz - 5.8f;
        if (!near_shaft_plan(hx, hz, 2.6f)) {
            for (float sx : {-1.95f, 1.95f}) {
                for (float sz : {-1.75f, 1.75f}) {
                    plan->prop_colliders.push_back({ColliderShape::Box, hx + sx, plan->floor_y + 1.55f, hz + sz, 0.28f,
                                                    1.45f, 0.28f, 1u, false, false});
                }
            }
        }
        const float fx = plan->hub_cx + 5.8f, fz = plan->hub_cz + 3.8f;
        if (!near_shaft_plan(fx, fz, 2.2f)) {
            plan->prop_colliders.push_back({ColliderShape::Box, fx + 0.95f, plan->floor_y + 1.35f, fz + 0.85f, 0.72f,
                                            1.35f, 0.66f, 1u, false, false});
            plan->prop_colliders.push_back(
                {ColliderShape::Box, fx, plan->floor_y + 0.58f, fz + 0.32f, 0.32f, 0.58f, 0.44f, 3u, false, false});
        }
        const float kx = plan->hub_cx + 5.8f, kz = plan->hub_cz - 5.6f;
        if (!near_shaft_plan(kx, kz, 2.0f)) {
            plan->prop_colliders.push_back(
                {ColliderShape::Box, kx, plan->floor_y + 0.45f, kz, 1.65f, 0.52f, 1.65f, 1u, false, false});
        }
        const float bx = plan->hub_cx + 6.3f, bz = plan->hub_cz + 7.2f;
        if (!near_shaft_plan(bx, bz, 1.8f)) {
            plan->prop_colliders.push_back(
                {ColliderShape::Box, bx, plan->floor_y + 0.75f, bz, 1.35f, 0.78f, 1.35f, 1u, false, false});
        }
    } else if (plan->archetype == ChunkArchetype::CrystalRift || plan->archetype == ChunkArchetype::SeleniteGeode) {
        const std::array<std::array<float, 3>, 4> cpos = {
            {{3.0f, -2.5f, 1.25f}, {-3.8f, 2.8f, 1.10f}, {1.2f, 4.2f, 0.85f}, {-4.5f, -3.6f, 0.95f}}};
        for (const auto& cp : cpos) {
            const float gx = plan->hub_cx + cp[0], gz = plan->hub_cz + cp[1];
            if (!near_shaft_plan(gx, gz, 1.2f)) {
                const float fy = eval_chamber_floor_y(*plan, gx, gz);
                plan->prop_colliders.push_back({ColliderShape::CylinderY, gx, fy + 1.3f * cp[2], gz, 0.62f * cp[2],
                                                1.5f * cp[2], 0.62f * cp[2], 4u, false, false});
            }
        }
    }

    // Natural stalagmite colliders in non-dungeon / non-settlement caverns
    if (plan->archetype != ChunkArchetype::AncientDungeon &&
        plan->archetype != ChunkArchetype::SubterraneanSettlement) {
        for (std::uint32_t si = 1; si < 4u; ++si) {
            const float ang = deterministic_unit(cx, cy, cz, 200u + si) * 2.0f * kPiF;
            const float dist = 3.2f + deterministic_unit(cx, cy, cz, 210u + si) * 5.8f;
            const float gx = plan->hub_cx + det_cos_f(ang) * dist;
            const float gz = plan->hub_cz + det_sin_f(ang) * dist;
            if (!near_shaft_plan(gx, gz, 1.4f)) {
                const float sh = 0.9f + deterministic_unit(cx, cy, cz, 230u + si) * 1.9f;
                const float fy = eval_chamber_floor_y(*plan, gx, gz);
                plan->prop_colliders.push_back({ColliderShape::CylinderY, gx, fy + sh * 0.45f, gz, 0.28f + sh * 0.06f,
                                                sh * 0.48f, 0.28f, 7u, false, false});
            }
        }
    }

    plan->expanded_bounds_3d = {ox - 10.5f,           oy - 10.5f,           oz - 10.5f,
                                ox + kChunkM + 10.5f, oy + kChunkM + 10.5f, oz + kChunkM + 10.5f};

    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        plan->lights.push_back(
            {plan->hub_cx - 3.4f, plan->floor_y + 2.2f, plan->hub_cz - 3.2f, 18.0f, 1.00f, 0.56f, 0.22f, 2.5f});
        plan->lights.push_back(
            {plan->hub_cx + 3.4f, plan->floor_y + 2.2f, plan->hub_cz + 3.2f, 18.0f, 1.00f, 0.52f, 0.20f, 2.3f});
    } else if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        plan->lights.push_back(
            {plan->hub_cx - 6.0f, plan->floor_y + 2.1f, plan->hub_cz - 5.8f, 18.0f, 1.00f, 0.62f, 0.26f, 2.35f});
        plan->lights.push_back(
            {plan->hub_cx + 5.8f, plan->floor_y + 2.0f, plan->hub_cz + 3.8f, 18.0f, 1.00f, 0.48f, 0.18f, 2.45f});
        plan->lights.push_back({plan->hub_cx, plan->floor_y + 2.6f, plan->hub_cz, 17.0f, 0.98f, 0.78f, 0.46f, 2.05f});
        plan->lights.push_back(
            {plan->hub_cx - 6.0f, plan->floor_y + 2.0f, plan->hub_cz + 5.8f, 15.0f, 0.22f, 0.96f, 0.80f, 1.95f});
    } else if (plan->archetype == ChunkArchetype::CrystalRift || plan->archetype == ChunkArchetype::SeleniteGeode) {
        plan->lights.push_back(
            {plan->hub_cx + 3.0f, plan->floor_y + 2.4f, plan->hub_cz - 2.5f, 19.0f, 0.30f, 0.80f, 1.00f, 2.5f});
        plan->lights.push_back(
            {plan->hub_cx - 3.8f, plan->floor_y + 2.8f, plan->hub_cz + 2.8f, 16.0f, 0.62f, 0.44f, 1.00f, 2.0f});
    } else if (plan->archetype == ChunkArchetype::DelverMine) {
        plan->lights.push_back(
            {plan->hub_cx, plan->floor_y + 3.4f, plan->hub_cz - 3.2f, 17.0f, 1.00f, 0.66f, 0.28f, 2.2f});
        plan->lights.push_back(
            {plan->hub_cx, plan->floor_y + 3.4f, plan->hub_cz + 4.0f, 15.0f, 0.96f, 0.62f, 0.26f, 1.8f});
    } else if (plan->archetype == ChunkArchetype::AbyssalVentChamber) {
        plan->lights.push_back({plan->hub_cx, plan->floor_y + 2.0f, plan->hub_cz, 19.0f, 1.00f, 0.34f, 0.12f, 2.7f});
    } else {
        plan->lights.push_back(
            {plan->hub_cx + 3.2f, plan->floor_y + 2.0f, plan->hub_cz + 2.4f, 16.0f, 0.18f, 0.94f, 0.76f, 2.0f});
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        plans_[key] = plan;
        if (!spawned_entity_chunks_.count(key)) {
            pending_spawn_chunks_.insert(key);
        }
        total_chunks_generated_.fetch_add(1u, std::memory_order_relaxed);
        evict_lru_locked();
    }
    return plan;
}

} // namespace islwe::runtime
