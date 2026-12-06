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
    case ChunkArchetype::NaturalCavern:      return "NaturalCavern";
    case ChunkArchetype::AncientDungeon:     return "AncientDungeon";
    case ChunkArchetype::DelverMine:         return "DelverMine";
    case ChunkArchetype::CrystalRift:        return "CrystalRift";
    case ChunkArchetype::SeleniteGeode:      return "SeleniteGeode";
    case ChunkArchetype::FloodedGrotto:      return "FloodedGrotto";
    case ChunkArchetype::LavaTubeGallery:        return "LavaTubeGallery";
    case ChunkArchetype::AbyssalVentChamber:     return "AbyssalVentChamber";
    case ChunkArchetype::SubterraneanSettlement: return "SubterraneanSettlement";
    }
    return "NaturalCavern";
}

std::string_view chunk_archetype_l10n_key(ChunkArchetype a) noexcept {
    switch (a) {
    case ChunkArchetype::NaturalCavern:          return "archetype.natural_cavern";
    case ChunkArchetype::AncientDungeon:         return "archetype.ancient_dungeon";
    case ChunkArchetype::DelverMine:             return "archetype.delver_mine";
    case ChunkArchetype::CrystalRift:            return "archetype.crystal_rift";
    case ChunkArchetype::SeleniteGeode:          return "archetype.selenite_geode";
    case ChunkArchetype::FloodedGrotto:          return "archetype.flooded_grotto";
    case ChunkArchetype::LavaTubeGallery:        return "archetype.lava_tube_gallery";
    case ChunkArchetype::AbyssalVentChamber:     return "archetype.abyssal_vent_chamber";
    case ChunkArchetype::SubterraneanSettlement: return "archetype.subterranean_settlement";
    }
    return "archetype.natural_cavern";
}

std::string_view chunk_archetype_display_name(ChunkArchetype a, std::string_view locale) noexcept {
    return text::localize_string(locale, chunk_archetype_l10n_key(a));
}

InfiniteWorldStreamer::InfiniteWorldStreamer(const Seed128& seed, std::uint32_t worker_threads,
                                             std::size_t max_cached_meshes, std::size_t max_cached_plans)
    : master_seed_(seed),
      world_key_(derive_world_key(seed)),
      jobs_(worker_threads),
      director_(max_cached_meshes, max_cached_plans),
      max_cached_meshes_(max_cached_meshes),
      max_cached_plans_(max_cached_plans)
{
    geo_ctx_.world_key = world_key_;
    init_subject_templates();
}

InfiniteWorldStreamer::~InfiniteWorldStreamer() {
    jobs_.wait_idle();
}

void InfiniteWorldStreamer::init_subject_templates() {
    if (!tpl_safety_lamp_.verts.empty()) return;
    auto convert = [&](media::geometry::AssetFamily fam, std::string_view sid, std::uint16_t mat_tag) -> SubjectGpuTemplate {
        SubjectGpuTemplate out{};
        const auto res = media::geometry::compile_subject_mesh(world_key_, fam, sid);
        if (!res) return out;
        out.indices = res->indices;
        out.verts.reserve(res->vertices.size());
        const float u_tag = 100.0f + static_cast<float>(mat_tag);
        for (const auto& v : res->vertices) {
            const float em = 1.0f + v.emissive * 1.4f;
            out.verts.push_back(render::GpuPresentationVertex{
                static_cast<float>(v.p.x) * 0.001f,
                static_cast<float>(v.p.y) * 0.001f,
                static_cast<float>(v.p.z) * 0.001f,
                static_cast<float>(v.nx_q16) / 65536.0f,
                static_cast<float>(v.ny_q16) / 65536.0f,
                static_cast<float>(v.nz_q16) / 65536.0f,
                u_tag, 0.88f,
                v.r * em, v.g * em, v.b * em, 0.35f
            });
        }
        return out;
    };

    tpl_safety_lamp_   = convert(media::geometry::AssetFamily::Manufactured, "item.miners_safety_lamp", 3u);
    tpl_survey_hammer_ = convert(media::geometry::AssetFamily::Manufactured, "item.survey_hammer", 3u);
    tpl_minecart_      = convert(media::geometry::AssetFamily::Manufactured, "structure.minecart", 3u);
    tpl_sluice_wheel_  = convert(media::geometry::AssetFamily::Manufactured, "structure.sluice_wheel", 3u);
    tpl_votive_amulet_ = convert(media::geometry::AssetFamily::Manufactured, "item.votive_amulet", 4u);
    tpl_parchment_map_ = convert(media::geometry::AssetFamily::Manufactured, "item.parchment_map", 2u);
    tpl_ore_lump_       = convert(media::geometry::AssetFamily::Geological,   "good.ore_lump", 8u);
    tpl_lamp_oil_       = convert(media::geometry::AssetFamily::Manufactured, "good.lamp_oil", 4u);
    tpl_glow_flora_     = convert(media::geometry::AssetFamily::Plant,        "", 6u);
    tpl_mycelial_cord_  = convert(media::geometry::AssetFamily::Plant,        "species.mycelial_cord", 6u);
    tpl_selenite_beam_  = convert(media::geometry::AssetFamily::Geological,   "material.selenite_beam", 4u);
    tpl_climb_piton_    = convert(media::geometry::AssetFamily::Manufactured, "good.climb_piton", 3u);
    tpl_survey_transit_ = convert(media::geometry::AssetFamily::Manufactured, "item.survey_transit", 3u);
    tpl_xpbd_banner_    = convert(media::geometry::AssetFamily::Cloth,        "", 1u);

    tpl_fauna_[0] = convert(media::geometry::AssetFamily::Creature, "species.blind_cavefish",  9u);
    tpl_fauna_[1] = convert(media::geometry::AssetFamily::Creature, "species.cave_salamander", 9u);
    tpl_fauna_[2] = convert(media::geometry::AssetFamily::Creature, "species.cave_isopod",     9u);
    tpl_fauna_[3] = convert(media::geometry::AssetFamily::Creature, "species.cave_cricket",    9u);
    tpl_fauna_[4] = convert(media::geometry::AssetFamily::Creature, "species.cave_bat",        9u);
    tpl_fauna_[5] = convert(media::geometry::AssetFamily::Creature, "species.snare_glowworm",  6u);
}

WorldPosition InfiniteWorldStreamer::chunk_world_position(std::int64_t cx, std::int64_t cy, std::int64_t cz) const noexcept {
    auto res = chunk_to_world_center(macro_shift_, ChunkCoord3D{cx, cy, cz});
    return res ? *res : WorldPosition{};
}

