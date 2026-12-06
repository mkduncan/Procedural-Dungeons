#include "infinite_world_internal.hpp"
#include "islwe/navigation/navigation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace islwe::runtime {

using namespace detail;

LocalEnvironmentSample InfiniteWorldStreamer::sample_local_environment(float cam_lx, float cam_ly, float cam_lz,
                                                                       const FpsControllerState& ctrl, float cam_yaw) {
    LocalEnvironmentSample out{};
    const auto cp = ensure_plan(origin_chunk_.x, origin_chunk_.y, origin_chunk_.z);
    const float oy = static_cast<float>(origin_chunk_.y) * kChunkM;
    const float h_above_floor = (oy + cam_ly) - cp->floor_y;

    // 3-Zone Buoyancy Gas Stratification (§8.2):
    // Zone 0 = Floor Sump (CO2 chokedamp when crawling < 0.85m), Zone 1 = Mid Breathable, Zone 2 = Ceiling Dome (CH4
    // firedamp > 3.8m)
    out.gas_zone = (h_above_floor < 0.85f || ctrl.crawling) ? 0 : ((h_above_floor > 3.8f) ? 2 : 1);
    out.o2_pct = 20.8f;
    out.ch4_pct = 0.0f;
    out.co2_pct = 0.05f;

    if (cp->gas_hazard || cp->archetype == ChunkArchetype::DelverMine) {
        if (out.gas_zone == 0) {
            out.co2_pct = cp->gas_hazard ? 5.8f : 1.8f;
            out.o2_pct = cp->gas_hazard ? 12.2f : 18.4f;
        } else if (out.gas_zone == 2) {
            out.ch4_pct = cp->gas_hazard ? 6.4f : 2.6f;
            out.o2_pct = 19.2f;
        } else {
            out.ch4_pct = cp->gas_hazard ? 2.4f : 1.1f;
            out.o2_pct = 20.1f;
        }
    }
    out.ch4_halo = std::clamp(out.ch4_pct / 5.0f, 0.0f, 0.95f);
    out.lamp_choked = (out.o2_pct < 12.5f);

    // Hoek-Brown roof arch Safety Factor + 3D Barometric Cave Wind + Magnetite Compass Deviation (§6.4, §8.2.4, §8.3)
    const float gsi = static_cast<float>(cp->geo.effective_gsi);
    float base_sf = std::clamp(1.12f + (gsi - 35.0f) * 0.038f, 1.08f, 3.80f);
    out.wind_speed_mps = std::sqrt(cp->wind_vx * cp->wind_vx + cp->wind_vy * cp->wind_vy + cp->wind_vz * cp->wind_vz);
    out.wind_az_rad = std::atan2(cp->wind_vx, -cp->wind_vz) - cam_yaw;
    out.compass_dev_deg = cp->compass_deviation_deg;

    // Check nearby waterfall spatial emitter & predator danger tension for adaptive music.
    const float pgx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
    const float pgz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;
    if (cp->has_water && cp->portal_down) {
        out.near_waterfall = true;
        out.waterfall_az_rad = std::atan2(cp->down_shaft_x - pgx, -(cp->down_shaft_z - pgz)) - cam_yaw;
    } else if (cp->portal_up) {
        const auto above = ensure_plan(origin_chunk_.x, origin_chunk_.y + 1, origin_chunk_.z);
        if (above->has_water && above->portal_down) {
            out.near_waterfall = true;
            out.waterfall_az_rad = std::atan2(cp->up_shaft_x - pgx, -(cp->up_shaft_z - pgz)) - cam_yaw;
        }
    }

    const bool hydrothermal =
        (cp->archetype == ChunkArchetype::AbyssalVentChamber || cp->archetype == ChunkArchetype::LavaTubeGallery);
    out.ambient_temp_c =
        hydrothermal ? 28.5f : ((cp->archetype == ChunkArchetype::SubterraneanSettlement) ? 16.5f : 12.8f);
    out.water_temp_c = hydrothermal ? 26.0f : 9.2f;
    out.radiant_heat_kw = ctrl.lantern_lit ? 0.28f : 0.0f;
    const float pgy = oy + cam_ly;
    for (const auto& lp : cp->lights) {
        if (lp.r > lp.b * 1.25f) {
            const float d2 =
                (pgx - lp.gx) * (pgx - lp.gx) + (pgy - lp.gy) * (pgy - lp.gy) + (pgz - lp.gz) * (pgz - lp.gz);
            if (d2 < 36.0f) out.radiant_heat_kw += (lp.intensity * 1.35f) / (1.0f + 0.35f * d2);
        }
    }

    std::lock_guard<std::mutex> lk(cache_mtx_);
    const std::uint32_t shored =
        chunk_shoring_count_.count(origin_chunk_) ? chunk_shoring_count_.at(origin_chunk_) : 0u;
    if (chunk_collapsed_.count(origin_chunk_) && chunk_collapsed_.at(origin_chunk_)) {
        out.safety_factor =
            1.85f + static_cast<float>(shored) * 0.60f; // Stabilized natural breakout arch post-collapse.
    } else {
        const std::uint32_t bores = chunk_excavations_.count(origin_chunk_) ? chunk_excavations_.at(origin_chunk_) : 0u;
        out.safety_factor =
            std::clamp(base_sf + static_cast<float>(shored) * 0.60f - static_cast<float>(bores) * 0.42f, 0.75f, 4.50f);
    }
    for (const auto& e : entities_) {
        if (e.active && e.kind == InteractiveKind::HostilePredator) {
            const float d = std::hypot(pgx - e.gx, pgz - e.gz);
            if (d < 18.0f) {
                const float threat = std::clamp((18.0f - d) / 14.0f, 0.0f, 1.0f) *
                                     ((e.alerted_sound || e.alerted_sight) ? 65536.0f : 36000.0f);
                out.nearest_danger_q16 = std::max(out.nearest_danger_q16, threat);
            }
        }
    }
    return out;
}

