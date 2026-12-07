#include "infinite_world.hpp"

#include "islwe/config/config.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/render/renderer.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/text/text_shaper.hpp"
#include "islwe/tools/tools_common.hpp"
#include "islwe/ui/immediate_deck.hpp"

#include <cmath>
#include <cstdio>
#include <exception>
#include <iostream>

// 3D Causal World Editor with 4 provenance & epistemic inspection panels + reversible Dcal undo/redo (§18.3)
int main(int argc, char** argv) try {
    using namespace islwe;
    ScopedDeterministicFp fp_entry;
    const auto args = tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_editor " << kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout << "islwe_editor " << kEngineVersion << "\n"
                  << "Usage: islwe_editor [--ui] [--seed <u64|hex128>] [--chunk <X> <Z> | --chunk3 <X> <Y> <Z> | "
                     "--cx <i64> --cy <i64> --cz <i64>] [--tab <0..3>]\n"
                  << "                    [--yaw-deg <f>] [--pitch-deg <f>] [--width <u32> --height <u32>] "
                     "[--capture-time <sec>]\n"
                  << "                    [--version] [--offscreen --frames <n> --screenshot <out.bmp>]\n";
        return 0;
    }

    const auto seed_r = args.try_get_seed128("seed", 0xED170001ull, 42ull);
    const auto chunk_r = args.try_get_chunk({0, 0, 0});
    if (!seed_r || !chunk_r) {
        JsonValue err = JsonValue::object();
        err["ok"] = false;
        err["error"] = !seed_r ? seed_r.error().message : chunk_r.error().message;
        std::cout << err.to_canonical_json() << "\n";
        return 2;
    }
    const Seed128 seed = *seed_r;
    auto rules = config::resolve_rule_stack("default", seed);
    world::World w = world::World::create(seed, *rules);
    simulation::run_world_genesis(w, 250u);

    runtime::InfiniteWorldStreamer streamer(seed, 1u);
    streamer.set_attached_world(&w);
    float lx = 16.384f, ly = 12.32f, lz = 16.384f;
    const std::int64_t init_cx = chunk_r->x;
    const std::int64_t init_cy = chunk_r->y;
    const std::int64_t init_cz = chunk_r->z;
    streamer.teleport_to_chunk(init_cx, init_cy, init_cz, lx, ly, lz, true);
    streamer.sync_chunk_to_world(w, ChunkCoord3D{init_cx, init_cy, init_cz});
    if (init_cx == 0 && init_cy == 0 && init_cz == 0) {
        if (const auto cp0 = streamer.ensure_plan(0, 0, 0)) {
            lx = cp0->hub_lx - 3.2f;
            ly = cp0->floor_ly + 2.6f;
            lz = cp0->hub_lz + 5.4f;
        }
    }

    auto apply_edit_undoable = [&](ChunkCoord3D c, geometry::SdfEditDelta delta) {
        w.Dcal.sdf_edits[c].push_back(delta);
        w.Dcal.undo_stack.emplace_back(c, delta);
        w.Dcal.redo_stack.clear();
        streamer.apply_chunk_edit(c, delta);
    };
    auto undo_edit = [&]() -> bool {
        if (w.Dcal.undo_stack.empty()) return false;
        const auto last = w.Dcal.undo_stack.back();
        w.Dcal.undo_stack.pop_back();
        w.Dcal.redo_stack.push_back(last);
        auto& vec = w.Dcal.sdf_edits[last.first];
        if (!vec.empty()) vec.pop_back();
        streamer.reset_chunk_edits(last.first, vec);
        return true;
    };
    auto redo_edit = [&]() -> bool {
        if (w.Dcal.redo_stack.empty()) return false;
        const auto item = w.Dcal.redo_stack.back();
        w.Dcal.redo_stack.pop_back();
        w.Dcal.undo_stack.push_back(item);
        w.Dcal.sdf_edits[item.first].push_back(item.second);
        streamer.apply_chunk_edit(item.first, item.second);
        return true;
    };

    if (!args.has("ui")) {
        // Headless editor causal inspection & undo/redo smoke check
        geometry::SdfEditDelta carve{geometry::SdfEditKind::CarveSphere, {16384, 12000, 14000}, {}, 1200, 0, 0, 1};
        apply_edit_undoable({0, 0, 0}, carve);
        const bool undone = undo_edit();
        const bool redone = redo_edit();

        JsonValue j = JsonValue::object();
        j["ok"] = (undone && redone && !w.Theta.events.empty() && !w.Kappa.agent_knowledge.empty());
        j["mode"] = "editor-headless";
        j["theta_events"] = static_cast<std::int64_t>(w.Theta.events.size());
        j["kappa_agents"] = static_cast<std::int64_t>(w.Kappa.agent_knowledge.size());
        j["undo_ok"] = undone;
        j["redo_ok"] = redone;
        std::cout << j.to_canonical_json() << "\n";
        return j["ok"].as_bool() ? 0 : 1;
    }

    const bool offscreen = args.has("offscreen");
    const auto frames_r = args.try_get_i64("frames", offscreen ? 2 : 0);
    const auto width_r = args.try_get_i64("width", offscreen ? 1280 : 1440);
    const auto height_r = args.try_get_i64("height", offscreen ? 720 : 900);
    const auto tab_r = args.try_get_i64("tab", 0);
    const auto ct_r = args.try_get_f64("capture-time", 0.5);
    const auto yaw_r = args.try_get_f64("yaw-deg", 25.8);
    const auto pitch_r = args.try_get_f64("pitch-deg", -10.3);
    if (!frames_r || !width_r || !height_r || !tab_r || !ct_r || !yaw_r || !pitch_r) {
        std::cerr << "[islwe_editor] Invalid numeric CLI option\n";
        return 2;
    }
    const std::int64_t max_frames = *frames_r;
    const std::uint32_t req_w = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*width_r, 320, 3840));
    const std::uint32_t req_h = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*height_r, 240, 2160));
    const float capture_time_s = args.has("capture-time") ? static_cast<float>(*ct_r) : 0.5f;

    platform::Platform plat;
    if (!offscreen) {
        platform::WindowConfig wcfg{"ISLWE 3D Causal World Editor", req_w, req_h, true, true};
        if (!plat.init(wcfg)) return 1;
        std::cerr << "[ISLWE] platform_backend=" << platform::window_backend_name(plat.native_handle().backend) << "\n";
    }
    render::VulkanRenderer vk;
    render::RendererInitOptions ropts{};
    ropts.width = offscreen ? req_w : plat.width();
    ropts.height = offscreen ? req_h : plat.height();
    ropts.offscreen = offscreen;
    ropts.shadow_cubemap_size = 512u;
    ropts.window = plat.native_handle();
    if (!vk.init(ropts).ok()) return 1;
    ScopedDeterministicFp fp_post_vk;

    text::GlyphAtlas512 atlas;
    ui::ImmediateDeck deck;
    int panel_tab = std::clamp(static_cast<int>(*tab_r), 0, 3);
    float yaw = args.has("yaw-deg") ? static_cast<float>(*yaw_r) * (3.14159265f / 180.0f) : 0.45f;
    float pitch =
        args.has("pitch-deg") ? std::clamp(static_cast<float>(*pitch_r) * (3.14159265f / 180.0f), -1.42f, 1.42f) : -0.18f;
    std::uint64_t frame_num = 0;
    std::uint64_t prev_us = platform::Platform::monotonic_time_us();

    while (!plat.input().quit_requested) {
        if (!offscreen) {
            plat.poll_events();
            const auto tel0 = vk.telemetry();
            if (plat.width() >= 64u && plat.height() >= 64u &&
                (plat.width() != tel0.width || plat.height() != tel0.height)) {
                (void)vk.resize(plat.width(), plat.height());
                ropts.width = vk.telemetry().width;
                ropts.height = vk.telemetry().height;
            }
        }
        const auto& in = plat.input();
        if (in.keys_pressed[platform::Platform::kKeyEscape]) break;

        const std::uint64_t now_us = platform::Platform::monotonic_time_us();
        const float dt_s = offscreen ? 0.025f : std::clamp(static_cast<float>(now_us - prev_us) * 1e-6f, 0.001f, 0.05f);
        prev_us = now_us;
        if (in.rmb_down) {
            yaw += in.raw_mouse_dx * 0.0032f;
            pitch = std::clamp(pitch - in.raw_mouse_dy * 0.0032f, -1.42f, 1.42f);
        }
        const float fx = std::sin(yaw), fz = -std::cos(yaw);
        const float rx = std::cos(yaw), rz = std::sin(yaw);
        if (in.keys['W']) {
            lx += fx * 8.0f * dt_s;
            lz += fz * 8.0f * dt_s;
        }
        if (in.keys['S']) {
            lx -= fx * 8.0f * dt_s;
            lz -= fz * 8.0f * dt_s;
        }
        if (in.keys['D']) {
            lx += rx * 8.0f * dt_s;
            lz += rz * 8.0f * dt_s;
        }
        if (in.keys['A']) {
            lx -= rx * 8.0f * dt_s;
            lz -= rz * 8.0f * dt_s;
        }
        if (in.keys['E']) {
            ly += 6.0f * dt_s;
        }
        if (in.keys['Q']) {
            ly -= 6.0f * dt_s;
        }
        streamer.update_player(lx, ly, lz, 0.0f, 0.0f, 0.0f, offscreen);

        render::HudCanvas hud(ropts.width, ropts.height, &atlas);
        deck.begin_frame(&hud, in.mouse_x, in.mouse_y, in.lmb_down, in.lmb_pressed);
        deck.begin_panel("ISLWE CAUSAL WORLD EDITOR", 14.0f, 14.0f, 480.0f, 460.0f);
        panel_tab = deck.tab_bar({"WHY EXISTS", "PROVENANCE", "NPC KAPPA", "SIMULATED"}, panel_tab);

        const auto cp =
            streamer.ensure_plan(streamer.origin_chunk().x, streamer.origin_chunk().y, streamer.origin_chunk().z);
        simulation::transition_region_tier(w, streamer.origin_chunk(), world::RealizationTier::R4);
        if (panel_tab == 0) {
            deck.text_line("1. WHY DOES THIS EXIST?", 0.96f, 0.85f, 0.45f);
            deck.text_line(std::string("Rock: ") +
                           std::string(generation::geology::rock_unit_by_id(cp->geo.rock_id).logical_id));
            deck.text_line(std::string("Regime: ") + generation::geology::depth_regime_name(cp->geo.regime));
            deck.text_line(std::string("Speleogenesis: ") + cp->cave.component_id);
            deck.text_line(std::string("Ore: ") + std::string(cp->geo.ore.logical_id));
            if (cp->has_dungeon_plan) {
                deck.text_line("Dungeon Plan: " + std::to_string(cp->dungeon_plan.rooms.size()) + " rooms / " +
                                   std::to_string(cp->dungeon_plan.edges.size()) + " edges",
                               0.72f, 0.92f, 0.85f);
            } else if (cp->has_mine_plan) {
                deck.text_line("Mine Plan: " + std::to_string(cp->mine_plan.haulage_drifts.size()) + " drifts / " +
                                   std::to_string(cp->mine_plan.blocks.size()) + " blocks",
                               0.96f, 0.78f, 0.48f);
            } else if (cp->has_settlement) {
                deck.text_line(std::string("Settlement: ") +
                                   (cp->settlement_district_role == 0u ? "Primary Hold (0,0,1)" : "East Annex (1,0,1)"),
                               0.92f, 0.88f, 0.56f);
            }
            if (cp->csg_graph && cp->csg_root != geometry::SdfGraph::kInvalidNode) {
                deck.text_line("CSG Graph: Active (" + std::to_string(cp->csg_graph->node_count()) + " nodes)", 0.65f,
                               0.88f, 0.98f);
            }
        } else if (panel_tab == 1) {
            deck.text_line("2. WHERE DID THIS COME FROM? (THETA)", 0.96f, 0.85f, 0.45f);
            for (std::size_t i = 0; i < std::min<std::size_t>(6u, w.Theta.events.size()); ++i) {
                deck.text_line(w.Theta.events[i].summary.substr(0, 52));
            }
            if (!w.Theta.artifacts.empty()) {
                deck.text_line("Artifact: " + w.Theta.artifacts[0].name, 0.55f, 0.92f, 0.82f);
            }
        } else if (panel_tab == 2) {
            deck.text_line("3. WHAT DOES THIS NPC KNOW? (KAPPA vs THETA)", 0.96f, 0.85f, 0.45f);
            if (!w.Kappa.agent_knowledge.empty()) {
                const auto& ak = w.Kappa.agent_knowledge.begin()->second;
                for (const auto& b : ak.beliefs) {
                    deck.text_line("Belief: " + b.claim.substr(0, 46), b.stale_or_distorted ? 0.98f : 0.72f, 0.72f,
                                   0.55f);
                }
            }
            deck.text_line("Objective Theta: East drift collapsed!", 0.52f, 0.92f, 0.65f);
        } else {
            deck.text_line("4. WHAT IS SIMULATED HERE?", 0.96f, 0.85f, 0.45f);
            if (!w.Hcal.chambers.empty()) {
                const auto lamp = simulation::evaluate_safety_lamp(w.Hcal.chambers[0], 1);
                char gbuf[96];
                std::snprintf(gbuf, sizeof(gbuf), "Gas Zone1 O2=%d.%d%% CH4=%d.%d%% pH=%.2f", lamp.o2_permille / 10,
                              lamp.o2_permille % 10, lamp.ch4_permille / 10, lamp.ch4_permille % 10,
                              static_cast<double>(w.Hcal.chambers[0].pH_q8) / 256.0);
                deck.text_line(gbuf);
            }
            if (!w.Rho.spans.empty()) {
                char sbuf[112];
                const auto tit = w.Rcal.regions.find(streamer.origin_chunk());
                const int tier_i = (tit != w.Rcal.regions.end()) ? static_cast<int>(tit->second.tier) : 0;
                std::snprintf(sbuf, sizeof(sbuf), "Hoek-Brown SF=%.2f | Tier=R%d | Holds=%zu | Eco=%zu",
                              static_cast<double>(w.Rho.spans[0].safety_factor_q16) / 65536.0, tier_i,
                              w.Xi.holds.size(), w.Lambda.regions.size());
                deck.text_line(sbuf);
            }
        }

        if (deck.button("Carve Dcal")) {
            const std::int64_t ex_mm = static_cast<std::int64_t>((lx + std::sin(yaw) * 3.0f) * 1000.0f);
            const std::int64_t ey_mm = static_cast<std::int64_t>(ly * 1000.0f);
            const std::int64_t ez_mm = static_cast<std::int64_t>((lz - std::cos(yaw) * 3.0f) * 1000.0f);
            apply_edit_undoable(
                streamer.origin_chunk(),
                {geometry::SdfEditKind::CarveSphere, {ex_mm, ey_mm, ez_mm}, {}, 1400, 0, 0, w.Omega.now.ticks});
        }
        deck.same_line();
        if (deck.button("Undo")) (void)undo_edit();
        deck.same_line();
        if (deck.button("Redo")) (void)redo_edit();
        deck.end_panel();

        vk.upload_glyph_atlas(atlas);

        const auto proj =
            render::make_vulkan_perspective(1.15f, static_cast<float>(ropts.width) / static_cast<float>(ropts.height));
        const auto view = render::make_look_at(lx, ly, lz, lx + std::sin(yaw) * std::cos(pitch), ly + std::sin(pitch),
                                               lz - std::cos(yaw) * std::cos(pitch), 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc frame{};
        streamer.build_render_scene(capture_time_s, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, frame.world_vertices,
                                    frame.world_indices, frame.lights, &frame.shadow_index_count, &mvp);
        frame.push.mvp = mvp;
        frame.push.camera_pos_mode = {lx, ly, lz, 1.0f};
        frame.push.light_pos_radius = {lx + 0.3f, ly - 0.2f, lz - 0.4f, 16.0f};
        frame.push.fog_color_density = {0.008f, 0.012f, 0.020f, 0.026f};
        frame.push.key_color_shade = {1.0f, 0.80f, 0.50f, 0.0f};
        frame.hud_vertices = hud.vertices();
        frame.render_shadows = true;
        (void)vk.render_frame(frame);
        ++frame_num;

        if (max_frames > 0 && static_cast<std::int64_t>(frame_num) >= max_frames) {
            if (args.has("screenshot")) (void)vk.capture_screenshot_bmp(args.get("screenshot"));
            break;
        }
    }

    vk.shutdown();
    plat.shutdown();
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
} catch (...) {
    std::fputs("fatal: unknown exception\n", stderr);
    return 1;
}
