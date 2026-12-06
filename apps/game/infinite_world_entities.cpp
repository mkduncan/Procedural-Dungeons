#include "infinite_world_internal.hpp"
#include "islwe/navigation/navigation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace islwe::runtime {

using namespace detail;

// =============================================================================
// Live 3D NPC Sensory AI, Hostile Predators, Fauna Kinematics, Minecarts & Flares
// =============================================================================
void InfiniteWorldStreamer::step_living_entities(float cam_lx, float cam_ly, float cam_lz,
                                                 FpsControllerState& ctrl,
                                                 float dt_s,
                                                 float* out_proj_impact_mps,
                                                 bool* out_proj_water_splash,
                                                 LivingWorldAudioEvents* out_events,
                                                 float cam_yaw)
{
    const float dt = std::clamp(dt_s, 0.001f, 0.05f);
    const float player_gx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
    const float player_gy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly;
    const float player_gz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;
    const float player_spd = std::sqrt(ctrl.vx * ctrl.vx + ctrl.vz * ctrl.vz);
    std::int32_t player_sound_db = ctrl.footstep_this_frame
        ? (ctrl.crouching ? 26 : (player_spd > 5.5f ? 64 : 48))
        : (player_spd > 1.2f ? 35 : 10);
    if (ctrl.stepped_mycelium_this_frame) player_sound_db = std::max(player_sound_db, 68);
    if (ctrl.hammer_swing_phase > 0.85f)  player_sound_db = std::max(player_sound_db, 72);

    if (out_proj_impact_mps) *out_proj_impact_mps = 0.0f;
    if (out_proj_water_splash) *out_proj_water_splash = false;
    if (out_events) {
        *out_events = LivingWorldAudioEvents{};
        out_events->stepped_mycelium = ctrl.stepped_mycelium_this_frame;
    }

    auto az_from_cam = [&](float gx, float gz) noexcept -> float {
        const float wx = gx - player_gx, wz = gz - player_gz;
        const float world_az = std::atan2(wx, -wz);
        float rel = world_az - cam_yaw;
        while (rel >  kPiF) rel -= 2.0f * kPiF;
        while (rel < -kPiF) rel += 2.0f * kPiF;
        return rel;
    };

    std::vector<WorldInteractiveEntity> ents_work;
    std::vector<ThrownProjectile> projs_copy;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        ents_work = entities_;
        projs_copy = projectiles_;
    }

    // Check if any hostile EchoStalker is active nearby (suppresses cave-cricket chirps per §10.2 #6!)
    bool stalker_nearby = false;
    for (const auto& e : ents_work) {
        if (e.active && e.kind == InteractiveKind::HostilePredator && e.subtype == 0u) {
            if (std::hypot(player_gx - e.gx, player_gz - e.gz) < 22.0f) {
                stalker_nearby = true;
                break;
            }
        }
    }

    const float origin_gx = static_cast<float>(origin_chunk_.x) * kChunkM;
    const float origin_gy = static_cast<float>(origin_chunk_.y) * kChunkM;
    const float origin_gz = static_cast<float>(origin_chunk_.z) * kChunkM;

    // Helper: A* local 3D path planner + line-of-sight string-pulling around columns, braziers, walls & drop shafts!
    auto plan_smooth_entity_path = [&](WorldInteractiveEntity& e, float goal_gx, float goal_gy, float goal_gz,
                                       const ChunkPlan& home_p) {
        e.nav_waypoints.clear();
        e.nav_wp_idx = 0;

        const Vec3Mm s_mm{
            static_cast<std::int64_t>(std::llround(e.gx * 1000.0)),
            static_cast<std::int64_t>(std::llround((e.gy + 0.72f) * 1000.0)),
            static_cast<std::int64_t>(std::llround(e.gz * 1000.0))
        };
        const Vec3Mm g_mm{
            static_cast<std::int64_t>(std::llround(goal_gx * 1000.0)),
            static_cast<std::int64_t>(std::llround((goal_gy + 0.72f) * 1000.0)),
            static_cast<std::int64_t>(std::llround(goal_gz * 1000.0))
        };

        auto sdf_fn = [&](Vec3Mm pos_mm) -> std::int64_t {
            const float gx_p = static_cast<float>(pos_mm.x) * 0.001f;
            const float gy_p = static_cast<float>(pos_mm.y) * 0.001f;
            const float gz_p = static_cast<float>(pos_mm.z) * 0.001f;
            if (home_p.portal_down &&
                std::hypot(gx_p - home_p.down_shaft_x, gz_p - home_p.down_shaft_z) < home_p.down_shaft_r + 1.25f) {
                return 600LL; // Treat open 33m vertical drop shaft as solid keep-out hazard!
            }
            const float d_m = eval_local_collision_sdf(gx_p - origin_gx, gy_p - origin_gy, gz_p - origin_gz,
                                                       nullptr, nullptr, e.id);
            return static_cast<std::int64_t>(std::llround(d_m * 1000.0f));
        };

        const std::uint8_t cap = static_cast<std::uint8_t>(world::TraversalCapability::Walk) |
                                 static_cast<std::uint8_t>(world::TraversalCapability::Climb);
        const std::int64_t wy_mm = home_p.has_water
            ? static_cast<std::int64_t>(std::llround(effective_chunk_water_y(home_p) * 1000.0))
            : -1'000'000'000LL;
        const auto astar = navigation::NavigationRuntime::find_local_path_3d(s_mm, g_mm, cap, sdf_fn, wy_mm, 280u);

        if (astar.found && astar.waypoints_mm.size() >= 2u) {
            std::vector<std::array<float, 3>> raw;
            raw.reserve(astar.waypoints_mm.size() + 1u);
            for (const auto& w : astar.waypoints_mm) {
                raw.push_back({static_cast<float>(w.x) * 0.001f,
                               static_cast<float>(w.y) * 0.001f - 0.72f,
                               static_cast<float>(w.z) * 0.001f});
            }
            raw.back()[0] = goal_gx;
            raw.back()[2] = goal_gz;

            // String-pull intermediate Manhattan staircase corners when line-of-sight is clear!
            std::size_t cur_i = 0;
            while (cur_i + 1 < raw.size()) {
                std::size_t fur = cur_i + 1;
                for (std::size_t test_i = cur_i + 2; test_i < raw.size() && test_i <= cur_i + 6; ++test_i) {
                    bool clear = true;
                    for (int k = 1; k <= 4; ++k) {
                        const float t = static_cast<float>(k) * 0.2f;
                        const float sx = raw[cur_i][0] + (raw[test_i][0] - raw[cur_i][0]) * t;
                        const float sy = raw[cur_i][1] + (raw[test_i][1] - raw[cur_i][1]) * t + 0.72f;
                        const float sz = raw[cur_i][2] + (raw[test_i][2] - raw[cur_i][2]) * t;
                        if (home_p.portal_down &&
                            std::hypot(sx - home_p.down_shaft_x, sz - home_p.down_shaft_z) < home_p.down_shaft_r + 1.25f) {
                            clear = false;
                            break;
                        }
                        if (eval_local_collision_sdf(sx - origin_gx, sy - origin_gy, sz - origin_gz,
                                                     nullptr, nullptr, e.id) > -0.40f) {
                            clear = false;
                            break;
                        }
                    }
                    if (clear) fur = test_i;
                }
                e.nav_waypoints.push_back(raw[fur]);
                cur_i = fur;
            }
        } else {
            e.nav_waypoints.push_back({goal_gx, goal_gy, goal_gz});
        }
    };

    // Helper: Smooth inertial steering + collision-SDF obstacle sliding + drop-shaft keepout + floor grounding!
    auto steer_and_ground_walker = [&](WorldInteractiveEntity& e,
                                       float wish_vx, float wish_vz,
                                       float accel, float max_turn_rate,
                                       float desired_yaw, bool force_desired_yaw,
                                       float gait_freq, const ChunkPlan& home_p) {
        if (home_p.portal_down) {
            const float sdx = e.gx - home_p.down_shaft_x;
            const float sdz = e.gz - home_p.down_shaft_z;
            const float sd = std::hypot(sdx, sdz);
            const float safe_r = home_p.down_shaft_r + 1.55f;
            if (sd < safe_r && sd > 1e-3f) {
                const float push = (safe_r - sd) * 3.8f;
                wish_vx += (sdx / sd) * push;
                wish_vz += (sdz / sd) * push;
            }
        }

        e.vx += (wish_vx - e.vx) * std::min(1.0f, dt * accel);
        e.vz += (wish_vz - e.vz) * std::min(1.0f, dt * accel);

        float lx = (e.gx + e.vx * dt) - origin_gx;
        float ly = e.gy - origin_gy;
        float lz = (e.gz + e.vz * dt) - origin_gz;

        const float col_r = 0.42f;
        for (int iter = 0; iter < 2; ++iter) {
            const float d_w = eval_local_collision_sdf(lx, ly + 0.72f, lz, nullptr, nullptr, e.id);
            if (d_w > -col_r) {
                const auto n = eval_local_collision_grad(lx, ly + 0.72f, lz, e.id);
                const float nh = std::hypot(n[0], n[2]);
                if (nh > 1e-3f) {
                    const float nx = n[0] / nh, nz = n[2] / nh;
                    const float pen = std::min(d_w + col_r, 3.0f * dt);
                    lx += nx * pen;
                    lz += nz * pen;
                    const float vn = e.vx * nx + e.vz * nz;
                    if (vn < 0.0f) {
                        e.vx -= nx * vn;
                        e.vz -= nz * vn;
                    }
                }
            }
        }

        float target_ly = home_p.floor_y - origin_gy;
        for (float y_p = ly + 0.95f; y_p >= ly - 1.35f; y_p -= 0.12f) {
            if (eval_local_sdf(lx, y_p, lz) >= 0.0f) {
                target_ly = y_p;
                break;
            }
        }
        if (home_p.has_water) {
            target_ly = std::max(target_ly, effective_chunk_water_y(home_p) - origin_gy - 0.15f);
        }
        ly += std::clamp(target_ly - ly, -4.5f * dt, 4.5f * dt);

        e.gx = origin_gx + lx;
        e.gy = origin_gy + ly;
        e.gz = origin_gz + lz;

        const float horiz_spd = std::hypot(e.vx, e.vz);
        float tgt_yaw = e.yaw;
        if (force_desired_yaw) {
            tgt_yaw = desired_yaw;
        } else if (horiz_spd > 0.08f) {
            tgt_yaw = std::atan2(e.vx, -e.vz);
        }
        const float yaw_diff = wrap_angle_pi(tgt_yaw - e.yaw);
        e.yaw = wrap_angle_pi(e.yaw + std::clamp(yaw_diff, -max_turn_rate * dt, max_turn_rate * dt));

        if (horiz_spd > 0.07f) {
            e.walk_cycle_phase = wrap_angle_pi(e.walk_cycle_phase + horiz_spd * dt * gait_freq);
        } else {
            e.walk_cycle_phase -= std::sin(e.walk_cycle_phase) * std::min(1.0f, dt * 8.5f);
        }
    };

    for (auto& e : ents_work) {
        if (!e.active) continue;
        const std::int64_t dcx = std::llabs(e.home_chunk.x - origin_chunk_.x);
        const std::int64_t dcy = std::llabs(e.home_chunk.y - origin_chunk_.y);
        const std::int64_t dcz = std::llabs(e.home_chunk.z - origin_chunk_.z);
        if (std::max({dcx, dcy, dcz}) > 2) continue;

        const float dx = player_gx - e.gx;
        const float dy = player_gy - (e.gy + 0.9f);
        const float dz = player_gz - e.gz;
        const float dist_m = std::sqrt(dx * dx + dy * dy + dz * dz);

        if (e.kind == InteractiveKind::NpcExplorer) {
            const auto home_p = ensure_plan(e.home_chunk.x, e.home_chunk.y, e.home_chunk.z);
            e.nav_repath_timer_s = std::max(0.0f, e.nav_repath_timer_s - dt);
            e.idle_pause_s = std::max(0.0f, e.idle_pause_s - dt);
            e.alert_hold_s = std::max(0.0f, e.alert_hold_s - dt);

            simulation::SensoryQuery sq{};
            sq.observer_is_blind_troglomorph = false;
            sq.target_illuminance_millilux = ctrl.lantern_lit
                ? static_cast<std::int32_t>(85000.0f / (1.0f + 0.18f * dist_m * dist_m))
                : 0;
            sq.distance_mm = static_cast<std::int32_t>(dist_m * 1000.0f);
            sq.emitted_sound_db = player_sound_db;
            const auto sres = simulation::evaluate_sensory_detection(sq);
            e.alerted_sight = sres.detected_by_sight;
            e.alerted_sound = sres.detected_by_hearing;
            if (!ctrl.is_dead && dist_m < 6.8f && (e.alerted_sight || e.alerted_sound)) {
                e.alert_hold_s = std::max(e.alert_hold_s, 1.85f);
            }

            if (e.alert_hold_s > 0.0f && dist_m < 8.2f) {
                const float face_yaw = std::atan2(dx, -dz);
                float keep_away_vx = 0.0f, keep_away_vz = 0.0f;
                const float hd = std::hypot(dx, dz);
                if (hd < 1.55f && hd > 1e-3f) {
                    keep_away_vx = -(dx / hd) * (1.55f - hd) * 1.8f;
                    keep_away_vz = -(dz / hd) * (1.55f - hd) * 1.8f;
                }
                steer_and_ground_walker(e, keep_away_vx, keep_away_vz, 7.5f, 3.6f, face_yaw, true, 3.4f, *home_p);
            } else if (e.idle_pause_s > 0.0f) {
                steer_and_ground_walker(e, 0.0f, 0.0f, 6.5f, 2.4f, e.yaw, false, 3.4f, *home_p);
            } else {
                if (e.nav_waypoints.empty() || e.nav_wp_idx >= e.nav_waypoints.size() || e.nav_repath_timer_s <= 0.0f) {
                    static constexpr std::array<std::pair<float, float>, 4> kOffsets = {{
                        { 2.4f,  1.8f}, {-2.4f,  1.8f}, {-2.2f, -2.0f}, { 2.2f, -2.0f}
                    }};
                    float gx_goal = e.base_gx, gz_goal = e.base_gz;
                    for (int tries = 0; tries < 4; ++tries) {
                        const auto& off = kOffsets[(e.patrol_idx + static_cast<std::uint8_t>(tries)) & 3u];
                        const float cx_t = home_p->hub_cx + off.first;
                        const float cz_t = home_p->hub_cz + off.second;
                        const bool clear_shaft = !home_p->portal_down ||
                            (std::hypot(cx_t - home_p->down_shaft_x, cz_t - home_p->down_shaft_z) > home_p->down_shaft_r + 1.9f);
                        if (clear_shaft &&
                            eval_local_collision_sdf(cx_t - origin_gx, (home_p->floor_y - origin_gy) + 0.85f, cz_t - origin_gz) < -0.52f) {
                            gx_goal = cx_t;
                            gz_goal = cz_t;
                            e.patrol_idx = static_cast<std::uint8_t>((e.patrol_idx + static_cast<std::uint8_t>(tries)) & 3u);
                            break;
                        }
                    }
                    plan_smooth_entity_path(e, gx_goal, home_p->floor_y, gz_goal, *home_p);
                    e.nav_repath_timer_s = 3.2f;
                }

                float wish_vx = 0.0f, wish_vz = 0.0f;
                if (e.nav_wp_idx < e.nav_waypoints.size()) {
                    const auto& wp = e.nav_waypoints[e.nav_wp_idx];
                    const float wdx = wp[0] - e.gx, wdz = wp[2] - e.gz;
                    const float wd = std::hypot(wdx, wdz);
                    if (wd < 0.55f) {
                        ++e.nav_wp_idx;
                        if (e.nav_wp_idx >= e.nav_waypoints.size()) {
                            e.patrol_idx = static_cast<std::uint8_t>((e.patrol_idx + 1u) & 3u);
                            e.idle_pause_s = 1.25f;
                        }
                    } else {
                        const float patrol_spd = 1.42f;
                        wish_vx = (wdx / wd) * patrol_spd;
                        wish_vz = (wdz / wd) * patrol_spd;
                    }
                }
                steer_and_ground_walker(e, wish_vx, wish_vz, 5.5f, 3.4f, e.yaw, false, 3.4f, *home_p);
            }
        } else if (e.kind == InteractiveKind::HostilePredator) {
            const auto home_p = ensure_plan(e.home_chunk.x, e.home_chunk.y, e.home_chunk.z);
            e.attack_cooldown_s = std::max(0.0f, e.attack_cooldown_s - dt);
            e.vocal_cooldown_s = std::max(0.0f, e.vocal_cooldown_s - dt);
            e.nav_repath_timer_s = std::max(0.0f, e.nav_repath_timer_s - dt);
            e.alert_hold_s = std::max(0.0f, e.alert_hold_s - dt);

            const bool is_blind_stalker = (e.subtype == 0u);
            simulation::SensoryQuery sq{};
            sq.observer_is_blind_troglomorph = is_blind_stalker;
            sq.target_illuminance_millilux = ctrl.lantern_lit
                ? static_cast<std::int32_t>(75000.0f / (1.0f + 0.16f * dist_m * dist_m))
                : 0;
            sq.distance_mm = static_cast<std::int32_t>(dist_m * 1000.0f);
            sq.emitted_sound_db = player_sound_db;
            const auto sres = simulation::evaluate_sensory_detection(sq);
            const bool fresh_detect = (!ctrl.free_fly && !ctrl.is_dead) &&
                                      (sres.detected_by_sight || sres.detected_by_hearing ||
                                       (ctrl.stepped_mycelium_this_frame && dist_m < 20.0f));
            if (fresh_detect && dist_m < 17.5f && std::fabs(dy) < 5.0f) {
                if (e.alert_hold_s <= 0.0f && e.vocal_cooldown_s <= 0.0f && out_events) {
                    out_events->predator_shriek = true;
                    out_events->predator_az_rad = az_from_cam(e.gx, e.gz);
                    e.vocal_cooldown_s = 4.2f;
                }
                e.alert_hold_s = 3.2f;
                e.last_target_gx = player_gx;
                e.last_target_gz = player_gz;
                e.alerted_sight = sres.detected_by_sight;
                e.alerted_sound = sres.detected_by_hearing;
            } else if (e.alert_hold_s <= 0.0f) {
                e.alerted_sight = false;
                e.alerted_sound = false;
            }

            bool dazzled_by_flare = false;
            float flare_rx = 0.0f, flare_rz = 0.0f;
            if (!is_blind_stalker) {
                for (const auto& pr : projs_copy) {
                    if (pr.is_flare && pr.life_s > 0.0f) {
                        const float fdx = e.gx - pr.gx, fdz = e.gz - pr.gz;
                        const float fd = std::hypot(fdx, fdz);
                        if (fd < 6.5f && fd > 1e-3f) {
                            dazzled_by_flare = true;
                            flare_rx = fdx / fd;
                            flare_rz = fdz / fd;
                            break;
                        }
                    }
                }
            }

            if (dazzled_by_flare) {
                e.windup_s = 0.0f;
                steer_and_ground_walker(e, flare_rx * 3.5f, flare_rz * 3.5f, 9.0f, 6.0f,
                                        std::atan2(flare_rx, -flare_rz), true, 4.8f, *home_p);
            } else if (e.alert_hold_s > 0.0f && !ctrl.is_dead) {
                const float hdist = std::max(std::hypot(dx, dz), 1e-3f);
                const float face_player_yaw = std::atan2(dx, -dz);

                if (hdist <= 2.45f && std::fabs(dy) < 2.2f) {
                    steer_and_ground_walker(e, 0.0f, 0.0f, 9.5f, 6.2f, face_player_yaw, true, 4.5f, *home_p);
                    if (e.attack_cooldown_s <= 0.0f) {
                        e.windup_s += dt;
                        if (e.windup_s >= 0.55f) {
                            e.windup_s = 0.0f;
                            e.attack_cooldown_s = 1.55f;
                            const float dmg = is_blind_stalker ? 25.0f : 18.0f;
                            apply_player_damage(ctrl, dmg, e.name);
                            ctrl.vx += (dx / hdist) * 4.8f;
                            ctrl.vz += (dz / hdist) * 4.8f;
                            ctrl.camera_dip_vel += 3.2f;
                            ctrl.camera_roll_rad = 0.14f;
                            ctrl.stagger_timer_s = 0.35f;
                            if (out_events) {
                                out_events->player_attacked = true;
                                out_events->attack_damage = dmg;
                                out_events->predator_az_rad = az_from_cam(e.gx, e.gz);
                            }
                        }
                    }
                } else {
                    e.windup_s = std::max(0.0f, e.windup_s - dt * 2.0f);
                    if (e.nav_repath_timer_s <= 0.0f || e.nav_waypoints.empty() || e.nav_wp_idx >= e.nav_waypoints.size()) {
                        plan_smooth_entity_path(e, e.last_target_gx, home_p->floor_y, e.last_target_gz, *home_p);
                        e.nav_repath_timer_s = 0.45f;
                    }
                    const float chase_spd = is_blind_stalker ? 4.2f : (ctrl.lantern_lit ? 2.6f : 4.4f);
                    float wvx = (dx / hdist) * chase_spd;
                    float wvz = (dz / hdist) * chase_spd;
                    if (e.nav_wp_idx < e.nav_waypoints.size()) {
                        const auto& wp = e.nav_waypoints[e.nav_wp_idx];
                        const float wdx = wp[0] - e.gx, wdz = wp[2] - e.gz;
                        const float wd = std::hypot(wdx, wdz);
                        if (wd < 0.70f) ++e.nav_wp_idx;
                        else {
                            wvx = (wdx / wd) * chase_spd;
                            wvz = (wdz / wd) * chase_spd;
                        }
                    }
                    steer_and_ground_walker(e, wvx, wvz, 8.5f, 5.6f, face_player_yaw, false, 4.6f, *home_p);
                }
            } else {
                e.windup_s = std::max(0.0f, e.windup_s - dt * 2.0f);
                if (e.nav_waypoints.empty() || e.nav_wp_idx >= e.nav_waypoints.size() || e.nav_repath_timer_s <= 0.0f) {
                    const float ang = static_cast<float>(e.patrol_idx) * (kPiF * 0.5f) + 0.4f;
                    const float gx_p = e.base_gx + std::cos(ang) * 2.5f;
                    const float gz_p = e.base_gz + std::sin(ang) * 2.1f;
                    plan_smooth_entity_path(e, gx_p, home_p->floor_y, gz_p, *home_p);
                    e.nav_repath_timer_s = 2.6f;
                }
                float wvx = 0.0f, wvz = 0.0f;
                if (e.nav_wp_idx < e.nav_waypoints.size()) {
                    const auto& wp = e.nav_waypoints[e.nav_wp_idx];
                    const float wdx = wp[0] - e.gx, wdz = wp[2] - e.gz;
                    const float wd = std::hypot(wdx, wdz);
                    if (wd < 0.60f) {
                        ++e.nav_wp_idx;
                        if (e.nav_wp_idx >= e.nav_waypoints.size()) {
                            e.patrol_idx = static_cast<std::uint8_t>((e.patrol_idx + 1u) & 3u);
                        }
                    } else {
                        wvx = (wdx / wd) * 1.65f;
                        wvz = (wdz / wd) * 1.65f;
                    }
                }
                steer_and_ground_walker(e, wvx, wvz, 6.0f, 4.2f, e.yaw, false, 4.4f, *home_p);

                if (is_blind_stalker && dist_m < 24.0f && e.vocal_cooldown_s <= 0.0f && out_events &&
                    out_events->predator_mimic_speech.empty()) {
                    out_events->predator_mimic_speech = ((frame_counter_ & 1u) == 0u)
                        ? "Over here, hold the light."
                        : "Help, below the stone.";
                    out_events->predator_az_rad = az_from_cam(e.gx, e.gz);
                    e.vocal_cooldown_s = 9.5f;
                }
            }
        } else if (e.kind == InteractiveKind::FaunaCreature) {
            const auto home_p = ensure_plan(e.home_chunk.x, e.home_chunk.y, e.home_chunk.z);
            e.vocal_cooldown_s = std::max(0.0f, e.vocal_cooldown_s - dt);
            e.alert_hold_s = std::max(0.0f, e.alert_hold_s - dt);
            simulation::SensoryQuery sq{};
            sq.observer_is_blind_troglomorph = (e.subtype <= 2u);
            sq.target_illuminance_millilux = ctrl.lantern_lit ? 25000 : 0;
            sq.distance_mm = static_cast<std::int32_t>(dist_m * 1000.0f);
            sq.emitted_sound_db = player_sound_db;
            const auto sres = simulation::evaluate_sensory_detection(sq);
            if (sres.detected_by_hearing) e.alert_hold_s = 1.6f;
            e.alerted_sound = (e.alert_hold_s > 0.0f);

            const float spd = e.alerted_sound ? 1.85f : 0.85f;
            e.walk_cycle_phase = wrap_angle_pi(e.walk_cycle_phase + spd * dt);
            const float ph = e.walk_cycle_phase + static_cast<float>(e.id.lo & 63u) * 0.25f;

            if (e.subtype == 0u || e.subtype == 1u) {
                float tx_f = e.base_gx + std::cos(ph) * 1.6f;
                float tz_f = e.base_gz + std::sin(ph) * 1.3f;
                if (home_p->portal_down) {
                    const float sdx = tx_f - home_p->down_shaft_x, sdz = tz_f - home_p->down_shaft_z;
                    const float sd = std::hypot(sdx, sdz);
                    if (sd < home_p->down_shaft_r + 1.5f && sd > 1e-3f) {
                        tx_f = home_p->down_shaft_x + (sdx / sd) * (home_p->down_shaft_r + 1.6f);
                        tz_f = home_p->down_shaft_z + (sdz / sd) * (home_p->down_shaft_r + 1.6f);
                    }
                }
                e.vx += ((tx_f - e.gx) * 2.2f - e.vx) * std::min(1.0f, dt * 4.5f);
                e.vz += ((tz_f - e.gz) * 2.2f - e.vz) * std::min(1.0f, dt * 4.5f);
                e.gx += e.vx * dt;
                e.gz += e.vz * dt;
                if (std::hypot(e.vx, e.vz) > 0.03f) {
                    const float diff = wrap_angle_pi(std::atan2(e.vx, -e.vz) - e.yaw);
                    e.yaw = wrap_angle_pi(e.yaw + std::clamp(diff, -4.0f * dt, 4.0f * dt));
                }
            } else if (e.subtype == 2u || e.subtype == 3u) {
                const float tx_f = e.base_gx + std::cos(ph * 0.8f) * 1.1f;
                const float tz_f = e.base_gz + std::sin(ph) * 0.9f;
                steer_and_ground_walker(e, (tx_f - e.gx) * 1.8f, (tz_f - e.gz) * 1.8f,
                                        5.5f, 4.0f, e.yaw, false, 3.0f, *home_p);
                if (e.subtype == 3u && !stalker_nearby && !e.alerted_sound && dist_m < 18.0f &&
                    e.vocal_cooldown_s <= 0.0f && out_events && !out_events->fauna_call) {
                    out_events->fauna_call = true;
                    out_events->fauna_species_idx = 5u;
                    out_events->fauna_az_rad = az_from_cam(e.gx, e.gz);
                    e.vocal_cooldown_s = 5.4f + static_cast<float>(e.id.lo & 3u);
                }
            } else if (e.subtype == 4u) {
                const float tx_b = e.base_gx + std::cos(ph * 1.3f) * 3.6f;
                const float tz_b = e.base_gz + std::sin(ph * 1.3f) * 3.1f;
                const float ty_b = e.base_gy + std::sin(ph * 2.6f) * 0.32f;
                e.vx += ((tx_b - e.gx) * 3.2f - e.vx) * std::min(1.0f, dt * 5.0f);
                e.vy += ((ty_b - e.gy) * 3.2f - e.vy) * std::min(1.0f, dt * 5.0f);
                e.vz += ((tz_b - e.gz) * 3.2f - e.vz) * std::min(1.0f, dt * 5.0f);
                e.gx += e.vx * dt;
                e.gy += e.vy * dt;
                e.gz += e.vz * dt;
                if (std::hypot(e.vx, e.vz) > 0.05f) {
                    const float diff = wrap_angle_pi(std::atan2(e.vx, -e.vz) - e.yaw);
                    e.yaw = wrap_angle_pi(e.yaw + std::clamp(diff, -5.2f * dt, 5.2f * dt));
                }
                if (dist_m < 20.0f && e.vocal_cooldown_s <= 0.0f && out_events && !out_events->fauna_call) {
                    out_events->fauna_call = true;
                    out_events->fauna_species_idx = 10u;
                    out_events->fauna_az_rad = az_from_cam(e.gx, e.gz);
                    e.vocal_cooldown_s = 6.2f + static_cast<float>(e.id.lo & 3u);
                }
            }
        } else if (e.kind == InteractiveKind::Minecart) {
            if (std::fabs(e.vz) > 0.02f) {
                e.gz += e.vz * dt;
                e.vz *= std::max(0.0f, 1.0f - dt * 0.85f);
                if (e.gz < e.rail_min_z) { e.gz = e.rail_min_z; e.vz = -e.vz * 0.45f; }
                if (e.gz > e.rail_max_z) { e.gz = e.rail_max_z; e.vz = -e.vz * 0.45f; }
            }
        } else if (e.kind == InteractiveKind::HoistLift) {
            const float target_y = e.toggled ? e.rail_min_z : e.rail_max_z;
            const float diff_y = target_y - e.gy;
            if (std::fabs(diff_y) > 0.015f) {
                const float step_y = std::clamp(diff_y, -3.4f * dt, 3.4f * dt);
                e.vy = step_y / dt;
                e.gy += step_y;
                if (out_events && dist_m < 14.0f) out_events->hoist_moving = true;
            } else {
                e.gy = target_y;
                e.vy = 0.0f;
            }
        } else if (e.kind == InteractiveKind::PressureTrap) {
            e.attack_cooldown_s = std::max(0.0f, e.attack_cooldown_s - dt);
            if (!e.toggled && !ctrl.is_dead && !ctrl.free_fly && !ctrl.crouching && !ctrl.crawling &&
                e.attack_cooldown_s <= 0.0f) {
                const float h_tr = std::hypot(player_gx - e.gx, player_gz - e.gz);
                const float f_tr = std::fabs((player_gy - ctrl.eye_height_m) - e.gy);
                if (h_tr < 0.72f && f_tr < 0.55f) {
                    e.attack_cooldown_s = 3.2f;
                    apply_player_damage(ctrl, 20.0f, "Dungeon wall-dart pressure trap");
                    ctrl.camera_dip_vel += 2.2f;
                    ctrl.camera_roll_rad = -0.10f;
                    if (out_events) out_events->trap_triggered = true;
                }
            }
        }
    }

    // Advance continuous Flash-Flood Sluice Water-Level Surge Waves (§8.1.4)!
    std::vector<ChunkCoord3D> water_rebuilds;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& [sc, tgt_d] : sluice_target_deltas_) {
            float& cur_d = sluice_water_deltas_[sc];
            const float err = tgt_d - cur_d;
            if (std::fabs(err) > 0.004f) {
                const float step_w = std::clamp(err, -0.36f * dt, 0.36f * dt);
                cur_d += step_w;
                if (out_events && std::llabs(sc.x - origin_chunk_.x) <= 1 && std::llabs(sc.z - origin_chunk_.z) <= 1) {
                    out_events->water_surge_active = true;
                }
                if (sc == origin_chunk_ && ctrl.in_water && !ctrl.free_fly) {
                    // Hydrodynamic surge drag current pushes wading/swimming player!
                    const float dir_s = (tgt_d > 0.0f) ? 1.0f : -1.0f;
                    ctrl.vx += 0.85f * dir_s * dt;
                    ctrl.vz += 0.65f * dir_s * dt;
                }
                const float built_d = sluice_built_deltas_.count(sc) ? sluice_built_deltas_[sc] : 0.0f;
                if (std::fabs(cur_d - built_d) >= 0.06f || std::fabs(tgt_d - cur_d) <= 0.008f) {
                    sluice_built_deltas_[sc] = cur_d;
                    water_rebuilds.push_back(sc);
                }
            }
        }
    }
    for (const auto& wc : water_rebuilds) {
        auto m0 = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(wc.x, wc.y, wc.z, 0u));
        std::lock_guard<std::mutex> lk(cache_mtx_);
        meshes_[MeshKey{wc, 0u}] = std::move(m0);
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        std::size_t wi = 0;
        for (auto& dst : entities_) {
            while (wi < ents_work.size() && ents_work[wi].id != dst.id) ++wi;
            if (wi < ents_work.size() && ents_work[wi].id == dst.id && dst.active) {
                const auto& src = ents_work[wi];
                dst.gx = src.gx; dst.gy = src.gy; dst.gz = src.gz;
                dst.vx = src.vx; dst.vy = src.vy; dst.vz = src.vz;
                dst.yaw = src.yaw;
                dst.windup_s = src.windup_s;
                dst.attack_cooldown_s = src.attack_cooldown_s;
                dst.vocal_cooldown_s = src.vocal_cooldown_s;
                dst.walk_cycle_phase = src.walk_cycle_phase;
                dst.alert_hold_s = src.alert_hold_s;
                dst.idle_pause_s = src.idle_pause_s;
                dst.nav_repath_timer_s = src.nav_repath_timer_s;
                dst.last_target_gx = src.last_target_gx;
                dst.last_target_gz = src.last_target_gz;
                dst.patrol_idx = src.patrol_idx;
                dst.nav_wp_idx = src.nav_wp_idx;
                dst.nav_waypoints = src.nav_waypoints;
                dst.alerted_sight = src.alerted_sight;
                dst.alerted_sound = src.alerted_sound;
            }
        }
    }

    // Step ballistic rigid-body thrown flares/stones + 5%-15% CH4 Firedamp Deflagration check (§8.2.2)!
    for (auto& pr : projs_copy) {
        pr.life_s -= dt;
        if (pr.settled || pr.life_s <= 0.0f) continue;

        const std::int64_t pcx = floor_div(static_cast<std::int64_t>(std::llround(pr.gx * 1000.0)), kChunkExtentMm);
        const std::int64_t pcy = floor_div(static_cast<std::int64_t>(std::llround(pr.gy * 1000.0)), kChunkExtentMm);
        const std::int64_t pcz = floor_div(static_cast<std::int64_t>(std::llround(pr.gz * 1000.0)), kChunkExtentMm);
        const auto pplan = ensure_plan(pcx, pcy, pcz);

        // Open-flame Magnesium Flare entering ceiling Zone-2 methane pocket triggers Firedamp Deflagration!
        if (pr.is_flare && !pr.in_water && pplan->gas_hazard && pr.gy > pplan->floor_y + 3.5f) {
            pr.life_s = 0.25f;
            pr.settled = true;
            if (out_events) out_events->firedamp_deflagration = true;
            const float bdx = player_gx - pr.gx, bdz = player_gz - pr.gz;
            const float bd = std::max(std::hypot(bdx, bdz), 0.5f);
                if (bd < 10.0f) {
                    apply_player_damage(ctrl, 42.0f * (1.0f - bd / 10.0f), "Firedamp CH4 deflagration");
                    ctrl.vx += (bdx / bd) * (12.0f / bd);
                    ctrl.vz += (bdz / bd) * (12.0f / bd);
                    ctrl.camera_roll_rad = 0.16f;
                }
                {
                    std::lock_guard<std::mutex> lk(cache_mtx_);
                    for (auto& pp : physics_props_) {
                        if (!pp.active || pp.home_chunk != pplan->coord) continue;
                        const float px = static_cast<float>(pp.body.pos_mm.x) * 0.001f - pr.gx;
                        const float pz = static_cast<float>(pp.body.pos_mm.z) * 0.001f - pr.gz;
                        const float pd = std::max(std::hypot(px, pz), 0.4f);
                        if (pd < 11.0f) {
                            const float imp_mm_s = (8500.0f / pd);
                            pp.body.vel_mm_s.x += static_cast<std::int64_t>((px / pd) * imp_mm_s);
                            pp.body.vel_mm_s.y += 2600LL;
                            pp.body.vel_mm_s.z += static_cast<std::int64_t>((pz / pd) * imp_mm_s);
                            pp.body.sleeping = false;
                        }
                    }
                }
                continue;
            }

        const float wy = effective_chunk_water_y(*pplan);
        if (pplan->has_water && pr.gy < wy) {
            if (!pr.in_water) {
                pr.in_water = true;
                if (out_proj_water_splash) *out_proj_water_splash = true;
            }
            pr.vx *= std::max(0.0f, 1.0f - dt * 4.5f);
            pr.vy = std::max(-1.8f, pr.vy * (1.0f - dt * 5.0f) - 2.2f * dt);
            pr.vz *= std::max(0.0f, 1.0f - dt * 4.5f);
        } else {
            pr.vy -= 9.81f * dt;
        }

        pr.gx += pr.vx * dt;
        pr.gy += pr.vy * dt;
        pr.gz += pr.vz * dt;

        const float lx = pr.gx - static_cast<float>(origin_chunk_.x) * kChunkM;
        const float ly = pr.gy - static_cast<float>(origin_chunk_.y) * kChunkM;
        const float lz = pr.gz - static_cast<float>(origin_chunk_.z) * kChunkM;
        const float d = eval_local_collision_sdf(lx, ly, lz);
        if (d > -0.10f) {
            const auto n = eval_local_collision_grad(lx, ly, lz);
            const float pen = d + 0.10f;
            pr.gx += n[0] * pen;
            pr.gy += n[1] * pen;
            pr.gz += n[2] * pen;
            const float vn = pr.vx * n[0] + pr.vy * n[1] + pr.vz * n[2];
            if (vn < 0.0f) {
                if (out_proj_impact_mps) *out_proj_impact_mps = std::max(*out_proj_impact_mps, -vn);
                pr.vx = (pr.vx - n[0] * vn) * 0.76f - n[0] * vn * 0.42f;
                pr.vy = (pr.vy - n[1] * vn) * 0.76f - n[1] * vn * 0.42f;
                pr.vz = (pr.vz - n[2] * vn) * 0.76f - n[2] * vn * 0.42f;
                if (std::sqrt(pr.vx * pr.vx + pr.vy * pr.vy + pr.vz * pr.vz) < 0.45f && n[1] > 0.6f) {
                    pr.settled = true;
                }
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        projectiles_.clear();
        for (const auto& pr : projs_copy) {
            if (pr.life_s > 0.0f) projectiles_.push_back(pr);
        }
    }

    // Step Live Millimetre Multi-Body Rigid Bodies & XPBD Tethered Hanging Lanterns (§11.3)!
    {
        const auto cur_p = ensure_plan(origin_chunk_.x, origin_chunk_.y, origin_chunk_.z);
        const auto nb_phys = gather_neighbors_3x3x3(origin_chunk_.x, origin_chunk_.y, origin_chunk_.z);
        std::vector<std::size_t> prop_indices;
        std::vector<physics::RigidBodyMm> bodies_step;
        std::vector<physics::XpbdDistanceConstraintMm> tethers_step;
        std::vector<Vec3Mm> prev_vels;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            for (std::size_t i = 0; i < physics_props_.size(); ++i) {
                auto& pp = physics_props_[i];
                if (!pp.active || pp.home_chunk != origin_chunk_) continue;
                // Couple barometric cave draft onto XPBD hanging lanterns + player body push onto crates/boulders
                if (pp.kind == PhysicsPropKind::HangingLantern) {
                    const float gust = std::sin(static_cast<float>(frame_counter_) * 0.045f + static_cast<float>(pp.body.id));
                    pp.body.vel_mm_s.x += static_cast<std::int64_t>((cur_p->wind_vx * 180.0f + gust * 95.0f) * dt);
                    pp.body.vel_mm_s.z += static_cast<std::int64_t>((cur_p->wind_vz * 180.0f - gust * 75.0f) * dt);
                } else if (!ctrl.free_fly && !ctrl.is_dead) {
                    const float px = static_cast<float>(pp.body.pos_mm.x) * 0.001f;
                    const float py = static_cast<float>(pp.body.pos_mm.y) * 0.001f;
                    const float pz = static_cast<float>(pp.body.pos_mm.z) * 0.001f;
                    const float pdx = px - player_gx;
                    const float pdy = py - (player_gy - ctrl.eye_height_m + 0.45f);
                    const float pdz = pz - player_gz;
                    const float hd = std::hypot(pdx, pdz);
                    if (hd < 0.88f && hd > 1e-3f && std::fabs(pdy) < 0.65f && player_spd > 0.3f) {
                        const float push_v = player_spd * 620.0f;
                        pp.body.vel_mm_s.x += static_cast<std::int64_t>((pdx / hd) * push_v * dt * 8.0f);
                        pp.body.vel_mm_s.z += static_cast<std::int64_t>((pdz / hd) * push_v * dt * 8.0f);
                        pp.body.sleeping = false;
                    }
                }
                const std::uint32_t local_bi = static_cast<std::uint32_t>(bodies_step.size());
                prop_indices.push_back(i);
                prev_vels.push_back(pp.body.vel_mm_s);
                bodies_step.push_back(pp.body);
                if (pp.has_tether) {
                    auto t_loc = pp.tether;
                    t_loc.body_a = local_bi;
                    t_loc.anchor_to_world = true;
                    tethers_step.push_back(t_loc);
                }
            }
        }

        if (!bodies_step.empty()) {
            const std::int32_t step_ms = std::clamp(static_cast<std::int32_t>(std::lround(dt * 1000.0f)), 4, 50);
            Vec3Mm flood_v{0, 0, 0};
            if (cur_p->archetype == ChunkArchetype::SubterraneanSettlement) {
                flood_v.x = 1350;
            } else if (cur_p->has_water && cur_p->portal_e) {
                flood_v.x = 380;
            }
            const std::int64_t wy_mm = cur_p->has_water
                ? static_cast<std::int64_t>(std::llround(effective_chunk_water_y(*cur_p) * 1000.0f))
                : (std::numeric_limits<std::int64_t>::min() / 2);

            auto rock_sdf_mm = [&](Vec3Mm pos_mm) -> std::int64_t {
                const float d_m = eval_world_sdf_3d(static_cast<double>(pos_mm.x) * 0.001,
                                                    static_cast<double>(pos_mm.y) * 0.001,
                                                    static_cast<double>(pos_mm.z) * 0.001, nb_phys);
                // Matches eval_world_sdf_3d sign convention: <0 in open air, >0 inside solid rock!
                return static_cast<std::int64_t>(std::llround(d_m * 1000.0f));
            };

            physics::PhysicsWorld::step_rigid_bodies_and_constraints(
                bodies_step, tethers_step, rock_sdf_mm, step_ms, flood_v, wy_mm);

            std::lock_guard<std::mutex> lk(cache_mtx_);
            std::size_t ti = 0;
            for (std::size_t bi = 0; bi < prop_indices.size(); ++bi) {
                const std::size_t idx = prop_indices[bi];
                if (idx >= physics_props_.size()) continue;
                auto& dst = physics_props_[idx];
                const Vec3Mm dv{
                    bodies_step[bi].vel_mm_s.x - prev_vels[bi].x,
                    bodies_step[bi].vel_mm_s.y - prev_vels[bi].y,
                    bodies_step[bi].vel_mm_s.z - prev_vels[bi].z
                };
                const float dv_mps = std::sqrt(static_cast<float>(dv.x * dv.x + dv.y * dv.y + dv.z * dv.z)) * 0.001f;
                if (dv_mps > 2.2f && out_events && dv_mps > out_events->prop_impact_mps) {
                    out_events->prop_impact_mps = dv_mps;
                    out_events->prop_impact_mat = (dst.kind == PhysicsPropKind::HangingLantern) ? 3u
                                                : ((dst.kind == PhysicsPropKind::SupplyCrate) ? 2u : 0u);
                }
                dst.body = bodies_step[bi];
                if (dst.has_tether && ti < tethers_step.size()) {
                    dst.tether.tension_mN = tethers_step[ti++].tension_mN;
                    const float dx_t = static_cast<float>(dst.body.pos_mm.x - dst.tether.world_anchor_mm.x);
                    const float dy_t = static_cast<float>(dst.tether.world_anchor_mm.y - dst.body.pos_mm.y);
                    const float dz_t = static_cast<float>(dst.body.pos_mm.z - dst.tether.world_anchor_mm.z);
                    const float len_t = std::max(dy_t, 250.0f);
                    dst.pitch_tilt = std::clamp(dz_t / len_t, -0.55f, 0.55f);
                    dst.roll_tilt  = std::clamp(-dx_t / len_t, -0.55f, 0.55f);
                }
            }
        }

        // Step incandescent 3D hammer-strike ballistic sparks
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (std::size_t si = 0; si < spark_particles_.size(); ) {
            auto& sp = spark_particles_[si];
            sp.life_s -= dt;
            if (sp.life_s <= 0.0f) {
                spark_particles_.erase(spark_particles_.begin() + static_cast<std::ptrdiff_t>(si));
                continue;
            }
            sp.vy -= 9.81f * dt;
            sp.gx += sp.vx * dt;
            sp.gy += sp.vy * dt;
            sp.gz += sp.vz * dt;
            ++si;
        }
    }
}

