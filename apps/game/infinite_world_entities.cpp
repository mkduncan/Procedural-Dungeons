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
void InfiniteWorldStreamer::step_living_entities(float cam_lx, float cam_ly, float cam_lz, FpsControllerState& ctrl,
                                                 float dt_s, float* out_proj_impact_mps, bool* out_proj_water_splash,
                                                 LivingWorldAudioEvents* out_events, float cam_yaw) {
    const float dt = std::clamp(dt_s, 0.001f, 0.05f);
    const float player_gx = static_cast<float>(origin_chunk_.x) * kChunkM + cam_lx;
    const float player_gy = static_cast<float>(origin_chunk_.y) * kChunkM + cam_ly;
    const float player_gz = static_cast<float>(origin_chunk_.z) * kChunkM + cam_lz;
    const float player_spd = std::sqrt(ctrl.vx * ctrl.vx + ctrl.vz * ctrl.vz);
    std::int32_t player_sound_db = ctrl.footstep_this_frame ? (ctrl.crouching ? 26 : (player_spd > 5.5f ? 64 : 48))
                                                            : (player_spd > 1.2f ? 35 : 10);
    if (ctrl.stepped_mycelium_this_frame) player_sound_db = std::max(player_sound_db, 68);
    if (ctrl.hammer_swing_phase > 0.85f) player_sound_db = std::max(player_sound_db, 72);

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
        while (rel > kPiF)
            rel -= 2.0f * kPiF;
        while (rel < -kPiF)
            rel += 2.0f * kPiF;
        return rel;
    };

    std::vector<WorldInteractiveEntity> ents_work;
    std::vector<ThrownProjectile> projs_copy;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        flush_pending_spawns_locked();
        ents_work = entities_;
        projs_copy = projectiles_;
    }

    // Check if any hostile EchoStalker is active nearby (suppresses cave-cricket chirps per §10.2 #6)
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

    // Helper: A* local 3D path planner + line-of-sight string-pulling around columns, braziers, walls & drop shafts.
    auto plan_smooth_entity_path = [&](WorldInteractiveEntity& e, float goal_gx, float goal_gy, float goal_gz,
                                       const ChunkPlan& home_p) {
        e.nav_waypoints.clear();
        e.nav_wp_idx = 0;

        const Vec3Mm s_mm{static_cast<std::int64_t>(std::llround(e.gx * 1000.0)),
                          static_cast<std::int64_t>(std::llround((e.gy + 0.72f) * 1000.0)),
                          static_cast<std::int64_t>(std::llround(e.gz * 1000.0))};
        const Vec3Mm g_mm{static_cast<std::int64_t>(std::llround(goal_gx * 1000.0)),
                          static_cast<std::int64_t>(std::llround((goal_gy + 0.72f) * 1000.0)),
                          static_cast<std::int64_t>(std::llround(goal_gz * 1000.0))};

        auto sdf_fn = [&](Vec3Mm pos_mm) -> std::int64_t {
            const float gx_p = static_cast<float>(pos_mm.x) * 0.001f;
            const float gy_p = static_cast<float>(pos_mm.y) * 0.001f;
            const float gz_p = static_cast<float>(pos_mm.z) * 0.001f;
            if (home_p.portal_down &&
                std::hypot(gx_p - home_p.down_shaft_x, gz_p - home_p.down_shaft_z) < home_p.down_shaft_r + 1.25f) {
                return 600LL; // Treat open 33m vertical drop shaft as solid keep-out hazard.
            }
            const float d_m =
                eval_local_collision_sdf(gx_p - origin_gx, gy_p - origin_gy, gz_p - origin_gz, nullptr, nullptr, e.id);
            return static_cast<std::int64_t>(std::llround(d_m * 1000.0f));
        };

        const std::uint8_t cap = static_cast<std::uint8_t>(world::TraversalCapability::Walk) |
                                 static_cast<std::uint8_t>(world::TraversalCapability::Climb);
        const std::int64_t wy_mm =
            home_p.has_water ? static_cast<std::int64_t>(std::llround(effective_chunk_water_y(home_p) * 1000.0))
                             : -1'000'000'000LL;
        const auto astar = navigation::NavigationRuntime::find_local_path_3d(s_mm, g_mm, cap, sdf_fn, wy_mm, 280u);

        if (astar.found && astar.waypoints_mm.size() >= 2u) {
            std::vector<std::array<float, 3>> raw;
            raw.reserve(astar.waypoints_mm.size() + 1u);
            for (const auto& w : astar.waypoints_mm) {
                raw.push_back({static_cast<float>(w.x) * 0.001f, static_cast<float>(w.y) * 0.001f - 0.72f,
                               static_cast<float>(w.z) * 0.001f});
            }
            raw.back()[0] = goal_gx;
            raw.back()[2] = goal_gz;

            // String-pull intermediate Manhattan staircase corners when line-of-sight is clear.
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
                        if (home_p.portal_down && std::hypot(sx - home_p.down_shaft_x, sz - home_p.down_shaft_z) <
                                                      home_p.down_shaft_r + 1.25f) {
                            clear = false;
                            break;
                        }
                        if (eval_local_collision_sdf(sx - origin_gx, sy - origin_gy, sz - origin_gz, nullptr, nullptr,
                                                     e.id) > -0.40f) {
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

    // Helper: Smooth inertial steering + collision-SDF obstacle sliding + drop-shaft keepout + floor grounding.
    auto steer_and_ground_walker = [&](WorldInteractiveEntity& e, float wish_vx, float wish_vz, float accel,
                                       float max_turn_rate, float desired_yaw, bool force_desired_yaw, float gait_freq,
                                       const ChunkPlan& home_p) {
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
        for (int step = 0; step < 20; ++step) {
            const float y_p = (ly + 0.95f) - static_cast<float>(step) * 0.12f;
            if (y_p < ly - 1.35f) break;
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
            sq.target_illuminance_millilux =
                ctrl.lantern_lit ? static_cast<std::int32_t>(85000.0f / (1.0f + 0.18f * dist_m * dist_m)) : 0;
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
                    static constexpr std::array<std::pair<float, float>, 4> kOffsets = {
                        {{2.4f, 1.8f}, {-2.4f, 1.8f}, {-2.2f, -2.0f}, {2.2f, -2.0f}}};
                    float gx_goal = e.base_gx, gz_goal = e.base_gz;
                    for (int tries = 0; tries < 4; ++tries) {
                        const auto& off = kOffsets[(e.patrol_idx + static_cast<std::uint8_t>(tries)) & 3u];
                        const float cx_t = home_p->hub_cx + off.first;
                        const float cz_t = home_p->hub_cz + off.second;
                        const bool clear_shaft = !home_p->portal_down ||
                                                 (std::hypot(cx_t - home_p->down_shaft_x, cz_t - home_p->down_shaft_z) >
                                                  home_p->down_shaft_r + 1.9f);
                        if (clear_shaft &&
                            eval_local_collision_sdf(cx_t - origin_gx, (home_p->floor_y - origin_gy) + 0.85f,
                                                     cz_t - origin_gz) < -0.52f) {
                            gx_goal = cx_t;
                            gz_goal = cz_t;
                            e.patrol_idx =
                                static_cast<std::uint8_t>((e.patrol_idx + static_cast<std::uint8_t>(tries)) & 3u);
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
            sq.target_illuminance_millilux =
                ctrl.lantern_lit ? static_cast<std::int32_t>(75000.0f / (1.0f + 0.16f * dist_m * dist_m)) : 0;
            sq.distance_mm = static_cast<std::int32_t>(dist_m * 1000.0f);
            sq.emitted_sound_db = player_sound_db;
            const auto sres = simulation::evaluate_sensory_detection(sq);
            const bool fresh_detect =
                (!ctrl.free_fly && !ctrl.is_dead) && (sres.detected_by_sight || sres.detected_by_hearing ||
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
                    if (e.nav_repath_timer_s <= 0.0f || e.nav_waypoints.empty() ||
                        e.nav_wp_idx >= e.nav_waypoints.size()) {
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
                        if (wd < 0.70f)
                            ++e.nav_wp_idx;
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
                    out_events->predator_mimic_speech =
                        ((frame_counter_.load(std::memory_order_relaxed) & 1u) == 0u) ? "Over here, hold the light."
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
                steer_and_ground_walker(e, (tx_f - e.gx) * 1.8f, (tz_f - e.gz) * 1.8f, 5.5f, 4.0f, e.yaw, false, 3.0f,
                                        *home_p);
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
                if (e.gz < e.rail_min_z) {
                    e.gz = e.rail_min_z;
                    e.vz = -e.vz * 0.45f;
                }
                if (e.gz > e.rail_max_z) {
                    e.gz = e.rail_max_z;
                    e.vz = -e.vz * 0.45f;
                }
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

    // Advance continuous Flash-Flood Sluice Water-Level Surge Waves (§8.1.4).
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
                    // Hydrodynamic surge drag current pushes wading/swimming player.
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
            while (wi < ents_work.size() && ents_work[wi].id != dst.id)
                ++wi;
            if (wi < ents_work.size() && ents_work[wi].id == dst.id && dst.active) {
                const auto& src = ents_work[wi];
                dst.gx = src.gx;
                dst.gy = src.gy;
                dst.gz = src.gz;
                dst.vx = src.vx;
                dst.vy = src.vy;
                dst.vz = src.vz;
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

    // Step ballistic rigid-body thrown flares/stones + 5%-15% CH4 Firedamp Deflagration check (§8.2.2).
    for (auto& pr : projs_copy) {
        pr.life_s -= dt;
        if (pr.settled || pr.life_s <= 0.0f) continue;

        const std::int64_t pcx = floor_div(static_cast<std::int64_t>(std::llround(pr.gx * 1000.0)), kChunkExtentMm);
        const std::int64_t pcy = floor_div(static_cast<std::int64_t>(std::llround(pr.gy * 1000.0)), kChunkExtentMm);
        const std::int64_t pcz = floor_div(static_cast<std::int64_t>(std::llround(pr.gz * 1000.0)), kChunkExtentMm);
        const auto pplan = ensure_plan(pcx, pcy, pcz);

        // Open-flame Magnesium Flare entering ceiling Zone-2 methane pocket triggers Firedamp Deflagration.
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

    // Step Live Millimetre Multi-Body Rigid Bodies & XPBD Tethered Hanging Lanterns (§11.3).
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
                    const float gust =
                        std::sin(static_cast<float>(frame_counter_.load(std::memory_order_relaxed)) * 0.045f +
                                 static_cast<float>(pp.body.id));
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
            const std::int64_t wy_mm =
                cur_p->has_water ? static_cast<std::int64_t>(std::llround(effective_chunk_water_y(*cur_p) * 1000.0f))
                                 : (std::numeric_limits<std::int64_t>::min() / 2);

            auto rock_sdf_mm = [&](Vec3Mm pos_mm) -> std::int64_t {
                const float d_m =
                    eval_world_sdf_3d(static_cast<double>(pos_mm.x) * 0.001, static_cast<double>(pos_mm.y) * 0.001,
                                      static_cast<double>(pos_mm.z) * 0.001, nb_phys);
                // Matches eval_world_sdf_3d sign convention: <0 in open air, >0 inside solid rock.
                return static_cast<std::int64_t>(std::llround(d_m * 1000.0f));
            };

            physics::PhysicsWorld::step_rigid_bodies_and_constraints(bodies_step, tethers_step, rock_sdf_mm, step_ms,
                                                                     flood_v, wy_mm);

            std::lock_guard<std::mutex> lk(cache_mtx_);
            std::size_t ti = 0;
            for (std::size_t bi = 0; bi < prop_indices.size(); ++bi) {
                const std::size_t idx = prop_indices[bi];
                if (idx >= physics_props_.size()) continue;
                auto& dst = physics_props_[idx];
                const Vec3Mm dv{bodies_step[bi].vel_mm_s.x - prev_vels[bi].x,
                                bodies_step[bi].vel_mm_s.y - prev_vels[bi].y,
                                bodies_step[bi].vel_mm_s.z - prev_vels[bi].z};
                const float dv_mps = std::sqrt(static_cast<float>(dv.x * dv.x + dv.y * dv.y + dv.z * dv.z)) * 0.001f;
                if (dv_mps > 2.2f && out_events && dv_mps > out_events->prop_impact_mps) {
                    out_events->prop_impact_mps = dv_mps;
                    out_events->prop_impact_mat = (dst.kind == PhysicsPropKind::HangingLantern)
                                                      ? 3u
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
                    dst.roll_tilt = std::clamp(-dx_t / len_t, -0.55f, 0.55f);
                }
            }
        }

        // Step incandescent 3D hammer-strike ballistic sparks
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (std::size_t si = 0; si < spark_particles_.size();) {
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

} // namespace islwe::runtime