void InfiniteWorldStreamer::spawn_chunk_entities_locked(const ChunkPlan& plan) {
    if (spawned_entity_chunks_.count(plan.coord)) return;
    if (entities_.size() > 768u) return;
    spawned_entity_chunks_[plan.coord] = true;

    const auto c = plan.coord;
    const std::uint64_t id_base = (static_cast<std::uint64_t>(c.x & 0xFFFF) << 32)
                                ^ (static_cast<std::uint64_t>(c.y & 0xFFFF) << 16)
                                ^ static_cast<std::uint64_t>(c.z & 0xFFFF);

    // 1. Culturally-authentic NPC Surveyor / Miner / Warden in key landmarks & ~35% of caverns
    const bool landmark = (std::llabs(c.x) <= 1 && std::llabs(c.y) <= 1 && std::llabs(c.z) <= 1);
    if (landmark || deterministic_unit(c.x, c.y, c.z, 701u) < 0.35f) {
        WorldInteractiveEntity npc{};
        npc.id = StableId{0xA000ull, id_base + 1u};
        npc.home_chunk = c;
        npc.kind = InteractiveKind::NpcExplorer;
        if (plan.archetype == ChunkArchetype::AncientDungeon) {
            npc.subtype = 2u; // Warden
            npc.name = (c.x == 0 && c.y == 0 && c.z == 0) ? "Warden-Surveyor Torvath" : "Ironwatch Sentinel";
            npc.speech_or_lore = (c.x == 0 && c.y == 0 && c.z == 0)
                ? "Hold the lamp high. Beyond the north arch lies a blind Echo Stalker, and a secret vault hides behind these stone walls."
                : "Keep quiet when moving north. The blind stalkers hunt by sound and floor vibrations.";
        } else if (plan.archetype == ChunkArchetype::DelverMine) {
            npc.subtype = 0u; // Delver
            npc.name = "Master Delver Khar-Bram";
            npc.speech_or_lore = "Rich sulfide seam on these walls! Watch for rock lurkers in dark stopes, and tap stone with your hammer.";
        } else if (plan.archetype == ChunkArchetype::SubterraneanSettlement) {
            npc.subtype = 0u; // Hold-Steward
            npc.name = "Hold-Steward Brenna of Khar-Vael";
            npc.speech_or_lore = "Welcome to Khar-Vael Hold! Our arched bridge spans the mill river, the waterwheel drives our trip-hammer forge, and the siphon fills the cistern.";
        } else {
            npc.subtype = 1u; // Deepfolk
            npc.name = "Deepfolk Cartographer Sael-Nai";
            npc.speech_or_lore = "Listen to the water echo. Blind cavefish and giant isopods gather where clean springs well up.";
        }
        const float off_x = (plan.archetype == ChunkArchetype::AncientDungeon) ? 2.6f
                          : ((plan.archetype == ChunkArchetype::SubterraneanSettlement) ? -3.2f : -2.8f);
        const float off_z = (plan.archetype == ChunkArchetype::SubterraneanSettlement) ? -4.2f : -2.4f;
        npc.gx = plan.hub_cx + off_x;
        npc.gz = plan.hub_cz + off_z;
        npc.gy = eval_chamber_floor_y(plan, npc.gx, npc.gz);
        if (plan.has_water && npc.gy < plan.water_y - 0.1f) {
            npc.gx = plan.hub_cx + 6.4f;
            npc.gz = plan.hub_cz + 5.2f;
            npc.gy = std::max(eval_chamber_floor_y(plan, npc.gx, npc.gz), plan.water_y - 0.15f);
        }
        if (plan.portal_down) {
            const float sdx = npc.gx - plan.down_shaft_x, sdz = npc.gz - plan.down_shaft_z;
            const float sd = std::hypot(sdx, sdz);
            if (sd < plan.down_shaft_r + 1.8f) {
                const float ux = (sd > 1e-3f) ? (sdx / sd) : 1.0f;
                const float uz = (sd > 1e-3f) ? (sdz / sd) : 0.0f;
                npc.gx = plan.down_shaft_x + ux * (plan.down_shaft_r + 2.0f);
                npc.gz = plan.down_shaft_z + uz * (plan.down_shaft_r + 2.0f);
            }
        }
        for (const auto& col : plan.prop_colliders) {
            if (col.climbable) continue;
            const float dc = eval_collider_f(col, npc.gx, npc.gy + 0.72f, npc.gz);
            if (dc < 0.65f) {
                const float dx = npc.gx - col.cx, dz = npc.gz - col.cz;
                const float dl = std::hypot(dx, dz);
                npc.gx += ((dl > 1e-3f) ? (dx / dl) : 1.0f) * (0.70f - dc);
                npc.gz += ((dl > 1e-3f) ? (dz / dl) : 0.0f) * (0.70f - dc);
            }
        }
        npc.base_gx = npc.gx;
        npc.base_gz = npc.gz;
        npc.gy = npc.base_gy = eval_chamber_floor_y(plan, npc.gx, npc.gz);
        npc.yaw = deterministic_unit(c.x, c.y, c.z, 702u) * 2.0f * kPiF;
        entities_.push_back(npc);
    }

    // 2. Diverse 12-Species Troglomorphic Fauna & Bioluminescent Harvestable Flora (§10.2)
    if (plan.has_water) {
        // School of 3 blind cavefish + 1 olm salamander + 2 giant bathynomid cave isopods on shore!
        for (std::uint32_t fi = 0; fi < 4u; ++fi) {
            WorldInteractiveEntity aq{};
            aq.id = StableId{0xB000ull, id_base + 10u + fi};
            aq.home_chunk = c;
            aq.kind = InteractiveKind::FaunaCreature;
            aq.subtype = (fi < 3u) ? 0u : 1u; // 3x Blind Cavefish + 1x Olm Salamander
            aq.name = (aq.subtype == 0u) ? "Eyeless Cavefish (Amblyopsidae)" : "Blind Olm Cave Salamander";
            aq.speech_or_lore = "Lateral-line & electroreceptive organs sense water pressure ripples in pitch blackness.";
            const float ang = static_cast<float>(fi) * 1.57f;
            float aq_x = plan.hub_cx + det_cos_f(ang) * 2.8f;
            float aq_z = plan.hub_cz + det_sin_f(ang) * 2.5f;
            if (plan.portal_down) {
                const float sdx = aq_x - plan.down_shaft_x, sdz = aq_z - plan.down_shaft_z;
                const float sd = std::hypot(sdx, sdz);
                if (sd < plan.down_shaft_r + 1.8f) {
                    const float ux_s = (sd > 1e-3f) ? (sdx / sd) : 1.0f;
                    const float uz_s = (sd > 1e-3f) ? (sdz / sd) : 0.0f;
                    aq_x = plan.down_shaft_x + ux_s * (plan.down_shaft_r + 2.2f);
                    aq_z = plan.down_shaft_z + uz_s * (plan.down_shaft_r + 2.2f);
                }
            }
            aq.gx = aq.base_gx = aq_x;
            aq.gz = aq.base_gz = aq_z;
            aq.gy = aq.base_gy = plan.water_y - ((aq.subtype == 0u) ? 0.34f : 0.22f);
            aq.radius_m = 0.35f;
            aq.half_h_m = 0.24f;
            entities_.push_back(aq);
        }
        for (std::uint32_t iso_i = 0; iso_i < 2u; ++iso_i) {
            WorldInteractiveEntity iso{};
            iso.id = StableId{0xB080ull, id_base + 16u + iso_i};
            iso.home_chunk = c;
            iso.kind = InteractiveKind::FaunaCreature;
            iso.subtype = 2u; // Giant Cave Isopod
            iso.name = "Giant Troglomorphic Cave Isopod";
            iso.speech_or_lore = "7-plate depigmented amphibious detritivore grazing wet calcite gours.";
            iso.gx = iso.base_gx = plan.hub_cx + (iso_i == 0 ? 5.6f : -5.8f);
            iso.gz = iso.base_gz = plan.hub_cz + (iso_i == 0 ? -3.4f : 3.8f);
            iso.gy = iso.base_gy = std::max(eval_chamber_floor_y(plan, iso.gx, iso.gz), plan.water_y - 0.12f);
            iso.radius_m = 0.42f;
            iso.half_h_m = 0.25f;
            entities_.push_back(iso);
        }
    } else {
        // Flock of 3 echolocating vault bats overhead + 2 saltatorial cave crickets on chamber margins!
        for (std::uint32_t bi = 0; bi < 3u; ++bi) {
            WorldInteractiveEntity bat{};
            bat.id = StableId{0xB100ull, id_base + 20u + bi};
            bat.home_chunk = c;
            bat.kind = InteractiveKind::FaunaCreature;
            bat.subtype = 4u; // Cave Bat
            bat.name = "Echolocating Vault Bat";
            bat.speech_or_lore = "Navigates high cavern domes via downward-sweeping FM biosonar click trains.";
            const float ang = static_cast<float>(bi) * 2.094f;
            bat.gx = bat.base_gx = plan.hub_cx + det_cos_f(ang) * 3.4f;
            bat.gz = bat.base_gz = plan.hub_cz + det_sin_f(ang) * 3.1f;
            bat.gy = bat.base_gy = plan.floor_y + 4.3f + 0.35f * static_cast<float>(bi % 2u);
            bat.radius_m = 0.36f;
            bat.half_h_m = 0.24f;
            entities_.push_back(bat);
        }
        for (std::uint32_t ci = 0; ci < 2u; ++ci) {
            WorldInteractiveEntity crit{};
            crit.id = StableId{0xB180ull, id_base + 25u + ci};
            crit.home_chunk = c;
            crit.kind = InteractiveKind::FaunaCreature;
            crit.subtype = 3u; // Cave Cricket
            crit.name = "Troglomorphic Cave Cricket";
            crit.speech_or_lore = "Rhythmic stridulation falls dead silent whenever an Echo Stalker hunts nearby!";
            crit.gx = crit.base_gx = plan.hub_cx + (ci == 0 ? -4.8f : 4.9f);
            crit.gz = crit.base_gz = plan.hub_cz + (ci == 0 ? 3.2f : -4.6f);
            crit.gy = crit.base_gy = eval_chamber_floor_y(plan, crit.gx, crit.gz);
            crit.radius_m = 0.32f;
            crit.half_h_m = 0.25f;
            entities_.push_back(crit);
        }
    }

    // Harvestable Bioluminescent Glow-Fungus Grove in every chunk (damp alcove in dungeons, lush floor in caverns!)
    {
        WorldInteractiveEntity flora{};
        flora.id = StableId{0xE000ull, id_base + 70u};
        flora.home_chunk = c;
        flora.kind = InteractiveKind::HarvestableFlora;
        flora.subtype = (plan.archetype == ChunkArchetype::AbyssalVentChamber) ? 2u : 0u;
        flora.name = (flora.subtype == 2u) ? "Crimson Chemosynthetic Vent Tubeworms" : "Bioluminescent Glow-Fungus Grove";
        flora.speech_or_lore = (flora.subtype == 2u)
            ? "Oxidizes abyssal H2S & H2 with zero solar input (+15 HP medicinal extract)."
            : "Saprotrophic cyan-emerald gill-mushrooms; yields lamp-oil lipids & antiseptic poultice (+15 HP).";
        flora.gx = flora.base_gx = plan.hub_cx + ((plan.archetype == ChunkArchetype::AncientDungeon) ? -5.8f : 4.2f);
        flora.gz = flora.base_gz = plan.hub_cz + ((plan.archetype == ChunkArchetype::AncientDungeon) ? -4.6f : 3.6f);
        flora.gy = flora.base_gy = std::max(eval_chamber_floor_y(plan, flora.gx, flora.gz),
                                            plan.has_water ? (plan.water_y - 0.05f) : -10000.0f);
        flora.radius_m = 0.55f;
        flora.half_h_m = 0.45f;
        entities_.push_back(flora);
    }

    // 3. Hostile Subterranean Predators (§10.2 #12, §10.4, §11.2):
    //    Keep initial spawn (0,0,0) sanctum safe; place an EchoStalker right in (0,0,-1) North Crypt & deep caves,
    //    and an Abyssal Rock-Lurker in (1,0,0) East Mine back-stope & dark rifts!
    const bool spawn_stalker = (plan.archetype != ChunkArchetype::SubterraneanSettlement) &&
                               ((c.x == 0 && c.y == 0 && c.z == -1) ||
                                (c.x == 0 && c.y == -2 && c.z == 0) ||
                                (!(c.x == 0 && c.y == 0 && c.z == 0) &&
                                 !plan.has_water &&
                                 deterministic_unit(c.x, c.y, c.z, 811u) < 0.42f));
    const bool spawn_lurker  = (plan.archetype != ChunkArchetype::SubterraneanSettlement) &&
                               ((c.x == 1 && c.y == 0 && c.z == 0) ||
                                (!(c.x == 0 && c.y == 0 && c.z == 0) && !spawn_stalker &&
                                 deterministic_unit(c.x, c.y, c.z, 812u) < 0.36f));
    if (spawn_stalker || spawn_lurker) {
        WorldInteractiveEntity pred{};
        pred.id = StableId{0xF000ull, id_base + 80u};
        pred.home_chunk = c;
        pred.kind = InteractiveKind::HostilePredator;
        pred.subtype = spawn_stalker ? 0u : 1u;
        pred.name = spawn_stalker ? "Blind Chitinous Echo Stalker" : "Venomous Abyssal Rock-Lurker";
        pred.speech_or_lore = spawn_stalker
            ? "Blind apex predator (950 kg): hunts strictly by sound & mycelial vibrations! Crouch to sneak or strike with H/LMB!"
            : "Photophobic ambush arachnid: dazzled by thrown Magnesium Flares (G); strike with Survey Hammer (H/LMB)!";
        pred.hp = pred.max_hp = spawn_stalker ? 105.0f : 75.0f;
        pred.gx = plan.hub_cx + (spawn_stalker ? -1.6f : 4.5f);
        pred.gz = plan.hub_cz + (spawn_stalker ? -1.4f : 4.2f);
        pred.gy = std::max(eval_chamber_floor_y(plan, pred.gx, pred.gz),
                           plan.has_water ? (plan.water_y + 0.05f) : -10000.0f);
        if (plan.portal_down) {
            const float sdx = pred.gx - plan.down_shaft_x, sdz = pred.gz - plan.down_shaft_z;
            const float sd = std::hypot(sdx, sdz);
            if (sd < plan.down_shaft_r + 1.9f) {
                const float ux = (sd > 1e-3f) ? (sdx / sd) : 1.0f;
                const float uz = (sd > 1e-3f) ? (sdz / sd) : 0.0f;
                pred.gx = plan.down_shaft_x + ux * (plan.down_shaft_r + 2.1f);
                pred.gz = plan.down_shaft_z + uz * (plan.down_shaft_r + 2.1f);
            }
        }
        for (const auto& col : plan.prop_colliders) {
            if (col.climbable) continue;
            const float dc = eval_collider_f(col, pred.gx, pred.gy + 0.72f, pred.gz);
            if (dc < 0.78f) {
                const float dx = pred.gx - col.cx, dz = pred.gz - col.cz;
                const float dl = std::hypot(dx, dz);
                pred.gx += ((dl > 1e-3f) ? (dx / dl) : 1.0f) * (0.85f - dc);
                pred.gz += ((dl > 1e-3f) ? (dz / dl) : 0.0f) * (0.85f - dc);
            }
        }
        pred.base_gx = pred.gx;
        pred.base_gz = pred.gz;
        pred.gy = pred.base_gy = std::max(eval_chamber_floor_y(plan, pred.gx, pred.gz),
                                          plan.has_water ? (plan.water_y + 0.05f) : -10000.0f);
        pred.radius_m = 0.68f;
        pred.half_h_m = 0.72f;
        entities_.push_back(pred);
    }

    // 4. Archetype-Specific Interactive Mechanisms, Secret-Vault Treasures & Collectibles (§9, §10.4)
    if (plan.archetype == ChunkArchetype::AncientDungeon) {
        if (plan.has_portcullis_gate) {
            WorldInteractiveEntity lev{};
            lev.id = StableId{0xC000ull, id_base + 30u};
            lev.home_chunk = c;
            lev.kind = InteractiveKind::PortcullisLever;
            lev.name = "Counterweight Portcullis Lever";
            lev.speech_or_lore = "Raises or lowers the forged-iron sanctum portcullis.";
            const float ox = static_cast<float>(c.x) * kChunkM;
            const float oz = static_cast<float>(c.z) * kChunkM;
            lev.gx = lev.base_gx = ox + plan.portal_n_u - 2.3f;
            lev.gz = lev.base_gz = oz + 6.8f;
            lev.gy = lev.base_gy = plan.floor_y;
            lev.toggled = gate_open_states_.count(c) ? gate_open_states_[c] : true;
            entities_.push_back(lev);
        }
        // Sanctum dais item
        WorldInteractiveEntity item{};
        item.id = StableId{0xD000ull, id_base + 40u};
        item.home_chunk = c;
        item.kind = (c.z == 0) ? InteractiveKind::CollectibleMap : InteractiveKind::CollectibleArtifact;
        item.name = (c.z == 0) ? "Surveyor's Parchment Map (Kappa)" : "Votive Sunless Medallion (Theta)";
        item.speech_or_lore = (c.z == 0)
            ? "Hand-drawn Delver chart showing nearby shafts, secret hollow walls & rumored east mine veins."
            : "Forged in Year 84 of Khar-Dum; single-custodian provenance verified.";
        item.gx = item.base_gx = plan.hub_cx + 3.4f;
        item.gz = item.base_gz = plan.hub_cz - 3.2f;
        item.gy = item.base_gy = plan.floor_y + 0.52f;
        item.radius_m = 0.35f;
        item.half_h_m = 0.30f;
        entities_.push_back(item);

        // Secret Hollow Vault treasure hidden behind 0.90m thin stone wall (§9.1)!
        if (plan.has_secret_vault) {
            WorldInteractiveEntity relic{};
            relic.id = StableId{0xD080ull, id_base + 45u};
            relic.home_chunk = c;
            relic.kind = InteractiveKind::CollectibleArtifact;
            relic.name = "Sealed Crown of the Deep Wardens (Secret Vault Theta)";
            relic.speech_or_lore = "Concealed behind a 0.90 m hollow ashlar wall since the Third Siege!";
            relic.gx = relic.base_gx = plan.secret_vault_x;
            relic.gz = relic.base_gz = plan.secret_vault_z;
            relic.gy = relic.base_gy = plan.floor_y + 0.35f;
            relic.radius_m = 0.42f;
            relic.half_h_m = 0.35f;
            entities_.push_back(relic);
        }

        // Physically Telegraphed Stone Pressure Plate & Wall Dart Trap outside (0,0,0) spawn sanctuary (§9.1.3)!
        if (!(c.x == 0 && c.y == 0 && c.z == 0)) {
            WorldInteractiveEntity trap{};
            trap.id = StableId{0xC300ull, id_base + 48u};
            trap.home_chunk = c;
            trap.kind = InteractiveKind::PressureTrap;
            trap.name = "Bronze-Rimmed Stone Pressure Plate Trap";
            trap.speech_or_lore = "Protrudes 35 mm above ashlar paving; crouch (C) to cross safely or press E to wedge with a piton!";
            trap.gx = trap.base_gx = plan.hub_cx - 2.8f;
            trap.gz = trap.base_gz = plan.hub_cz + 3.6f;
            trap.gy = trap.base_gy = plan.floor_y;
            trap.radius_m = 0.68f;
            trap.half_h_m = 0.25f;
            entities_.push_back(trap);
        }
    } else if (plan.archetype == ChunkArchetype::DelverMine) {
        float rail_gx = plan.hub_cx;
        if (plan.portal_down && std::fabs(rail_gx - plan.down_shaft_x) < plan.down_shaft_r + 1.4f) {
            rail_gx = plan.down_shaft_x + ((plan.hub_cx >= plan.down_shaft_x) ? (plan.down_shaft_r + 1.5f) : -(plan.down_shaft_r + 1.5f));
        }
        WorldInteractiveEntity cart{};
        cart.id = StableId{0xC100ull, id_base + 50u};
        cart.home_chunk = c;
        cart.kind = InteractiveKind::Minecart;
        cart.name = "Riveted Ore Minecart";
        cart.speech_or_lore = "Rolls along the graded iron haulage rails on conserved momentum.";
        cart.gx = cart.base_gx = rail_gx;
        cart.gz = cart.base_gz = plan.hub_cz - 1.8f;
        cart.gy = cart.base_gy = plan.floor_y + 0.42f;
        cart.rail_min_z = plan.hub_cz - 5.2f;
        cart.rail_max_z = plan.hub_cz + 5.2f;
        cart.radius_m = 0.72f;
        cart.half_h_m = 0.55f;
        entities_.push_back(cart);

        WorldInteractiveEntity ore{};
        ore.id = StableId{0xD100ull, id_base + 51u};
        ore.home_chunk = c;
        ore.kind = InteractiveKind::CollectibleOre;
        ore.name = "Chalcopyrite Sulfide Ore Cobble (3.0 kg)";
        ore.speech_or_lore = "High-grade hydrothermal vein specimen.";
        ore.gx = ore.base_gx = plan.hub_cx - 2.4f;
        ore.gz = ore.base_gz = plan.hub_cz + 1.6f;
        ore.gy = ore.base_gy = plan.floor_y + 0.16f;
        ore.radius_m = 0.32f;
        entities_.push_back(ore);

        // Operable Vertical Hoist Cage Lift inside DelverMine drop shafts (§9.2.2)!
        if (plan.portal_down) {
            WorldInteractiveEntity hoist{};
            hoist.id = StableId{0xC400ull, id_base + 55u};
            hoist.home_chunk = c;
            hoist.kind = InteractiveKind::HoistLift;
            hoist.name = "Counterweight Forged-Iron Hoist Cage Lift";
            hoist.speech_or_lore = "Carries miners & ore crates smoothly across the 32.8 m vertical hoist shaft!";
            hoist.gx = hoist.base_gx = plan.down_shaft_x;
            hoist.gz = hoist.base_gz = plan.down_shaft_z;
            hoist.gy = hoist.base_gy = plan.floor_y;
            hoist.rail_min_z = plan.floor_y - kChunkM; // Lower level landing
            hoist.rail_max_z = plan.floor_y;           // Upper level collar
            hoist.radius_m = 1.08f;
            hoist.half_h_m = 1.20f;
            entities_.push_back(hoist);
        }
    } else if (plan.archetype == ChunkArchetype::SubterraneanSettlement) {
        WorldInteractiveEntity smith{};
        smith.id = StableId{0xA080ull, id_base + 61u};
        smith.home_chunk = c;
        smith.kind = InteractiveKind::NpcExplorer;
        smith.subtype = 0u;
        smith.name = "Hydraulic Forge-Wright Torin";
        smith.speech_or_lore = "The undershot cavern wheel turns day and night on subterranean river head, driving our iron trip-hammer without burning scarce timber!";
        smith.gx = smith.base_gx = plan.hub_cx + 3.4f;
        smith.gz = smith.base_gz = plan.hub_cz + 4.0f;
        smith.gy = smith.base_gy = plan.floor_y;
        smith.yaw = -1.2f;
        entities_.push_back(smith);

        WorldInteractiveEntity sluice{};
        sluice.id = StableId{0xC200ull, id_base + 62u};
        sluice.home_chunk = c;
        sluice.kind = InteractiveKind::SluiceWheel;
        sluice.name = "Settlement Mill-Race & Siphon Sluice Capstan";
        sluice.speech_or_lore = "Regulates river weir head feeding the Undershot Waterwheel and Inverted-U Cistern Siphon.";
        sluice.gx = sluice.base_gx = plan.hub_cx + 3.6f;
        sluice.gz = sluice.base_gz = plan.hub_cz - 4.2f;
        sluice.gy = sluice.base_gy = plan.floor_y;
        sluice.radius_m = 0.45f;
        sluice.half_h_m = 0.65f;
        entities_.push_back(sluice);

        WorldInteractiveEntity ingot{};
        ingot.id = StableId{0xD100ull, id_base + 63u};
        ingot.home_chunk = c;
        ingot.kind = InteractiveKind::CollectibleOre;
        ingot.name = "Water-Hammered Sulfide Iron Billet (3.0 kg)";
        ingot.speech_or_lore = "Stamped beneath the waterwheel trip-hammer of Khar-Vael Hold.";
        ingot.gx = ingot.base_gx = plan.hub_cx + 4.4f;
        ingot.gz = ingot.base_gz = plan.hub_cz + 3.4f;
        ingot.gy = ingot.base_gy = plan.floor_y + 0.32f;
        ingot.radius_m = 0.32f;
        entities_.push_back(ingot);

        WorldInteractiveEntity chart{};
        chart.id = StableId{0xD000ull, id_base + 64u};
        chart.home_chunk = c;
        chart.kind = InteractiveKind::CollectibleMap;
        chart.name = "Hold Charter & Hydraulic Survey Roll (Kappa)";
        chart.speech_or_lore = "Records the parabolic river bridge, cistern siphon, and trade drifts of the Hold.";
        chart.gx = chart.base_gx = plan.hub_cx - 4.2f;
        chart.gz = chart.base_gz = plan.hub_cz - 5.2f;
        chart.gy = chart.base_gy = plan.floor_y + 0.36f;
        chart.radius_m = 0.35f;
        entities_.push_back(chart);
    } else if (plan.has_water) {
        WorldInteractiveEntity sluice{};
        sluice.id = StableId{0xC200ull, id_base + 60u};
        sluice.home_chunk = c;
        sluice.kind = InteractiveKind::SluiceWheel;
        sluice.name = "Cast-Iron Hydraulic Sluice Capstan";
        sluice.speech_or_lore = "Regulates local grotto weir head (+/- 0.45 m conserved water level).";
        sluice.gx = sluice.base_gx = plan.hub_cx - 5.4f;
        sluice.gz = sluice.base_gz = plan.hub_cz - 4.8f;
        sluice.gy = sluice.base_gy = std::max(eval_chamber_floor_y(plan, sluice.gx, sluice.gz), plan.water_y + 0.05f);
        sluice.radius_m = 0.45f;
        sluice.half_h_m = 0.65f;
        entities_.push_back(sluice);
    }

    // 5. Authoritative Millimetre Rigid-Body & XPBD Tethered Hanging Props (§11.3)!
    if (physics_props_.size() < 512u) {
        auto safe_alcove = [&](float& px, float& pz) {
            if (plan.portal_down) {
                const float sdx = px - plan.down_shaft_x, sdz = pz - plan.down_shaft_z;
                const float sd = std::hypot(sdx, sdz);
                if (sd < plan.down_shaft_r + 2.2f) {
                    const float ux = (sd > 1e-3f) ? (sdx / sd) : 1.0f;
                    const float uz = (sd > 1e-3f) ? (sdz / sd) : 0.0f;
                    px = plan.down_shaft_x + ux * (plan.down_shaft_r + 2.4f);
                    pz = plan.down_shaft_z + uz * (plan.down_shaft_r + 2.4f);
                }
            }
        };

        if (plan.archetype == ChunkArchetype::AncientDungeon ||
            plan.archetype == ChunkArchetype::DelverMine ||
            plan.archetype == ChunkArchetype::SubterraneanSettlement)
        {
            // A. XPBD Chain-Suspended Swinging Brass Safety Lantern (casts real moving 6-face cubemap shadows!)
            float lx_g = plan.hub_cx - 1.95f;
            float lz_g = plan.hub_cz - 1.35f;
            safe_alcove(lx_g, lz_g);
            const float anchor_gy = plan.floor_y + ((plan.archetype == ChunkArchetype::SubterraneanSettlement) ? 4.65f : 4.25f);
            const std::int32_t chain_len_mm = 1350;

            LivePhysicsProp lamp{};
            lamp.home_chunk = c;
            lamp.kind = PhysicsPropKind::HangingLantern;
            lamp.lit = true;
            lamp.body.id = next_phys_prop_id_++;
            lamp.body.shape = physics::RigidShapeKind::Sphere;
            lamp.body.half_extents_mm = {180, 180, 180};
            lamp.body.mass_g = 4'800;
            lamp.body.restitution_u16 = 19'660;
            lamp.body.friction_u16 = 26'214;
            lamp.body.cross_section_cm2 = 950;
            lamp.body.pos_mm = Vec3Mm{
                static_cast<std::int64_t>(std::llround(lx_g * 1000.0)),
                static_cast<std::int64_t>(std::llround(anchor_gy * 1000.0)) - chain_len_mm,
                static_cast<std::int64_t>(std::llround(lz_g * 1000.0))
            };
            lamp.body.prev_pos_mm = lamp.body.pos_mm;
            lamp.has_tether = true;
            lamp.tether.body_a = lamp.body.id;
            lamp.tether.anchor_to_world = true;
            lamp.tether.world_anchor_mm = Vec3Mm{
                lamp.body.pos_mm.x,
                static_cast<std::int64_t>(std::llround(anchor_gy * 1000.0)),
                lamp.body.pos_mm.z
            };
            lamp.tether.rest_length_mm = chain_len_mm;
            lamp.tether.compliance_mm_per_kN = 0; // Inextensible forged-iron chain
            lamp.tether.unilateral_rope = true;
            physics_props_.push_back(lamp);

            // B. Stacked Wooden Expedition Supply Crates in side alcove (climbable / pushable / hammer-reactive!)
            float cx_g = plan.hub_cx - 5.15f;
            float cz_g = plan.hub_cz + ((plan.archetype == ChunkArchetype::SubterraneanSettlement) ? -5.8f : 2.15f);
            safe_alcove(cx_g, cz_g);
            const float fl_c = std::max(eval_chamber_floor_y(plan, cx_g, cz_g),
                                        plan.has_water ? (plan.water_y + 0.05f) : -10000.0f);
            for (int st_i = 0; st_i < 2; ++st_i) {
                LivePhysicsProp crate{};
                crate.home_chunk = c;
                crate.kind = PhysicsPropKind::SupplyCrate;
                crate.yaw = 0.18f * static_cast<float>(st_i);
                crate.body.id = next_phys_prop_id_++;
                crate.body.shape = physics::RigidShapeKind::Box;
                crate.body.half_extents_mm = {310, 280, 310};
                crate.body.mass_g = 14'500;
                crate.body.restitution_u16 = 9'830;
                crate.body.friction_u16 = 42'598;
                crate.body.cross_section_cm2 = 3'400;
                crate.body.pos_mm = Vec3Mm{
                    static_cast<std::int64_t>(std::llround((cx_g + 0.04f * static_cast<float>(st_i)) * 1000.0)),
                    static_cast<std::int64_t>(std::llround(fl_c * 1000.0)) + 282LL + static_cast<std::int64_t>(st_i) * 564LL,
                    static_cast<std::int64_t>(std::llround(cz_g * 1000.0))
                };
                crate.body.prev_pos_mm = crate.body.pos_mm;
                physics_props_.push_back(crate);
            }
        } else {
            // Natural Karst Cavern / Flooded Grotto: loose spall boulder (+ buoyant driftwood crate in water!)
            float bx_g = plan.hub_cx + 4.85f;
            float bz_g = plan.hub_cz - 2.65f;
            safe_alcove(bx_g, bz_g);
            const float fl_b = eval_chamber_floor_y(plan, bx_g, bz_g);
            LivePhysicsProp bld{};
            bld.home_chunk = c;
            bld.kind = PhysicsPropKind::SpallBoulder;
            bld.body.id = next_phys_prop_id_++;
            bld.body.shape = physics::RigidShapeKind::Sphere;
            bld.body.half_extents_mm = {290, 290, 290};
            bld.body.mass_g = 28'000;
            bld.body.restitution_u16 = 13'107;
            bld.body.friction_u16 = 39'321;
            bld.body.cross_section_cm2 = 2'600;
            bld.body.pos_mm = Vec3Mm{
                static_cast<std::int64_t>(std::llround(bx_g * 1000.0)),
                static_cast<std::int64_t>(std::llround(fl_b * 1000.0)) + 310LL,
                static_cast<std::int64_t>(std::llround(bz_g * 1000.0))
            };
            bld.body.prev_pos_mm = bld.body.pos_mm;
            physics_props_.push_back(bld);
        }
    }
}