bool InfiniteWorldStreamer::anchor_guideline_piton(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_y,
                                                   float dir_z) {
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;
    float ax = cam_lx, ay = cam_ly - 1.25f, az = cam_lz;
    for (int step = 0; step <= 23; ++step) {
        const float t = 0.4f + static_cast<float>(step) * 0.14f;
        if (t > 3.6f) break;
        if (eval_local_sdf(cam_lx + ux * t, cam_ly + uy * t, cam_lz + uz * t) >= 0.0f) {
            ax = cam_lx + ux * (t - 0.06f);
            ay = cam_ly + uy * (t - 0.06f);
            az = cam_lz + uz * (t - 0.06f);
            break;
        }
    }
    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (guideline_anchors_.size() >= 48u) guideline_anchors_.erase(guideline_anchors_.begin());
    guideline_anchors_.push_back(GuidelineAnchor{static_cast<float>(origin_chunk_.x) * kChunkM + ax,
                                                 static_cast<float>(origin_chunk_.y) * kChunkM + ay,
                                                 static_cast<float>(origin_chunk_.z) * kChunkM + az});
    return true;
}

std::string InfiniteWorldStreamer::inspect_survey_transit(float cam_lx, float cam_ly, float cam_lz, float yaw,
                                                          float pitch) {
    const float ux = std::sin(yaw) * std::cos(pitch);
    const float uy = std::sin(pitch);
    const float uz = -std::cos(yaw) * std::cos(pitch);
    float range_m = 48.0f;
    for (int step = 0; step <= 192; ++step) {
        const float t = 0.3f + static_cast<float>(step) * 0.25f;
        if (t > 48.0f) break;
        if (eval_local_collision_sdf(cam_lx + ux * t, cam_ly + uy * t, cam_lz + uz * t) >= 0.0f) {
            range_m = t;
            break;
        }
    }
    float az_deg = std::fmod(yaw * (180.0f / kPiF), 360.0f);
    if (az_deg < 0.0f) az_deg += 360.0f;
    const float inc_deg = pitch * (180.0f / kPiF);
    const auto cp = ensure_plan(origin_chunk_.x, origin_chunk_.y, origin_chunk_.z);
    const auto& rock = generation::geology::rock_unit_by_id(cp->geo.rock_id);
    const FpsControllerState dummy{};
    const auto env = sample_local_environment(cam_lx, cam_ly, cam_lz, dummy, yaw);
    char buf[220];
    std::snprintf(buf, sizeof(buf),
                  "[TRANSIT] Gyro Az %.1f deg | Inc %+.1f deg | Range %.1f m | %.*s | Hoek-Brown SF=%.2f | Zone%d "
                  "O2=%.1f%% CH4=%.1f%%",
                  az_deg, inc_deg, range_m, static_cast<int>(rock.logical_id.size()), rock.logical_id.data(),
                  env.safety_factor, env.gas_zone, env.o2_pct, env.ch4_pct);
    return buf;
}

