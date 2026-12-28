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
    const ChunkCoord3D cur_origin = origin_chunk();
    const auto cp = ensure_plan(cur_origin.x, cur_origin.y, cur_origin.z);
    const float h_above_floor = cam_ly - cp->floor_ly;

    // 3-Zone Buoyancy Gas Stratification (§9.1, AP4-A5, AP4-D1):
    // Prefer authoritative World::Hcal (SpatialGasGrid -> HydroChamberNode) when attached.
    out.gas_zone = (h_above_floor < 0.85f || ctrl.crawling) ? 0 : ((h_above_floor > 3.8f) ? 2 : 1);
    out.o2_pct = 20.8f;
    out.ch4_pct = 0.0f;
    out.co2_pct = 0.05f;
    bool sampled_auth_gas = false;
    if (attached_world_ != nullptr) {
        auto try_sample_world_gas = [&](simulation::SafetyLampReading& lr_out) -> bool {
            if (auto git = attached_world_->Hcal.gas_grids.find(cur_origin);
                git != attached_world_->Hcal.gas_grids.end() && git->second.active) {
                lr_out = simulation::sample_spatial_gas_lamp(git->second, cam_lx,
                                                             static_cast<std::uint8_t>(out.gas_zone), cam_lz);
                return true;
            }
            for (const auto& ch : attached_world_->Hcal.chambers) {
                if (ch.chunk == cur_origin) {
                    lr_out = simulation::evaluate_safety_lamp(ch, static_cast<std::uint8_t>(out.gas_zone));
                    return true;
                }
            }
            return false;
        };
        simulation::SafetyLampReading lr{};
        sampled_auth_gas = try_sample_world_gas(lr);
        if (!sampled_auth_gas) {
            // Auto-sync unvisited chunk into attached authoritative World::Hcal so live play never uses hardcoded
            // fallbacks (1.12)
            sync_chunk_to_world(*attached_world_, cur_origin);
            sampled_auth_gas = try_sample_world_gas(lr);
        }
        if (sampled_auth_gas) {
            out.o2_pct = static_cast<float>(lr.o2_permille) * 0.1f;
            out.ch4_pct = static_cast<float>(lr.ch4_permille) * 0.1f;
            out.co2_pct = static_cast<float>(lr.co2_permille) * 0.1f;
            out.ch4_halo = std::clamp(static_cast<float>(lr.methane_halo_q16) / 65536.0f, 0.0f, 0.95f);
            out.lamp_choked = lr.flame_extinguished;
        }
    }
    if (attached_world_ == nullptr && !sampled_auth_gas) {
        // Standalone unattached preview only (never executed when attached to an authoritative World, 1.12)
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
        if (cp->archetype == ChunkArchetype::DelverMine && cp->has_mine_plan &&
            cp->mine_plan_v3.base.has_ventilation_brattices && !cp->mine_plan_v3.base.abandoned) {
            out.ch4_pct *= 0.55f;
        }
        out.ch4_halo = std::clamp(out.ch4_pct / 5.0f, 0.0f, 0.95f);
        out.lamp_choked = (out.o2_pct < 12.5f);
    }

    const float gsi = static_cast<float>(cp->geo.effective_gsi);
    const float base_sf = std::clamp(1.12f + (gsi - 35.0f) * 0.038f, 1.08f, 3.80f);
    out.wind_speed_mps = std::sqrt(cp->wind_vx * cp->wind_vx + cp->wind_vy * cp->wind_vy + cp->wind_vz * cp->wind_vz);
    if (attached_world_ != nullptr) {
        std::size_t ch_i = SIZE_MAX;
        for (std::size_t i = 0; i < attached_world_->Hcal.chambers.size(); ++i) {
            if (attached_world_->Hcal.chambers[i].chunk == cur_origin) {
                ch_i = i;
                break;
            }
        }
        if (ch_i != SIZE_MAX) {
            std::int64_t peak_air = 0;
            for (const auto& ed : attached_world_->Hcal.conduits) {
                if (ed.node_a == ch_i || ed.node_b == ch_i) {
                    peak_air =
                        std::max<std::int64_t>(peak_air, static_cast<std::int64_t>(std::llabs(ed.last_air_flux_mL)));
                }
            }
            if (peak_air > 0) {
                out.wind_speed_mps =
                    std::max(out.wind_speed_mps, std::min(8.5f, static_cast<float>(peak_air) * 0.0005f));
            }
        }
    }
    out.wind_az_rad = det_atan2_f(cp->wind_vx, -cp->wind_vz) - cam_yaw;
    out.compass_dev_deg = cp->compass_deviation_deg;

    if (cp->has_water && cp->portal_down) {
        out.near_waterfall = true;
        out.waterfall_az_rad = det_atan2_f(cp->down_shaft_lx - cam_lx, -(cp->down_shaft_lz - cam_lz)) - cam_yaw;
    } else if (cp->portal_up) {
        const auto above = ensure_plan(cur_origin.x, cur_origin.y + 1, cur_origin.z);
        if (above->has_water && above->portal_down) {
            out.near_waterfall = true;
            out.waterfall_az_rad = det_atan2_f(cp->up_shaft_lx - cam_lx, -(cp->up_shaft_lz - cam_lz)) - cam_yaw;
        }
    }

    // Ambient cavern temperature derived directly from GeologySample::temperature_mK (§5.1, AP3-D7)
    const float geo_temp_c = std::clamp(static_cast<float>(cp->geo.temperature_mK - 273'150) * 0.001f, -5.0f, 120.0f);
    out.ambient_temp_c = geo_temp_c;
    const bool hydrothermal =
        (cp->geo.intrusion.thermal_plume_mK > 2000 || cp->archetype == ChunkArchetype::AbyssalVentChamber ||
         cp->archetype == ChunkArchetype::LavaTubeGallery);
    out.water_temp_c =
        hydrothermal ? std::clamp(geo_temp_c + 4.0f, 18.0f, 95.0f) : std::clamp(geo_temp_c - 3.2f, 4.0f, 45.0f);
    out.radiant_heat_kw = ctrl.lantern_lit ? 0.28f : 0.0f;
    for (const auto& lp : cp->lights) {
        if (lp.r > lp.b * 1.25f) {
            const float d2 = (cam_lx - lp.lx) * (cam_lx - lp.lx) + (cam_ly - lp.ly) * (cam_ly - lp.ly) +
                             (cam_lz - lp.lz) * (cam_lz - lp.lz);
            if (d2 < 36.0f) out.radiant_heat_kw += (lp.intensity * 1.35f) / (1.0f + 0.35f * d2);
        }
    }

    const Vec3Mm player_mm = chunk_local_f_to_mm(cur_origin, cam_lx, cam_ly, cam_lz);
    bool sampled_auth_sf = false;
    if (attached_world_ != nullptr) {
        for (const auto& sp : attached_world_->Rho.spans) {
            if (sp.chunk == cur_origin) {
                const std::int64_t sf_q16 = simulation::structure::compute_hoek_brown_sf_q16(sp);
                out.safety_factor = std::clamp(static_cast<float>(sf_q16) / 65536.0f, 0.50f, 8.00f);
                sampled_auth_sf = true;
                break;
            }
        }
    }
    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (!sampled_auth_sf) {
        const std::uint32_t shored = chunk_shoring_count_.count(cur_origin) ? chunk_shoring_count_.at(cur_origin) : 0u;
        if (chunk_collapsed_.count(cur_origin) && chunk_collapsed_.at(cur_origin)) {
            out.safety_factor = 1.85f + static_cast<float>(shored) * 0.60f;
        } else {
            const std::uint32_t bores = chunk_excavations_.count(cur_origin) ? chunk_excavations_.at(cur_origin) : 0u;
            out.safety_factor = std::clamp(
                base_sf + static_cast<float>(shored) * 0.60f - static_cast<float>(bores) * 0.42f, 0.75f, 4.50f);
        }
    }
    for (const auto& e : entities_) {
        if (e.active && e.kind == InteractiveKind::HostilePredator) {
            const float dx = static_cast<float>(player_mm.x - e.pos_mm.x) * 0.001f;
            const float dz = static_cast<float>(player_mm.z - e.pos_mm.z) * 0.001f;
            const float d = det_hypot_f(dx, dz);
            if (d < 18.0f) {
                const float threat = std::clamp((18.0f - d) / 14.0f, 0.0f, 1.0f) *
                                     ((e.alerted_sound || e.alerted_sight) ? 65536.0f : 36000.0f);
                out.nearest_danger_q16 = std::max(out.nearest_danger_q16, threat);
            }
        }
    }
    return out;
}

const char* InfiniteWorldStreamer::chalk_blaze_symbol_name(std::uint8_t sym) noexcept {
    switch (sym % 7u) {
    case 0u:
        return "ARROW_N";
    case 1u:
        return "GAS";
    case 2u:
        return "SUMP";
    case 3u:
        return "UNSTABLE";
    case 4u:
        return "CLAN_DELVER";
    case 5u:
        return "CLAN_DEEPFOLK";
    case 6u:
        return "CLAN_WARDEN";
    default:
        return "ARROW_N";
    }
}

std::uint8_t InfiniteWorldStreamer::chalk_blaze_symbol_from_name(std::string_view tag) noexcept {
    if (tag == "GAS") return 1u;
    if (tag == "SUMP") return 2u;
    if (tag == "UNSTABLE" || tag == "HAZARD") return 3u;
    if (tag == "CLAN_DELVER") return 4u;
    if (tag == "CLAN_DEEPFOLK") return 5u;
    if (tag == "CLAN_WARDEN") return 6u;
    return 0u;
}

std::int32_t InfiniteWorldStreamer::total_guideline_paid_mm() const noexcept {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    std::int64_t total = 0;
    for (std::size_t i = 1u; i < guideline_anchors_.size(); ++i) {
        const auto& a = guideline_anchors_[i - 1u].pos_mm;
        const auto& b = guideline_anchors_[i].pos_mm;
        const std::int64_t dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
        total += static_cast<std::int64_t>(
            isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz))));
    }
    return static_cast<std::int32_t>(std::min<std::int64_t>(total, 1'000'000LL));
}