std::shared_ptr<const ChunkPlan> InfiniteWorldStreamer::ensure_plan(std::int64_t cx, std::int64_t cy, std::int64_t cz) {
    const ChunkCoord3D key{cx, cy, cz};
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = plans_.find(key); it != plans_.end()) {
            it->second->last_used_frame = frame_counter_;
            return it->second;
        }
    }

    auto plan = std::make_shared<ChunkPlan>();
    plan->coord = key;
    plan->macro_shift = macro_shift_;
    plan->last_used_frame = frame_counter_;

    const WorldPosition wp = chunk_world_position(cx, cy, cz);
    plan->geo = generation::geology::sample_geology(geo_ctx_, wp);
    plan->cave = generation::speleogenesis::sample_cave(geo_ctx_, wp, plan->geo);
    plan->hydro = generation::hydrology::sample_hydrology(geo_ctx_, wp, plan->geo, plan->cave);

    const auto pw = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx,     cy,     cz,     0);
    const auto pe = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx + 1, cy,     cz,     0);
    const auto pd = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx,     cy,     cz,     1);
    const auto pu = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx,     cy + 1, cz,     1);
    const auto pn = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx,     cy,     cz,     2);
    const auto ps = generation::speleogenesis::compute_shared_portal_3d(world_key_, cx,     cy,     cz + 1, 2);

    plan->portal_w = pw.open; plan->portal_e = pe.open;
    plan->portal_down = pd.open; plan->portal_up = pu.open;
    plan->portal_n = pn.open; plan->portal_s = ps.open;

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
        const auto cult = (deterministic_unit(cx, cy, cz, 911u) < 0.55f)
            ? world::CultureId::Delver : world::CultureId::Deepfolk;
        plan->settlement = generation::constructed::plan_settlement(
            world_key_, key,
            Vec3Mm{cx * kChunkExtentMm, cy * kChunkExtentMm, cz * kChunkExtentMm},
            cult, local_anchors);
        plan->settlement.hydraulics = generation::constructed::plan_hydraulic_works(
            world_key_, key, true, 4'500);
        // Verify exact 2D millimeter bridge-vs-river half-space orientation via orient2d_mm (§3.7, §9.3)
        const std::int64_t hx_mm = static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_cx) * 1000.0));
        const std::int64_t hz_mm = static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_cz) * 1000.0));
        plan->settlement.hydraulics.bridge_perpendicular_to_river =
            (math::orient2d_mm(hx_mm - 4000LL, hz_mm, hx_mm + 4000LL, hz_mm, hx_mm, hz_mm + 3500LL) > 0);
    } else {
        plan->has_water = (cy < 0) && ((plan->archetype == ChunkArchetype::FloodedGrotto) ||
                          (plan->hydro.has_river_channel && plan->archetype != ChunkArchetype::AncientDungeon));
        plan->water_y = plan->has_water ? (plan->floor_y + 0.58f) : (oy - 40.0f);
    }
    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        const AabbMm chunk_box{
            Vec3Mm{cx * kChunkExtentMm, cy * kChunkExtentMm, cz * kChunkExtentMm},
            Vec3Mm{(cx + 1) * kChunkExtentMm, (cy + 1) * kChunkExtentMm, (cz + 1) * kChunkExtentMm}
        };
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
        const std::int64_t ax = static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_cx - 7.8f) * 1000.0));
        const std::int64_t ay = static_cast<std::int64_t>(std::llround(static_cast<double>(plan->floor_y + 1.85f) * 1000.0));
        const std::int64_t az = static_cast<std::int64_t>(std::llround(static_cast<double>(plan->hub_cz + 7.6f) * 1000.0));
        const std::array<Vec3Mm, 3> pts = {
            Vec3Mm{ax, ay, az - 1400LL},
            Vec3Mm{ax - 600LL, ay + 150LL, az},
            Vec3Mm{ax, ay, az + 1400LL}
        };
        const std::array<std::int32_t, 3> rads = {1300, 1450, 1300};
        const auto sw = sg->add_sweep(pts, rads, geometry::PassageProfile::AshlarVault, true,
                                      static_cast<std::int64_t>(std::llround(static_cast<double>(plan->floor_y) * 1000.0)));
        const auto dome = sg->add_sphere(Vec3Mm{ax - 300LL, ay + 400LL, az}, 1550);
        plan->csg_root = sg->add_union(sw, dome);
        plan->csg_graph = std::move(sg);
        plan->csg_bounds_mm = AabbMm{
            Vec3Mm{ax - 3200LL, ay - 2600LL, az - 3600LL},
            Vec3Mm{ax + 3200LL, ay + 3200LL, az + 3600LL}
        };
    }
    plan->gas_hazard = (plan->archetype != ChunkArchetype::SubterraneanSettlement) &&
                       (plan->geo.ore.emits_ch4 || plan->geo.h2s_upwelling);
    // Operable portcullis gate on AncientDungeon chunks (other than (0,0,0) smoke-walk doorway, or openable at (0,0,-1)!)
    plan->has_portcullis_gate = (plan->archetype == ChunkArchetype::AncientDungeon && plan->portal_n && !(cx == 0 && cy == 0 && cz == 0));

    // Sabine acoustic geometry metrics + 3D Barometric/Thermal Chimney Cave Wind + Magnetite Compass Deviation!
    plan->chamber_volume_m3 = (4.188f * plan->hub_rx * plan->hub_ry * plan->hub_rz) * 0.55f;
    plan->chamber_surface_m2 = 4.0f * kPiF * plan->hub_rx * plan->hub_ry * 0.85f;
    plan->rock_absorption = (plan->archetype == ChunkArchetype::FloodedGrotto || plan->archetype == ChunkArchetype::CrystalRift)
        ? 0.032f : ((plan->archetype == ChunkArchetype::DelverMine) ? 0.14f : 0.065f);

    const float draft_x = (plan->portal_e ? 0.55f : 0.0f) - (plan->portal_w ? 0.42f : 0.0f) +
                          (deterministic_unit(cx, cy, cz, 51u) - 0.5f) * 0.45f;
    const float draft_z = (plan->portal_s ? 0.50f : 0.0f) - (plan->portal_n ? 0.58f : 0.0f) +
                          (deterministic_unit(cx, cy, cz, 52u) - 0.5f) * 0.45f;
    const float draft_y = (plan->archetype == ChunkArchetype::AbyssalVentChamber || plan->archetype == ChunkArchetype::LavaTubeGallery)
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
        plan->rock_r = 0.62f; plan->rock_g = 0.58f; plan->rock_b = 0.51f; plan->rock_wet = 0.25f;
        break;
    case ChunkArchetype::SubterraneanSettlement:
        plan->primary_mat_id = 1;
        plan->rock_r = 0.64f; plan->rock_g = 0.59f; plan->rock_b = 0.52f; plan->rock_wet = 0.28f;
        break;
    case ChunkArchetype::DelverMine:
        plan->primary_mat_id = 8;
        plan->rock_r = 0.50f; plan->rock_g = 0.45f; plan->rock_b = 0.40f; plan->rock_wet = 0.22f;
        break;
    case ChunkArchetype::CrystalRift:
    case ChunkArchetype::SeleniteGeode:
        plan->primary_mat_id = 7;
        plan->rock_r = 0.44f; plan->rock_g = 0.55f; plan->rock_b = 0.68f; plan->rock_wet = 0.58f;
        break;
    case ChunkArchetype::FloodedGrotto:
        plan->primary_mat_id = 7;
        plan->rock_r = 0.42f; plan->rock_g = 0.51f; plan->rock_b = 0.53f; plan->rock_wet = 0.85f;
        break;
    case ChunkArchetype::LavaTubeGallery:
        plan->primary_mat_id = 0;
        plan->rock_r = 0.30f; plan->rock_g = 0.28f; plan->rock_b = 0.32f; plan->rock_wet = 0.16f;
        break;
    case ChunkArchetype::AbyssalVentChamber:
        plan->primary_mat_id = 0;
        plan->rock_r = 0.34f; plan->rock_g = 0.26f; plan->rock_b = 0.24f; plan->rock_wet = 0.38f;
        break;
    default:
        plan->primary_mat_id = 0;
        plan->rock_r = 0.55f; plan->rock_g = 0.51f; plan->rock_b = 0.45f; plan->rock_wet = 0.34f;
        break;
    }

    const bool arch_style = (plan->archetype == ChunkArchetype::AncientDungeon ||
                             plan->archetype == ChunkArchetype::DelverMine ||
                             plan->archetype == ChunkArchetype::SubterraneanSettlement);

    auto push_capsule = [&](std::vector<SdfCapsule3f>& dst,
                            float ax, float ay, float az,
                            float bx, float by, float bz,
                            float ra, float rb,
                            bool has_fl, float fl_a, float fl_b, bool is_arch) {
        SdfCapsule3f c{};
        c.ax = ax; c.ay = ay; c.az = az;
        c.bx = bx; c.by = by; c.bz = bz;
        c.ra = ra; c.rb = rb;
        c.has_floor = has_fl;
        c.floor_a = fl_a;
        c.floor_b = fl_b;
        c.is_arch_vault = is_arch;
        const float pad = std::max(ra, rb) + 2.6f;
        c.bounds = {
            std::min(ax, bx) - pad, std::min(ay, by) - pad, std::min(az, bz) - pad,
            std::max(ax, bx) + pad, std::max(ay, by) + pad, std::max(az, bz) + pad
        };
        dst.push_back(c);
    };

    auto add_horiz_tunnel = [&](float tx, float ty, float tz, float r_portal, std::uint32_t salt) {
        const float r_use = std::max(3.3f, r_portal);
        const float start_x = plan->hub_cx, start_y = plan->floor_y + 2.4f, start_z = plan->hub_cz;
        const float end_y = std::max(plan->floor_y + 2.2f, ty);
        const float end_fl = std::max(plan->floor_y, end_y - r_use * 0.62f);

        if (plan->archetype == ChunkArchetype::AncientDungeon ||
            plan->archetype == ChunkArchetype::SubterraneanSettlement) {
            push_capsule(plan->horiz_capsules, start_x, start_y, start_z, tx, end_y, tz,
                         r_use, r_use, true, plan->floor_y, end_fl, true);
        } else {
            const float dx = tx - start_x, dz = tz - start_z;
            const float len = std::max(std::sqrt(dx * dx + dz * dz), 1.0f);
            const float px = -dz / len, pz = dx / len;
            const float bend = (deterministic_unit(cx, cy, cz, salt) - 0.5f) * 5.2f;
            const float mx = (start_x + tx) * 0.5f + px * bend;
            const float mz = (start_z + tz) * 0.5f + pz * bend;
            const float my = (start_y + end_y) * 0.5f + (deterministic_unit(cx, cy, cz, salt + 1u) - 0.5f) * 0.9f;
            const float mfl = (plan->floor_y + end_fl) * 0.5f;
            push_capsule(plan->horiz_capsules, start_x, start_y, start_z, mx, my, mz,
                         r_use * 1.04f, r_use * 0.96f, true, plan->floor_y, mfl, arch_style);
            push_capsule(plan->horiz_capsules, mx, my, mz, tx, end_y, tz,
                         r_use * 0.96f, r_use, true, mfl, end_fl, arch_style);
        }
    };

    if (plan->portal_w) add_horiz_tunnel(ox - 3.4f,           oy + plan->portal_w_v, oz + plan->portal_w_u, plan->portal_w_r, 101u);
    if (plan->portal_e) add_horiz_tunnel(ox + kChunkM + 3.4f, oy + plan->portal_e_v, oz + plan->portal_e_u, plan->portal_e_r, 103u);
    if (plan->portal_n) add_horiz_tunnel(ox + plan->portal_n_u, oy + plan->portal_n_v, oz - 3.4f,           plan->portal_n_r, 105u);
    if (plan->portal_s) add_horiz_tunnel(ox + plan->portal_s_u, oy + plan->portal_s_v, oz + kChunkM + 3.4f, plan->portal_s_r, 107u);

    auto add_shared_vertical_connection = [&](const generation::speleogenesis::SharedPortal3D& port,
                                              float oy_seam, bool is_upper_owner) {
        const float sx = ox + static_cast<float>(port.offset_u_mm) * 0.001f;
        const float sz = oz + static_cast<float>(port.offset_v_mm) * 0.001f;
        const float r_drop = std::clamp(static_cast<float>(port.radius_mm) * 0.001f * 0.76f, 2.15f, 2.35f);
        const float floor_up = oy_seam + 10.600f;
        const float floor_dn = (oy_seam - kChunkM) + 10.600f;

        if (is_upper_owner) {
            plan->down_shaft_x = sx;
            plan->down_shaft_z = sz;
            plan->down_shaft_r = r_drop;
            push_capsule(plan->vertical_shafts, sx, oy_seam, sz, sx, floor_up + 2.6f, sz,
                         r_drop, r_drop, false, 0.0f, 0.0f, false);
            push_capsule(plan->horiz_capsules, plan->hub_cx, floor_up + 2.4f, plan->hub_cz,
                         sx, floor_up + 2.4f, sz, 3.1f, 2.9f, true, floor_up, floor_up, arch_style);
            // Climbable wooden/iron shaft ladder mounted flush on +X wall of drop shaft!
            plan->prop_colliders.push_back(SolidCollider3f{
                ColliderShape::Box, sx + r_drop - 0.16f, 0.5f * (oy_seam + floor_up + 1.2f), sz,
                0.28f, 0.5f * (floor_up + 1.2f - oy_seam), 0.36f, 2u, true, false
            });
        } else {
            plan->up_shaft_x = sx;
            plan->up_shaft_z = sz;
            plan->up_shaft_r = r_drop;
            push_capsule(plan->vertical_shafts, sx, floor_dn + r_drop, sz, sx, oy_seam, sz,
                         r_drop, r_drop, false, 0.0f, 0.0f, false);
            push_capsule(plan->horiz_capsules, plan->hub_cx, floor_dn + 2.4f, plan->hub_cz,
                         sx, floor_dn + 2.4f, sz, 3.1f, 2.9f, true, floor_dn, floor_dn, arch_style);
            plan->prop_colliders.push_back(SolidCollider3f{
                ColliderShape::Box, sx + r_drop - 0.16f, 0.5f * (floor_dn + oy_seam), sz,
                0.28f, 0.5f * (oy_seam - floor_dn), 0.36f, 2u, true, false
            });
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
            push_capsule(plan->spiral_ramps,
                         p0[0], p0[1] + 1.9f, p0[2],
                         p1[0], p1[1] + 1.9f, p1[2],
                         kRampRad, kRampRad, true, p0[1], p1[1], true);
        }

        const float door_in_x = hc_x + cx_sign * 5.0f;
        const float door_in_z = hc_z + cz_sign * 5.0f;
        if (is_upper_owner) {
            const auto top_pt = helix_pt(kSteps);
            push_capsule(plan->spiral_ramps,
                         door_in_x, floor_up + 2.0f, door_in_z,
                         top_pt[0], top_pt[1] + 1.9f, top_pt[2],
                         2.45f, kRampRad, true, floor_up, top_pt[1], true);
            plan->lights.push_back({top_pt[0], top_pt[1] + 2.5f, top_pt[2], 14.0f, 1.00f, 0.64f, 0.28f, 1.95f});
            const auto mid_u = helix_pt(20);
            plan->lights.push_back({mid_u[0], mid_u[1] + 2.4f, mid_u[2], 13.0f, 1.00f, 0.60f, 0.24f, 1.85f});
        } else {
            const auto bot_pt = helix_pt(0);
            push_capsule(plan->spiral_ramps,
                         door_in_x, floor_dn + 2.0f, door_in_z,
                         bot_pt[0], bot_pt[1] + 1.9f, bot_pt[2],
                         2.45f, kRampRad, true, floor_dn, bot_pt[1], true);
            plan->lights.push_back({bot_pt[0], bot_pt[1] + 2.5f, bot_pt[2], 14.0f, 0.42f, 0.84f, 1.00f, 1.85f});
            const auto mid_l = helix_pt(8);
            plan->lights.push_back({mid_l[0], mid_l[1] + 2.4f, mid_l[2], 13.0f, 0.42f, 0.82f, 1.00f, 1.75f});
        }
    };

    if (pd.open) add_shared_vertical_connection(pd, oy, true);
    if (pu.open) add_shared_vertical_connection(pu, oy + kChunkM, false);

    // Concealed SecretHollowVault behind ~0.88m ashlar wall in AncientDungeon chunks (§9.1, §14.1)!
    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        // Place off the ±X or ±Z ashlar wall (at hub_rx * 0.78f + 0.88m + 1.75m), offset away from portals/shafts/ramps!
        const float wall_hx = plan->hub_rx * 0.78f;
        const float sv_r = 1.75f;
        const float wall_thick = 0.88f;
        const float out_d = wall_hx + wall_thick + sv_r;
        const std::array<std::pair<float, float>, 8> cands = {{
            {-out_d,  5.8f}, { out_d,  5.8f}, {-out_d, -5.8f}, { out_d, -5.8f},
            {  5.8f, -out_d}, { -5.8f, -out_d}, {  5.8f,  out_d}, { -5.8f,  out_d}
        }};
        for (std::size_t ci = 0; ci < cands.size(); ++ci) {
            const float vx = plan->hub_cx + cands[ci].first;
            const float vz = plan->hub_cz + cands[ci].second;
            bool clear = true;
            if (ci < 4u) {
                if (cands[ci].first < 0.0f && plan->portal_w && std::fabs((vz - oz) - plan->portal_w_u) < plan->portal_w_r + 2.4f) clear = false;
                if (cands[ci].first > 0.0f && plan->portal_e && std::fabs((vz - oz) - plan->portal_e_u) < plan->portal_e_r + 2.4f) clear = false;
            } else {
                if (cands[ci].second < 0.0f && plan->portal_n && std::fabs((vx - ox) - plan->portal_n_u) < plan->portal_n_r + 2.4f) clear = false;
                if (cands[ci].second > 0.0f && plan->portal_s && std::fabs((vx - ox) - plan->portal_s_u) < plan->portal_s_r + 2.4f) clear = false;
            }
            if (plan->portal_down && std::hypot(vx - plan->down_shaft_x, vz - plan->down_shaft_z) < 5.6f) clear = false;
            if (plan->portal_up   && std::hypot(vx - plan->up_shaft_x,   vz - plan->up_shaft_z)   < 5.6f) clear = false;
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

    // Register conductive floor species.mycelial_cord webs (§10.2 #4: stepping transmits 20m alert vibration!)
    if (!plan->has_water) {
        for (int mw = 0; mw < 2; ++mw) {
            const float ang = deterministic_unit(cx, cy, cz, 510u + static_cast<std::uint32_t>(mw)) * 2.0f * kPiF;
            const float dist = 2.6f + deterministic_unit(cx, cy, cz, 520u + static_cast<std::uint32_t>(mw)) * 3.8f;
            const float wx = plan->hub_cx + det_cos_f(ang) * dist;
            const float wz = plan->hub_cz + det_sin_f(ang) * dist;
            if ((!plan->portal_down || std::hypot(wx - plan->down_shaft_x, wz - plan->down_shaft_z) > plan->down_shaft_r + 1.8f)) {
                plan->mycelial_webs.push_back({wx, plan->floor_y, wz});
            }
        }
    }

    // =========================================================================
    // Register Solid Physical Colliders for All Props, Columns, Timbers & Gates!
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
                    plan->prop_colliders.push_back({ColliderShape::Box, gx, plan->floor_y + 0.26f, gz, 0.88f, 0.30f, 0.88f, 1u, false, false});
                    plan->prop_colliders.push_back({ColliderShape::CylinderY, gx, plan->floor_y + 3.2f, gz, 0.56f, 3.2f, 0.56f, 1u, false, false});
                }
            }
        }
        for (auto [bx_off, bz_off] : std::array<std::pair<float, float>, 2>{{{-3.4f, -3.2f}, {3.4f, 3.2f}}}) {
            const float gx = plan->hub_cx + bx_off, gz = plan->hub_cz + bz_off;
            if (!near_shaft_plan(gx, gz, 1.2f)) {
                plan->prop_colliders.push_back({ColliderShape::CylinderY, gx, plan->floor_y + 0.72f, gz, 0.58f, 0.72f, 0.58f, 3u, false, false});
            }
        }
        // Stone sanctum pedestal dais for artifact/map
        if (!near_shaft_plan(plan->hub_cx + 3.4f, plan->hub_cz - 3.2f, 1.0f)) {
            plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx + 3.4f, plan->floor_y + 0.25f, plan->hub_cz - 3.2f, 0.65f, 0.26f, 0.65f, 1u, false, false});
        }
        if (plan->has_portcullis_gate) {
            plan->prop_colliders.push_back({ColliderShape::Box, ox + plan->portal_n_u, plan->floor_y + 2.2f, oz + 3.2f, 3.2f, 2.4f, 0.22f, 3u, false, true});
        }
    } else if (plan->archetype == ChunkArchetype::DelverMine) {
        for (float dz : {-4.6f, 0.0f, 4.6f}) {
            const float gz = plan->hub_cz + dz;
            if (!near_shaft_plan(plan->hub_cx, gz, 1.5f)) {
                plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx - 3.5f, plan->floor_y + 2.4f, gz, 0.22f, 2.5f, 0.22f, 2u, false, false});
                plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx + 3.5f, plan->floor_y + 2.4f, gz, 0.22f, 2.5f, 0.22f, 2u, false, false});
            }
        }
    } else if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        const std::array<std::pair<float, float>, 5> bridge_steps = {{
            {-2.70f, 0.18f}, {-1.35f, 0.40f}, {0.0f, 0.56f}, {1.35f, 0.40f}, {2.70f, 0.18f}
        }};
        for (const auto& [bz_off, top_rise] : bridge_steps) {
            const float cy_box = plan->floor_y + 0.5f * (top_rise - 1.20f);
            const float hy_box = 0.5f * (top_rise + 1.20f);
            plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx, cy_box, plan->hub_cz + bz_off,
                                            1.62f, hy_box, 0.72f, 1u, false, false});
        }
        for (float sx : {-1.62f, 1.62f}) {
            plan->prop_colliders.push_back({ColliderShape::Box, plan->hub_cx + sx, plan->floor_y + 0.72f, plan->hub_cz,
                                            0.18f, 0.46f, 3.45f, 1u, false, false});
        }
        const float hx = plan->hub_cx - 6.0f, hz = plan->hub_cz - 5.8f;
        if (!near_shaft_plan(hx, hz, 2.6f)) {
            for (float sx : {-1.95f, 1.95f}) {
                for (float sz : {-1.75f, 1.75f}) {
                    plan->prop_colliders.push_back({ColliderShape::Box, hx + sx, plan->floor_y + 1.55f, hz + sz, 0.28f, 1.45f, 0.28f, 1u, false, false});
                }
            }
        }
        const float fx = plan->hub_cx + 5.8f, fz = plan->hub_cz + 3.8f;
        if (!near_shaft_plan(fx, fz, 2.2f)) {
            plan->prop_colliders.push_back({ColliderShape::Box, fx + 0.95f, plan->floor_y + 1.35f, fz + 0.85f, 0.72f, 1.35f, 0.66f, 1u, false, false});
            plan->prop_colliders.push_back({ColliderShape::Box, fx, plan->floor_y + 0.58f, fz + 0.32f, 0.32f, 0.58f, 0.44f, 3u, false, false});
        }
        const float kx = plan->hub_cx + 5.8f, kz = plan->hub_cz - 5.6f;
        if (!near_shaft_plan(kx, kz, 2.0f)) {
            plan->prop_colliders.push_back({ColliderShape::Box, kx, plan->floor_y + 0.45f, kz, 1.65f, 0.52f, 1.65f, 1u, false, false});
        }
        const float bx = plan->hub_cx + 6.3f, bz = plan->hub_cz + 7.2f;
        if (!near_shaft_plan(bx, bz, 1.8f)) {
            plan->prop_colliders.push_back({ColliderShape::Box, bx, plan->floor_y + 0.75f, bz, 1.35f, 0.78f, 1.35f, 1u, false, false});
        }
    } else if (plan->archetype == ChunkArchetype::CrystalRift || plan->archetype == ChunkArchetype::SeleniteGeode) {
        const std::array<std::array<float, 3>, 4> cpos = {{{3.0f, -2.5f, 1.25f}, {-3.8f, 2.8f, 1.10f}, {1.2f, 4.2f, 0.85f}, {-4.5f, -3.6f, 0.95f}}};
        for (const auto& cp : cpos) {
            const float gx = plan->hub_cx + cp[0], gz = plan->hub_cz + cp[1];
            if (!near_shaft_plan(gx, gz, 1.2f)) {
                const float fy = eval_chamber_floor_y(*plan, gx, gz);
                plan->prop_colliders.push_back({ColliderShape::CylinderY, gx, fy + 1.3f * cp[2], gz, 0.62f * cp[2], 1.5f * cp[2], 0.62f * cp[2], 4u, false, false});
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
                plan->prop_colliders.push_back({ColliderShape::CylinderY, gx, fy + sh * 0.45f, gz, 0.28f + sh * 0.06f, sh * 0.48f, 0.28f, 7u, false, false});
            }
        }
    }

    plan->expanded_bounds_3d = {
        ox - 10.5f, oy - 10.5f, oz - 10.5f,
        ox + kChunkM + 10.5f, oy + kChunkM + 10.5f, oz + kChunkM + 10.5f
    };

    if (plan->archetype == ChunkArchetype::AncientDungeon) {
        plan->lights.push_back({plan->hub_cx - 3.4f, plan->floor_y + 2.2f, plan->hub_cz - 3.2f, 18.0f, 1.00f, 0.56f, 0.22f, 2.5f});
        plan->lights.push_back({plan->hub_cx + 3.4f, plan->floor_y + 2.2f, plan->hub_cz + 3.2f, 18.0f, 1.00f, 0.52f, 0.20f, 2.3f});
    } else if (plan->archetype == ChunkArchetype::SubterraneanSettlement) {
        plan->lights.push_back({plan->hub_cx - 6.0f, plan->floor_y + 2.1f, plan->hub_cz - 5.8f, 18.0f, 1.00f, 0.62f, 0.26f, 2.35f});
        plan->lights.push_back({plan->hub_cx + 5.8f, plan->floor_y + 2.0f, plan->hub_cz + 3.8f, 18.0f, 1.00f, 0.48f, 0.18f, 2.45f});
        plan->lights.push_back({plan->hub_cx,        plan->floor_y + 2.6f, plan->hub_cz,        17.0f, 0.98f, 0.78f, 0.46f, 2.05f});
        plan->lights.push_back({plan->hub_cx - 6.0f, plan->floor_y + 2.0f, plan->hub_cz + 5.8f, 15.0f, 0.22f, 0.96f, 0.80f, 1.95f});
    } else if (plan->archetype == ChunkArchetype::CrystalRift || plan->archetype == ChunkArchetype::SeleniteGeode) {
        plan->lights.push_back({plan->hub_cx + 3.0f, plan->floor_y + 2.4f, plan->hub_cz - 2.5f, 19.0f, 0.30f, 0.80f, 1.00f, 2.5f});
        plan->lights.push_back({plan->hub_cx - 3.8f, plan->floor_y + 2.8f, plan->hub_cz + 2.8f, 16.0f, 0.62f, 0.44f, 1.00f, 2.0f});
    } else if (plan->archetype == ChunkArchetype::DelverMine) {
        plan->lights.push_back({plan->hub_cx, plan->floor_y + 3.4f, plan->hub_cz - 3.2f, 17.0f, 1.00f, 0.66f, 0.28f, 2.2f});
        plan->lights.push_back({plan->hub_cx, plan->floor_y + 3.4f, plan->hub_cz + 4.0f, 15.0f, 0.96f, 0.62f, 0.26f, 1.8f});
    } else if (plan->archetype == ChunkArchetype::AbyssalVentChamber) {
        plan->lights.push_back({plan->hub_cx, plan->floor_y + 2.0f, plan->hub_cz, 19.0f, 1.00f, 0.34f, 0.12f, 2.7f});
    } else {
        plan->lights.push_back({plan->hub_cx + 3.2f, plan->floor_y + 2.0f, plan->hub_cz + 2.4f, 16.0f, 0.18f, 0.94f, 0.76f, 2.0f});
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        plans_[key] = plan;
        spawn_chunk_entities_locked(*plan);
        ++total_chunks_generated_;
        evict_lru_locked();
    }
    return plan;
}