LocalEnvironmentSample InfiniteWorldStreamer::sample_local_environment(float cam_lx, float cam_ly, float cam_lz,
                                                                       const FpsControllerState& ctrl,
                                                                       float cam_yaw)
{
    LocalEnvironmentSample out{};
    const auto cp = ensure_plan(origin_chunk_.x, origin_chunk_.y, origin_chunk_.z);
    const float oy = static_cast<float>(origin_chunk_.y) * kChunkM;
    const float h_above_floor = (oy + cam_ly) - cp->floor_y;

    // 3-Zone Buoyancy Gas Stratification (§8.2):
    // Zone 0 = Floor Sump (CO2 chokedamp when crawling < 0.85m), Zone 1 = Mid Breathable, Zone 2 = Ceiling Dome (CH4 firedamp > 3.8m)
    out.gas_zone = (h_above_floor < 0.85f || ctrl.crawling) ? 0 : ((h_above_floor > 3.8f) ? 2 : 1);
    out.o2_pct = 20.8f;
    out.ch4_pct = 0.0f;
    out.co2_pct = 0.05f;

    if (cp->gas_hazard || cp->archetype == ChunkArchetype::DelverMine) {
        if (out.gas_zone == 0) {
            out.co2_pct = cp->gas_hazard ? 5.8f : 1.8f;
            out.o2_pct  = cp->gas_hazard ? 12.2f : 18.4f;
        } else if (out.gas_zone == 2) {
            out.ch4_pct = cp->gas_hazard ? 6.4f : 2.6f;
            out.o2_pct  = 19.2f;
        } else {
            out.ch4_pct = cp->gas_hazard ? 2.4f : 1.1f;
            out.o2_pct  = 20.1f;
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

    // Check nearby waterfall spatial emitter & predator danger tension for adaptive music!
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

    const bool hydrothermal = (cp->archetype == ChunkArchetype::AbyssalVentChamber ||
                               cp->archetype == ChunkArchetype::LavaTubeGallery);
    out.ambient_temp_c = hydrothermal ? 28.5f : ((cp->archetype == ChunkArchetype::SubterraneanSettlement) ? 16.5f : 12.8f);
    out.water_temp_c   = hydrothermal ? 26.0f : 9.2f;
    out.radiant_heat_kw = ctrl.lantern_lit ? 0.28f : 0.0f;
    const float pgy = oy + cam_ly;
    for (const auto& lp : cp->lights) {
        if (lp.r > lp.b * 1.25f) {
            const float d2 = (pgx - lp.gx) * (pgx - lp.gx) + (pgy - lp.gy) * (pgy - lp.gy) + (pgz - lp.gz) * (pgz - lp.gz);
            if (d2 < 36.0f) out.radiant_heat_kw += (lp.intensity * 1.35f) / (1.0f + 0.35f * d2);
        }
    }

    std::lock_guard<std::mutex> lk(cache_mtx_);
    const std::uint32_t shored = chunk_shoring_count_.count(origin_chunk_) ? chunk_shoring_count_.at(origin_chunk_) : 0u;
    if (chunk_collapsed_.count(origin_chunk_) && chunk_collapsed_.at(origin_chunk_)) {
        out.safety_factor = 1.85f + static_cast<float>(shored) * 0.60f; // Stabilized natural breakout arch post-collapse!
    } else {
        const std::uint32_t bores = chunk_excavations_.count(origin_chunk_) ? chunk_excavations_.at(origin_chunk_) : 0u;
        out.safety_factor = std::clamp(base_sf + static_cast<float>(shored) * 0.60f - static_cast<float>(bores) * 0.42f, 0.75f, 4.50f);
    }
    for (const auto& e : entities_) {
        if (e.active && e.kind == InteractiveKind::HostilePredator) {
            const float d = std::hypot(pgx - e.gx, pgz - e.gz);
            if (d < 18.0f) {
                const float threat = std::clamp((18.0f - d) / 14.0f, 0.0f, 1.0f) * ((e.alerted_sound || e.alerted_sight) ? 65536.0f : 36000.0f);
                out.nearest_danger_q16 = std::max(out.nearest_danger_q16, threat);
            }
        }
    }
    return out;
}

bool InfiniteWorldStreamer::anchor_guideline_piton(float cam_lx, float cam_ly, float cam_lz,
                                                   float dir_x, float dir_y, float dir_z)
{
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;
    float ax = cam_lx, ay = cam_ly - 1.25f, az = cam_lz;
    for (float t = 0.4f; t <= 3.6f; t += 0.14f) {
        if (eval_local_sdf(cam_lx + ux * t, cam_ly + uy * t, cam_lz + uz * t) >= 0.0f) {
            ax = cam_lx + ux * (t - 0.06f);
            ay = cam_ly + uy * (t - 0.06f);
            az = cam_lz + uz * (t - 0.06f);
            break;
        }
    }
    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (guideline_anchors_.size() >= 48u) guideline_anchors_.erase(guideline_anchors_.begin());
    guideline_anchors_.push_back(GuidelineAnchor{
        static_cast<float>(origin_chunk_.x) * kChunkM + ax,
        static_cast<float>(origin_chunk_.y) * kChunkM + ay,
        static_cast<float>(origin_chunk_.z) * kChunkM + az
    });
    return true;
}

std::string InfiniteWorldStreamer::inspect_survey_transit(float cam_lx, float cam_ly, float cam_lz,
                                                          float yaw, float pitch)
{
    const float ux = std::sin(yaw) * std::cos(pitch);
    const float uy = std::sin(pitch);
    const float uz = -std::cos(yaw) * std::cos(pitch);
    float range_m = 48.0f;
    for (float t = 0.3f; t <= 48.0f; t += 0.25f) {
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
                  "[TRANSIT] Gyro Az %.1f deg | Inc %+.1f deg | Range %.1f m | %s | Hoek-Brown SF=%.2f | Zone%d O2=%.1f%% CH4=%.1f%%",
                  az_deg, inc_deg, range_m, rock.logical_id.data(), env.safety_factor, env.gas_zone, env.o2_pct, env.ch4_pct);
    return buf;
}

std::string InfiniteWorldStreamer::peek_interaction_prompt(float cam_lx, float cam_ly, float cam_lz,
                                                           float dir_x, float dir_y, float dir_z)
{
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
    case InteractiveKind::NpcExplorer:       return "[E] Speak with " + best->name;
    case InteractiveKind::PortcullisLever:   return std::string("[E] Pull ") + best->name + (best->toggled ? " (Close Gate)" : " (Open Gate)");
    case InteractiveKind::SluiceWheel:       return "[E] Turn " + best->name;
    case InteractiveKind::Minecart:          return "[E] Push / Roll " + best->name;
    case InteractiveKind::CollectibleArtifact:
    case InteractiveKind::CollectibleMap:
    case InteractiveKind::CollectibleOre:
    case InteractiveKind::CollectibleOil:    return "[E] Collect " + best->name;
    case InteractiveKind::HarvestableFlora:  return "[E] Harvest " + best->name;
    case InteractiveKind::HoistLift:         return std::string("[E] Operate ") + best->name + (best->toggled ? " (Ascend Shaft)" : " (Descend Shaft)");
    case InteractiveKind::PressureTrap:      return best->toggled ? "[DISARMED] Wedged Stone Pressure Plate" : "[E] Wedge " + best->name + " with Steel Piton";
    case InteractiveKind::HostilePredator:   return "[H/LMB] Strike " + best->name + " (HP " + std::to_string(static_cast<int>(best->hp)) + ")";
    case InteractiveKind::FaunaCreature:     return "[E] Observe " + best->name;
    default: return "[E] Interact: " + best->name;
    }
}

InteractionResult InfiniteWorldStreamer::try_interact(float cam_lx, float cam_ly, float cam_lz,
                                                      float dir_x, float dir_y, float dir_z,
                                                      FpsControllerState* ctrl)
{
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
            res.prompt_or_status = best->toggled
                ? "[MECHANISM] Portcullis raised! North sanctum archway open."
                : "[MECHANISM] Portcullis lowered! Iron bars sealed.";
        } else if (best->kind == InteractiveKind::SluiceWheel) {
            best->toggled = !best->toggled;
            sluice_target_deltas_[best->home_chunk] = best->toggled ? +0.46f : -0.34f;
            rebuild_water_chunk = best->home_chunk;
            res.water_changed = true;
            res.prompt_or_status = best->toggled
                ? "[SURGE] Sluice gate opened: multi-chunk flash-flood surge rising (+0.46 m) with hydrodynamic drag!"
                : "[SURGE] Sluice drainage weir opened: water surging downward (-0.34 m) across connected channels!";
        } else if (best->kind == InteractiveKind::HoistLift) {
            best->toggled = !best->toggled;
            res.gate_toggled = true;
            res.prompt_or_status = best->toggled
                ? "[HOIST] Counterweight released — iron hoist cage descending 32.8 m down shaft!"
                : "[HOIST] Counterweight engaged — iron hoist cage ascending 32.8 m to collar!";
        } else if (best->kind == InteractiveKind::PressureTrap) {
            if (!best->toggled) {
                best->toggled = true;
                res.item_collected = true;
                if (ctrl && ctrl->piton_count > 0u) --ctrl->piton_count;
                res.prompt_or_status = "[DISARMED] Wedged bronze-rimmed pressure plate flush with a forged steel piton!";
            } else {
                res.prompt_or_status = "[TRAP] Pressure plate is already safely wedged flush.";
            }
        } else if (best->kind == InteractiveKind::Minecart) {
            const float push_sign = (dir_z >= 0.0f) ? 1.0f : -1.0f;
            best->vz = push_sign * 4.6f;
            res.minecart_pushed = true;
            res.prompt_or_status = "[HAULAGE] Shoved riveted ore minecart along iron rails!";
        } else if (best->kind == InteractiveKind::CollectibleArtifact ||
                   best->kind == InteractiveKind::CollectibleMap ||
                   best->kind == InteractiveKind::CollectibleOre ||
                   best->kind == InteractiveKind::CollectibleOil) {
            best->active = false;
            res.item_collected = true;
            res.prompt_or_status = "[ACQUIRED] " + best->name + " — " + best->speech_or_lore;
            if (ctrl) {
                if (best->kind == InteractiveKind::CollectibleArtifact) ++ctrl->collected_artifacts;
                else if (best->kind == InteractiveKind::CollectibleMap) ++ctrl->collected_maps;
                else if (best->kind == InteractiveKind::CollectibleOre) ++ctrl->collected_ore;
                else ctrl->lamp_oil = 100.0f;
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
        auto m0 = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(rebuild_water_chunk.x, rebuild_water_chunk.y, rebuild_water_chunk.z, 0u));
        std::lock_guard<std::mutex> lk(cache_mtx_);
        meshes_[MeshKey{rebuild_water_chunk, 0u}] = std::move(m0);
    }
    return res;
}

