#include "infinite_world_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace islwe::runtime {

using namespace detail;

void InfiniteWorldStreamer::flush_pending_spawns_locked() {
    if (pending_spawn_chunks_.empty()) return;
    // Drain in strictly ascending ChunkCoord3D order on the main/tick thread (thread-count invariant & race-free)
    for (const auto& cc : pending_spawn_chunks_) {
        if (spawned_entity_chunks_.count(cc)) continue;
        if (auto it = plans_.find(cc); it != plans_.end() && it->second) {
            spawn_chunk_entities_locked(*it->second);
        }
    }
    pending_spawn_chunks_.clear();
}

void InfiniteWorldStreamer::spawn_chunk_entities_locked(const ChunkPlan& plan) {
    if (spawned_entity_chunks_.count(plan.coord)) return;
    if (entities_.size() > 768u) return;
    spawned_entity_chunks_[plan.coord] = true;

    const auto c = plan.coord;
    const std::uint64_t id_base = (static_cast<std::uint64_t>(c.x & 0xFFFF) << 32) ^
                                  (static_cast<std::uint64_t>(c.y & 0xFFFF) << 16) ^
                                  static_cast<std::uint64_t>(c.z & 0xFFFF);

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
            npc.speech_or_lore =
                (c.x == 0 && c.y == 0 && c.z == 0)
                    ? "Hold the lamp high. Beyond the north arch lies a blind Echo Stalker, and a secret vault hides "
                      "behind these stone walls."
                    : "Keep quiet when moving north. The blind stalkers hunt by sound and floor vibrations.";
        } else if (plan.archetype == ChunkArchetype::DelverMine) {
            npc.subtype = 0u; // Delver
            npc.name = "Master Delver Khar-Bram";
            npc.speech_or_lore = "Rich sulfide seam on these walls! Watch for rock lurkers in dark stopes, and tap "
                                 "stone with your hammer.";
        } else if (plan.archetype == ChunkArchetype::SubterraneanSettlement) {
            npc.subtype = 0u; // Hold-Steward
            npc.name = "Hold-Steward Brenna of Khar-Vael";
            npc.speech_or_lore = "Welcome to Khar-Vael Hold! Our arched bridge spans the mill river, the waterwheel "
                                 "drives our trip-hammer forge, and the siphon fills the cistern.";
        } else {
            npc.subtype = 1u; // Deepfolk
            npc.name = "Deepfolk Cartographer Sael-Nai";
            npc.speech_or_lore =
                "Listen to the water echo. Blind cavefish and giant isopods gather where clean springs well up.";
        }
        const float off_x = (plan.archetype == ChunkArchetype::AncientDungeon)
                                ? 2.6f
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
        // School of 3 blind cavefish + 1 olm salamander + 2 giant bathynomid cave isopods on shore.
        for (std::uint32_t fi = 0; fi < 4u; ++fi) {
            WorldInteractiveEntity aq{};
            aq.id = StableId{0xB000ull, id_base + 10u + fi};
            aq.home_chunk = c;
            aq.kind = InteractiveKind::FaunaCreature;
            aq.subtype = (fi < 3u) ? 0u : 1u; // 3x Blind Cavefish + 1x Olm Salamander
            aq.name = (aq.subtype == 0u) ? "Eyeless Cavefish (Amblyopsidae)" : "Blind Olm Cave Salamander";
            aq.speech_or_lore =
                "Lateral-line & electroreceptive organs sense water pressure ripples in pitch blackness.";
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
        // Flock of 3 echolocating vault bats overhead + 2 saltatorial cave crickets on chamber margins.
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

    // Harvestable Bioluminescent Glow-Fungus Grove in every chunk (damp alcove in dungeons, lush floor in caverns)
    {
        WorldInteractiveEntity flora{};
        flora.id = StableId{0xE000ull, id_base + 70u};
        flora.home_chunk = c;
        flora.kind = InteractiveKind::HarvestableFlora;
        flora.subtype = (plan.archetype == ChunkArchetype::AbyssalVentChamber) ? 2u : 0u;
        flora.name =
            (flora.subtype == 2u) ? "Crimson Chemosynthetic Vent Tubeworms" : "Bioluminescent Glow-Fungus Grove";
        flora.speech_or_lore =
            (flora.subtype == 2u)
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
    //    and an Abyssal Rock-Lurker in (1,0,0) East Mine back-stope & dark rifts.
    const bool spawn_stalker =
        (plan.archetype != ChunkArchetype::SubterraneanSettlement) &&
        ((c.x == 0 && c.y == 0 && c.z == -1) || (c.x == 0 && c.y == -2 && c.z == 0) ||
         (!(c.x == 0 && c.y == 0 && c.z == 0) && !plan.has_water && deterministic_unit(c.x, c.y, c.z, 811u) < 0.42f));
    const bool spawn_lurker =
        (plan.archetype != ChunkArchetype::SubterraneanSettlement) &&
        ((c.x == 1 && c.y == 0 && c.z == 0) ||
         (!(c.x == 0 && c.y == 0 && c.z == 0) && !spawn_stalker && deterministic_unit(c.x, c.y, c.z, 812u) < 0.36f));
    if (spawn_stalker || spawn_lurker) {
        WorldInteractiveEntity pred{};
        pred.id = StableId{0xF000ull, id_base + 80u};
        pred.home_chunk = c;
        pred.kind = InteractiveKind::HostilePredator;
        pred.subtype = spawn_stalker ? 0u : 1u;
        pred.name = spawn_stalker ? "Blind Chitinous Echo Stalker" : "Venomous Abyssal Rock-Lurker";
        pred.speech_or_lore = spawn_stalker ? "Blind apex predator (950 kg): hunts strictly by sound & mycelial "
                                              "vibrations! Crouch to sneak or strike with H/LMB!"
                                            : "Photophobic ambush arachnid: dazzled by thrown Magnesium Flares (G); "
                                              "strike with Survey Hammer (H/LMB)!";
        pred.hp = pred.max_hp = spawn_stalker ? 105.0f : 75.0f;
        pred.gx = plan.hub_cx + (spawn_stalker ? -1.6f : 4.5f);
        pred.gz = plan.hub_cz + (spawn_stalker ? -1.4f : 4.2f);
        pred.gy =
            std::max(eval_chamber_floor_y(plan, pred.gx, pred.gz), plan.has_water ? (plan.water_y + 0.05f) : -10000.0f);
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
        pred.gy = pred.base_gy =
            std::max(eval_chamber_floor_y(plan, pred.gx, pred.gz), plan.has_water ? (plan.water_y + 0.05f) : -10000.0f);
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
        item.speech_or_lore =
            (c.z == 0) ? "Hand-drawn Delver chart showing nearby shafts, secret hollow walls & rumored east mine veins."
                       : "Forged in Year 84 of Khar-Dum; single-custodian provenance verified.";
        item.gx = item.base_gx = plan.hub_cx + 3.4f;
        item.gz = item.base_gz = plan.hub_cz - 3.2f;
        item.gy = item.base_gy = plan.floor_y + 0.52f;
        item.radius_m = 0.35f;
        item.half_h_m = 0.30f;
        entities_.push_back(item);

        // Secret Hollow Vault treasure hidden behind 0.90m thin stone wall (§9.1).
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

        // Physically Telegraphed Stone Pressure Plate & Wall Dart Trap outside (0,0,0) spawn sanctuary (§9.1.3).
        if (!(c.x == 0 && c.y == 0 && c.z == 0)) {
            WorldInteractiveEntity trap{};
            trap.id = StableId{0xC300ull, id_base + 48u};
            trap.home_chunk = c;
            trap.kind = InteractiveKind::PressureTrap;
            trap.name = "Bronze-Rimmed Stone Pressure Plate Trap";
            trap.speech_or_lore =
                "Protrudes 35 mm above ashlar paving; crouch (C) to cross safely or press E to wedge with a piton!";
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
            rail_gx = plan.down_shaft_x +
                      ((plan.hub_cx >= plan.down_shaft_x) ? (plan.down_shaft_r + 1.5f) : -(plan.down_shaft_r + 1.5f));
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

        // Operable Vertical Hoist Cage Lift inside DelverMine drop shafts (§9.2.2).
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
        smith.speech_or_lore = "The undershot cavern wheel turns day and night on subterranean river head, driving our "
                               "iron trip-hammer without burning scarce timber!";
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
        sluice.speech_or_lore =
            "Regulates river weir head feeding the Undershot Waterwheel and Inverted-U Cistern Siphon.";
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

    // 5. Authoritative Millimetre Rigid-Body & XPBD Tethered Hanging Props (§11.3).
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

        if (plan.archetype == ChunkArchetype::AncientDungeon || plan.archetype == ChunkArchetype::DelverMine ||
            plan.archetype == ChunkArchetype::SubterraneanSettlement) {
            // A. XPBD Chain-Suspended Swinging Brass Safety Lantern (casts real moving 6-face cubemap shadows)
            float lx_g = plan.hub_cx - 1.95f;
            float lz_g = plan.hub_cz - 1.35f;
            safe_alcove(lx_g, lz_g);
            const float anchor_gy =
                plan.floor_y + ((plan.archetype == ChunkArchetype::SubterraneanSettlement) ? 4.65f : 4.25f);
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
            lamp.body.pos_mm = Vec3Mm{static_cast<std::int64_t>(std::llround(lx_g * 1000.0)),
                                      static_cast<std::int64_t>(std::llround(anchor_gy * 1000.0)) - chain_len_mm,
                                      static_cast<std::int64_t>(std::llround(lz_g * 1000.0))};
            lamp.body.prev_pos_mm = lamp.body.pos_mm;
            lamp.has_tether = true;
            lamp.tether.body_a = lamp.body.id;
            lamp.tether.anchor_to_world = true;
            lamp.tether.world_anchor_mm = Vec3Mm{
                lamp.body.pos_mm.x, static_cast<std::int64_t>(std::llround(anchor_gy * 1000.0)), lamp.body.pos_mm.z};
            lamp.tether.rest_length_mm = chain_len_mm;
            lamp.tether.compliance_mm_per_kN = 0; // Inextensible forged-iron chain
            lamp.tether.unilateral_rope = true;
            physics_props_.push_back(lamp);

            // B. Stacked Wooden Expedition Supply Crates in side alcove (climbable / pushable / hammer-reactive)
            float cx_g = plan.hub_cx - 5.15f;
            float cz_g = plan.hub_cz + ((plan.archetype == ChunkArchetype::SubterraneanSettlement) ? -5.8f : 2.15f);
            safe_alcove(cx_g, cz_g);
            const float fl_c =
                std::max(eval_chamber_floor_y(plan, cx_g, cz_g), plan.has_water ? (plan.water_y + 0.05f) : -10000.0f);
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
                crate.body.pos_mm =
                    Vec3Mm{static_cast<std::int64_t>(std::llround((cx_g + 0.04f * static_cast<float>(st_i)) * 1000.0)),
                           static_cast<std::int64_t>(std::llround(fl_c * 1000.0)) + 282LL +
                               static_cast<std::int64_t>(st_i) * 564LL,
                           static_cast<std::int64_t>(std::llround(cz_g * 1000.0))};
                crate.body.prev_pos_mm = crate.body.pos_mm;
                physics_props_.push_back(crate);
            }
        } else {
            // Natural Karst Cavern / Flooded Grotto: loose spall boulder (+ buoyant driftwood crate in water)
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
            bld.body.pos_mm = Vec3Mm{static_cast<std::int64_t>(std::llround(bx_g * 1000.0)),
                                     static_cast<std::int64_t>(std::llround(fl_b * 1000.0)) + 310LL,
                                     static_cast<std::int64_t>(std::llround(bz_g * 1000.0))};
            bld.body.prev_pos_mm = bld.body.pos_mm;
            physics_props_.push_back(bld);
        }
    }
}

} // namespace islwe::runtime