std::array<std::shared_ptr<const ChunkPlan>, 27> InfiniteWorldStreamer::gather_neighbors_3x3x3(
    std::int64_t cx, std::int64_t cy, std::int64_t cz)
{
    std::array<std::shared_ptr<const ChunkPlan>, 27> out{};
    int idx = 0;
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                out[static_cast<std::size_t>(idx++)] = ensure_plan(cx + dx, cy + dy, cz + dz);
            }
        }
    }
    return out;
}

float InfiniteWorldStreamer::eval_world_sdf_3d(
    double gx_m, double gy_m, double gz_m,
    const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
    std::uint16_t* mat_id_out) const noexcept
{
    const float wx = static_cast<float>(gx_m);
    const float wy = static_cast<float>(gy_m);
    const float wz = static_cast<float>(gz_m);

    float d_void = +16.384f;
    std::uint16_t best_mat = 0;
    float near_floor_damp = 1.0f;

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;

        float d_ch = eval_chamber_shell(*nb, wx, wy, wz);
        const float y_fl = eval_chamber_floor_y(*nb, wx, wz);
        const float d_fl = y_fl - wy;
        if (d_fl > d_ch - 0.6f && d_ch < 1.2f) {
            near_floor_damp = std::min(near_floor_damp, 0.22f);
        }
        if (nb->has_secret_vault) {
            const float svdx = wx - nb->secret_vault_x, svdz = wz - nb->secret_vault_z;
            if (svdx * svdx + svdz * svdz < (nb->secret_vault_r + 1.5f) * (nb->secret_vault_r + 1.5f)) {
                near_floor_damp = std::min(near_floor_damp, 0.08f);
            }
        }
        if (nb->has_water && nb->portal_down) {
            const float fdx = wx - nb->down_shaft_x, fdz = wz - nb->down_shaft_z;
            if (fdx * fdx + fdz * fdz < (nb->down_shaft_r + 2.4f) * (nb->down_shaft_r + 2.4f)) {
                near_floor_damp = std::min(near_floor_damp, 0.05f);
            }
        }
        d_ch = std::max(d_ch, d_fl);
        if (d_ch < d_void) best_mat = nb->primary_mat_id;
        d_void = smin_f(d_void, d_ch, 1.15f);

        for (const SdfCapsule3f& cap : nb->horiz_capsules) {
            if (!cap.bounds.contains(wx, wy, wz)) continue;
            float h_param = 0.0f;
            float dc = eval_capsule_f(cap, wx, wy, wz, h_param);
            if (cap.has_floor) {
                const float cap_fl = cap.floor_a + (cap.floor_b - cap.floor_a) * h_param;
                const float cfl_d = cap_fl - wy;
                if (cfl_d > dc - 0.6f && dc < 1.2f) {
                    near_floor_damp = std::min(near_floor_damp, 0.18f);
                }
                dc = std::max(dc, cfl_d);
            }
            if (dc < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, dc, 1.05f);
        }
    }

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
        for (const SdfCapsule3f& ramp : nb->spiral_ramps) {
            if (!ramp.has_floor || std::fabs(ramp.floor_b - ramp.floor_a) <= 0.05f) continue;
            if (!ramp.bounds.contains(wx, wy, wz)) continue;
            const float bax = ramp.bx - ramp.ax, baz = ramp.bz - ramp.az;
            const float seg_len = std::sqrt(bax * bax + baz * baz);
            if (seg_len <= 1e-3f) continue;
            const float tx = bax / seg_len, tz = baz / seg_len;
            const float pax = wx - ramp.ax, paz = wz - ramp.az;
            const float along = pax * tx + paz * tz;
            const float perp = std::fabs(pax * (-tz) + paz * tx);
            const float h2 = std::clamp(along / seg_len, 0.0f, 1.0f);
            const float rfl = ramp.floor_a + (ramp.floor_b - ramp.floor_a) * h2;
            const float r_use = ramp.ra + (ramp.rb - ramp.ra) * h2;
            const float qa = std::fabs(along - seg_len * 0.5f) - (seg_len * 0.5f + 0.45f);
            const float qp = perp - (r_use * 0.94f);
            const float qv = std::fabs(wy - (rfl - 0.72f)) - 0.72f;
            const float oa = std::max(qa, 0.0f), op = std::max(qp, 0.0f), ov = std::max(qv, 0.0f);
            const float d_deck = std::sqrt(oa * oa + op * op + ov * ov) + std::min(std::max({qa, qp, qv}), 0.0f);
            if (-d_deck > d_void) {
                best_mat = nb->primary_mat_id;
                d_void = -d_deck;
            }
            if (std::fabs(d_deck) < 0.60f) {
                near_floor_damp = std::min(near_floor_damp, 0.10f);
            }
        }
    }

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
        for (const SdfCapsule3f& ramp : nb->spiral_ramps) {
            if (!ramp.bounds.contains(wx, wy, wz)) continue;
            float h_param = 0.0f;
            float dr = eval_capsule_f(ramp, wx, wy, wz, h_param);
            if (ramp.has_floor) {
                const float rfl = ramp.floor_a + (ramp.floor_b - ramp.floor_a) * h_param;
                const float rfl_d = rfl - wy;
                if (rfl_d > dr - 0.7f && dr < 1.2f) {
                    near_floor_damp = std::min(near_floor_damp, 0.10f);
                }
                dr = std::max(dr, rfl_d);
            }
            if (dr < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, dr, 0.50f);
        }
    }

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
        for (const SdfCapsule3f& shaft : nb->vertical_shafts) {
            if (!shaft.bounds.contains(wx, wy, wz)) continue;
            float h_unused = 0.0f;
            const float ds = eval_capsule_f(shaft, wx, wy, wz, h_unused);
            if (ds < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, ds, 0.75f);
        }
        if (nb->csg_graph && nb->csg_root != geometry::SdfGraph::kInvalidNode) {
            const Vec3Mm p_mm{
                static_cast<std::int64_t>(std::llround(gx_m * 1000.0)),
                static_cast<std::int64_t>(std::llround(gy_m * 1000.0)),
                static_cast<std::int64_t>(std::llround(gz_m * 1000.0))
            };
            if (nb->csg_bounds_mm.contains(p_mm)) {
                const float d_csg = static_cast<float>(nb->csg_graph->evaluate_mm(nb->csg_root, p_mm)) * 0.001f;
                if (d_csg < d_void) best_mat = nb->primary_mat_id;
                d_void = std::min(d_void, d_csg);
            }
        }
    }

    if (mat_id_out) *mat_id_out = best_mat;
    if (d_void > 2.8f || d_void < -3.4f) return d_void;
    return d_void + rock_geological_relief(wx, wy, wz, best_mat) * near_floor_damp;
}