HammerStrikeResult InfiniteWorldStreamer::strike_survey_hammer(float cam_lx, float cam_ly, float cam_lz,
                                                               float dir_x, float dir_y, float dir_z,
                                                               bool excavate_rock,
                                                               FpsControllerState& ctrl)
{
    HammerStrikeResult out{};
    ctrl.hammer_swing_phase = 1.0f;
    physics::PhysicsWorld::step_combat_swing(ctrl.hammer_combat_state, WorldTime{ctrl.combat_clock_ms}, true);

    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;

    // 1. Check close-quarters melee combat strike against HostilePredator entities (§11.2)!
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

    // 1b. Check direct kinetic hammer strike against LivePhysicsProp (XPBD Hanging Lanterns, Supply Crates, Spall Boulders) (§11.3)!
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

            const Vec3Mm imp_mN_s{
                static_cast<std::int64_t>(ux * 26'000.0f),
                static_cast<std::int64_t>(std::max(7'500.0f, uy * 18'000.0f + 8'500.0f)),
                static_cast<std::int64_t>(uz * 26'000.0f)
            };
            // Off-center impact lever arm induces realistic tumbling torque (r x J) via PhysicsWorld (§11.3)!
            const Vec3Mm offset_mm{
                static_cast<std::int64_t>(-ux * static_cast<float>(pp.body.half_extents_mm.x) * 0.65f),
                static_cast<std::int64_t>(static_cast<float>(pp.body.half_extents_mm.y) * 0.55f),
                static_cast<std::int64_t>(-uz * static_cast<float>(pp.body.half_extents_mm.z) * 0.65f)
            };
            physics::PhysicsWorld::apply_impulse_at_offset_mm(pp.body, imp_mN_s, offset_mm);

            for (int sk = 0; sk < 8 && spark_particles_.size() < 96u; ++sk) {
                const float a = static_cast<float>(sk) * 0.785f;
                SparkBurstParticle sp{};
                sp.gx = px - ux * 0.15f; sp.gy = py; sp.gz = pz - uz * 0.15f;
                sp.vx = -ux * 2.2f + std::cos(a) * 2.4f;
                sp.vy = 1.8f + (sk & 1) * 1.4f;
                sp.vz = -uz * 2.2f + std::sin(a) * 2.4f;
                sp.life_s = sp.max_life_s = 0.42f;
                spark_particles_.push_back(sp);
            }

            out.hit_prop = true;
            out.distance_m = dist;
            out.echo_distance_m = dist;
            out.report = (pp.kind == PhysicsPropKind::HangingLantern)
                ? "[PHYSICS] Struck XPBD Chain-Suspended Brass Lantern — swinging shadows cast across chamber!"
                : ((pp.kind == PhysicsPropKind::SupplyCrate)
                   ? "[PHYSICS] Struck Wooden Expedition Supply Crate — millimetre rigid-body impulse applied!"
                   : "[PHYSICS] Struck Loose Karst Spall Boulder — rolling on millimetre SDF floor!");
            return out;
        }
    }

    // Authoritative acoustic ray-march & hollow-wall drumminess (< 1.8 m) via PhysicsWorld (§11.2, §14.1)!
    const Vec3Mm probe_origin_mm{
        static_cast<std::int64_t>(std::llround(cam_lx * 1000.0)),
        static_cast<std::int64_t>(std::llround(cam_ly * 1000.0)),
        static_cast<std::int64_t>(std::llround(cam_lz * 1000.0))
    };
    const Vec3Mm probe_dir_q16{
        static_cast<std::int64_t>(std::llround(ux * 65536.0)),
        static_cast<std::int64_t>(std::llround(uy * 65536.0)),
        static_cast<std::int64_t>(std::llround(uz * 65536.0))
    };
    std::uint16_t hit_mat = 0u;
    auto probe_sdf_mm = [&](Vec3Mm p_mm) -> std::int64_t {
        std::uint16_t m = 0u;
        const float d = eval_local_collision_sdf(static_cast<float>(p_mm.x) * 0.001f,
                                                 static_cast<float>(p_mm.y) * 0.001f,
                                                 static_cast<float>(p_mm.z) * 0.001f, &m, nullptr);
        if (d >= 0.0f) hit_mat = m;
        return static_cast<std::int64_t>(std::llround(d * 1000.0f));
    };
    const auto echo_probe = physics::PhysicsWorld::survey_hammer_echolocation_probe(
        probe_origin_mm, probe_dir_q16, probe_sdf_mm, 36'000LL);
    const float first_hit_t = echo_probe.hit_surface ? (static_cast<float>(echo_probe.distance_mm) * 0.001f) : -1.0f;

    if (first_hit_t < 0.0f) {
        out.echo_distance_m = 34.0f;
        out.report = "[ECHO] Deep abyssal void ahead (>34 m echo)";
        return out;
    }

    out.echo_distance_m = first_hit_t;
    if (first_hit_t > 3.3f) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "[ECHO] Hammer impulse reflected off rock at %.1f m (%.1f ms)",
                      first_hit_t, (2.0f * first_hit_t / 343.0f) * 1000.0f);
        out.report = buf;
        return out;
    }

    out.hit_rock = true;
    out.hit_crystal = (hit_mat == 4u);
    out.distance_m = first_hit_t;

    // Emit incandescent flint / pyrite / crystal spark shower at hammer impact point!
    {
        const float hgx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx + ux * (first_hit_t - 0.08f);
        const float hgy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly + uy * (first_hit_t - 0.08f);
        const float hgz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz + uz * (first_hit_t - 0.08f);
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (int sk = 0; sk < 10 && spark_particles_.size() < 96u; ++sk) {
            const float a = static_cast<float>(sk) * 0.6283f + first_hit_t;
            SparkBurstParticle sp{};
            sp.gx = hgx; sp.gy = hgy; sp.gz = hgz;
            sp.vx = -ux * 2.4f + std::cos(a) * (1.5f + 0.35f * static_cast<float>(sk & 3));
            sp.vy = -uy * 1.6f + 1.6f + 0.45f * static_cast<float>(sk % 3);
            sp.vz = -uz * 2.4f + std::sin(a) * (1.5f + 0.35f * static_cast<float>(sk & 3));
            sp.life_s = sp.max_life_s = 0.46f;
            if (out.hit_crystal) { sp.r = 0.55f; sp.g = 1.65f; sp.b = 2.15f; }
            else if (hit_mat == 8u) { sp.r = 2.35f; sp.g = 1.55f; sp.b = 0.42f; }
            else { sp.r = 2.05f; sp.g = 1.15f; sp.b = 0.36f; }
            spark_particles_.push_back(sp);
        }
    }

    out.hollow_behind = echo_probe.hollow_behind_wall;
    out.wall_thickness_m = static_cast<float>(echo_probe.wall_thickness_mm) * 0.001f;

    if (excavate_rock) {
        const double hit_gx = static_cast<double>(origin_chunk_.x) * kChunkM + static_cast<double>(cam_lx + ux * first_hit_t);
        const double hit_gy = static_cast<double>(origin_chunk_.y) * kChunkM + static_cast<double>(cam_ly + uy * first_hit_t);
        const double hit_gz = static_cast<double>(origin_chunk_.z) * kChunkM + static_cast<double>(cam_lz + uz * first_hit_t);
        const Vec3Mm g_mm{
            static_cast<std::int64_t>(std::llround(hit_gx * 1000.0)),
            static_cast<std::int64_t>(std::llround(hit_gy * 1000.0)),
            static_cast<std::int64_t>(std::llround(hit_gz * 1000.0))
        };
        const ChunkCoord3D hc{floor_div(g_mm.x, kChunkExtentMm), floor_div(g_mm.y, kChunkExtentMm), floor_div(g_mm.z, kChunkExtentMm)};
        const Vec3Mm loc_mm{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm), floor_mod(g_mm.z, kChunkExtentMm)};

        geometry::SdfEditDelta carve{};
        carve.kind = geometry::SdfEditKind::CarveSphere;
        carve.local_center_mm = loc_mm;
        carve.radius_mm = 1150;
        apply_chunk_edit(hc, carve);

        // Evaluate Hoek-Brown arch stability degradation from over-excavation (§8.3.1)!
        const auto hplan = ensure_plan(hc.x, hc.y, hc.z);
        const float base_sf = std::clamp(1.12f + (static_cast<float>(hplan->geo.effective_gsi) - 35.0f) * 0.038f, 1.08f, 3.80f);
        bool do_collapse = false;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            const std::uint32_t bores = ++chunk_excavations_[hc];
            const std::uint32_t shored = chunk_shoring_count_.count(hc) ? chunk_shoring_count_.at(hc) : 0u;
            const bool already_col = chunk_collapsed_.count(hc) ? chunk_collapsed_[hc] : false;
            out.post_strike_sf = already_col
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
            // Carve stable upward breakout arch dome, deposit conserved 3D talus mound & spawn live falling spall boulders!
            geometry::SdfEditDelta breakout{};
            breakout.kind = geometry::SdfEditKind::CarveSphere;
            breakout.local_center_mm = Vec3Mm{loc_mm.x, std::min<std::int64_t>(kChunkExtentMm - 1800, loc_mm.y + 1650), loc_mm.z};
            breakout.radius_mm = 1650;
            apply_chunk_edit(hc, breakout);

            const float fl_y = eval_chamber_floor_y(*hplan, static_cast<float>(hit_gx), static_cast<float>(hit_gz));
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                talus_mounds_.push_back(TalusMound{hc, static_cast<float>(hit_gx), fl_y, static_cast<float>(hit_gz), 1.35f});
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
                    spall.body.pos_mm = Vec3Mm{
                        g_mm.x + (bi == 0 ? -420LL : 420LL),
                        g_mm.y + 950LL + static_cast<std::int64_t>(bi) * 380LL,
                        g_mm.z + (bi == 0 ? 320LL : -320LL)
                    };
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
            out.report = "[COLLAPSE!] Over-mining dropped Hoek-Brown SF < 1.0 — roof caved into breakout arch & talus mound!";
        } else if (out.post_strike_sf < 1.30f) {
            char sbuf[160];
            std::snprintf(sbuf, sizeof(sbuf), "[ROCK-STRESS!] Excavated bore — Warning: Roof Arch SF=%.2f groaning near collapse!", out.post_strike_sf);
            out.report = sbuf;
        } else {
            out.report = out.yielded_ore
                ? "[EXCAVATE] Excavated 1.15m bore & extracted Chalcopyrite Sulfide Ore!"
                : "[EXCAVATE] Excavated 1.15m rock bore into persistent SparseChunkVolume!";
        }
    } else if (out.hollow_behind) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "[DRUMMY!] Hollow chamber detected %.2f m behind rock wall! (Press R to breach)", out.wall_thickness_m);
        out.report = buf;
    } else {
        out.report = "[SOLID] Dense intact host rock (>2.0 m overburden).";
    }
    return out;
}