std::string InfiniteWorldStreamer::peek_interaction_prompt(float cam_lx, float cam_ly, float cam_lz, float dir_x,
                                                           float dir_y, float dir_z) {
    const float pgx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
    const float pgy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly;
    const float pgz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;

    std::lock_guard<std::mutex> lk(cache_mtx_);
    float best_score = 4.2f;
    const WorldInteractiveEntity* best = nullptr;
    for (const auto& e : entities_) {
        if (!e.active) continue;
        const float dx = e.gx - pgx, dy = (e.gy + e.half_h_m) - pgy, dz = e.gz - pgz;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > 3.8f || dist < 1e-3f) continue;
        const float cos_a = (dx * dir_x + dy * dir_y + dz * dir_z) / dist;
        if (cos_a < 0.55f) continue;
        const float score = dist * (1.35f - cos_a);
        if (score < best_score) {
            best_score = score;
            best = &e;
        }
    }
    if (!best) return {};
    switch (best->kind) {
    case InteractiveKind::NpcExplorer:
        return "[E] Speak with " + best->name;
    case InteractiveKind::PortcullisLever:
        return std::string("[E] Pull ") + best->name + (best->toggled ? " (Close Gate)" : " (Open Gate)");
    case InteractiveKind::SluiceWheel:
        return "[E] Turn " + best->name;
    case InteractiveKind::Minecart:
        return "[E] Push / Roll " + best->name;
    case InteractiveKind::CollectibleArtifact:
    case InteractiveKind::CollectibleMap:
    case InteractiveKind::CollectibleOre:
    case InteractiveKind::CollectibleOil:
        return "[E] Collect " + best->name;
    case InteractiveKind::HarvestableFlora:
        return "[E] Harvest " + best->name;
    case InteractiveKind::HoistLift:
        return std::string("[E] Operate ") + best->name + (best->toggled ? " (Ascend Shaft)" : " (Descend Shaft)");
    case InteractiveKind::PressureTrap:
        return best->toggled ? "[DISARMED] Wedged Stone Pressure Plate"
                             : "[E] Wedge " + best->name + " with Steel Piton";
    case InteractiveKind::HostilePredator:
        return "[H/LMB] Strike " + best->name + " (HP " + std::to_string(static_cast<int>(best->hp)) + ")";
    case InteractiveKind::FaunaCreature:
        return "[E] Observe " + best->name;
    default:
        return "[E] Interact: " + best->name;
    }
}