bool InfiniteWorldStreamer::anchor_guideline_piton(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_y,
                                                   float dir_z, std::int32_t* rope_remaining_mm,
                                                   std::string* out_status) {
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;
    float ax = cam_lx, ay = cam_ly - 1.25f, az = cam_lz;
    for (int step = 0; step <= 23; ++step) {
        const float t = 0.4f + static_cast<float>(step) * 0.14f;
        if (t > 3.6f) break;
        if (eval_local_sdf(cam_lx + ux * t, cam_ly + uy * t, cam_lz + uz * t) <= 0.0f) {
            ax = cam_lx + ux * (t - 0.06f);
            ay = cam_ly + uy * (t - 0.06f);
            az = cam_lz + uz * (t - 0.06f);
            break;
        }
    }
    const ChunkCoord3D cur_origin = origin_chunk();
    const Vec3Mm end_mm = chunk_local_f_to_mm(cur_origin, ax, ay, az);
    Vec3Mm start_mm = end_mm;
    std::int32_t seg_len_mm = 0;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        std::int64_t paid_before = 0;
        for (std::size_t i = 1u; i < guideline_anchors_.size(); ++i) {
            const auto& a = guideline_anchors_[i - 1u].pos_mm;
            const auto& b = guideline_anchors_[i].pos_mm;
            const std::int64_t dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
            paid_before += static_cast<std::int64_t>(
                isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz))));
        }
        if (!guideline_anchors_.empty()) {
            start_mm = guideline_anchors_.back().pos_mm;
            const std::int64_t dxg = end_mm.x - start_mm.x;
            const std::int64_t dyg = end_mm.y - start_mm.y;
            const std::int64_t dzg = end_mm.z - start_mm.z;
            seg_len_mm = static_cast<std::int32_t>(std::min<std::int64_t>(
                200'000LL, static_cast<std::int64_t>(isqrt128(wide_add(
                               wide_add(wide_mul_i64(dxg, dxg), wide_mul_i64(dyg, dyg)), wide_mul_i64(dzg, dzg))))));
        } else {
            seg_len_mm = 1'000; // 1.0 m initial anchor tie-off
        }
        // Enforce strict 100 m (100,000 mm) rope coil limit (§12.3 good.rope_coil, AP3-A8)
        const std::int64_t avail_mm =
            rope_remaining_mm ? static_cast<std::int64_t>(*rope_remaining_mm) : (100'000LL - paid_before);
        if (seg_len_mm > avail_mm || paid_before + seg_len_mm > 100'000LL) {
            if (out_status) {
                char rbuf[160];
                std::snprintf(rbuf, sizeof(rbuf),
                              "[GUIDELINE] Refused: segment %.1f m exceeds 100.0 m rope coil limit (%.1f m left)!",
                              static_cast<float>(seg_len_mm) * 0.001f,
                              static_cast<float>(std::max<std::int64_t>(0LL, avail_mm)) * 0.001f);
                *out_status = rbuf;
            }
            return false;
        }
        if (rope_remaining_mm) *rope_remaining_mm = static_cast<std::int32_t>(avail_mm - seg_len_mm);
        if (guideline_anchors_.size() >= 48u) guideline_anchors_.erase(guideline_anchors_.begin());
        guideline_anchors_.push_back(GuidelineAnchor{end_mm});
    }
    if (attached_world_ != nullptr) {
        simulation::RecordedCommand gcmd{};
        gcmd.command_type = "guideline";
        gcmd.chunk = cur_origin;
        gcmd.arg0 = end_mm.x;
        gcmd.arg1 = end_mm.y;
        gcmd.arg2 = end_mm.z;
        gcmd.arg3 = seg_len_mm;
        gcmd.tag = std::to_string(start_mm.x) + "," + std::to_string(start_mm.y) + "," + std::to_string(start_mm.z);
        dispatch_world_command(*attached_world_, std::move(gcmd));
    }
    if (out_status) {
        const float rem_m = rope_remaining_mm
                                ? (static_cast<float>(*rope_remaining_mm) * 0.001f)
                                : (static_cast<float>(std::max(0, 100'000 - total_guideline_paid_mm())) * 0.001f);
        char gbuf[160];
        std::snprintf(gbuf, sizeof(gbuf), "[GUIDELINE] Anchored steel piton (+%.1f m line, %.1f m remaining on coil)!",
                      static_cast<float>(seg_len_mm) * 0.001f, rem_m);
        *out_status = gbuf;
    }
    return true;
}

std::string InfiniteWorldStreamer::inspect_survey_transit(float cam_lx, float cam_ly, float cam_lz, float yaw,
                                                          float pitch) {
    const float ux = det_sin_f(yaw) * det_cos_f(pitch);
    const float uy = det_sin_f(pitch);
    const float uz = -det_cos_f(yaw) * det_cos_f(pitch);
    float range_m = 48.0f;
    for (int step = 0; step <= 192; ++step) {
        const float t = 0.3f + static_cast<float>(step) * 0.25f;
        if (t > 48.0f) break;
        if (eval_local_collision_sdf(cam_lx + ux * t, cam_ly + uy * t, cam_lz + uz * t) <= 0.0f) {
            range_m = t;
            break;
        }
    }
    float az_deg = yaw * (180.0f / kPiF);
    while (az_deg >= 360.0f)
        az_deg -= 360.0f;
    while (az_deg < 0.0f)
        az_deg += 360.0f;
    const float inc_deg = pitch * (180.0f / kPiF);
    const ChunkCoord3D cur_origin = origin_chunk();
    const auto cp = ensure_plan(cur_origin.x, cur_origin.y, cur_origin.z);
    const auto& rock = generation::geology::rock_unit_by_id(cp->geo.rock_id);
    const FpsControllerState dummy{};
    const auto env = sample_local_environment(cam_lx, cam_ly, cam_lz, dummy, yaw);
    char buf[220];
    std::snprintf(buf, sizeof(buf),
                  "[TRANSIT] Gyro Az %.1f deg | Inc %+.1f deg | Range %.1f m | %.*s | Hoek-Brown SF=%.2f | Zone%d "
                  "O2=%.1f%% CH4=%.1f%%",
                  az_deg, inc_deg, range_m, static_cast<int>(rock.logical_id.size()), rock.logical_id.data(),
                  env.safety_factor, env.gas_zone, env.o2_pct, env.ch4_pct);
    // Record accurate gyroscopic transit chunk entry into subjective epistemic channel Kappa (§12.3, AP3-A8)
    if (attached_world_ != nullptr) {
        simulation::RecordedCommand tcmd{};
        tcmd.command_type = "transit_survey";
        tcmd.chunk = cur_origin;
        tcmd.arg0 = static_cast<std::int64_t>(std::llround(az_deg * 1000.0f));
        tcmd.arg1 = static_cast<std::int64_t>(std::llround(inc_deg * 1000.0f));
        tcmd.arg2 = static_cast<std::int64_t>(std::llround(range_m * 1000.0f));
        tcmd.tag = buf;
        dispatch_world_command(*attached_world_, std::move(tcmd));
    }
    return buf;
}

namespace {

template <typename EvalFn> bool has_direct_los_5pt(EvalFn&& eval_sdf_mm, Vec3Mm player_mm, Vec3Mm target_mm) {
    static constexpr std::array<double, 5> kLosSamples = {{0.20, 0.35, 0.50, 0.65, 0.80}};
    for (double t : kLosSamples) {
        const Vec3Mm p_mm{
            player_mm.x + static_cast<std::int64_t>(std::llround(static_cast<double>(target_mm.x - player_mm.x) * t)),
            player_mm.y + static_cast<std::int64_t>(std::llround(static_cast<double>(target_mm.y - player_mm.y) * t)),
            player_mm.z + static_cast<std::int64_t>(std::llround(static_cast<double>(target_mm.z - player_mm.z) * t))};
        if (eval_sdf_mm(p_mm) <= -0.05f) {
            return false;
        }
    }
    return true;
}

} // namespace

std::string InfiniteWorldStreamer::peek_interaction_prompt(float cam_lx, float cam_ly, float cam_lz, float dir_x,
                                                           float dir_y, float dir_z) {
    const Vec3Mm player_mm = chunk_local_f_to_mm(origin_chunk(), cam_lx, cam_ly, cam_lz);

    constexpr float kMeleeReachM = 3.50f;
    struct PromptCandidate {
        float score{0.0f};
        InteractiveKind kind{InteractiveKind::NpcExplorer};
        std::string name;
        bool toggled{false};
        float hp{0.0f};
        Vec3Mm pos_mm{};
        std::int64_t half_h_mm{0};
    };
    std::vector<PromptCandidate> candidates;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& e : entities_) {
            if (!e.active) continue;
            const float dx = static_cast<float>(e.pos_mm.x - player_mm.x) * 0.001f;
            const float dy = static_cast<float>(e.pos_mm.y + e.half_h_mm - player_mm.y) * 0.001f;
            const float dz = static_cast<float>(e.pos_mm.z - player_mm.z) * 0.001f;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float max_dist = (e.kind == InteractiveKind::HostilePredator) ? kMeleeReachM : 3.8f;
            if (dist > max_dist || dist < 1e-3f) continue;
            const float cos_a = (dx * dir_x + dy * dir_y + dz * dir_z) / dist;
            if (cos_a < 0.55f) continue;
            const float score = dist * (1.35f - cos_a);
            if (score >= 4.2f) continue;
            candidates.push_back(PromptCandidate{score, e.kind, e.name, e.toggled, e.hp, e.pos_mm, e.half_h_mm});
        }
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const PromptCandidate& a, const PromptCandidate& b) { return a.score < b.score; });

    const PromptCandidate* best = nullptr;
    for (const auto& cand : candidates) {
        if (cand.kind == InteractiveKind::HostilePredator) {
            const std::int64_t center_h_mm = std::max<std::int64_t>(cand.half_h_mm, 350LL);
            const Vec3Mm enemy_center_mm{cand.pos_mm.x, cand.pos_mm.y + center_h_mm, cand.pos_mm.z};
            if (!has_direct_los_5pt([this](Vec3Mm p) { return eval_world_sdf_global_mm(p); }, player_mm,
                                    enemy_center_mm)) {
                continue;
            }
        }
        best = &cand;
        break;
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
    const Vec3Mm player_mm = chunk_local_f_to_mm(origin_chunk(), cam_lx, cam_ly, cam_lz);

    ChunkCoord3D rebuild_water_chunk{};
    bool need_water_rebuild = false;
    std::vector<simulation::RecordedCommand> deferred_cmds;

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        auto move_gate = [&](ChunkCoord3D c, bool open, const char* tag) {
            start_gate_locked(c, open);
            std::vector<StableId> entries{gate_entry_id(c)};
            if (attached_world_ != nullptr) { // An entry from an older save must not contradict the gate's own
                for (const StableId id : old_gate_entries_locked(*attached_world_, c))
                    entries.push_back(id);
            }
            for (const StableId id : entries) {
                deferred_cmds.push_back(simulation::RecordedCommand{{},
                                                                    "door",
                                                                    static_cast<std::int64_t>(id.hi),
                                                                    static_cast<std::int64_t>(id.lo),
                                                                    open ? 1LL : 0LL,
                                                                    0,
                                                                    c,
                                                                    tag});
            }
        };
        float best_score = 4.2f;
        WorldInteractiveEntity* best = nullptr;
        for (auto& e : entities_) {
            if (!e.active) continue;
            const float dx = static_cast<float>(e.pos_mm.x - player_mm.x) * 0.001f;
            const float dy = static_cast<float>(e.pos_mm.y + e.half_h_mm - player_mm.y) * 0.001f;
            const float dz = static_cast<float>(e.pos_mm.z - player_mm.z) * 0.001f;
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
        res.has_source_pos = true;
        res.source_pos_mm = best->pos_mm;
        if (best->kind == InteractiveKind::NpcExplorer) {
            best->alert_hold_s = 5.0f;
            best->vx = 0.0f;
            best->vz = 0.0f;
            res.klatt_speech_text = best->speech_or_lore;
            res.voice_pitch_hz = (best->subtype == 2u) ? 108 : ((best->subtype == 0u) ? 118 : 148);
            res.prompt_or_status = "[VOICE] " + best->name + ": \"" + best->speech_or_lore + "\"";
            if (ctrl) ctrl->lamp_oil = std::min(100.0f, ctrl->lamp_oil + 25.0f);
        } else if (best->kind == InteractiveKind::PortcullisLever) {
            move_gate(best->home_chunk, !gate_open_locked(best->home_chunk), "");
            const std::uint8_t bit_mask = static_cast<std::uint8_t>(1u << (best->subtype & 3u));
            if (best->toggled)
                dungeon_unlocked_gate_mask_[best->home_chunk] |= bit_mask;
            else
                dungeon_unlocked_gate_mask_[best->home_chunk] &= static_cast<std::uint8_t>(~bit_mask);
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
            deferred_cmds.push_back(simulation::RecordedCommand{{},
                                                                "door",
                                                                static_cast<std::int64_t>(best->id.hi),
                                                                static_cast<std::int64_t>(best->id.lo),
                                                                best->toggled ? 1LL : 0LL,
                                                                0,
                                                                best->home_chunk,
                                                                "hoist"});
            res.gate_toggled = true;
            res.prompt_or_status =
                best->toggled ? "[HOIST] Counterweight released — iron hoist cage descending 32.8 m down shaft!"
                              : "[HOIST] Counterweight engaged — iron hoist cage ascending 32.8 m to collar!";
        } else if (best->kind == InteractiveKind::PressureTrap) {
            if (!best->toggled) {
                if (ctrl == nullptr || ctrl->piton_count == 0u) {
                    res.item_collected = false;
                    res.prompt_or_status =
                        "[TRAP] Disarming failed: requires 1 forged steel piton (good.climb_piton) to wedge flush.";
                } else {
                    best->toggled = true;
                    deferred_cmds.push_back(simulation::RecordedCommand{{},
                                                                        "door",
                                                                        static_cast<std::int64_t>(best->id.hi),
                                                                        static_cast<std::int64_t>(best->id.lo),
                                                                        1LL,
                                                                        0,
                                                                        best->home_chunk,
                                                                        "trap_wedged"});
                    res.item_collected = true;
                    if (ctrl) --ctrl->piton_count;
                    res.prompt_or_status =
                        "[DISARMED] Wedged bronze-rimmed pressure plate flush with a forged steel piton!";
                }
            } else {
                res.prompt_or_status = "[TRAP] Pressure plate is already safely wedged flush.";
            }
        } else if (best->kind == InteractiveKind::Minecart) {
            if (std::fabs(best->vz) > 0.25f || (ctrl != nullptr && ctrl->crouching)) {
                best->toggled = true;
                best->vz = 0.0f;
                res.minecart_pushed = false;
                res.prompt_or_status = "[HAULAGE] Mechanical shoe brake engaged — minecart locked on iron rails.";
            } else {
                best->toggled = false;
                const float push_sign = (dir_z >= 0.0f) ? 1.0f : -1.0f;
                best->vz = push_sign * 4.6f;
                res.minecart_pushed = true;
                res.prompt_or_status = "[HAULAGE] Released brake & shoved riveted ore minecart along iron rails!";
            }
        } else if (best->kind == InteractiveKind::CollectibleArtifact ||
                   best->kind == InteractiveKind::CollectibleMap || best->kind == InteractiveKind::CollectibleOre ||
                   best->kind == InteractiveKind::CollectibleOil) {
            best->active = false;
            deferred_cmds.push_back(simulation::RecordedCommand{{},
                                                                "entity_state",
                                                                static_cast<std::int64_t>(best->id.hi),
                                                                static_cast<std::int64_t>(best->id.lo),
                                                                0LL,
                                                                0LL,
                                                                best->home_chunk,
                                                                "collected@" + std::to_string(best->pos_mm.x) + "," +
                                                                    std::to_string(best->pos_mm.y) + "," +
                                                                    std::to_string(best->pos_mm.z)});
            res.item_collected = true;
            res.prompt_or_status = "[ACQUIRED] " + best->name + " — " + best->speech_or_lore;
            if (best->kind == InteractiveKind::CollectibleArtifact && best->id.hi == 0xD0C0ull) {
                const std::uint8_t bit_mask = static_cast<std::uint8_t>(1u << (best->subtype & 3u));
                dungeon_unlocked_gate_mask_[best->home_chunk] |= bit_mask;
                move_gate(best->home_chunk, true, "keyring_emblem");
                res.gate_toggled = true;
            }
            if (ctrl) {
                if (best->kind == InteractiveKind::CollectibleArtifact)
                    ++ctrl->collected_artifacts;
                else if (best->kind == InteractiveKind::CollectibleMap) {
                    ++ctrl->collected_maps;
                    // Resolve the actual NPC author in this chunk (or nearest NPC), never hardcoding (0,0) (2.11)
                    ObjectId author_id = best->id;
                    float best_npc_d2 = 1.0e18f;
                    for (const auto& cand : entities_) {
                        if (!cand.active || cand.kind != InteractiveKind::NpcExplorer) continue;
                        if (cand.home_chunk == best->home_chunk) {
                            author_id = cand.id;
                            break;
                        }
                        const float ndx = static_cast<float>(cand.pos_mm.x - best->pos_mm.x) * 0.001f;
                        const float ndz = static_cast<float>(cand.pos_mm.z - best->pos_mm.z) * 0.001f;
                        const float d2 = ndx * ndx + ndz * ndz;
                        if (d2 < best_npc_d2) {
                            best_npc_d2 = d2;
                            author_id = cand.id;
                        }
                    }
                    deferred_cmds.push_back(simulation::RecordedCommand{{},
                                                                        "acquire_map",
                                                                        static_cast<std::int64_t>(author_id.hi),
                                                                        static_cast<std::int64_t>(author_id.lo),
                                                                        0,
                                                                        0,
                                                                        best->home_chunk,
                                                                        best->speech_or_lore});
                } else if (best->kind == InteractiveKind::CollectibleOre) {
                    ++ctrl->collected_ore;
                    deferred_cmds.push_back(
                        simulation::RecordedCommand{{}, "pickup_good", 6, 1, 0, 0, best->home_chunk, {}});
                } else {
                    ctrl->lamp_oil = 100.0f;
                    deferred_cmds.push_back(
                        simulation::RecordedCommand{{}, "pickup_good", 10, 1, 0, 0, best->home_chunk, {}});
                }
            }
        } else if (best->kind == InteractiveKind::HarvestableFlora) {
            best->active = false;
            deferred_cmds.push_back(simulation::RecordedCommand{{},
                                                                "entity_state",
                                                                static_cast<std::int64_t>(best->id.hi),
                                                                static_cast<std::int64_t>(best->id.lo),
                                                                0LL,
                                                                0LL,
                                                                best->home_chunk,
                                                                "harvested@" + std::to_string(best->pos_mm.x) + "," +
                                                                    std::to_string(best->pos_mm.y) + "," +
                                                                    std::to_string(best->pos_mm.z)});
            res.item_collected = true;
            res.prompt_or_status = "[HARVESTED] " + best->name + " — " + best->speech_or_lore;
            if (ctrl) {
                ++ctrl->collected_flora;
                ctrl->health_hp = std::min(100.0f, ctrl->health_hp + 15.0f);
                ctrl->lamp_oil = std::min(100.0f, ctrl->lamp_oil + 20.0f);
                deferred_cmds.push_back(
                    simulation::RecordedCommand{{}, "pickup_good", 2, 2, 0, 0, best->home_chunk, {}});
                deferred_cmds.push_back(
                    simulation::RecordedCommand{{}, "pickup_good", 15, 1, 0, 0, best->home_chunk, {}});
                deferred_cmds.push_back(
                    simulation::RecordedCommand{{}, "pickup_good", 17, 1, 0, 0, best->home_chunk, {}});
            }
        } else {
            res.prompt_or_status = "[ECOLOGY] " + best->name + ": " + best->speech_or_lore;
        }
    }

    if (attached_world_ != nullptr) {
        for (auto& dc : deferred_cmds) {
            dispatch_world_command(*attached_world_, std::move(dc));
        }
    }

    if (res.water_changed) {
        const auto sp = ensure_plan(rebuild_water_chunk.x, rebuild_water_chunk.y, rebuild_water_chunk.z);
        float primary_d = 0.0f;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            primary_d = sluice_target_deltas_[rebuild_water_chunk];
            const float coupled_d = primary_d * 0.65f;
            if (sp->portal_n)
                sluice_target_deltas_[ChunkCoord3D{sp->coord.x, sp->coord.y, sp->coord.z - 1}] = coupled_d;
            if (sp->portal_s)
                sluice_target_deltas_[ChunkCoord3D{sp->coord.x, sp->coord.y, sp->coord.z + 1}] = coupled_d;
            if (sp->portal_w)
                sluice_target_deltas_[ChunkCoord3D{sp->coord.x - 1, sp->coord.y, sp->coord.z}] = coupled_d;
            if (sp->portal_e)
                sluice_target_deltas_[ChunkCoord3D{sp->coord.x + 1, sp->coord.y, sp->coord.z}] = coupled_d;
        }
        // Couple SluiceWheel directly into authoritative Hcal SluiceGate conduit & FlashFloodGrid surge (AP4-A1,
        // AP4-D1, 2.2)
        if (attached_world_ != nullptr) {
            auto find_ch = [&]() -> std::uint32_t {
                for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(attached_world_->Hcal.chambers.size()); ++i) {
                    if (attached_world_->Hcal.chambers[i].chunk == rebuild_water_chunk) return i;
                }
                return 0xFFFFFFFFu;
            };
            std::uint32_t ch_idx = find_ch();
            if (ch_idx == 0xFFFFFFFFu) {
                sync_chunk_to_world(*attached_world_, rebuild_water_chunk);
                ch_idx = find_ch();
            }
            const std::uint16_t target_ap = (primary_d > 0.0f) ? 65535u : 8192u;
            if (ch_idx < attached_world_->Hcal.chambers.size()) {
                bool matched_sluice = false;
                for (std::size_t ei = 0; ei < attached_world_->Hcal.conduits.size(); ++ei) {
                    const auto& cd = attached_world_->Hcal.conduits[ei];
                    const bool incident = (cd.node_a == ch_idx || cd.node_b == ch_idx);
                    if (incident && cd.model == world::HydraulicEdgeModelId::SluiceGate) {
                        matched_sluice = true;
                        simulation::RecordedCommand scmd{};
                        scmd.command_type = "sluice";
                        scmd.chunk = rebuild_water_chunk;
                        scmd.arg0 = static_cast<std::int64_t>(ei);
                        scmd.arg1 = static_cast<std::int64_t>(target_ap);
                        dispatch_world_command(*attached_world_, std::move(scmd));
                    }
                }
                if (!matched_sluice) {
                    for (std::size_t ei = 0; ei < attached_world_->Hcal.conduits.size(); ++ei) {
                        const auto& cd = attached_world_->Hcal.conduits[ei];
                        if (cd.node_a == ch_idx || cd.node_b == ch_idx) {
                            simulation::RecordedCommand scmd{};
                            scmd.command_type = "sluice";
                            scmd.chunk = rebuild_water_chunk;
                            scmd.arg0 = static_cast<std::int64_t>(ei);
                            scmd.arg1 = static_cast<std::int64_t>(target_ap);
                            dispatch_world_command(*attached_world_, std::move(scmd));
                        }
                    }
                }
                const std::int64_t surge_mL =
                    std::min<std::int64_t>(attached_world_->Hcal.chambers[ch_idx].water_mL / 8LL, 450'000LL);
                if (surge_mL > 0) {
                    simulation::RecordedCommand sgcmd{};
                    sgcmd.command_type = "surge";
                    sgcmd.chunk = rebuild_water_chunk;
                    sgcmd.arg0 = static_cast<std::int64_t>(ch_idx);
                    sgcmd.arg1 = 16;
                    sgcmd.arg2 = 16;
                    sgcmd.arg3 = surge_mL;
                    dispatch_world_command(*attached_world_, std::move(sgcmd));
                }
            }
        }
    }

    if (need_water_rebuild) {
        enqueue_chunk_mesh_rebuild(rebuild_water_chunk, 0u);
    }
    return res;
}