float InfiniteWorldStreamer::eval_world_sdf_global_mm(Vec3Mm global_mm) {
    const std::int64_t cx = floor_div(global_mm.x, kChunkExtentMm);
    const std::int64_t cy = floor_div(global_mm.y, kChunkExtentMm);
    const std::int64_t cz = floor_div(global_mm.z, kChunkExtentMm);
    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    float d = eval_world_sdf_3d(static_cast<double>(global_mm.x) * 0.001,
                                static_cast<double>(global_mm.y) * 0.001,
                                static_cast<double>(global_mm.z) * 0.001, nb);
    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (auto it = sparse_edits_.find(ChunkCoord3D{cx, cy, cz}); it != sparse_edits_.end()) {
        const Vec3Mm loc{
            floor_mod(global_mm.x, kChunkExtentMm),
            floor_mod(global_mm.y, kChunkExtentMm),
            floor_mod(global_mm.z, kChunkExtentMm)
        };
        const std::int64_t mod_mm = it->second->sample_mm(loc, static_cast<std::int64_t>(std::llround(d * 1000.0f)));
        d = static_cast<float>(mod_mm) * 0.001f;
    }
    return d;
}

float InfiniteWorldStreamer::eval_local_sdf(float lx_m, float ly_m, float lz_m) {
    const Vec3Mm g_mm{
        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lx_m) * 1000.0)),
        origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(ly_m) * 1000.0)),
        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lz_m) * 1000.0))
    };
    return eval_world_sdf_global_mm(g_mm);
}