InteractionResult InfiniteWorldStreamer::try_interact(float cam_lx, float cam_ly, float cam_lz, float dir_x,
                                                      float dir_y, float dir_z, FpsControllerState* ctrl) {
    InteractionResult res{};
    const float pgx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
    const float pgy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly;
    const float pgz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;

    ChunkCoord3D rebuild_water_chunk{};
    bool need_water_rebuild = false;

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        float best_score = 4.2f;
        WorldInteractiveEntity* best = nullptr;
        for (auto& e : entities_) {
            if (!e.active) continue;
            const float dx = e.gx - pgx, dy = (e.gy + e.half_h_m) - pgy, dz = e.gz - pgz;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 3.8f || dist < 1e-3f) continue;
            const float cos_a = (dx * dir_x + dy * dir_y + dz * dir_z) / dist;
            if (cos_a < 0.45f) continue;
            const float score = dist * (1.35f - cos_a);
            if (score < best_score) {
                best_score = score;
                best = &e;
            }
        }
        if (!best) return res;

        res.triggered = true;
        res.kind = best->kind;
        if (best->kind == InteractiveKind::NpcExplorer) {
            best->alert_hold_s = 5.0f;
            best->vx = 0.0f;
            best->vz = 0.0f;
            res.klatt_speech_text = best->speech_or_lore;
            res.voice_pitch_hz = (best->subtype == 2u) ? 108 : ((best->subtype == 0u) ? 118 : 148);
            res.prompt_or_status = "[VOICE] " + best->name + ": \"" + best->speech_or_lore + "\"";
            if (ctrl) ctrl->lamp_oil = std::min(100.0f, ctrl->lamp_oil + 25.0f);
        } else if (best->kind == InteractiveKind::PortcullisLever) {
            best->toggled = !best->toggled;
            gate_open_states_[best->home_chunk] = best->toggled;
            res.gate_toggled = true;
            res.prompt_or_status = best->toggled ? "[MECHANISM] Portcullis raised! North sanctum archway open."
                                                 : "[MECHANISM] Portcullis lowered! Iron bars sealed.";
        } else if (best->kind == InteractiveKind::SluiceWheel) {
            best->toggled = !best->toggled;
            sluice_target_deltas_[best->home_chunk] = best->toggled ? +0.46f : -0.34f;
            rebuild_water_chunk = best->home_chunk;
            res.water_changed = true;
            res.prompt_or_status = best->toggled ? "[SURGE] Sluice gate opened: multi-chunk flash-flood surge rising "
                                                   "(+0.46 m) with hydrodynamic drag!"
                                                 : "[SURGE] Sluice drainage weir opened: water surging downward (-0.34 "
                                                   "m) across connected channels!";
        } else if (best->kind == InteractiveKind::HoistLift) {
            best->toggled = !best->toggled;
            res.gate_toggled = true;
            res.prompt_or_status =
                best->toggled ? "[HOIST] Counterweight released — iron hoist cage descending 32.8 m down shaft!"
                              : "[HOIST] Counterweight engaged — iron hoist cage ascending 32.8 m to collar!";
        } else if (best->kind == InteractiveKind::PressureTrap) {
            if (!best->toggled) {
                best->toggled = true;
                res.item_collected = true;
                if (ctrl && ctrl->piton_count > 0u) --ctrl->piton_count;
                res.prompt_or_status =
                    "[DISARMED] Wedged bronze-rimmed pressure plate flush with a forged steel piton!";
            } else {
                res.prompt_or_status = "[TRAP] Pressure plate is already safely wedged flush.";
            }
        } else if (best->kind == InteractiveKind::Minecart) {
            const float push_sign = (dir_z >= 0.0f) ? 1.0f : -1.0f;
            best->vz = push_sign * 4.6f;
            res.minecart_pushed = true;
            res.prompt_or_status = "[HAULAGE] Shoved riveted ore minecart along iron rails!";
        } else if (best->kind == InteractiveKind::CollectibleArtifact ||
                   best->kind == InteractiveKind::CollectibleMap || best->kind == InteractiveKind::CollectibleOre ||
                   best->kind == InteractiveKind::CollectibleOil) {
            best->active = false;
            res.item_collected = true;
            res.prompt_or_status = "[ACQUIRED] " + best->name + " — " + best->speech_or_lore;
            if (ctrl) {
                if (best->kind == InteractiveKind::CollectibleArtifact)
                    ++ctrl->collected_artifacts;
                else if (best->kind == InteractiveKind::CollectibleMap)
                    ++ctrl->collected_maps;
                else if (best->kind == InteractiveKind::CollectibleOre)
                    ++ctrl->collected_ore;
                else
                    ctrl->lamp_oil = 100.0f;
            }
        } else if (best->kind == InteractiveKind::HarvestableFlora) {
            best->active = false;
            res.item_collected = true;
            res.prompt_or_status = "[HARVESTED] " + best->name + " — " + best->speech_or_lore;
            if (ctrl) {
                ++ctrl->collected_flora;
                ctrl->health_hp = std::min(100.0f, ctrl->health_hp + 15.0f);
                ctrl->lamp_oil = std::min(100.0f, ctrl->lamp_oil + 20.0f);
            }
        } else {
            res.prompt_or_status = "[ECOLOGY] " + best->name + ": " + best->speech_or_lore;
        }
    }

    if (res.water_changed) {
        const auto sp = ensure_plan(rebuild_water_chunk.x, rebuild_water_chunk.y, rebuild_water_chunk.z);
        std::lock_guard<std::mutex> lk(cache_mtx_);
        const float primary_d = sluice_target_deltas_[rebuild_water_chunk];
        const float coupled_d = primary_d * 0.65f;
        if (sp->portal_n) sluice_target_deltas_[ChunkCoord3D{sp->coord.x, sp->coord.y, sp->coord.z - 1}] = coupled_d;
        if (sp->portal_s) sluice_target_deltas_[ChunkCoord3D{sp->coord.x, sp->coord.y, sp->coord.z + 1}] = coupled_d;
        if (sp->portal_w) sluice_target_deltas_[ChunkCoord3D{sp->coord.x - 1, sp->coord.y, sp->coord.z}] = coupled_d;
        if (sp->portal_e) sluice_target_deltas_[ChunkCoord3D{sp->coord.x + 1, sp->coord.y, sp->coord.z}] = coupled_d;
    }

    if (need_water_rebuild) {
        auto m0 = std::make_shared<ChunkMeshEntry>(
            build_chunk_mesh(rebuild_water_chunk.x, rebuild_water_chunk.y, rebuild_water_chunk.z, 0u));
        std::lock_guard<std::mutex> lk(cache_mtx_);
        meshes_[MeshKey{rebuild_water_chunk, 0u}] = std::move(m0);
    }
    return res;
}