void InfiniteWorldStreamer::throw_flare_or_stone(float cam_lx, float cam_ly, float cam_lz,
                                                 float dir_x, float dir_y, float dir_z,
                                                 bool is_flare)
{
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

bool InfiniteWorldStreamer::place_chalk_blaze(float cam_lx, float cam_ly, float cam_lz,
                                              float dir_x, float dir_y, float dir_z,
                                              std::uint8_t symbol)
{
    const float dl = std::max(std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z), 1e-5f);
    const float ux = dir_x / dl, uy = dir_y / dl, uz = dir_z / dl;
    for (float t = 0.3f; t <= 3.8f; t += 0.12f) {
        const float px = cam_lx + ux * t, py = cam_ly + uy * t, pz = cam_lz + uz * t;
        if (eval_local_sdf(px, py, pz) >= 0.0f) {
            const auto n = eval_local_sdf_grad(px, py, pz);
            std::lock_guard<std::mutex> lk(cache_mtx_);
            if (chalk_blazes_.size() >= 64u) chalk_blazes_.erase(chalk_blazes_.begin());
            chalk_blazes_.push_back(ChalkBlazeMark{
                origin_chunk_, px + n[0] * 0.05f, py + n[1] * 0.05f, pz + n[2] * 0.05f, n[0], n[1], n[2], symbol
            });
            return true;
        }
    }
    return false;
}

bool InfiniteWorldStreamer::erect_timber_shoring(float cam_lx, float cam_ly, float cam_lz,
                                                 float dir_x, float dir_z,
                                                 std::string* out_status)
{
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
    for (float s = 0.2f; s <= 4.5f; s += 0.15f) {
        if (eval_local_sdf(px, cam_ly - s, pz) >= 0.0f) {
            fl_ly = cam_ly - s;
            break;
        }
    }
    float cl_ly = fl_ly + 4.4f;
    for (float s = 0.4f; s <= 11.0f; s += 0.20f) {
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