std::array<float, 3> InfiniteWorldStreamer::eval_local_sdf_grad(float lx_m, float ly_m, float lz_m) {
    constexpr float eps = 0.08f;
    const float gx = eval_local_sdf(lx_m + eps, ly_m, lz_m) - eval_local_sdf(lx_m - eps, ly_m, lz_m);
    const float gy = eval_local_sdf(lx_m, ly_m + eps, lz_m) - eval_local_sdf(lx_m, ly_m - eps, lz_m);
    const float gz = eval_local_sdf(lx_m, ly_m, lz_m + eps) - eval_local_sdf(lx_m, ly_m, lz_m - eps);
    const float l = std::max(std::sqrt(gx * gx + gy * gy + gz * gz), 1e-5f);
    return {-gx / l, -gy / l, -gz / l};
}

float InfiniteWorldStreamer::eval_local_collision_sdf(float lx_m, float ly_m, float lz_m,
                                                      std::uint16_t* hit_mat_out,
                                                      bool* near_climbable_out,
                                                      StableId ignore_entity)
{
    const double gx_d = static_cast<double>(origin_chunk_.x) * kChunkM + static_cast<double>(lx_m);
    const double gy_d = static_cast<double>(origin_chunk_.y) * kChunkM + static_cast<double>(ly_m);
    const double gz_d = static_cast<double>(origin_chunk_.z) * kChunkM + static_cast<double>(lz_m);
    const float wx = static_cast<float>(gx_d);
    const float wy = static_cast<float>(gy_d);
    const float wz = static_cast<float>(gz_d);

    const Vec3Mm g_mm{
        static_cast<std::int64_t>(std::llround(gx_d * 1000.0)),
        static_cast<std::int64_t>(std::llround(gy_d * 1000.0)),
        static_cast<std::int64_t>(std::llround(gz_d * 1000.0))
    };
    const std::int64_t cx = floor_div(g_mm.x, kChunkExtentMm);
    const std::int64_t cy = floor_div(g_mm.y, kChunkExtentMm);
    const std::int64_t cz = floor_div(g_mm.z, kChunkExtentMm);

    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    std::uint16_t best_mat = 0u;
    float d = eval_world_sdf_3d(gx_d, gy_d, gz_d, nb, &best_mat);

    bool near_climb = false;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = sparse_edits_.find(ChunkCoord3D{cx, cy, cz}); it != sparse_edits_.end()) {
            const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm), floor_mod(g_mm.z, kChunkExtentMm)};
            d = static_cast<float>(it->second->sample_mm(loc, static_cast<std::int64_t>(std::llround(d * 1000.0f)))) * 0.001f;
        }

        // Union solid 3D props, columns, timbers, closed gates & ladders from active chunk plans
        for (const auto& plan_ptr : nb) {
            if (!plan_ptr || !plan_ptr->expanded_bounds_3d.contains(wx, wy, wz)) continue;
            const bool gate_open = gate_open_states_.count(plan_ptr->coord) ? gate_open_states_.at(plan_ptr->coord) : false;
            for (const auto& col : plan_ptr->prop_colliders) {
                if (col.is_gate && gate_open) continue;
                const float dc = eval_collider_f(col, wx, wy, wz);
                if (col.climbable) {
                    if (dc < 0.48f) near_climb = true;
                    continue; // Ladders guide climbing without blocking shaft interior
                }
                // dc < 0 inside solid prop -> -dc > 0 solid convention matching rock SDF!
                if (-dc > d) {
                    d = -dc;
                    best_mat = col.mat_id;
                }
            }
        }

        // Collide against solid dynamic entities (minecarts, sluice capstans, NPCs, hostile predators)
        for (const auto& e : entities_) {
            if (!e.active) continue;
            if ((ignore_entity.hi != 0ull || ignore_entity.lo != 0ull) &&
                e.id.hi == ignore_entity.hi && e.id.lo == ignore_entity.lo) {
                continue;
            }
            if (e.kind == InteractiveKind::HoistLift) {
                // Solid walkable cage deck slab (1.08m x 0.12m x 1.08m) so player can stand inside the hoist over open shafts!
                const float qx = std::fabs(wx - e.gx) - 1.08f;
                const float qy = std::fabs(wy - (e.gy - 0.08f)) - 0.10f;
                const float qz = std::fabs(wz - e.gz) - 1.08f;
                const float ox_c = std::max(qx, 0.0f), oy_c = std::max(qy, 0.0f), oz_c = std::max(qz, 0.0f);
                const float dh = std::sqrt(ox_c * ox_c + oy_c * oy_c + oz_c * oz_c) + std::min(std::max({qx, qy, qz}), 0.0f);
                if (-dh > d) {
                    d = -dh;
                    best_mat = 3u;
                }
                continue;
            }
            if (e.kind != InteractiveKind::Minecart &&
                e.kind != InteractiveKind::SluiceWheel &&
                e.kind != InteractiveKind::NpcExplorer &&
                e.kind != InteractiveKind::HostilePredator) continue;
            const float dx = wx - e.gx, dz = wz - e.gz;
            if (dx * dx + dz * dz > 9.0f) continue;
            const float qh = std::sqrt(dx * dx + dz * dz) - e.radius_m;
            const float qv = std::fabs(wy - (e.gy + e.half_h_m)) - e.half_h_m;
            const float oh = std::max(qh, 0.0f), ov = std::max(qv, 0.0f);
            const float de = std::sqrt(oh * oh + ov * ov) + std::min(std::max(qh, qv), 0.0f);
            if (-de > d) {
                d = -de;
                best_mat = (e.kind == InteractiveKind::HostilePredator) ? 9u
                         : ((e.kind == InteractiveKind::NpcExplorer) ? 2u : 3u);
            }
        }

        // Collide against conserved Hoek-Brown collapse talus rubble mounds (§8.3.1)
        for (const auto& tm : talus_mounds_) {
            const float dx = wx - tm.gx, dy = wy - tm.gy, dz = wz - tm.gz;
            if (dx * dx + dz * dz > 9.0f) continue;
            const float dt_m = std::sqrt(dx * dx + dy * dy * 2.2f + dz * dz) - tm.radius_m;
            if (-dt_m > d) {
                d = -dt_m;
                best_mat = 0u;
            }
        }

        // Collide against player-erected floor-to-ceiling Timber Shoring Posts (§8.3)
        for (const auto& sp : shoring_posts_) {
            const float dx = wx - sp.gx, dz = wz - sp.gz;
            if (dx * dx + dz * dz > 4.0f) continue;
            const float mid_y = 0.5f * (sp.floor_gy + sp.ceil_gy);
            const float half_h = std::max(0.5f, 0.5f * (sp.ceil_gy - sp.floor_gy));
            const float dsp = eval_box_f(wx, wy, wz, sp.gx, mid_y, sp.gz, 0.16f, half_h, 0.16f);
            if (-dsp > d) {
                d = -dsp;
                best_mat = 2u;
            }
        }

        // Collide against live 3D Rigid-Body Supply Crates & Spall Boulders so player can stand on or push them (§11.3)
        for (const auto& pp : physics_props_) {
            if (!pp.active || pp.kind == PhysicsPropKind::HangingLantern) continue;
            const float px = static_cast<float>(pp.body.pos_mm.x) * 0.001f;
            const float py = static_cast<float>(pp.body.pos_mm.y) * 0.001f;
            const float pz = static_cast<float>(pp.body.pos_mm.z) * 0.001f;
            const float dx = wx - px, dz = wz - pz;
            if (dx * dx + dz * dz > 6.25f) continue;
            float dp = 10.0f;
            if (pp.body.shape == physics::RigidShapeKind::Sphere) {
                const float r_m = static_cast<float>(pp.body.half_extents_mm.x) * 0.001f;
                const float dy = wy - py;
                dp = std::sqrt(dx * dx + dy * dy + dz * dz) - r_m;
            } else {
                const float hx = static_cast<float>(pp.body.half_extents_mm.x) * 0.001f;
                const float hy = static_cast<float>(pp.body.half_extents_mm.y) * 0.001f;
                const float hz = static_cast<float>(pp.body.half_extents_mm.z) * 0.001f;
                dp = eval_box_f(wx, wy, wz, px, py, pz, hx, hy, hz);
            }
            if (-dp > d) {
                d = -dp;
                best_mat = (pp.kind == PhysicsPropKind::SupplyCrate) ? 2u : 0u;
            }
        }
    }

    if (hit_mat_out) *hit_mat_out = best_mat;
    if (near_climbable_out) *near_climbable_out = near_climb;
    return d;
}