HammerStrikeResult InfiniteWorldStreamer::strike_survey_hammer(float cam_lx, float cam_ly, float cam_lz, float dir_x,
                                                               float dir_y, float dir_z, bool excavate_rock,
                                                               FpsControllerState& ctrl) {
    HammerStrikeResult out{};
    ctrl.hammer_swing_phase = 1.0f;
    physics::PhysicsWorld::step_combat_swing(ctrl.hammer_combat_state, WorldTime{ctrl.combat_clock_ms}, true);

    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;

    // 1. Check close-quarters melee combat strike against HostilePredator entities (§11.2).
    {
        const float pgx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
        const float pgy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly;
        const float pgz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (auto& e : entities_) {
            if (!e.active || e.kind != InteractiveKind::HostilePredator) continue;
            const float dx = e.gx - pgx, dy = (e.gy + e.half_h_m) - pgy, dz = e.gz - pgz;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 3.25f || dist < 1e-3f) continue;
            if ((dx * ux + dy * uy + dz * uz) / dist < 0.45f) continue;

            e.hp -= 42.0f;
            e.windup_s = 0.0f;
            e.attack_cooldown_s = 0.75f;
            const float hdist = std::max(std::hypot(dx, dz), 1e-3f);
            e.gx += (dx / hdist) * 0.95f;
            e.gz += (dz / hdist) * 0.95f;
            out.hit_enemy = true;
            out.distance_m = dist;
            out.echo_distance_m = dist;
            if (e.hp <= 0.0f) {
                e.active = false;
                out.defeated_enemy = true;
                ++ctrl.defeated_predators;
                ctrl.health_hp = std::min(100.0f, ctrl.health_hp + 15.0f);
                out.report = "[COMBAT] Defeated " + e.name + "! Salvaged chitin & restorative gland (+15 HP)!";
            } else {
                char cbuf[140];
                std::snprintf(cbuf, sizeof(cbuf), "[COMBAT] Struck %s with Survey Hammer! (Predator HP: %.0f/%.0f)",
                              e.name.c_str(), e.hp, e.max_hp);
                out.report = cbuf;
            }
            return out;
        }
    }

    // 1b. Check direct kinetic hammer strike against LivePhysicsProp (XPBD Hanging Lanterns, Supply Crates, Spall
    // Boulders) (§11.3).
    if (!excavate_rock) {
        const float pgx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
        const float pgy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly;
        const float pgz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (auto& pp : physics_props_) {
            if (!pp.active || pp.home_chunk != origin_chunk_) continue;
            const float px = static_cast<float>(pp.body.pos_mm.x) * 0.001f;
            const float py = static_cast<float>(pp.body.pos_mm.y) * 0.001f;
            const float pz = static_cast<float>(pp.body.pos_mm.z) * 0.001f;
            const float dx = px - pgx, dy = py - pgy, dz = pz - pgz;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 3.15f || dist < 1e-3f) continue;
            if ((dx * ux + dy * uy + dz * uz) / dist < 0.78f) continue;

            const Vec3Mm imp_mN_s{static_cast<std::int64_t>(ux * 26'000.0f),
                                  static_cast<std::int64_t>(std::max(7'500.0f, uy * 18'000.0f + 8'500.0f)),
                                  static_cast<std::int64_t>(uz * 26'000.0f)};
            // Off-center impact lever arm induces realistic tumbling torque (r x J) via PhysicsWorld (§11.3).
            const Vec3Mm offset_mm{
                static_cast<std::int64_t>(-ux * static_cast<float>(pp.body.half_extents_mm.x) * 0.65f),
                static_cast<std::int64_t>(static_cast<float>(pp.body.half_extents_mm.y) * 0.55f),
                static_cast<std::int64_t>(-uz * static_cast<float>(pp.body.half_extents_mm.z) * 0.65f)};
            physics::PhysicsWorld::apply_impulse_at_offset_mm(pp.body, imp_mN_s, offset_mm);

            for (int sk = 0; sk < 8 && spark_particles_.size() < 96u; ++sk) {
                const float a = static_cast<float>(sk) * 0.785f;
                SparkBurstParticle sp{};
                sp.gx = px - ux * 0.15f;
                sp.gy = py;
                sp.gz = pz - uz * 0.15f;
                sp.vx = -ux * 2.2f + std::cos(a) * 2.4f;
                sp.vy = 1.8f + (sk & 1) * 1.4f;
                sp.vz = -uz * 2.2f + std::sin(a) * 2.4f;
                sp.life_s = sp.max_life_s = 0.42f;
                spark_particles_.push_back(sp);
            }

            out.hit_prop = true;
            out.distance_m = dist;
            out.echo_distance_m = dist;
            out.report =
                (pp.kind == PhysicsPropKind::HangingLantern)
                    ? "[PHYSICS] Struck XPBD Chain-Suspended Brass Lantern — swinging shadows cast across chamber!"
                    : ((pp.kind == PhysicsPropKind::SupplyCrate)
                           ? "[PHYSICS] Struck Wooden Expedition Supply Crate — millimetre rigid-body impulse applied!"
                           : "[PHYSICS] Struck Loose Karst Spall Boulder — rolling on millimetre SDF floor!");
            return out;
        }
    }

    // Authoritative acoustic ray-march & hollow-wall drumminess (< 1.8 m) via PhysicsWorld (§11.2, §14.1).
    const Vec3Mm probe_origin_mm{static_cast<std::int64_t>(std::llround(cam_lx * 1000.0)),
                                 static_cast<std::int64_t>(std::llround(cam_ly * 1000.0)),
                                 static_cast<std::int64_t>(std::llround(cam_lz * 1000.0))};
    const Vec3Mm probe_dir_q16{static_cast<std::int64_t>(std::llround(ux * 65536.0)),
                               static_cast<std::int64_t>(std::llround(uy * 65536.0)),
                               static_cast<std::int64_t>(std::llround(uz * 65536.0))};
    std::uint16_t hit_mat = 0u;
    auto probe_sdf_mm = [&](Vec3Mm p_mm) -> std::int64_t {
        std::uint16_t m = 0u;
        const float d =
            eval_local_collision_sdf(static_cast<float>(p_mm.x) * 0.001f, static_cast<float>(p_mm.y) * 0.001f,
                                     static_cast<float>(p_mm.z) * 0.001f, &m, nullptr);
        if (d >= 0.0f) hit_mat = m;
        return static_cast<std::int64_t>(std::llround(d * 1000.0f));
    };
    const auto echo_probe =
        physics::PhysicsWorld::survey_hammer_echolocation_probe(probe_origin_mm, probe_dir_q16, probe_sdf_mm, 36'000LL);
    const float first_hit_t = echo_probe.hit_surface ? (static_cast<float>(echo_probe.distance_mm) * 0.001f) : -1.0f;

    if (first_hit_t < 0.0f) {
        out.echo_distance_m = 34.0f;
        out.report = "[ECHO] Deep abyssal void ahead (>34 m echo)";
        return out;
    }

    out.echo_distance_m = first_hit_t;
    if (first_hit_t > 3.3f) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "[ECHO] Hammer impulse reflected off rock at %.1f m (%.1f ms)", first_hit_t,
                      (2.0f * first_hit_t / 343.0f) * 1000.0f);
        out.report = buf;
        return out;
    }

    out.hit_rock = true;
    out.hit_crystal = (hit_mat == 4u);
    out.distance_m = first_hit_t;

    // Emit incandescent flint / pyrite / crystal spark shower at hammer impact point.
    {
        const float hgx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx + ux * (first_hit_t - 0.08f);
        const float hgy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly + uy * (first_hit_t - 0.08f);
        const float hgz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz + uz * (first_hit_t - 0.08f);
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (int sk = 0; sk < 10 && spark_particles_.size() < 96u; ++sk) {
            const float a = static_cast<float>(sk) * 0.6283f + first_hit_t;
            SparkBurstParticle sp{};
            sp.gx = hgx;
            sp.gy = hgy;
            sp.gz = hgz;
            sp.vx = -ux * 2.4f + std::cos(a) * (1.5f + 0.35f * static_cast<float>(sk & 3));
            sp.vy = -uy * 1.6f + 1.6f + 0.45f * static_cast<float>(sk % 3);
            sp.vz = -uz * 2.4f + std::sin(a) * (1.5f + 0.35f * static_cast<float>(sk & 3));
            sp.life_s = sp.max_life_s = 0.46f;
            if (out.hit_crystal) {
                sp.r = 0.55f;
                sp.g = 1.65f;
                sp.b = 2.15f;
            } else if (hit_mat == 8u) {
                sp.r = 2.35f;
                sp.g = 1.55f;
                sp.b = 0.42f;
            } else {
                sp.r = 2.05f;
                sp.g = 1.15f;
                sp.b = 0.36f;
            }
            spark_particles_.push_back(sp);
        }
    }

    out.hollow_behind = echo_probe.hollow_behind_wall;
    out.wall_thickness_m = static_cast<float>(echo_probe.wall_thickness_mm) * 0.001f;

    if (excavate_rock) {
        const double hit_gx =
            static_cast<double>(origin_chunk_.x) * kChunkM + static_cast<double>(cam_lx + ux * first_hit_t);
        const double hit_gy =
            static_cast<double>(origin_chunk_.y) * kChunkM + static_cast<double>(cam_ly + uy * first_hit_t);
        const double hit_gz =
            static_cast<double>(origin_chunk_.z) * kChunkM + static_cast<double>(cam_lz + uz * first_hit_t);
        const Vec3Mm g_mm{static_cast<std::int64_t>(std::llround(hit_gx * 1000.0)),
                          static_cast<std::int64_t>(std::llround(hit_gy * 1000.0)),
                          static_cast<std::int64_t>(std::llround(hit_gz * 1000.0))};
        const ChunkCoord3D hc{floor_div(g_mm.x, kChunkExtentMm), floor_div(g_mm.y, kChunkExtentMm),
                              floor_div(g_mm.z, kChunkExtentMm)};
        const Vec3Mm loc_mm{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                            floor_mod(g_mm.z, kChunkExtentMm)};

        geometry::SdfEditDelta carve{};
        carve.kind = geometry::SdfEditKind::CarveSphere;
        carve.local_center_mm = loc_mm;
        carve.radius_mm = 1150;
        apply_chunk_edit(hc, carve);

        // Evaluate Hoek-Brown arch stability degradation from over-excavation (§8.3.1).
        const auto hplan = ensure_plan(hc.x, hc.y, hc.z);
        const float base_sf =
            std::clamp(1.12f + (static_cast<float>(hplan->geo.effective_gsi) - 35.0f) * 0.038f, 1.08f, 3.80f);
        bool do_collapse = false;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            const std::uint32_t bores = ++chunk_excavations_[hc];
            const std::uint32_t shored = chunk_shoring_count_.count(hc) ? chunk_shoring_count_.at(hc) : 0u;
            const bool already_col = chunk_collapsed_.count(hc) ? chunk_collapsed_[hc] : false;
            out.post_strike_sf =
                already_col
                    ? (1.85f + static_cast<float>(shored) * 0.60f)
                    : std::max(0.70f, base_sf + static_cast<float>(shored) * 0.60f - static_cast<float>(bores) * 0.42f);
            if (!already_col && out.post_strike_sf < 1.00f) {
                chunk_collapsed_[hc] = true;
                do_collapse = true;
                out.triggered_collapse = true;
                out.post_strike_sf = 1.85f;
            }
        }

        if (do_collapse) {
            // Carve stable upward breakout arch dome, deposit conserved 3D talus mound & spawn live falling spall
            // boulders.
            geometry::SdfEditDelta breakout{};
            breakout.kind = geometry::SdfEditKind::CarveSphere;
            breakout.local_center_mm =
                Vec3Mm{loc_mm.x, std::min<std::int64_t>(kChunkExtentMm - 1800, loc_mm.y + 1650), loc_mm.z};
            breakout.radius_mm = 1650;
            apply_chunk_edit(hc, breakout);

            const float fl_y = eval_chamber_floor_y(*hplan, static_cast<float>(hit_gx), static_cast<float>(hit_gz));
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                talus_mounds_.push_back(
                    TalusMound{hc, static_cast<float>(hit_gx), fl_y, static_cast<float>(hit_gz), 1.35f});
                for (int bi = 0; bi < 2 && physics_props_.size() < 512u; ++bi) {
                    LivePhysicsProp spall{};
                    spall.home_chunk = hc;
                    spall.kind = PhysicsPropKind::SpallBoulder;
                    spall.body.id = next_phys_prop_id_++;
                    spall.body.shape = physics::RigidShapeKind::Sphere;
                    spall.body.half_extents_mm = {260, 260, 260};
                    spall.body.mass_g = 24'000;
                    spall.body.restitution_u16 = 16'384;
                    spall.body.friction_u16 = 39'321;
                    spall.body.cross_section_cm2 = 2'100;
                    spall.body.pos_mm = Vec3Mm{g_mm.x + (bi == 0 ? -420LL : 420LL),
                                               g_mm.y + 950LL + static_cast<std::int64_t>(bi) * 380LL,
                                               g_mm.z + (bi == 0 ? 320LL : -320LL)};
                    spall.body.prev_pos_mm = spall.body.pos_mm;
                    physics_props_.push_back(spall);
                }
            }
            if (first_hit_t < 3.6f) {
                apply_player_damage(ctrl, 24.0f, "Hoek-Brown roof arch spall collapse");
                ctrl.stagger_timer_s = 0.55f;
                ctrl.camera_dip_vel += 3.6f;
                ctrl.camera_roll_rad = 0.15f;
            }
        }

        // Rebuild excavated chunk LOD0 immediately
        auto fresh = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(hc.x, hc.y, hc.z, 0u));
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            meshes_[MeshKey{hc, 0u}] = std::move(fresh);
            if (hit_mat == 8u) {
                ++ctrl.collected_ore;
                out.yielded_ore = true;
            }
        }
        out.carved_voxel = true;
        if (out.triggered_collapse) {
            out.report =
                "[COLLAPSE!] Over-mining dropped Hoek-Brown SF < 1.0 — roof caved into breakout arch & talus mound!";
        } else if (out.post_strike_sf < 1.30f) {
            char sbuf[160];
            std::snprintf(sbuf, sizeof(sbuf),
                          "[ROCK-STRESS!] Excavated bore — Warning: Roof Arch SF=%.2f groaning near collapse!",
                          out.post_strike_sf);
            out.report = sbuf;
        } else {
            out.report = out.yielded_ore ? "[EXCAVATE] Excavated 1.15m bore & extracted Chalcopyrite Sulfide Ore!"
                                         : "[EXCAVATE] Excavated 1.15m rock bore into persistent SparseChunkVolume!";
        }
    } else if (out.hollow_behind) {
        char buf[128];
        std::snprintf(buf, sizeof(buf),
                      "[DRUMMY!] Hollow chamber detected %.2f m behind rock wall! (Press R to breach)",
                      out.wall_thickness_m);
        out.report = buf;
    } else {
        out.report = "[SOLID] Dense intact host rock (>2.0 m overburden).";
    }
    return out;
}