bool InfiniteWorldStreamer::toggle_nearest_sluice(float cam_lx, float cam_ly, float cam_lz, std::string* out_status) {
    const ChunkCoord3D oc = origin_chunk();
    const Vec3Mm player_mm = chunk_local_f_to_mm(oc, cam_lx, cam_ly, cam_lz);
    ChunkCoord3D target_chunk = oc;
    bool opened = false;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        WorldInteractiveEntity* best_sluice = nullptr;
        float best_d2 = 1.0e9f;
        for (auto& e : entities_) {
            if (!e.active || e.kind != InteractiveKind::SluiceWheel) continue;
            const float dx = static_cast<float>(e.pos_mm.x - player_mm.x) * 0.001f;
            const float dy = static_cast<float>(e.pos_mm.y - player_mm.y) * 0.001f;
            const float dz = static_cast<float>(e.pos_mm.z - player_mm.z) * 0.001f;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < best_d2) {
                best_d2 = d2;
                best_sluice = &e;
            }
        }
        if (best_sluice != nullptr) {
            best_sluice->toggled = !best_sluice->toggled;
            opened = best_sluice->toggled;
            target_chunk = best_sluice->home_chunk;
        } else {
            const float cur = sluice_target_deltas_.count(oc) ? sluice_target_deltas_[oc] : 0.0f;
            opened = (cur <= 0.0f);
            target_chunk = oc;
        }
        sluice_target_deltas_[target_chunk] = opened ? +0.46f : -0.34f;
    }

    const auto sp = ensure_plan(target_chunk.x, target_chunk.y, target_chunk.z);
    if (sp) {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        const float coupled_d = (opened ? +0.46f : -0.34f) * 0.65f;
        if (sp->portal_n) sluice_target_deltas_[ChunkCoord3D{sp->coord.x, sp->coord.y, sp->coord.z - 1}] = coupled_d;
        if (sp->portal_s) sluice_target_deltas_[ChunkCoord3D{sp->coord.x, sp->coord.y, sp->coord.z + 1}] = coupled_d;
        if (sp->portal_w) sluice_target_deltas_[ChunkCoord3D{sp->coord.x - 1, sp->coord.y, sp->coord.z}] = coupled_d;
        if (sp->portal_e) sluice_target_deltas_[ChunkCoord3D{sp->coord.x + 1, sp->coord.y, sp->coord.z}] = coupled_d;
    }
    if (attached_world_ != nullptr) {
        auto find_ch = [&]() -> std::uint32_t {
            for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(attached_world_->Hcal.chambers.size()); ++i) {
                if (attached_world_->Hcal.chambers[i].chunk == target_chunk) return i;
            }
            return 0xFFFFFFFFu;
        };
        std::uint32_t ch_idx = find_ch();
        if (ch_idx == 0xFFFFFFFFu) {
            sync_chunk_to_world(*attached_world_, target_chunk);
            ch_idx = find_ch();
        }
        const std::uint16_t target_ap = opened ? 65535u : 8192u;
        if (ch_idx < attached_world_->Hcal.chambers.size()) {
            bool matched_sluice = false;
            for (std::size_t ei = 0; ei < attached_world_->Hcal.conduits.size(); ++ei) {
                const auto& cd = attached_world_->Hcal.conduits[ei];
                const bool incident = (cd.node_a == ch_idx || cd.node_b == ch_idx);
                if (incident && cd.model == world::HydraulicEdgeModelId::SluiceGate) {
                    matched_sluice = true;
                    simulation::RecordedCommand scmd{};
                    scmd.command_type = "sluice";
                    scmd.chunk = target_chunk;
                    scmd.arg0 = static_cast<std::int64_t>(ei);
                    scmd.arg1 = static_cast<std::int64_t>(target_ap);
                    dispatch_world_command(*attached_world_, std::move(scmd));
                }
            }
            if (!matched_sluice) {
                for (std::size_t ei = 0; ei < attached_world_->Hcal.conduits.size(); ++ei) {
                    const auto& cd = attached_world_->Hcal.conduits[ei];
                    if (cd.node_a == ch_idx || cd.node_b == ch_idx) {
                        simulation::RecordedCommand scmd{};
                        scmd.command_type = "sluice";
                        scmd.chunk = target_chunk;
                        scmd.arg0 = static_cast<std::int64_t>(ei);
                        scmd.arg1 = static_cast<std::int64_t>(target_ap);
                        dispatch_world_command(*attached_world_, std::move(scmd));
                    }
                }
            }
        }
    }
    if (out_status) {
        *out_status = opened ? "[SURGE] Sluice gate opened: hydraulic aperture 100% (+0.46 m surge)"
                             : "[SURGE] Sluice gate closed to drainage weir (-0.34 m)";
    }
    return true;
}

