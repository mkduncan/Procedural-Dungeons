#include "game_hud.hpp"

#include "hit_marks.hpp"

#include "islwe/text/text_shaper.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace islwe::game {

void build_play_hud(render::HudCanvas& hud, std::uint32_t width, std::uint32_t height, const world::World& w,
                    runtime::InfiniteWorldStreamer& streamer, const runtime::ChunkPlan& cur_plan,
                    const runtime::LocalEnvironmentSample& env, const simulation::SafetyLampReading& lamp,
                    PlayState& st, const platform::InputState& in, float look_dx, float look_dy, float look_dz) {
    const auto& pres = w.Omega.rules.presentation;
    const float ui_sc = std::clamp(static_cast<float>(pres.ui_scale_q8) / 256.0f, 1.0f, 1.75f);
    const float max_hud_w = std::max(320.0f, static_cast<float>(width) - 24.0f);

    const char* lamp_badge =
        (!st.fps_ctrl.lantern_lit || lamp.flame_extinguished || env.lamp_choked)
            ? "LAMP:OUT[X]"
            : (lamp.explosive_envelope
                   ? "LAMP:LEL[!!]"
                   : (lamp.gauze_blue_flame ? "LAMP:HISS[!!]"
                                            : ((lamp.methane_halo_q16 > 0 || env.ch4_halo > 0.18f)
                                                   ? "LAMP:HALO[^]"
                                                   : (lamp.flame_dim_red ? "LAMP:LOW-O2[v]" : "LAMP:OK[*]"))));
    const std::int64_t depth_m =
        -static_cast<std::int64_t>(static_cast<float>(streamer.origin_chunk().y) * 32.768f + st.ly);
    const char* stance_str =
        st.fps_ctrl.free_fly
            ? "FLY"
            : (st.fps_ctrl.diving
                   ? "DIVE"
                   : (st.fps_ctrl.swimming
                          ? "SWIM"
                          : (st.fps_ctrl.climbing
                                 ? "CLIMB"
                                 : (st.fps_ctrl.crawling
                                        ? "CRAWL"
                                        : (st.fps_ctrl.crouching ? "CROUCH"
                                                                 : (st.fps_ctrl.grounded ? "WALK" : "FALL"))))));
    char top_bar[340];
    const std::string_view arch_label = runtime::chunk_archetype_display_name(cur_plan.archetype, pres.locale);
    const char* shade_lbl =
        (st.shade_mode == 1)
            ? " | SHADE:NRM"
            : ((st.shade_mode == 2)
                   ? " | SHADE:ALB"
                   : ((st.shade_mode == 3) ? " | SHADE:DEPTH" : ((st.shade_mode == 4) ? " | SHADE:LOD" : "")));
    std::snprintf(top_bar, sizeof(top_bar),
                  "CHUNK (%lld,%lld,%lld) | %lldM | %.*s | %s | HP %.0f%% | O2 %.0fs | %s | CH4 %d.%d%%%s",
                  static_cast<long long>(streamer.origin_chunk().x), static_cast<long long>(streamer.origin_chunk().y),
                  static_cast<long long>(streamer.origin_chunk().z), static_cast<long long>(depth_m),
                  static_cast<int>(arch_label.size()), arch_label.data(), stance_str, st.fps_ctrl.health_hp,
                  st.fps_ctrl.breath_o2_s, lamp_badge, lamp.ch4_permille / 10, lamp.ch4_permille % 10, shade_lbl);

    // Scale radar panel by ui_sc (AP8-B7) while clamping cleanly on narrow viewports
    const float rad_sc = std::min(ui_sc, 1.35f);
    const int rad_r = st.expanded_radar ? 3 : 2;
    const int rad_side = 2 * rad_r + 1;
    const float rad_cell = (st.expanded_radar ? 26.0f : 22.0f) * rad_sc;
    const float rad_grid_w = static_cast<float>(rad_side) * rad_cell;
    const float rad_w = std::max(rad_grid_w + 18.0f * rad_sc, 218.0f * rad_sc);
    const float rad_h = rad_grid_w + 54.0f * rad_sc;
    const float rad_left = static_cast<float>(width) - rad_w - 14.0f;

    const float top_h = 34.0f * ui_sc;
    const float top_w = std::min(max_hud_w, std::min(1068.0f * ui_sc, std::max(320.0f, rad_left - 24.0f)));
    hud.add_rect(12.0f, 12.0f, top_w, top_h, 0.04f, 0.06f, 0.10f, 0.94f);
    hud.add_rect_outline(12.0f, 12.0f, top_w, top_h, 1.0f, 0.34f, 0.56f, 0.74f, 0.85f);
    hud.add_text(22.0f, 12.0f + 8.0f * ui_sc, 1.08f * ui_sc, top_bar, 0.94f, 0.97f, 1.0f, 1.0f, top_w - 20.0f);

    const float row2_y = 18.0f + top_h;
    const float row2_h = 22.0f * ui_sc;
    const float hp_w = 240.0f * ui_sc;
    const float hp_frac = std::clamp(st.fps_ctrl.health_hp / std::max(1.0f, st.fps_ctrl.max_health_hp), 0.0f, 1.0f);
    hud.add_rect(12.0f, row2_y, hp_w, row2_h, 0.06f, 0.05f, 0.07f, 0.94f);
    const float h_r = (hp_frac < 0.5f) ? 0.95f : (0.95f - (hp_frac - 0.5f) * 1.4f);
    const float h_g = (hp_frac > 0.5f) ? 0.86f : (hp_frac * 1.6f);
    hud.add_rect(14.0f, row2_y + 2.0f, (hp_w - 4.0f) * hp_frac, row2_h - 4.0f, h_r, h_g, 0.28f, 0.92f);
    hud.add_rect_outline(12.0f, row2_y, hp_w, row2_h, 1.0f, 0.75f, 0.78f, 0.82f, 0.85f);

    char bc_bar[160];
    if (streamer.is_breadcrumb_beacon_active()) {
        std::snprintf(bc_bar, sizeof(bc_bar), "BEACON ON [X]: %.1fm TO BREADCRUMB",
                      streamer.active_beacon_distance_m());
    } else if (streamer.has_checkpoint_breadcrumb()) {
        std::snprintf(bc_bar, sizeof(bc_bar), "BREADCRUMB SET [K] | PRESS [X] FOR BEACON");
    } else {
        std::snprintf(bc_bar, sizeof(bc_bar), "PRESS [K] LEAVE BREADCRUMB | [X] BEACON");
    }
    const float bc_x = 20.0f + hp_w;
    const float bc_w = std::min(440.0f * ui_sc, std::max(120.0f, rad_left - bc_x - 12.0f));
    hud.add_rect(bc_x, row2_y, bc_w, row2_h, 0.03f, 0.07f, 0.10f, 0.90f);
    hud.add_rect_outline(bc_x, row2_y, bc_w, row2_h, 1.0f, 0.30f, 0.88f, 0.76f, 0.85f);
    hud.add_text(bc_x + 8.0f, row2_y + 4.0f * ui_sc, 1.00f * ui_sc, bc_bar, 0.78f, 0.98f, 0.92f, 1.0f, bc_w - 16.0f);

    const float row3_y = row2_y + row2_h + 4.0f;
    char kit_bar[260];
    std::snprintf(
        kit_bar, sizeof(kit_bar),
        "OIL %.0f MIN | STAM %.0f%% | %.1fC%s | SF %.2f | FLORA %u ORE %u PITON %u FLARE %u | [1-4] Craft | [ESC] Menu",
        std::ceil(runtime::lamp_minutes_left(st.fps_ctrl.lamp_oil)), st.fps_ctrl.stamina, st.fps_ctrl.body_temp_c,
        (st.fps_ctrl.wetness > 25.0f ? "[WET]" : ""), env.safety_factor, st.fps_ctrl.collected_flora,
        st.fps_ctrl.collected_ore, st.fps_ctrl.piton_count, st.fps_ctrl.flare_count);
    const float kit_w = std::min(max_hud_w, std::min(960.0f * ui_sc, std::max(320.0f, rad_left - 24.0f)));
    hud.add_rect(12.0f, row3_y, kit_w, row2_h, 0.04f, 0.06f, 0.09f, 0.90f);
    hud.add_rect_outline(12.0f, row3_y, kit_w, row2_h, 1.0f, 0.56f, 0.52f, 0.34f, 0.78f);
    hud.add_text(20.0f, row3_y + 4.0f * ui_sc, 1.00f * ui_sc, kit_bar, 0.92f, 0.88f, 0.74f, 1.0f, kit_w - 16.0f);
    if (pres.locale != "en") {
        const float loc_y = row3_y + row2_h + 4.0f;
        hud.add_rect(12.0f, loc_y, 320.0f * ui_sc, row2_h, 0.05f, 0.07f, 0.11f, 0.84f);
        hud.add_text(20.0f, loc_y + 3.0f * ui_sc, 1.05f * ui_sc, text::localize_string(pres.locale, "ui.new_world"),
                     0.98f, 0.88f, 0.54f, 1.0f);
    }
    const float hint_y = (pres.locale != "en") ? (row3_y + 2.0f * row2_h + 12.0f) : (row3_y + row2_h + 10.0f);
    const float hint_h = 52.0f * ui_sc;
    if (st.controls_hint.active && !st.pause_menu.open) {
        const float hint_w = std::min(max_hud_w, std::min(680.0f * ui_sc, std::max(320.0f, rad_left - 24.0f)));
        const float hint_x = 12.0f;
        hud.add_rect(hint_x, hint_y, hint_w, hint_h, 0.03f, 0.05f, 0.09f, 0.92f);
        hud.add_rect_outline(hint_x, hint_y, hint_w, hint_h, 2.0f, 0.04f, 0.90f, 0.85f, 1.0f);
        hud.add_text(hint_x + 12.0f, hint_y + 8.0f * ui_sc, 1.00f * ui_sc,
                     "CONTROLS: CLICK TO CAPTURE MOUSE | ESC RELEASE CURSOR", 0.72f, 0.98f, 0.94f, 1.0f,
                     hint_w - 24.0f);
        hud.add_text(hint_x + 12.0f, hint_y + 29.0f * ui_sc, 1.00f * ui_sc,
                     "WASD Move | Click/H Hammer | E Interact | L Lamp | ESC (uncaptured) Menu", 0.92f, 0.95f, 0.98f,
                     1.0f, hint_w - 24.0f);
    }
    float card_y = st.controls_hint.active ? (hint_y + hint_h + 8.0f) : hint_y;
    const float guide_max_w = std::min(max_hud_w, std::max(320.0f, rad_left - 24.0f));
    if (st.first_session_guide.visible() && !st.pause_menu.open) {
        const float guide_y = card_y;
        card_y += 64.0f * ui_sc;
        draw_first_session_guide(hud, width, height, ui_sc, guide_y, guide_max_w, st.first_session_guide, pres.bindings,
                                 GuideHintContext{st.fps_ctrl.lantern_lit, streamer.has_checkpoint_breadcrumb()});
    }
    if (st.lamp_told.help_s > 0.0f && !st.pause_menu.open) {
        const float card_w = std::min(guide_max_w, 680.0f * ui_sc);
        hud.add_rect(12.0f, card_y, card_w, 56.0f * ui_sc, 0.03f, 0.05f, 0.09f, 0.92f);
        hud.add_rect_outline(12.0f, card_y, card_w, 56.0f * ui_sc, 2.0f, 0.96f, 0.78f, 0.30f, 0.98f);
        hud.add_text(24.0f, card_y + 9.0f * ui_sc, ui_sc, dark_help_title(), 0.96f, 0.78f, 0.30f, 1.0f, card_w - 24.0f);
        hud.add_text(24.0f, card_y + 31.0f * ui_sc, ui_sc, dark_help_words(pres.bindings), 0.94f, 0.96f, 0.99f, 1.0f,
                     card_w - 24.0f);
    }

    // Top-Right Multi-Slice Subterranean Survey Radar with Gyro+Magnetic Compass & Non-Colour-Solely Icons (AP8-B7,
    // AP8-C5)
    {
        const float mx0 = rad_left;
        const float my0 = 12.0f;
        const float grid_x0 = mx0 + (rad_w - rad_grid_w) * 0.5f;
        const float grid_y0 = my0 + 28.0f * rad_sc;
        hud.add_rect(mx0, my0, rad_w, rad_h, 0.03f, 0.05f, 0.08f, 0.92f);
        hud.add_rect_outline(mx0, my0, rad_w, rad_h, 1.2f, 0.34f, 0.62f, 0.78f, 0.88f);

        float gyro_deg = std::fmod(st.yaw * (180.0f / 3.14159265f), 360.0f);
        if (gyro_deg < 0.0f) gyro_deg += 360.0f;
        float mag_deg = std::fmod(gyro_deg + env.compass_dev_deg + 360.0f, 360.0f);
        char rhead[96];
        std::snprintf(rhead, sizeof(rhead), "dY=%+lld | GYRO %.0f | MAG %.0f",
                      static_cast<long long>(st.radar_slice_dy), gyro_deg, mag_deg);
        hud.add_text(mx0 + 6.0f * rad_sc, my0 + 6.0f * rad_sc, rad_sc, rhead, 0.76f, 0.94f, 1.0f, 1.0f,
                     rad_w - 12.0f * rad_sc);

        const auto snap = streamer.map_snapshot(rad_r, st.radar_slice_dy);
        for (std::size_t idx_m = 0; idx_m < snap.size(); ++idx_m) {
            const int gx_i = static_cast<int>(idx_m) % rad_side;
            const int gz_i = static_cast<int>(idx_m) / rad_side;
            const auto& ce = snap[idx_m];
            const float tx = grid_x0 + static_cast<float>(gx_i) * rad_cell;
            const float ty = grid_y0 + static_cast<float>(gz_i) * rad_cell;
            float cr = 0.16f, cg = 0.20f, cb = 0.24f;
            if (ce.archetype == runtime::ChunkArchetype::SubterraneanSettlement) {
                cr = 0.48f;
                cg = 0.42f;
                cb = 0.20f;
            } else if (ce.archetype == runtime::ChunkArchetype::AncientDungeon) {
                cr = 0.42f;
                cg = 0.36f;
                cb = 0.24f;
            } else if (ce.archetype == runtime::ChunkArchetype::DelverMine) {
                cr = 0.38f;
                cg = 0.28f;
                cb = 0.18f;
            } else if (ce.has_water) {
                cr = 0.12f;
                cg = 0.38f;
                cb = 0.48f;
            } else if (ce.archetype == runtime::ChunkArchetype::CrystalRift ||
                       ce.archetype == runtime::ChunkArchetype::SeleniteGeode) {
                cr = 0.24f;
                cg = 0.34f;
                cb = 0.52f;
            }
            hud.add_rect(tx + 1.0f, ty + 1.0f, rad_cell - 2.0f, rad_cell - 2.0f, cr, cg, cb,
                         ce.resident ? 0.92f : 0.45f);
            // Distinct non-colour-solely geometric overlays per archetype & hazard (colorblind-accessible, §15.5)
            if (ce.archetype == runtime::ChunkArchetype::SubterraneanSettlement) {
                hud.add_rect_outline(tx + rad_cell * 0.22f, ty + rad_cell * 0.22f, rad_cell * 0.56f, rad_cell * 0.56f,
                                     1.3f, 1.0f, 0.90f, 0.44f, 0.96f);
            } else if (ce.archetype == runtime::ChunkArchetype::AncientDungeon) {
                // Battlement notch crown
                hud.add_rect(tx + rad_cell * 0.22f, ty + rad_cell * 0.20f, rad_cell * 0.18f, 2.5f * rad_sc, 0.96f,
                             0.90f, 0.72f, 0.90f);
                hud.add_rect(tx + rad_cell * 0.60f, ty + rad_cell * 0.20f, rad_cell * 0.18f, 2.5f * rad_sc, 0.96f,
                             0.90f, 0.72f, 0.90f);
            } else if (ce.archetype == runtime::ChunkArchetype::DelverMine) {
                // Diagonal crossed timbers / pick
                hud.add_line(tx + rad_cell * 0.26f, ty + rad_cell * 0.72f, tx + rad_cell * 0.74f, ty + rad_cell * 0.28f,
                             1.4f, 0.94f, 0.78f, 0.48f, 0.85f);
            } else if (ce.archetype == runtime::ChunkArchetype::CrystalRift ||
                       ce.archetype == runtime::ChunkArchetype::SeleniteGeode) {
                // Diamond facet cross
                hud.add_line(tx + rad_cell * 0.50f, ty + rad_cell * 0.22f, tx + rad_cell * 0.76f, ty + rad_cell * 0.50f,
                             1.3f, 0.72f, 0.92f, 1.0f, 0.90f);
                hud.add_line(tx + rad_cell * 0.50f, ty + rad_cell * 0.22f, tx + rad_cell * 0.24f, ty + rad_cell * 0.50f,
                             1.3f, 0.72f, 0.92f, 1.0f, 0.90f);
            }
            if (ce.has_water) {
                hud.add_rect(tx + rad_cell * 0.22f, ty + rad_cell * 0.68f, rad_cell * 0.56f, 1.6f, 0.58f, 0.94f, 1.0f,
                             0.90f);
            }
            if (ce.portal_n) hud.add_rect(tx + rad_cell * 0.42f, ty, rad_cell * 0.16f, 3.0f, 0.75f, 0.90f, 0.95f, 0.9f);
            if (ce.portal_s)
                hud.add_rect(tx + rad_cell * 0.42f, ty + rad_cell - 3.0f, rad_cell * 0.16f, 3.0f, 0.75f, 0.90f, 0.95f,
                             0.9f);
            if (ce.portal_w) hud.add_rect(tx, ty + rad_cell * 0.42f, 3.0f, rad_cell * 0.16f, 0.75f, 0.90f, 0.95f, 0.9f);
            if (ce.portal_e)
                hud.add_rect(tx + rad_cell - 3.0f, ty + rad_cell * 0.42f, 3.0f, rad_cell * 0.16f, 0.75f, 0.90f, 0.95f,
                             0.9f);
            if (ce.portal_down) hud.add_rect(tx + 2.0f, ty + 4.0f, 6.0f * rad_sc, 2.0f, 0.98f, 0.58f, 0.24f, 0.98f);
            if (ce.portal_up) {
                hud.add_rect(tx + rad_cell - 8.0f * rad_sc, ty + 4.0f, 6.0f * rad_sc, 2.0f, 0.38f, 0.98f, 0.72f, 0.98f);
                hud.add_rect(tx + rad_cell - 6.0f * rad_sc, ty + 2.0f, 2.0f, 6.0f * rad_sc, 0.38f, 0.98f, 0.72f, 0.98f);
            }
            if (ce.gas_hazard) {
                hud.add_rect(tx + 3.0f, ty + rad_cell - 8.0f * rad_sc, 2.2f, 5.0f * rad_sc, 1.0f, 0.36f, 0.32f, 0.98f);
                hud.add_rect(tx + 3.0f, ty + rad_cell - 2.5f * rad_sc, 2.2f, 1.8f, 1.0f, 0.88f, 0.42f, 0.98f);
            }
            if (gx_i == rad_r && gz_i == rad_r && st.radar_slice_dy == 0) {
                hud.add_rect(tx + rad_cell * 0.36f, ty + rad_cell * 0.36f, rad_cell * 0.28f, rad_cell * 0.28f, 1.0f,
                             0.95f, 0.32f, 1.0f);
            }
        }
        hud.add_text(mx0 + 6.0f * rad_sc, my0 + rad_h - 17.0f * rad_sc, rad_sc, "[/] SLICE +UP -DN !GAS TAB", 0.76f,
                     0.90f, 0.97f, 1.0f);
    }

    if (st.user_settings.show_frame_times) {
        draw_frame_time_overlay(hud, width, height, ui_sc, 12.0f + rad_h + 10.0f * rad_sc, st.frametime_overlay,
                                st.user_settings.bindings.key_frame_times);
    }

    if (st.fps_ctrl.damage_flash_s > 0.01f || st.fps_ctrl.is_dead) {
        const float a_fl = st.fps_ctrl.is_dead ? 0.52f : (st.fps_ctrl.damage_flash_s * 0.34f);
        hud.add_rect(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.72f, 0.06f, 0.06f, a_fl);
    }
    draw_hit_marks(hud, ui_sc, st.fps_ctrl, player_mm(streamer, st), st.yaw);
    if (st.fps_ctrl.is_dead) {
        const float bw = std::min(max_hud_w, 580.0f * ui_sc);
        const float bh = 72.0f * ui_sc;
        const float bx_d = static_cast<float>(width) * 0.5f - bw * 0.5f;
        const float by_d = static_cast<float>(height) * 0.5f - bh * 0.5f;
        hud.add_rect(bx_d, by_d, bw, bh, 0.08f, 0.02f, 0.03f, 0.92f);
        hud.add_rect_outline(bx_d, by_d, bw, bh, 2.0f, 0.96f, 0.28f, 0.24f, 0.95f);
        hud.add_text(bx_d + 22.0f * ui_sc, by_d + 16.0f * ui_sc, 1.28f * ui_sc, "YOU HAVE FALLEN IN THE DEEP", 1.0f,
                     0.48f, 0.42f, 1.0f);
        hud.add_text(bx_d + 22.0f * ui_sc, by_d + 44.0f * ui_sc, 1.02f * ui_sc,
                     "RESPAWNING AT CHECKPOINT BREADCRUMB...", 0.95f, 0.88f, 0.78f, 1.0f);
    }

    const float cx_px = static_cast<float>(width) * 0.5f;
    const float cy_px = static_cast<float>(height) * 0.5f;
    hud.add_rect(cx_px - 5.0f, cy_px - 1.0f, 10.0f, 2.0f, 0.95f, 0.88f, 0.65f, 0.72f);
    hud.add_rect(cx_px - 1.0f, cy_px - 5.0f, 2.0f, 10.0f, 0.95f, 0.88f, 0.65f, 0.72f);
    const std::string prompt = streamer.peek_interaction_prompt(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz);
    if (!prompt.empty() && !st.pause_menu.open) {
        float text_px = 0.0f;
        for (char ch : prompt)
            text_px += (ch == ' ' ? 6.0f : 8.0f) * 1.05f * ui_sc;
        const float min_pr_w = 220.0f * ui_sc;
        const float pr_w = std::clamp(text_px + 24.0f * ui_sc, min_pr_w, std::max(min_pr_w, max_hud_w));
        const float pr_h = 28.0f * ui_sc;
        hud.add_rect(cx_px - pr_w * 0.5f, cy_px + 22.0f * ui_sc, pr_w, pr_h, 0.03f, 0.06f, 0.10f, 0.82f);
        hud.add_rect_outline(cx_px - pr_w * 0.5f, cy_px + 22.0f * ui_sc, pr_w, pr_h, 1.0f, 0.90f, 0.72f, 0.32f, 0.90f);
        hud.add_text(cx_px - pr_w * 0.5f + 12.0f * ui_sc, cy_px + 28.0f * ui_sc, 1.05f * ui_sc, prompt, 1.0f, 0.92f,
                     0.62f, 1.0f, pr_w - 24.0f * ui_sc);
    }

    // Queued multi-line accessible closed-caption stack (up to 4 lines, §15.5, AP8-A4)
    const std::size_t n_caps = st.caption_queue.empty() ? 1u : st.caption_queue.size();
    const float line_h = 24.0f * ui_sc;
    const float cap_h = static_cast<float>(n_caps) * line_h + 10.0f * ui_sc;
    const float cap_w = std::min(max_hud_w, 980.0f * ui_sc);
    const float cap_y = static_cast<float>(height) - cap_h - 12.0f;
    hud.add_rect(12.0f, cap_y, cap_w, cap_h, 0.03f, 0.05f, 0.08f, 0.84f);
    hud.add_rect_outline(12.0f, cap_y, cap_w, cap_h, 1.0f, 0.42f, 0.48f, 0.56f, 0.72f);
    if (st.caption_queue.empty()) {
        hud.add_text(22.0f, cap_y + 6.0f * ui_sc, 1.04f * ui_sc, st.caption, 0.92f, 0.88f, 0.62f, 1.0f, cap_w - 20.0f);
    } else {
        for (std::size_t ci = 0; ci < st.caption_queue.size(); ++ci) {
            const bool latest = (ci + 1u == st.caption_queue.size());
            const float alpha = latest ? 1.0f : 0.78f;
            hud.add_text(22.0f, cap_y + 6.0f * ui_sc + static_cast<float>(ci) * line_h, 1.00f * ui_sc,
                         st.caption_queue[ci].text, latest ? 0.96f : 0.78f, latest ? 0.90f : 0.82f,
                         latest ? 0.62f : 0.74f, alpha, cap_w - 20.0f);
        }
    }

    if (st.pause_menu.open) {
        step_and_draw_pause_menu(hud, width, height, ui_sc, in, st.user_settings, st.pause_menu, st.settings_file_path);
    }
}

} // namespace islwe::game