void InfiniteWorldStreamer::throw_flare_or_stone(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_y,
                                                 float dir_z, bool is_flare) {
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    ThrownProjectile p{};
    p.gx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx + (dir_x / dl) * 0.55f;
    p.gy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly - 0.12f + (dir_y / dl) * 0.55f;
    p.gz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz + (dir_z / dl) * 0.55f;
    p.vx = (dir_x / dl) * 13.5f;
    p.vy = (dir_y / dl) * 13.5f + 1.8f;
    p.vz = (dir_z / dl) * 13.5f;
    p.is_flare = is_flare;
    p.life_s = 28.0f;

    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (projectiles_.size() >= 16u) projectiles_.erase(projectiles_.begin());
    projectiles_.push_back(p);
}

bool InfiniteWorldStreamer::place_chalk_blaze(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_y,
                                              float dir_z, std::uint8_t symbol) {
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;
    for (int step = 0; step <= 30; ++step) {
        const float t = 0.3f + static_cast<float>(step) * 0.12f;
        if (t > 3.8f) break;
        const float px = cam_lx + ux * t, py = cam_ly + uy * t, pz = cam_lz + uz * t;
        if (eval_local_sdf(px, py, pz) >= 0.0f) {
            const auto n = eval_local_sdf_grad(px, py, pz);
            std::lock_guard<std::mutex> lk(cache_mtx_);
            if (chalk_blazes_.size() >= 64u) chalk_blazes_.erase(chalk_blazes_.begin());
            chalk_blazes_.push_back(ChalkBlazeMark{origin_chunk_, px + n[0] * 0.05f, py + n[1] * 0.05f,
                                                   pz + n[2] * 0.05f, n[0], n[1], n[2], symbol});
            return true;
        }
    }
    return false;
}