HammerStrikeResult InfiniteWorldStreamer::strike_survey_hammer(float cam_lx, float cam_ly, float cam_lz, float dir_x,
                                                               float dir_y, float dir_z, bool excavate_rock,
                                                               FpsControllerState& ctrl, bool active_arc_sweep) {
    HammerStrikeResult out{};
    if (attached_world_ != nullptr) {
        ctrl.combat_clock_ms = attached_world_->Omega.now.ticks / kTicksPerMillisecond;
    }
    const WorldTime combat_now{attached_world_ ? attached_world_->Omega.now.ticks
                                               : (ctrl.combat_clock_ms * kTicksPerMillisecond)};
    // Always advance combat phase to current clock first before checking ActiveArc or triggering a new Windup (AP5-B7)
    physics::PhysicsWorld::step_combat_swing(ctrl.hammer_combat_state, combat_now, false);
    if (ctrl.hammer_combat_state.phase != physics::CombatPhase::ActiveArc) {
        ctrl.hammer_swing_phase = 1.0f;
        physics::PhysicsWorld::step_combat_swing(ctrl.hammer_combat_state, combat_now, true);
    }

    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;
    const ChunkCoord3D cur_origin = origin_chunk();
    const Vec3Mm player_mm = chunk_local_f_to_mm(cur_origin, cam_lx, cam_ly, cam_lz);

    // Terrain-only acoustic ray-march & hollow-wall drumminess (< 1.8 m) via PhysicsWorld (§12.3, §15.1).
    // Uses pure terrain SDF (never dynamic entity colliders) so creatures are never mistaken for rock faces,
    // and we know exact wall occlusion distance before evaluating melee combat & excavation reach.
    const Vec3Mm probe_origin_mm{static_cast<std::int64_t>(std::llround(cam_lx * 1000.0)),
                                 static_cast<std::int64_t>(std::llround(cam_ly * 1000.0)),
                                 static_cast<std::int64_t>(std::llround(cam_lz * 1000.0))};
    const Vec3Mm probe_dir_q16{static_cast<std::int64_t>(std::llround(ux * 65536.0)),
                               static_cast<std::int64_t>(std::llround(uy * 65536.0)),
                               static_cast<std::int64_t>(std::llround(uz * 65536.0))};
    auto probe_sdf_mm = [&](Vec3Mm p_mm) -> std::int64_t {
        const float d = eval_local_sdf(static_cast<float>(p_mm.x) * 0.001f, static_cast<float>(p_mm.y) * 0.001f,
                                       static_cast<float>(p_mm.z) * 0.001f);
        return static_cast<std::int64_t>(std::llround(d * 1000.0f));
    };
    const auto echo_probe =
        physics::PhysicsWorld::survey_hammer_echolocation_probe(probe_origin_mm, probe_dir_q16, probe_sdf_mm, 36'000LL);
    const float first_hit_t = echo_probe.hit_surface ? (static_cast<float>(echo_probe.distance_mm) * 0.001f) : -1.0f;

    // 1. Close-quarters melee combat strike against HostilePredator & FaunaCreature — strictly gated on
    //    CombatPhase::ActiveArc (AP5-B7). Evaluated BEFORE rock excavation so aiming at a spider/creature
    //    (even when pressing R) strikes the creature instead of mining the cave wall behind it.
    //    Candidates are snapshotted under cache_mtx_, then direct 5-point LOS is tested lock-free via
    //    eval_world_sdf_global_mm (which acquires cache_mtx_) to prevent deadlock and avoid both false floor
    //    occlusion on low spiders and corner-wall hits.
    {
        constexpr float kMeleeReachM = 3.50f;
        bool melee_done = false;
        bool record_defeated = false;
        StableId defeated_id{};
        ChunkCoord3D defeated_chunk{};
        Vec3Mm defeated_pos_mm{};
        bool apply_knockback = false;
        StableId kb_id{};
        Vec3Mm kb_start_mm{};
        float kb_ux = 0.0f, kb_uz = 0.0f, kb_total_mm = 0.0f, kb_clear_m = 0.45f;

        struct MeleeCandidate {
            StableId id{};
            std::string name;
            Vec3Mm pos_mm{};
            std::int64_t half_h_mm{0};
            bool is_pred{false};
            float eff_t{0.0f};
            float score{0.0f};
        };
        std::vector<MeleeCandidate> candidates;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            const float max_melee_reach = excavate_rock ? 2.65f : kMeleeReachM;
            for (const auto& e : entities_) {
                if (!e.active) continue;
                const bool is_pred = (e.kind == InteractiveKind::HostilePredator);
                const bool is_fauna = (e.kind == InteractiveKind::FaunaCreature);
                if (!is_pred && !is_fauna) continue;

                const float ex = static_cast<float>(e.pos_mm.x - player_mm.x) * 0.001f;
                const float ey = static_cast<float>(e.pos_mm.y - player_mm.y) * 0.001f;
                const float ez = static_cast<float>(e.pos_mm.z - player_mm.z) * 0.001f;
                const float y_bot = ey + (is_pred ? 0.08f : 0.0f);
                const float y_top = ey + std::max(static_cast<float>(e.half_h_mm) * 0.002f, is_pred ? 1.05f : 0.65f);
                const float y_mid = 0.5f * (y_bot + y_top);

                // Closest approach between the player's aim ray P(t) and the creature's vertical body segment
                const float h_den = ux * ux + uz * uz;
                const float t_h =
                    (h_den > 1e-4f) ? std::clamp((ex * ux + ez * uz) / h_den, 0.0f, max_melee_reach) : 0.0f;
                const std::array<float, 4> cand_t = {
                    t_h,
                    std::clamp(ex * ux + y_bot * uy + ez * uz, 0.0f, max_melee_reach),
                    std::clamp(ex * ux + y_mid * uy + ez * uz, 0.0f, max_melee_reach),
                    std::clamp(ex * ux + y_top * uy + ez * uz, 0.0f, max_melee_reach),
                };
                float seg_dist = 1e9f;
                float hit_t = 0.0f;
                for (float ct : cand_t) {
                    const float rx = ct * ux - ex;
                    const float rz = ct * uz - ez;
                    const float ry = ct * uy - std::clamp(ct * uy, y_bot, y_top);
                    const float d = std::sqrt(rx * rx + ry * ry + rz * rz);
                    if (d < seg_dist) {
                        seg_dist = d;
                        hit_t = ct;
                    }
                }

                const float body_r = static_cast<float>(e.radius_mm) * 0.001f;
                const float r_hit =
                    excavate_rock ? (body_r + 0.14f) : std::max(is_pred ? 0.84f : 0.64f, body_r + 0.22f);
                const float cdx = ex;
                const float cdy = static_cast<float>(e.pos_mm.y + e.half_h_mm - player_mm.y) * 0.001f;
                const float cdz = ez;
                const float cdist = std::sqrt(cdx * cdx + cdy * cdy + cdz * cdz);
                const float cdot = (cdist > 1e-3f) ? ((cdx * ux + cdy * uy + cdz * uz) / cdist) : -1.0f;

                const bool ray_hit = (hit_t > 0.05f && hit_t <= max_melee_reach && seg_dist <= r_hit);
                const bool arc_hit =
                    (!excavate_rock && is_pred && cdist >= 1e-3f && cdist <= kMeleeReachM && cdot >= 0.45f);
                if (!ray_hit && !arc_hit) continue;

                const float eff_t = ray_hit ? hit_t : cdist;
                const float score = eff_t + seg_dist * 0.35f;
                candidates.push_back(MeleeCandidate{e.id, e.name, e.pos_mm, e.half_h_mm, is_pred, eff_t, score});
            }
        }

        // Order candidates: HostilePredator before FaunaCreature, then lowest score.
        std::sort(candidates.begin(), candidates.end(), [](const MeleeCandidate& a, const MeleeCandidate& b) {
            if (a.is_pred != b.is_pred) return a.is_pred;
            return a.score < b.score;
        });

        // Direct 5-point LOS check outside cache_mtx_ (eval_world_sdf_global_mm locks cache_mtx_).
        std::size_t best_cand_idx = candidates.size();
        for (std::size_t ci = 0; ci < candidates.size(); ++ci) {
            const auto& cand = candidates[ci];
            const std::int64_t center_h_mm = std::max<std::int64_t>(cand.half_h_mm, cand.is_pred ? 350LL : 250LL);
            const Vec3Mm enemy_center_mm{cand.pos_mm.x, cand.pos_mm.y + center_h_mm, cand.pos_mm.z};
            if (has_direct_los_5pt([this](Vec3Mm p) { return eval_world_sdf_global_mm(p); }, player_mm,
                                   enemy_center_mm)) {
                best_cand_idx = ci;
                break;
            }
        }

        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            std::size_t best_idx = entities_.size();
            float best_dist = 0.0f;
            bool best_is_pred = false;
            if (best_cand_idx < candidates.size()) {
                const auto& win = candidates[best_cand_idx];
                for (std::size_t ei = 0; ei < entities_.size(); ++ei) {
                    if (entities_[ei].active && entities_[ei].id == win.id) {
                        best_idx = ei;
                        best_dist = win.eff_t;
                        best_is_pred = win.is_pred;
                        break;
                    }
                }
            }

            if (best_idx < entities_.size() && !best_is_pred && !excavate_rock) {
                for (const auto& pp : physics_props_) {
                    if (!pp.active || pp.home_chunk != cur_origin) continue;
                    const float pdx = static_cast<float>(pp.body.pos_mm.x - player_mm.x) * 0.001f;
                    const float pdy = static_cast<float>(pp.body.pos_mm.y - player_mm.y) * 0.001f;
                    const float pdz = static_cast<float>(pp.body.pos_mm.z - player_mm.z) * 0.001f;
                    const float pdist = std::sqrt(pdx * pdx + pdy * pdy + pdz * pdz);
                    if (pdist >= 1e-3f && pdist <= 2.5f && pdist < best_dist &&
                        ((pdx * ux + pdy * uy + pdz * uz) / pdist) >= 0.85f) {
                        best_idx = entities_.size();
                        break;
                    }
                }
            }

            if (best_idx < entities_.size()) {
                auto& e = entities_[best_idx];
                if (ctrl.hammer_combat_state.phase == physics::CombatPhase::Recovery ||
                    (ctrl.hammer_combat_state.phase == physics::CombatPhase::ActiveArc &&
                     ctrl.pending_strike_hit_delivered)) {
                    ctrl.queued_melee_swing = true;
                    ctrl.pending_strike_had_target = true;
                    ctrl.pending_strike_dx = ux;
                    ctrl.pending_strike_dy = uy;
                    ctrl.pending_strike_dz = uz;
                    out.pending_windup = true;
                    out.distance_m = best_dist;
                    out.echo_distance_m = best_dist;
                    out.report = "[COMBAT] Recovering Survey Hammer — next strike queued against " + e.name + "...";
                    return out;
                }
                if (ctrl.hammer_combat_state.phase != physics::CombatPhase::ActiveArc) {
                    ctrl.pending_melee_strike = true;
                    ctrl.pending_strike_hit_delivered = false;
                    ctrl.pending_strike_had_target = true;
                    ctrl.pending_strike_dx = ux;
                    ctrl.pending_strike_dy = uy;
                    ctrl.pending_strike_dz = uz;
                    out.pending_windup = true;
                    out.distance_m = best_dist;
                    out.echo_distance_m = best_dist;
                    out.report = "[COMBAT] Winding up Survey Hammer strike against " + e.name + "...";
                    return out;
                }

                const bool is_pred = (e.kind == InteractiveKind::HostilePredator);
                const float dmg = is_pred ? 42.0f : 55.0f;
                e.hp -= dmg;
                e.windup_s = 0.0f;
                e.combat_swing =
                    physics::CombatSwingState{physics::CombatPhase::Idle, combat_now, 66'000, 16'800, 103'200};
                e.hit_delivered_this_arc = false;
                e.attack_cooldown_s = 0.75f;
                const float kdx = static_cast<float>(e.pos_mm.x - player_mm.x) * 0.001f;
                const float kdz = static_cast<float>(e.pos_mm.z - player_mm.z) * 0.001f;
                const float hdist = std::max(det_hypot_f(kdx, kdz), 1e-3f);
                if (e.hp > 0.0f) {
                    apply_knockback = true;
                    kb_id = e.id;
                    kb_start_mm = e.pos_mm;
                    kb_ux = kdx / hdist;
                    kb_uz = kdz / hdist;
                    kb_total_mm = is_pred ? 950.0f : 520.0f;
                    kb_clear_m = std::max(0.45f, static_cast<float>(e.radius_mm) * 0.001f);
                }

                // Emit impact sparks at creature carapace so melee strikes have clear visual feedback
                for (int sk = 0; sk < 8 && spark_particles_.size() < 96u; ++sk) {
                    const float a = static_cast<float>(sk) * 0.785f;
                    SparkBurstParticle sp{};
                    sp.pos_mm = Vec3Mm{e.pos_mm.x, e.pos_mm.y + std::max<std::int64_t>(e.half_h_mm, 320LL), e.pos_mm.z};
                    sp.vx = -ux * 2.0f + det_cos_f(a) * 2.2f;
                    sp.vy = 1.6f + static_cast<float>(sk & 1) * 1.3f;
                    sp.vz = -uz * 2.0f + det_sin_f(a) * 2.2f;
                    sp.life_s = sp.max_life_s = 0.38f;
                    sp.r = 2.25f;
                    sp.g = 0.85f;
                    sp.b = 0.32f;
                    spark_particles_.push_back(sp);
                }

                out.hit_enemy = true;
                ++ctrl.melee_hits_total;
                out.distance_m = best_dist;
                out.echo_distance_m = best_dist;
                if (e.hp <= 0.0f) {
                    e.active = false;
                    out.defeated_enemy = true;
                    record_defeated = true;
                    defeated_id = e.id;
                    defeated_chunk = e.home_chunk;
                    defeated_pos_mm = e.pos_mm;
                    if (is_pred) {
                        ++ctrl.defeated_predators;
                        ctrl.health_hp = std::min(100.0f, ctrl.health_hp + 15.0f);
                        out.report = "[COMBAT] Defeated " + e.name + "! Salvaged chitin & restorative gland (+15 HP)!";
                    } else {
                        out.report = "[COMBAT] Struck down " + e.name + "!";
                    }
                } else {
                    char cbuf[160];
                    std::snprintf(cbuf, sizeof(cbuf),
                                  is_pred ? "[COMBAT] Struck %s with Survey Hammer! (Predator HP: %.0f/%.0f)"
                                          : "[COMBAT] Struck %s with Survey Hammer! (Creature HP: %.0f/%.0f)",
                                  e.name.c_str(), e.hp, e.max_hp);
                    out.report = cbuf;
                }
                melee_done = true;
            }
        }
        if (apply_knockback) {
            // Clamp melee knockback against solid rock SDF so creatures are never shoved inside cave walls
            Vec3Mm safe_mm = kb_start_mm;
            for (int kstep = 1; kstep <= 4; ++kstep) {
                const float frac = static_cast<float>(kstep) * 0.25f;
                const Vec3Mm cand{kb_start_mm.x + static_cast<std::int64_t>(
                                                      std::llround(static_cast<double>(kb_ux * kb_total_mm * frac))),
                                  kb_start_mm.y,
                                  kb_start_mm.z + static_cast<std::int64_t>(
                                                      std::llround(static_cast<double>(kb_uz * kb_total_mm * frac)))};
                if (eval_world_sdf_global_mm(Vec3Mm{cand.x, cand.y + 550LL, cand.z}) > kb_clear_m) {
                    safe_mm = cand;
                } else {
                    break;
                }
            }
            if (safe_mm.x != kb_start_mm.x || safe_mm.z != kb_start_mm.z) {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                for (auto& e : entities_) {
                    if (e.id == kb_id && e.active) {
                        e.pos_mm.x = safe_mm.x;
                        e.pos_mm.z = safe_mm.z;
                        break;
                    }
                }
            }
        }
        if (record_defeated && attached_world_ != nullptr) {
            dispatch_world_command(*attached_world_,
                                   simulation::RecordedCommand{{},
                                                               "entity_state",
                                                               static_cast<std::int64_t>(defeated_id.hi),
                                                               static_cast<std::int64_t>(defeated_id.lo),
                                                               1LL,
                                                               0LL,
                                                               defeated_chunk,
                                                               "defeated@" + std::to_string(defeated_pos_mm.x) + "," +
                                                                   std::to_string(defeated_pos_mm.y) + "," +
                                                                   std::to_string(defeated_pos_mm.z)});
        }
        if (melee_done) return out;
        // During ActiveArc sweep retries, never fall through to LivePhysicsProp (prevents crate double-hit)
        // or rock echo/sparks (prevents per-frame spark spam).
        if (active_arc_sweep) return out;
    }

    // 1b. Check direct kinetic hammer strike against LivePhysicsProp (§12.1)
    if (!excavate_rock) {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (auto& pp : physics_props_) {
            if (!pp.active || pp.home_chunk != cur_origin) continue;
            const float dx = static_cast<float>(pp.body.pos_mm.x - player_mm.x) * 0.001f;
            const float dy = static_cast<float>(pp.body.pos_mm.y - player_mm.y) * 0.001f;
            const float dz = static_cast<float>(pp.body.pos_mm.z - player_mm.z) * 0.001f;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 3.15f || dist < 1e-3f) continue;
            if ((dx * ux + dy * uy + dz * uz) / dist < 0.78f) continue;
            if (first_hit_t >= 0.0f && dist > first_hit_t + 0.25f) continue;

            const Vec3Mm imp_mN_s{static_cast<std::int64_t>(ux * 26'000.0f),
                                  static_cast<std::int64_t>(std::max(7'500.0f, uy * 18'000.0f + 8'500.0f)),
                                  static_cast<std::int64_t>(uz * 26'000.0f)};
            const Vec3Mm offset_mm{
                static_cast<std::int64_t>(-ux * static_cast<float>(pp.body.half_extents_mm.x) * 0.65f),
                static_cast<std::int64_t>(static_cast<float>(pp.body.half_extents_mm.y) * 0.55f),
                static_cast<std::int64_t>(-uz * static_cast<float>(pp.body.half_extents_mm.z) * 0.65f)};
            physics::PhysicsWorld::apply_impulse_at_offset_mm(pp.body, imp_mN_s, offset_mm);

            for (int sk = 0; sk < 8 && spark_particles_.size() < 96u; ++sk) {
                const float a = static_cast<float>(sk) * 0.785f;
                SparkBurstParticle sp{};
                sp.pos_mm =
                    Vec3Mm{pp.body.pos_mm.x - static_cast<std::int64_t>(std::llround(ux * 150.0)), pp.body.pos_mm.y,
                           pp.body.pos_mm.z - static_cast<std::int64_t>(std::llround(uz * 150.0))};
                sp.vx = -ux * 2.2f + det_cos_f(a) * 2.4f;
                sp.vy = 1.8f + static_cast<float>(sk & 1) * 1.4f;
                sp.vz = -uz * 2.2f + det_sin_f(a) * 2.4f;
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

    // Unconditional melee intent on Idle -> Windup for !excavate_rock so walk-in/turn-on-target swings connect
    // without double-hitting LivePhysicsProps handled in 1b above.
    if (!excavate_rock && ctrl.hammer_combat_state.phase == physics::CombatPhase::Windup &&
        !ctrl.pending_melee_strike) {
        ctrl.pending_melee_strike = true;
        ctrl.pending_strike_hit_delivered = false;
        ctrl.pending_strike_had_target = false;
        ctrl.pending_strike_dx = ux;
        ctrl.pending_strike_dy = uy;
        ctrl.pending_strike_dz = uz;
    }

    if (first_hit_t < 0.0f) {
        out.echo_distance_m = 34.0f;
        out.report = excavate_rock ? "[EXCAVATE] Nothing within reach — no rock within 34 m."
                                   : "[SWING] Nothing within reach — no echo within 34 m.";
        return out;
    }

    out.echo_distance_m = first_hit_t;
    constexpr float kExcavateReachM = 2.85f;
    constexpr float kTapReachM = 3.30f;
    if (excavate_rock && first_hit_t > kExcavateReachM) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "[EXCAVATE] Rock face is %.1f m away — step within %.1f m to mine!",
                      first_hit_t, kExcavateReachM);
        out.report = buf;
        return out;
    }
    if (!excavate_rock && first_hit_t > kTapReachM) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "[SWING] Nothing within reach — the echo comes from rock %.1f m away.",
                      first_hit_t);
        out.report = buf;
        return out;
    }

    const float hit_lx = cam_lx + ux * first_hit_t;
    const float hit_ly = cam_ly + uy * first_hit_t;
    const float hit_lz = cam_lz + uz * first_hit_t;
    const Vec3Mm hit_g_mm = chunk_local_f_to_mm(cur_origin, hit_lx, hit_ly, hit_lz);
    std::uint16_t hit_mat = 0u;
    {
        const auto hnb =
            gather_neighbors_3x3x3(floor_div(hit_g_mm.x, kChunkExtentMm), floor_div(hit_g_mm.y, kChunkExtentMm),
                                   floor_div(hit_g_mm.z, kChunkExtentMm));
        (void)eval_world_sdf_mm_exact(hit_g_mm, hnb, &hit_mat);
    }

    out.hit_rock = true;
    out.hit_crystal = (hit_mat == 4u);
    out.distance_m = first_hit_t;

    // Emit incandescent flint / pyrite / crystal spark shower at hammer impact point
    {
        const Vec3Mm hit_spark_mm =
            chunk_local_f_to_mm(cur_origin, cam_lx + ux * (first_hit_t - 0.08f), cam_ly + uy * (first_hit_t - 0.08f),
                                cam_lz + uz * (first_hit_t - 0.08f));
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (int sk = 0; sk < 10 && spark_particles_.size() < 96u; ++sk) {
            const float a = static_cast<float>(sk) * 0.6283f + first_hit_t;
            SparkBurstParticle sp{};
            sp.pos_mm = hit_spark_mm;
            sp.vx = -ux * 2.4f + det_cos_f(a) * (1.5f + 0.35f * static_cast<float>(sk & 3));
            sp.vy = -uy * 1.6f + 1.6f + 0.45f * static_cast<float>(sk % 3);
            sp.vz = -uz * 2.4f + det_sin_f(a) * (1.5f + 0.35f * static_cast<float>(sk & 3));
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

    // Record hammer echolocation impulse into World::Psi acoustics channel (§12.3, AP5-D6)
    if (attached_world_ != nullptr) {
        auto& psi = attached_world_->Psi.chunks[cur_origin];
        psi.chunk = cur_origin;
        psi.last_echo_delay_s = (2.0f * out.echo_distance_m) / 343.0f;
        psi.last_drumminess_ratio = echo_probe.drumminess_pitch_ratio;
    }

    if (excavate_rock) {
        const Vec3Mm g_mm = hit_g_mm;

        // Outward terrain surface normal before carving (+Y = upward floor, -Y = overhead ceiling, ~0 = wall)
        const auto hit_n = eval_local_sdf_grad(hit_lx, hit_ly, hit_lz);
        const float hit_ny = hit_n[1];
        const bool is_floor_strike = (hit_ny > 0.45f) || (g_mm.y < player_mm.y - 950LL && uy < -0.45f);
        const bool is_ceiling_strike = (hit_ny < -0.45f) || (g_mm.y > player_mm.y + 300LL && uy > 0.35f);

        const ChunkCoord3D hc{floor_div(g_mm.x, kChunkExtentMm), floor_div(g_mm.y, kChunkExtentMm),
                              floor_div(g_mm.z, kChunkExtentMm)};
        const Vec3Mm loc_mm{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                            floor_mod(g_mm.z, kChunkExtentMm)};

        geometry::SdfEditDelta carve{};
        carve.kind = geometry::SdfEditKind::CarveSphere;
        carve.local_center_mm = loc_mm;
        carve.radius_mm = 1150;
        carve.tick = combat_now.ticks;
        apply_chunk_edit(hc, carve);

        out.applied_chunk = hc;
        out.applied_center_mm = loc_mm;
        out.applied_radius_mm = carve.radius_mm;

        // Record exact applied hammer carve delta in authoritative Dcal, degrade Rho span & check water breach (AP2-B7,
        // AP4-A1/A4, AP5-B9)
        if (attached_world_ != nullptr) {
            simulation::RecordedCommand ecmd{};
            ecmd.command_type = "excavate";
            ecmd.chunk = hc;
            ecmd.arg0 = loc_mm.x;
            ecmd.arg1 = loc_mm.y;
            ecmd.arg2 = loc_mm.z;
            ecmd.arg3 = carve.radius_mm;
            dispatch_world_command(*attached_world_, std::move(ecmd));
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                applied_dcal_counts_[hc] = attached_world_->Dcal.sdf_edits[hc].size();
            }
            if (attached_world_->Dcal.sdf_edits[hc].size() > geometry::kMaxDeltaChainLength) {
                (void)compact_chunk_deltas(*attached_world_, hc);
            }
        }

        const auto hplan = ensure_plan(hc.x, hc.y, hc.z);
        const float base_sf =
            std::clamp(1.12f + (static_cast<float>(hplan->geo.effective_gsi) - 35.0f) * 0.038f, 1.08f, 3.80f);
        bool do_collapse = false;
        bool collapse_hit_player = false;
        float collapse_dmg_dealt = 0.0f;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            const std::uint32_t bores = ++chunk_excavations_[hc];
            const std::uint32_t shored = chunk_shoring_count_.count(hc) ? chunk_shoring_count_.at(hc) : 0u;
            bool already_col = chunk_collapsed_.count(hc) ? chunk_collapsed_[hc] : false;
            out.post_strike_sf =
                already_col
                    ? (1.85f + static_cast<float>(shored) * 0.60f)
                    : std::max(0.70f, base_sf + static_cast<float>(shored) * 0.60f - static_cast<float>(bores) * 0.42f);
            if (attached_world_ != nullptr) {
                for (const auto& sp : attached_world_->Rho.spans) {
                    if (sp.chunk == hc) {
                        if (sp.collapsed) {
                            already_col = true;
                            chunk_collapsed_[hc] = true;
                        } else if (!is_floor_strike || bores >= 2u) {
                            out.post_strike_sf =
                                std::min(out.post_strike_sf, static_cast<float>(sp.safety_factor_q16) / 65536.0f);
                        }
                        break;
                    }
                }
            }
            if (!already_col && out.post_strike_sf < 1.00f) {
                chunk_collapsed_[hc] = true;
                do_collapse = true;
                out.triggered_collapse = true;
                out.post_strike_sf = 1.85f;
            }
        }

        if (do_collapse) {
            const auto hit_hlp = mm_to_chunk_local_f(g_mm, hc);
            const float fl_ly = eval_chamber_floor_ly(*hplan, hit_hlp[0], hit_hlp[2]);
            const std::int64_t fl_ly_mm =
                std::clamp<std::int64_t>(static_cast<std::int64_t>(std::llround(static_cast<double>(fl_ly) * 1000.0)),
                                         1'000LL, kChunkExtentMm - 2'400LL);
            const std::int64_t ceil_arch_loc_y_mm = static_cast<std::int64_t>(
                std::llround(static_cast<double>(fl_ly + std::max(4.2f, hplan->hub_ry * 1.9f)) * 1000.0));
            const std::int64_t breakout_loc_y_mm =
                is_ceiling_strike
                    ? std::min<std::int64_t>(kChunkExtentMm - 1'800LL,
                                             std::max<std::int64_t>(loc_mm.y + 1'650LL, fl_ly_mm + 1'200LL))
                    : std::clamp<std::int64_t>(std::max<std::int64_t>(loc_mm.y + 1'650LL, ceil_arch_loc_y_mm),
                                               fl_ly_mm + 1'200LL, kChunkExtentMm - 1'800LL);

            // Build detached slab AABB (2.2 m x 0.9 m x 2.2 m) for watertight Manifold Voronoi fracture (§9.3.2)
            constexpr std::int64_t kSlabHalfXZ = 1'100LL;
            constexpr std::int64_t kSlabHalfY = 450LL;
            const std::int64_t slab_cx_loc =
                std::clamp<std::int64_t>(loc_mm.x, 1'000LL + kSlabHalfXZ, kChunkExtentMm - 1'000LL - kSlabHalfXZ);
            const std::int64_t slab_cz_loc =
                std::clamp<std::int64_t>(loc_mm.z, 1'000LL + kSlabHalfXZ, kChunkExtentMm - 1'000LL - kSlabHalfXZ);
            const std::int64_t slab_cy_loc = std::clamp<std::int64_t>(breakout_loc_y_mm, fl_ly_mm + 500LL + kSlabHalfY,
                                                                      kChunkExtentMm - 1'000LL - kSlabHalfY);

            const std::int64_t gx0 = hc.x * kChunkExtentMm;
            const std::int64_t gy0 = hc.y * kChunkExtentMm;
            const std::int64_t gz0 = hc.z * kChunkExtentMm;
            const std::int64_t floor_world_y_mm = gy0 + fl_ly_mm;
            const AabbMm detached_slab_mm{Vec3Mm{gx0 + slab_cx_loc - kSlabHalfXZ, gy0 + slab_cy_loc - kSlabHalfY,
                                                 gz0 + slab_cz_loc - kSlabHalfXZ},
                                          Vec3Mm{gx0 + slab_cx_loc + kSlabHalfXZ, gy0 + slab_cy_loc + kSlabHalfY,
                                                 gz0 + slab_cz_loc + kSlabHalfXZ}};
            const std::int64_t slab_vol_mm3 = (kSlabHalfXZ * 2LL) * (kSlabHalfY * 2LL) * (kSlabHalfXZ * 2LL);
            const std::int32_t r_breakout_mm = simulation::structure::volume_conserved_dome_radius_mm(slab_vol_mm3);

            geometry::SdfEditDelta breakout{};
            breakout.kind = geometry::SdfEditKind::CarveSphere;
            breakout.local_center_mm = Vec3Mm{slab_cx_loc, slab_cy_loc, slab_cz_loc};
            breakout.radius_mm = r_breakout_mm;
            breakout.tick = carve.tick;
            apply_chunk_edit(hc, breakout);

            // Spawn deterministic Manifold Voronoi fracture shards (<= 24) into JoltDebrisWorld;
            // permanent volume-conserved DepositTalus bakes once shards settle (< 50 mJ for 60,000 ticks, §9.3.2).
            simulation::structure::ActiveFractureEvent fev{};
            std::array<std::uint8_t, 24> fscope{};
            encode_u64_le(fscope.data(), static_cast<std::uint64_t>(hc.x));
            encode_u64_le(fscope.data() + 8, static_cast<std::uint64_t>(hc.y));
            encode_u64_le(fscope.data() + 16, static_cast<std::uint64_t>(hc.z));
            fev.span_id = derive_stable_id(world_key_, "ISLWE/HAMMER/COLLAPSE", fscope,
                                           static_cast<std::uint64_t>(combat_now.ticks));
            fev.chunk = hc;
            fev.detached_slab_mm = detached_slab_mm;
            fev.floor_target_mm = Vec3Mm{gx0 + slab_cx_loc, floor_world_y_mm, gz0 + slab_cz_loc};
            fev.density_kg_m3 = generation::geology::rock_unit_by_id(hplan->geo.rock_id).density_kg_m3;
            fev.requested_shards = 12u;
            fev.is_rockburst = false;

            auto debris = simulation::structure::LiveFractureDebris::spawn(world_key_, fev, combat_now);
            const auto initial_shards = debris ? debris->snapshot_shards() : std::vector<physics::JoltShardState>{};
            out.fracture_shard_count = debris ? static_cast<std::uint32_t>(debris->fracture.shards.size()) : 0u;
            out.fracture_source_volume_mm3 = debris ? debris->fracture.source_volume_mm3 : 0LL;
            out.fracture_shard_volume_mm3 = debris ? debris->fracture.shard_volume_sum_mm3 : 0LL;
            out.fracture_all_watertight = debris ? debris->fracture.all_watertight : false;

            // Immediately persist the roof breakout CarveSphere (and pending falling debris record) so a save taken
            // mid-fall keeps the broken roof and resumes Jolt shard settling on reload (§9.3.2).
            if (attached_world_ != nullptr) {
                simulation::RecordedCommand bcmd{};
                bcmd.command_type = "collapse_breakout";
                bcmd.chunk = hc;
                bcmd.arg0 = breakout.local_center_mm.x;
                bcmd.arg1 = breakout.local_center_mm.y;
                bcmd.arg2 = breakout.local_center_mm.z;
                bcmd.arg3 = breakout.radius_mm;
                if (debris && !debris->fracture.shards.empty()) {
                    bcmd.tag =
                        std::to_string(fev.span_id.hi) + "," + std::to_string(fev.span_id.lo) + "," +
                        std::to_string(fev.detached_slab_mm.min.x) + "," + std::to_string(fev.detached_slab_mm.min.y) +
                        "," + std::to_string(fev.detached_slab_mm.min.z) + "," +
                        std::to_string(fev.detached_slab_mm.max.x) + "," + std::to_string(fev.detached_slab_mm.max.y) +
                        "," + std::to_string(fev.detached_slab_mm.max.z) + "," + std::to_string(fev.floor_target_mm.x) +
                        "," + std::to_string(fev.floor_target_mm.y) + "," + std::to_string(fev.floor_target_mm.z) +
                        "," + std::to_string(fev.density_kg_m3) + "," + std::to_string(fev.requested_shards) + "," +
                        std::to_string(combat_now.ticks) + "," + std::to_string(fev.is_rockburst ? 1 : 0);
                }
                dispatch_world_command(*attached_world_, std::move(bcmd));
                ++attached_world_->Omega.snapshot.geom_rev;
                ++attached_world_->N.version;
                {
                    std::lock_guard<std::mutex> lk(cache_mtx_);
                    applied_dcal_counts_[hc] = attached_world_->Dcal.sdf_edits[hc].size();
                }
                if (attached_world_->Dcal.sdf_edits[hc].size() > geometry::kMaxDeltaChainLength) {
                    (void)compact_chunk_deltas(*attached_world_, hc);
                }
            }

            std::uint32_t cluster_id = 0u;
            LiveClusterEntry evicted{};
            if (debris && !debris->fracture.shards.empty()) {
                std::lock_guard<std::mutex> flk(fracture_mtx_);
                cluster_id = next_fracture_cluster_id_++;
                if (active_fracture_debris_.size() >= 8u) {
                    evicted = std::move(active_fracture_debris_.front());
                    active_fracture_debris_.erase(active_fracture_debris_.begin());
                }
                LiveClusterEntry entry{};
                entry.cluster_id = cluster_id;
                entry.collapse_id = fev.span_id;
                entry.chunk = hc;
                entry.breakout_local_mm = breakout.local_center_mm;
                entry.breakout_radius_mm = breakout.radius_mm;
                entry.debris = std::move(debris);
                active_fracture_debris_.push_back(std::move(entry));
            }
            if (evicted.debris) {
                const auto ev_talus = evicted.debris->build_conserved_talus_edit(combat_now, 0u);
                const Vec3Mm ev_world_mm{evicted.chunk.x * kChunkExtentMm + ev_talus.local_center_mm.x,
                                         evicted.chunk.y * kChunkExtentMm + ev_talus.local_center_mm.y,
                                         evicted.chunk.z * kChunkExtentMm + ev_talus.local_center_mm.z};
                const std::int64_t ev_vol = evicted.debris->baked_volume_mm3 > 0LL
                                                ? evicted.debris->baked_volume_mm3
                                                : evicted.debris->fracture.shard_volume_sum_mm3;
                {
                    std::lock_guard<std::mutex> flk(fracture_mtx_);
                    ++baked_talus_count_;
                    last_baked_talus_volume_mm3_ = ev_vol;
                    last_baked_talus_radius_mm_ = ev_talus.radius_mm;
                }
                commit_baked_talus_to_world(evicted.chunk, evicted.collapse_id, ev_talus, ev_world_mm,
                                            evicted.cluster_id, true);
            }

            const std::int64_t breakout_world_y_mm = gy0 + breakout.local_center_mm.y;
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                spawn_fracture_shard_props_locked(hc, cluster_id, initial_shards);
            }
            // Falling stone ONLY strikes the player when overhead ceiling rock collapses directly above the player's
            // horizontal footprint — never from digging floors, breaking walls, or distant ceiling collapses.
            const float horiz_dist_m = det_hypot_f(static_cast<float>(g_mm.x - player_mm.x) * 0.001f,
                                                   static_cast<float>(g_mm.z - player_mm.z) * 0.001f);
            const bool hit_by_overhead_rockfall =
                is_ceiling_strike && (breakout_world_y_mm > player_mm.y + 150LL) && (horiz_dist_m < 1.25f);
            if (hit_by_overhead_rockfall) {
                collapse_dmg_dealt = std::clamp(24.0f * (1.0f - horiz_dist_m / 1.50f), 8.0f, 24.0f);
                apply_player_damage(ctrl, collapse_dmg_dealt, "Hoek-Brown roof arch spall collapse",
                                    HitSource{HitKind::FallingRock, Vec3Mm{g_mm.x, breakout_world_y_mm, g_mm.z}});
                ctrl.stagger_timer_s = 0.55f;
                ctrl.camera_dip_vel += 3.6f;
                ctrl.camera_roll_rad = 0.15f;
                collapse_hit_player = true;
            } else {
                ctrl.camera_dip_vel += 0.85f;
            }
        }

        // Dispatch non-blocking async rebuild for excavated chunk & any touched halo border chunks (AP2-B6, AP2-C19)
        const std::int64_t r_reb = do_collapse ? 6200LL : 5700LL;
        for (std::int64_t rz = floor_div(g_mm.z - r_reb, kChunkExtentMm);
             rz <= floor_div(g_mm.z + r_reb, kChunkExtentMm); ++rz) {
            for (std::int64_t ry = floor_div(g_mm.y - r_reb, kChunkExtentMm);
                 ry <= floor_div(g_mm.y + r_reb, kChunkExtentMm); ++ry) {
                for (std::int64_t rx = floor_div(g_mm.x - r_reb, kChunkExtentMm);
                     rx <= floor_div(g_mm.x + r_reb, kChunkExtentMm); ++rx) {
                    enqueue_chunk_mesh_rebuild(ChunkCoord3D{rx, ry, rz}, 0u);
                }
            }
        }
        if (hit_mat == 8u) {
            ++ctrl.collected_ore;
            out.yielded_ore = true;
            if (attached_world_ != nullptr) {
                dispatch_world_command(*attached_world_,
                                       simulation::RecordedCommand{{}, "pickup_good", 6, 1, 0, 0, hc, {}});
            }
        }
        out.carved_voxel = true;
        if (out.triggered_collapse) {
            if (collapse_hit_player) {
                char cbuf[160];
                std::snprintf(
                    cbuf, sizeof(cbuf),
                    "[COLLAPSE!] Overhead Hoek-Brown roof arch caved onto you (-%.0f HP)! Step back or shore!",
                    collapse_dmg_dealt);
                out.report = cbuf;
            } else {
                out.report = "[COLLAPSE!] Over-mining dropped Hoek-Brown SF < 1.0 — roof arch caved into talus rubble "
                             "ahead (you stayed clear)!";
            }
        } else if (out.post_strike_sf < 1.30f) {
            char sbuf[160];
            std::snprintf(sbuf, sizeof(sbuf),
                          "[ROCK-STRESS!] Excavated bore — Warning: Roof Arch SF=%.2f groaning near collapse!",
                          out.post_strike_sf);
            out.report = sbuf;
        } else {
            const std::string ore_label = (hplan->geo.ore.present && hplan->geo.ore.assemblage != "none")
                                              ? std::string(hplan->geo.ore.assemblage)
                                              : std::string("Au-Ag-Quartz-Chalcopyrite");
            out.report = out.yielded_ore ? ("[EXCAVATE] Excavated 1.15m bore & extracted " + ore_label + " Ore!")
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
    p.pos_mm = chunk_local_f_to_mm(origin_chunk(), cam_lx + (dir_x / dl) * 0.55f, cam_ly - 0.12f + (dir_y / dl) * 0.55f,
                                   cam_lz + (dir_z / dl) * 0.55f);
    p.vx = (dir_x / dl) * 13.5f;
    p.vy = (dir_y / dl) * 13.5f + 1.8f;
    p.vz = (dir_z / dl) * 13.5f;
    p.is_flare = is_flare;
    p.life_s = 28.0f;

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (projectiles_.size() >= 16u) projectiles_.erase(projectiles_.begin());
        projectiles_.push_back(p);
    }
    // Register thrown magnesium flare as an unshielded ActiveFire in World::Rho (AP4-A2)
    if (is_flare && attached_world_ != nullptr && !attached_world_->Hcal.chambers.empty()) {
        simulation::RecordedCommand fcmd{};
        fcmd.command_type = "ignite_fire";
        fcmd.chunk = origin_chunk();
        fcmd.arg0 = (cam_ly > 14.0f) ? 2LL : 1LL;
        fcmd.arg1 = 560LL;
        fcmd.arg2 = 1'650'000LL;
        fcmd.arg3 = 0LL;
        dispatch_world_command(*attached_world_, std::move(fcmd));
    }
}

bool InfiniteWorldStreamer::place_chalk_blaze(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_y,
                                              float dir_z, std::uint8_t symbol) {
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;
    const ChunkCoord3D cur_origin = origin_chunk();
    for (int step = 0; step <= 30; ++step) {
        const float t = 0.3f + static_cast<float>(step) * 0.12f;
        if (t > 3.8f) break;
        const float px = cam_lx + ux * t, py = cam_ly + uy * t, pz = cam_lz + uz * t;
        if (eval_local_sdf(px, py, pz) <= 0.0f) {
            const auto n = eval_local_sdf_grad(px, py, pz);
            const float bx = px + n[0] * 0.05f;
            const float by = py + n[1] * 0.05f;
            const float bz = pz + n[2] * 0.05f;
            const char* sym_tag = chalk_blaze_symbol_name(symbol);
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                if (chalk_blazes_.size() >= 64u) chalk_blazes_.erase(chalk_blazes_.begin());
                chalk_blazes_.push_back(ChalkBlazeMark{cur_origin, bx, by, bz, n[0], n[1], n[2],
                                                       static_cast<std::uint8_t>(symbol % 7u), sym_tag, true,
                                                       next_chalk_blaze_seq_++});
            }
            if (attached_world_ != nullptr) {
                simulation::RecordedCommand bcmd{};
                bcmd.command_type = "blaze";
                bcmd.chunk = cur_origin;
                bcmd.arg0 = static_cast<std::int64_t>(std::llround(static_cast<double>(bx) * 1000.0));
                bcmd.arg1 = static_cast<std::int64_t>(std::llround(static_cast<double>(by) * 1000.0));
                bcmd.arg2 = static_cast<std::int64_t>(std::llround(static_cast<double>(bz) * 1000.0));
                bcmd.tag = sym_tag;
                dispatch_world_command(*attached_world_, std::move(bcmd));
            }
            return true;
        }
    }
    return false;
}

bool InfiniteWorldStreamer::erect_timber_shoring(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_z,
                                                 std::string* out_status) {
    const float hlen = det_hypot_f(dir_x, dir_z);
    const float ux = (hlen > 1e-4f) ? (dir_x / hlen) : 0.0f;
    const float uz = (hlen > 1e-4f) ? (dir_z / hlen) : -1.0f;
    const float px = cam_lx + ux * 1.55f;
    const float pz = cam_lz + uz * 1.55f;
    if (eval_local_sdf(px, cam_ly - 0.35f, pz) <= 0.20f) {
        if (out_status) *out_status = "[SHORING] Need open chamber headroom in front of you to erect timber shoring!";
        return false;
    }

    float fl_ly = cam_ly - 1.68f;
    for (int step = 0; step <= 29; ++step) {
        const float s = 0.2f + static_cast<float>(step) * 0.15f;
        if (s > 4.5f) break;
        if (eval_local_sdf(px, cam_ly - s, pz) <= 0.0f) {
            fl_ly = cam_ly - s;
            break;
        }
    }
    float cl_ly = fl_ly + 4.4f;
    for (int step = 0; step <= 54; ++step) {
        const float s = 0.4f + static_cast<float>(step) * 0.20f;
        if (s > 11.0f) break;
        if (eval_local_sdf(px, cam_ly + s, pz) <= 0.0f) {
            cl_ly = cam_ly + s;
            break;
        }
    }
    if (cl_ly - fl_ly < 1.6f || cl_ly - fl_ly > 11.5f) {
        if (out_status) *out_status = "[SHORING] Roof span unsuitable for standard timber shoring post (>11.5 m void).";
        return false;
    }

    const ChunkCoord3D cur_origin = origin_chunk();
    float new_sf = 2.4f;
    const Vec3Mm base_mm = chunk_local_f_to_mm(cur_origin, px, fl_ly, pz);
    const std::int64_t ceil_y_mm =
        cur_origin.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(cl_ly) * 1000.0));
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (shoring_posts_.size() >= 64u) shoring_posts_.erase(shoring_posts_.begin());
        shoring_posts_.push_back(TimberShoringPost{cur_origin, base_mm, ceil_y_mm});
        ++chunk_shoring_count_[cur_origin];
    }
    // Couple timber shoring directly into authoritative World::Rho StructuralSpan & Dcal.shoring_posts (AP5-D7, N1)
    if (attached_world_ != nullptr) {
        bool found_sp = false;
        for (const auto& sp : attached_world_->Rho.spans) {
            if (sp.chunk == cur_origin) {
                found_sp = true;
                break;
            }
        }
        if (!found_sp) {
            sync_chunk_to_world(*attached_world_, cur_origin);
        }
        simulation::RecordedCommand shcmd{};
        shcmd.command_type = "shore";
        shcmd.chunk = cur_origin;
        shcmd.arg0 = 1'200LL;
        shcmd.arg1 = base_mm.x;
        shcmd.arg2 = base_mm.y;
        shcmd.arg3 = base_mm.z;
        shcmd.tag = std::to_string(ceil_y_mm);
        dispatch_world_command(*attached_world_, std::move(shcmd));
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

std::size_t InfiniteWorldStreamer::active_fracture_cluster_count() const {
    std::lock_guard<std::mutex> flk(fracture_mtx_);
    return active_fracture_debris_.size();
}

std::size_t InfiniteWorldStreamer::active_fracture_shard_count() const {
    std::lock_guard<std::mutex> flk(fracture_mtx_);
    std::size_t total = 0u;
    for (const auto& entry : active_fracture_debris_) {
        if (entry.debris) total += entry.debris->fracture.shards.size();
    }
    return total;
}

std::uint64_t InfiniteWorldStreamer::baked_talus_count() const {
    std::lock_guard<std::mutex> flk(fracture_mtx_);
    return baked_talus_count_;
}

std::int64_t InfiniteWorldStreamer::last_baked_talus_volume_mm3() const {
    std::lock_guard<std::mutex> flk(fracture_mtx_);
    return last_baked_talus_volume_mm3_;
}

std::int32_t InfiniteWorldStreamer::last_baked_talus_radius_mm() const {
    std::lock_guard<std::mutex> flk(fracture_mtx_);
    return last_baked_talus_radius_mm_;
}

void InfiniteWorldStreamer::set_portcullis_open_state(ChunkCoord3D c, bool open) {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    set_gate_open_locked(c, open);
}

std::uint8_t InfiniteWorldStreamer::dungeon_unlocked_gate_mask(ChunkCoord3D c) const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    const auto it = dungeon_unlocked_gate_mask_.find(c);
    return (it != dungeon_unlocked_gate_mask_.end()) ? it->second : 0u;
}

PortalAcousticPath InfiniteWorldStreamer::estimate_portal_acoustic_path(float listener_lx, float listener_ly,
                                                                        float listener_lz, float listener_yaw,
                                                                        Vec3Mm source_global_mm) {
    PortalAcousticPath out{};
    const ChunkCoord3D start_c = origin_chunk();
    const Vec3Mm listener_mm = chunk_local_f_to_mm(start_c, listener_lx, listener_ly, listener_lz);

    const float dx = static_cast<float>(source_global_mm.x - listener_mm.x) * 0.001f;
    const float dy = static_cast<float>(source_global_mm.y - listener_mm.y) * 0.001f;
    const float dz = static_cast<float>(source_global_mm.z - listener_mm.z) * 0.001f;
    const float direct_dist = std::max(1.0f, std::sqrt(dx * dx + dy * dy + dz * dz));

    // Listener-relative horizontal azimuth (+pi/2 = right ear, -pi/2 = left ear, 0 = straight ahead) (§15.2, AP6-D27)
    const float fwd_x = det_sin_f(listener_yaw);
    const float fwd_z = -det_cos_f(listener_yaw);
    const float right_x = det_cos_f(listener_yaw);
    const float right_z = det_sin_f(listener_yaw);
    const float f_proj = dx * fwd_x + dz * fwd_z;
    const float r_proj = dx * right_x + dz * right_z;
    out.azimuth_rad = (std::fabs(f_proj) + std::fabs(r_proj) > 1e-4f) ? det_atan2_f(r_proj, f_proj) : 0.0f;

    std::map<ChunkCoord3D, bool> gates_snap;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        gates_snap = fully_open_gates_locked();
    }

    auto gate_closed = [&](const ChunkPlan& p) -> bool {
        if (!p.has_portcullis_gate) return false;
        auto it = gates_snap.find(p.coord);
        return (it == gates_snap.end()) ? true : !it->second;
    };

    const ChunkCoord3D goal_c{floor_div(source_global_mm.x, kChunkExtentMm),
                              floor_div(source_global_mm.y, kChunkExtentMm),
                              floor_div(source_global_mm.z, kChunkExtentMm)};

    if (start_c == goal_c) {
        out.path_distance_m = direct_dist;
        const auto p = ensure_plan(start_c.x, start_c.y, start_c.z);
        if (direct_dist > 2.0f) {
            const Vec3Mm mid_mm{(listener_mm.x + source_global_mm.x) / 2LL, (listener_mm.y + source_global_mm.y) / 2LL,
                                (listener_mm.z + source_global_mm.z) / 2LL};
            if (eval_world_sdf_global_mm(mid_mm) < -0.25f) {
                out.portal_bends = 1;
            }
        }
        if (p && gate_closed(*p)) {
            const float src_lz = static_cast<float>(source_global_mm.z - start_c.z * kChunkExtentMm) * 0.001f;
            if ((listener_lz > 3.2f && src_lz < 3.2f) || (listener_lz < 3.2f && src_lz > 3.2f)) {
                out.closed_doors = 1;
            }
        }
        return out;
    }

    // BFS over chunk portal graph (up to 5 hops) tracking portal bends, closed portcullis gates & polyline path length
    struct Node {
        ChunkCoord3D c{};
        int last_dir{-1};
        int bends{0};
        int doors{0};
        float dist_m{0.0f};
        Vec3Mm entry_mm{};
        int hops{0};
    };
    auto portal_pos_mm = [&](const ChunkPlan& p, int dir) -> Vec3Mm {
        float lx = p.hub_lx, ly = p.hub_ly, lz = p.hub_lz;
        if (dir == 0) {
            lx = 0.0f;
            lz = p.portal_w_u;
            ly = p.portal_w_v;
        } else if (dir == 1) {
            lx = kChunkM;
            lz = p.portal_e_u;
            ly = p.portal_e_v;
        } else if (dir == 2) {
            ly = 0.0f;
            lx = p.down_shaft_lx;
            lz = p.down_shaft_lz;
        } else if (dir == 3) {
            ly = kChunkM;
            lx = p.up_shaft_lx;
            lz = p.up_shaft_lz;
        } else if (dir == 4) {
            lz = 0.0f;
            lx = p.portal_n_u;
            ly = p.portal_n_v;
        } else if (dir == 5) {
            lz = kChunkM;
            lx = p.portal_s_u;
            ly = p.portal_s_v;
        }
        return chunk_local_f_to_mm(p.coord, lx, ly, lz);
    };
    auto dist_mm_m = [](Vec3Mm a, Vec3Mm b) -> float {
        const float vx = static_cast<float>(b.x - a.x) * 0.001f;
        const float vy = static_cast<float>(b.y - a.y) * 0.001f;
        const float vz = static_cast<float>(b.z - a.z) * 0.001f;
        return std::sqrt(vx * vx + vy * vy + vz * vz);
    };

    static constexpr std::array<ChunkCoord3D, 6> kDirs = {
        {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}}};
    std::vector<Node> queue;
    queue.push_back(Node{start_c, -1, 0, 0, 0.0f, listener_mm, 0});
    std::map<ChunkCoord3D, int> best_cost;
    best_cost[start_c] = 0;

    bool found = false;
    int best_bends = 0;
    int best_doors = 0;
    float best_dist = direct_dist;
    int best_score = 1'000'000;

    for (std::size_t qh = 0; qh < queue.size(); ++qh) {
        const Node cur = queue[qh];
        if (cur.hops >= 5) continue;
        const auto p = ensure_plan(cur.c.x, cur.c.y, cur.c.z);
        if (!p) continue;
        const std::array<bool, 6> open = {p->portal_w,  p->portal_e, p->portal_down,
                                          p->portal_up, p->portal_n, p->portal_s};
        for (int dir = 0; dir < 6; ++dir) {
            if (!open[static_cast<std::size_t>(dir)]) continue;
            const ChunkCoord3D nxt{cur.c.x + kDirs[static_cast<std::size_t>(dir)].x,
                                   cur.c.y + kDirs[static_cast<std::size_t>(dir)].y,
                                   cur.c.z + kDirs[static_cast<std::size_t>(dir)].z};
            if (std::max({std::llabs(nxt.x - start_c.x), std::llabs(nxt.y - start_c.y),
                          std::llabs(nxt.z - start_c.z)}) > 4LL) {
                continue;
            }
            const Vec3Mm p_mm = portal_pos_mm(*p, dir);
            const int nb = cur.bends + ((cur.last_dir >= 0 && cur.last_dir != dir) ? 1 : 0);
            int nd = cur.doors;
            if (dir == 4 && gate_closed(*p)) ++nd;
            if (dir == 5) {
                const auto np = ensure_plan(nxt.x, nxt.y, nxt.z);
                if (np && gate_closed(*np)) ++nd;
            }
            const float seg_d = cur.dist_m + dist_mm_m(cur.entry_mm, p_mm);
            const int sc = nb * 4 + nd * 18 + (cur.hops + 1) * 2;
            if (nxt == goal_c) {
                const float total_d = std::max(1.0f, seg_d + dist_mm_m(p_mm, source_global_mm));
                if (!found || sc < best_score || (sc == best_score && total_d < best_dist)) {
                    found = true;
                    best_score = sc;
                    best_bends = nb;
                    best_doors = nd;
                    best_dist = total_d;
                }
                continue;
            }
            auto it = best_cost.find(nxt);
            if (it == best_cost.end() || sc < it->second) {
                best_cost[nxt] = sc;
                queue.push_back(Node{nxt, dir, nb, nd, seg_d, p_mm, cur.hops + 1});
            }
        }
    }

    if (found) {
        out.path_distance_m = std::max(direct_dist, best_dist);
        out.portal_bends = best_bends;
        out.closed_doors = best_doors;
    } else {
        const int manh = static_cast<int>(std::llabs(goal_c.x - start_c.x) + std::llabs(goal_c.y - start_c.y) +
                                          std::llabs(goal_c.z - start_c.z));
        out.path_distance_m = direct_dist * 1.35f;
        out.portal_bends = std::max(2, manh);
        out.closed_doors = 1;
    }
    return out;
}

} // namespace islwe::runtime