std::array<float, 3> InfiniteWorldStreamer::eval_local_collision_grad(float lx_m, float ly_m, float lz_m,
                                                                      StableId ignore_entity) {
    constexpr float eps = 0.07f;
    const float gx = eval_local_collision_sdf(lx_m + eps, ly_m, lz_m, nullptr, nullptr, ignore_entity) -
                     eval_local_collision_sdf(lx_m - eps, ly_m, lz_m, nullptr, nullptr, ignore_entity);
    const float gy = eval_local_collision_sdf(lx_m, ly_m + eps, lz_m, nullptr, nullptr, ignore_entity) -
                     eval_local_collision_sdf(lx_m, ly_m - eps, lz_m, nullptr, nullptr, ignore_entity);
    const float gz = eval_local_collision_sdf(lx_m, ly_m, lz_m + eps, nullptr, nullptr, ignore_entity) -
                     eval_local_collision_sdf(lx_m, ly_m, lz_m - eps, nullptr, nullptr, ignore_entity);
    const float l = std::max(std::sqrt(gx * gx + gy * gy + gz * gz), 1e-5f);
    return {-gx / l, -gy / l, -gz / l};
}

float InfiniteWorldStreamer::effective_chunk_water_y(const ChunkPlan& plan) const {
    if (!plan.has_water) return plan.water_y;
    std::lock_guard<std::mutex> lk(cache_mtx_);
    const auto it = sluice_water_deltas_.find(plan.coord);
    return plan.water_y + ((it != sluice_water_deltas_.end()) ? it->second : 0.0f);
}

} // namespace islwe::runtime