bool InfiniteWorldStreamer::erect_timber_shoring(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_z,
                                                 std::string* out_status) {
    const float hlen = std::hypot(dir_x, dir_z);
    const float ux = (hlen > 1e-4f) ? (dir_x / hlen) : 0.0f;
    const float uz = (hlen > 1e-4f) ? (dir_z / hlen) : -1.0f;
    const float px = cam_lx + ux * 1.55f;
    const float pz = cam_lz + uz * 1.55f;
    if (eval_local_sdf(px, cam_ly - 0.35f, pz) >= -0.20f) {
        if (out_status) *out_status = "[SHORING] Need open chamber headroom in front of you to erect timber shoring!";
        return false;
    }

    float fl_ly = cam_ly - 1.68f;
    for (int step = 0; step <= 29; ++step) {
        const float s = 0.2f + static_cast<float>(step) * 0.15f;
        if (s > 4.5f) break;
        if (eval_local_sdf(px, cam_ly - s, pz) >= 0.0f) {
            fl_ly = cam_ly - s;
            break;
        }
    }
    float cl_ly = fl_ly + 4.4f;
    for (int step = 0; step <= 54; ++step) {
        const float s = 0.4f + static_cast<float>(step) * 0.20f;
        if (s > 11.0f) break;
        if (eval_local_sdf(px, cam_ly + s, pz) >= 0.0f) {
            cl_ly = cam_ly + s;
            break;
        }
    }
    if (cl_ly - fl_ly < 1.6f || cl_ly - fl_ly > 11.5f) {
        if (out_status) *out_status = "[SHORING] Roof span unsuitable for standard timber shoring post (>11.5 m void).";
        return false;
    }

    const float ox = static_cast<float>(origin_chunk_.x) * kChunkM;
    const float oy = static_cast<float>(origin_chunk_.y) * kChunkM;
    const float oz = static_cast<float>(origin_chunk_.z) * kChunkM;
    float new_sf = 2.4f;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (shoring_posts_.size() >= 64u) shoring_posts_.erase(shoring_posts_.begin());
        shoring_posts_.push_back(TimberShoringPost{origin_chunk_, ox + px, oy + fl_ly, oy + cl_ly, oz + pz});
        ++chunk_shoring_count_[origin_chunk_];
    }
    const FpsControllerState dummy{};
    new_sf = sample_local_environment(cam_lx, cam_ly, cam_lz, dummy, 0.0f).safety_factor;
    if (out_status) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "[SHORING] Erected mortised floor-to-ceiling Timber Shoring Post (+0.60 Hoek-Brown SF -> %.2f)!",
                      new_sf);
        *out_status = buf;
    }
    return true;
}

std::vector<LivePhysicsProp> InfiniteWorldStreamer::snapshot_physics_props() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return physics_props_;
}

std::size_t InfiniteWorldStreamer::shoring_post_count(ChunkCoord3D c) const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    const auto it = chunk_shoring_count_.find(c);
    return (it != chunk_shoring_count_.end()) ? static_cast<std::size_t>(it->second) : 0u;
}

} // namespace islwe::runtime
