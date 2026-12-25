#include "infinite_world.hpp"

#include "islwe/config/config.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/render/renderer.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/text/text_shaper.hpp"
#include "islwe/tools/tools_common.hpp"
#include "islwe/ui/immediate_deck.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>

// 3D Causal World Editor with 4 chunk-coupled provenance & epistemic panels, reversible Dcal undo/redo,
// and transactional V2 .islwe world load/save (§16.2.2, AP8-A5, AP8-C3, Part A §10)
int main(int argc, char** argv) try {
    using namespace islwe;
    ScopedDeterministicFp fp_entry;
    const auto args = tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_editor " << kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout << "Procedural Dungeons — Causal World Editor (islwe_editor) " << kEngineVersion << "\n"
                  << "Usage: islwe_editor [--ui] [--world <in.islwe>] [--save-out <out.islwe>] [--seed <u64|hex128>]\n"
                  << "                    [--chunk <X> <Z> | --chunk3 <X> <Y> <Z> | --cx <i64> --cy <i64> --cz <i64>] "
                     "[--tab <0..3>]\n"
                  << "                    [--yaw-deg <f>] [--pitch-deg <f>] [--width <u32> --height <u32>] "
                     "[--capture-time <sec>]\n"
                  << "                    [--version] [--offscreen --frames <n> --screenshot <out.bmp>]\n";
        return 0;
    }

    auto fail_cli = [](const std::string& msg) -> int {
        JsonValue err = JsonValue::object();
        err["ok"] = false;
        err["error"] = msg;
        std::cout << err.to_canonical_json() << "\n";
        return 2;
    };

    const auto seed_r = args.try_get_seed128("seed", 0xED170001ull, 42ull);
    const auto chunk_r = args.try_get_chunk({0, 0, 0});
    if (!seed_r || !chunk_r) {
        return fail_cli(!seed_r ? seed_r.error().message : chunk_r.error().message);
    }

    const std::string world_in_path = args.get("world", "");
    const std::string save_out_arg = args.get("save-out", "");
    std::filesystem::path active_save_path =
        !save_out_arg.empty()
            ? std::filesystem::path(save_out_arg)
            : (!world_in_path.empty() ? std::filesystem::path(world_in_path)
                                      : (tools::default_user_data_dir() / "saves" / "editor_world.islwe"));

    world::World w{};
    bool loaded_from_file = false;
    if (!world_in_path.empty()) {
        std::filesystem::path migrated_path, kept_copy;
        auto sc = persistence::open_or_migrate_world_container(world_in_path, ParserLimits{}, nullptr, &migrated_path,
                                                               &kept_copy);
        if (!sc) return fail_cli("failed to open world: " + sc.error().message);
        if (!kept_copy.empty()) {
            std::cerr << "[islwe_editor] The earlier converted copy was kept as \"" << kept_copy.filename().string()
                      << "\".\n";
        }
        if (!migrated_path.empty() && save_out_arg.empty()) {
            active_save_path = migrated_path;
        }
        auto loaded = sc->load_world_snapshot();
        if (!loaded) return fail_cli("failed to load world snapshot: " + loaded.error().message);
        w = std::move(*loaded);
        loaded_from_file = true;
    } else {
        const Seed128 seed = *seed_r;
        auto rules = config::resolve_rule_stack("default", seed);
        if (!rules) return fail_cli("failed to resolve default rules");
        w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, 250u);
    }

    runtime::InfiniteWorldStreamer streamer(w.Omega.master_seed, 1u);
    streamer.set_attached_world(&w);
    float lx = 16.384f, ly = 12.32f, lz = 16.384f;
    const std::int64_t init_cx = chunk_r->x;
    const std::int64_t init_cy = chunk_r->y;
    const std::int64_t init_cz = chunk_r->z;
    streamer.teleport_to_chunk(init_cx, init_cy, init_cz, lx, ly, lz, true);
    streamer.sync_chunk_to_world(w, ChunkCoord3D{init_cx, init_cy, init_cz});
    if (loaded_from_file) {
        streamer.sync_world_edits_from_dcal(w, true);
    }
    if (init_cx == 0 && init_cy == 0 && init_cz == 0) {
        if (const auto cp0 = streamer.ensure_plan(0, 0, 0)) {
            lx = cp0->hub_lx - 3.2f;
            ly = cp0->floor_ly + 2.6f;
            lz = cp0->hub_lz + 5.4f;
        }
    }

    auto save_world_to = [&](const std::filesystem::path& dst, std::string* msg_out) -> bool {
        if (const auto parent = dst.parent_path(); !parent.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
        }
        const bool exists = std::filesystem::exists(dst);
        auto sc = exists ? persistence::SaveContainer::open_existing(dst)
                         : persistence::SaveContainer::create_new(dst, w.Omega.world_id, w.Omega.master_seed);
        if (!sc) {
            if (msg_out) *msg_out = "Save failed: " + sc.error().message;
            return false;
        }
        if (exists) {
            StableId fid{};
            fid.hi = decode_u64_le(sc->header().world_id);
            fid.lo = decode_u64_le(sc->header().world_id + 8);
            if (fid != w.Omega.world_id) {
                sc = persistence::SaveContainer::create_new(dst, w.Omega.world_id, w.Omega.master_seed);
                if (!sc) {
                    if (msg_out) *msg_out = "Save recreate failed: " + sc.error().message;
                    return false;
                }
            }
        }
        auto sb = sc->save_world_snapshot(w, true);
        if (!sb) {
            if (msg_out) *msg_out = "Save snapshot failed: " + sb.error().message;
            return false;
        }
        if (msg_out) {
            *msg_out = "Saved " + dst.filename().string() + " (gen " + std::to_string(sb->generation) + ")";
        }
        return true;
    };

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
        // Headless editor causal inspection, undo/redo, and optional --world / --save-out round-trip
        const std::size_t pre_edits = w.Dcal.sdf_edits[ChunkCoord3D{init_cx, init_cy, init_cz}].size();
        geometry::SdfEditDelta carve{
            geometry::SdfEditKind::CarveSphere, {16384, 12000, 14000}, {}, 1200, 0, 0, w.Omega.now.ticks + 1};
        apply_edit_undoable({init_cx, init_cy, init_cz}, carve);
        const bool undone = undo_edit();
        const bool redone = redo_edit();
        bool saved_ok = true;
        std::string save_msg;
        if (!save_out_arg.empty()) {
            saved_ok = save_world_to(active_save_path, &save_msg);
        }

        JsonValue j = JsonValue::object();
        j["ok"] = (undone && redone && saved_ok && !w.Theta.events.empty() && !w.Kappa.agent_knowledge.empty());
        j["mode"] = "editor-headless";
        j["loaded_world"] = loaded_from_file;
        j["pre_existing_chunk_edits"] = static_cast<std::int64_t>(pre_edits);
        j["post_chunk_edits"] =
            static_cast<std::int64_t>(w.Dcal.sdf_edits[ChunkCoord3D{init_cx, init_cy, init_cz}].size());
        j["theta_events"] = static_cast<std::int64_t>(w.Theta.events.size());
        j["kappa_agents"] = static_cast<std::int64_t>(w.Kappa.agent_knowledge.size());
        j["undo_ok"] = undone;
        j["redo_ok"] = redone;
        j["saved_ok"] = saved_ok;
        if (!save_msg.empty()) j["save_message"] = save_msg;
        j["authoritative_hash"] = hex_encode(w.compute_authoritative_hash());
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
        return fail_cli("invalid numeric CLI option");
    }
    const std::int64_t max_frames = *frames_r;
    const std::uint32_t req_w = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*width_r, 320, 3840));
    const std::uint32_t req_h = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*height_r, 240, 2160));
    const float capture_time_s = args.has("capture-time") ? static_cast<float>(*ct_r) : 0.5f;

    platform::Platform plat;
    {
        platform::WindowConfig wcfg{"Procedural Dungeons — Causal World Editor", req_w, req_h, !offscreen, !offscreen};
        if (!plat.init(wcfg)) return 1;
        if (!offscreen) {
            std::cerr << "[Procedural Dungeons Editor] platform_backend="
                      << platform::window_backend_name(plat.native_handle().backend) << "\n";
        }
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
    int npc_idx = 0;
    std::string editor_status = loaded_from_file ? ("Loaded: " + world_in_path) : "Ready (Causal Inspector)";
    float yaw = args.has("yaw-deg") ? static_cast<float>(*yaw_r) * (3.14159265f / 180.0f) : 0.45f;
    float pitch = args.has("pitch-deg")
                      ? std::clamp(static_cast<float>(*pitch_r) * (3.14159265f / 180.0f), -1.42f, 1.42f)
                      : -0.18f;
    std::uint64_t frame_num = 0;
    std::uint64_t prev_us = platform::Platform::monotonic_time_us();
    ChunkCoord3D last_synced_chunk{999999, 999999, 999999};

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
            yaw += in.raw_mouse_dx * 0.0020f;
            pitch = std::clamp(pitch - in.raw_mouse_dy * 0.0020f, -1.42f, 1.42f);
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
        if (in.keys['E']) ly += 6.0f * dt_s;
        if (in.keys['Q']) ly -= 6.0f * dt_s;
        streamer.update_player(lx, ly, lz, 0.0f, 0.0f, 0.0f, offscreen);

        const ChunkCoord3D oc = streamer.origin_chunk();
        if (oc != last_synced_chunk) {
            last_synced_chunk = oc;
            streamer.sync_chunk_to_world(w, oc);
        }

        render::HudCanvas hud(ropts.width, ropts.height, &atlas);
        deck.begin_frame(&hud, in.mouse_x, in.mouse_y, in.lmb_down, in.lmb_pressed);
        deck.begin_panel("PROCEDURAL DUNGEONS — CAUSAL EDITOR", 14.0f, 14.0f, 510.0f, 500.0f);
        panel_tab = deck.tab_bar({"WHY EXISTS", "PROVENANCE", "NPC KAPPA", "SIMULATED"}, panel_tab);

        const auto cp = streamer.ensure_plan(oc.x, oc.y, oc.z);
        char cbuf[96];
        std::snprintf(cbuf, sizeof(cbuf), "Chunk (%lld, %lld, %lld) | Dcal Edits: %zu", static_cast<long long>(oc.x),
                      static_cast<long long>(oc.y), static_cast<long long>(oc.z),
                      w.Dcal.sdf_edits.count(oc) ? w.Dcal.sdf_edits.at(oc).size() : 0u);
        deck.text_line(cbuf, 0.72f, 0.90f, 0.98f);

        if (panel_tab == 0) {
            deck.text_line("1. WHY DOES THIS EXIST?", 0.96f, 0.85f, 0.45f);
            deck.text_line(std::string("Rock: ") +
                           std::string(generation::geology::rock_unit_by_id(cp->geo.rock_id).logical_id));
            deck.text_line(std::string("Regime: ") + generation::geology::depth_regime_name(cp->geo.regime));
            deck.text_line(std::string("Dominant Regime: ") +
                           generation::geology::depth_regime_name(cp->province_dominant_regime));
            deck.text_line("Province Neighbors: " + std::to_string(cp->province_neighbor_count) + " | Bed " +
                           std::to_string(cp->stratum_thickness_mm) + " mm (rank " +
                           std::to_string(cp->stratum_layer_rank) + ")");
            deck.text_line(std::string("Speleogenesis: ") + cp->cave.component_id);
            deck.text_line(std::string("Ore: ") + std::string(cp->geo.ore.logical_id));
            if (cp->has_dungeon_plan) {
                deck.text_line("Dungeon Plan: " + std::to_string(cp->dungeon_plan.rooms.size()) + " rooms / " +
                                   std::to_string(cp->dungeon_plan.edges.size()) + " edges",
                               0.72f, 0.92f, 0.85f);
            } else if (cp->has_mine_plan) {
                deck.text_line("Mine Plan: " + std::to_string(cp->mine_plan_v3.base.haulage_drifts.size()) +
                                   " drifts / " + std::to_string(cp->mine_plan_v3.base.blocks.size()) + " blocks",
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
            // Prioritize Theta events linked to active chunk oc, then show global timeline
            std::size_t shown = 0;
            for (const auto& ev : w.Theta.events) {
                if (ev.location_chunk == oc && shown < 4u) {
                    deck.text_line("[LOCAL] " + ev.summary.substr(0, 46), 0.72f, 0.98f, 0.82f);
                    ++shown;
                }
            }
            for (const auto& ev : w.Theta.events) {
                if (shown >= 5u) break;
                if (ev.location_chunk != oc) {
                    deck.text_line(ev.summary.substr(0, 52));
                    ++shown;
                }
            }
            if (!w.Theta.artifacts.empty()) {
                const auto* art = &w.Theta.artifacts[0];
                for (const auto& a : w.Theta.artifacts) {
                    if (a.current_chunk == oc) {
                        art = &a;
                        break;
                    }
                }
                char abuf[128];
                std::snprintf(abuf, sizeof(abuf), "Artifact: %s | Chain: %zu | Chunk(%lld,%lld,%lld)",
                              art->name.c_str(), art->event_chain.size(), static_cast<long long>(art->current_chunk.x),
                              static_cast<long long>(art->current_chunk.y),
                              static_cast<long long>(art->current_chunk.z));
                deck.text_line(abuf, 0.55f, 0.92f, 0.82f);
                char c2[96];
                std::snprintf(c2, sizeof(c2), "Custodian: %016llx | SingleCustodian=%s",
                              static_cast<unsigned long long>(art->current_custodian.lo),
                              simulation::verify_single_custodian_artifacts(w) ? "OK" : "VIOLATION");
                deck.text_line(c2, 0.78f, 0.90f, 0.76f);
            }
        } else if (panel_tab == 2) {
            deck.text_line("3. WHAT DOES THIS NPC KNOW? (KAPPA vs THETA)", 0.96f, 0.85f, 0.45f);
            if (!w.Kappa.agent_knowledge.empty()) {
                if (deck.button("Next NPC")) {
                    npc_idx = (npc_idx + 1) % static_cast<int>(w.Kappa.agent_knowledge.size());
                }
                auto it = w.Kappa.agent_knowledge.begin();
                std::advance(it,
                             static_cast<std::ptrdiff_t>(npc_idx % static_cast<int>(w.Kappa.agent_knowledge.size())));
                const ObjectId aid = it->first;
                const auto& ak = it->second;
                char nbuf[96];
                std::snprintf(nbuf, sizeof(nbuf), "NPC %016llx | Beliefs:%zu | Maps:%zu",
                              static_cast<unsigned long long>(aid.lo), ak.beliefs.size(), ak.maps.size());
                deck.text_line(nbuf, 0.78f, 0.94f, 0.98f);
                std::size_t bshown = 0;
                for (const auto& b : ak.beliefs) {
                    if (bshown++ >= 4u) break;
                    deck.text_line(std::string(b.stale_or_distorted ? "[STALE] " : "[FRESH] ") + b.claim.substr(0, 44),
                                   b.stale_or_distorted ? 0.98f : 0.72f, 0.76f, 0.55f);
                }
                // Live subjective parchment map authored from this NPC's Kappa_a (AP8-A5)
                const auto pmap = simulation::author_npc_parchment_map(w, aid);
                char mbuf[128];
                std::snprintf(mbuf, sizeof(mbuf), "Authored Map: %zu sectors | Outdated=%s", pmap.known_chunks.size(),
                              pmap.contains_outdated_drift ? "YES" : "NO");
                deck.text_line(mbuf, 0.92f, 0.84f, 0.56f);
            }
            // Real ground-truth Theta / Rho / Hcal lookup for current chunk (never hardcoded, AP8-C3)
            std::string truth = "Objective Theta: No recorded collapse/flood in this chunk.";
            for (auto rit = w.Theta.events.rbegin(); rit != w.Theta.events.rend(); ++rit) {
                if (rit->location_chunk == oc) {
                    truth = "Objective Theta: " + rit->summary.substr(0, 42);
                    break;
                }
            }
            deck.text_line(truth, 0.52f, 0.92f, 0.65f);
        } else {
            deck.text_line("4. WHAT IS SIMULATED HERE?", 0.96f, 0.85f, 0.45f);
            // Lookup active chunk oc across spatial gas, chambers, surges, Rho spans, Lambda & Xi (AP8-C3)
            simulation::SafetyLampReading lamp{};
            double ph_val = 7.0;
            bool have_gas = false;
            if (auto git = w.Hcal.gas_grids.find(oc); git != w.Hcal.gas_grids.end()) {
                lamp = simulation::sample_spatial_gas_lamp(git->second, lx, 1u, lz);
                have_gas = true;
            }
            for (const auto& ch : w.Hcal.chambers) {
                if (ch.chunk == oc) {
                    if (!have_gas) lamp = simulation::evaluate_safety_lamp(ch, 1u);
                    ph_val = static_cast<double>(ch.pH_q8) / 256.0;
                    have_gas = true;
                    break;
                }
            }
            if (!have_gas && !w.Hcal.chambers.empty()) {
                lamp = simulation::evaluate_safety_lamp(w.Hcal.chambers[0], 1u);
                ph_val = static_cast<double>(w.Hcal.chambers[0].pH_q8) / 256.0;
            }
            char gbuf[128];
            std::snprintf(gbuf, sizeof(gbuf), "Gas Z1 O2=%d.%d%% CH4=%d.%d%% pH=%.2f | Conduits=%zu",
                          lamp.o2_permille / 10, lamp.o2_permille % 10, lamp.ch4_permille / 10, lamp.ch4_permille % 10,
                          ph_val, w.Hcal.conduits.size());
            deck.text_line(gbuf);

            double sf = 2.40;
            for (const auto& sp : w.Rho.spans) {
                if (sp.chunk == oc) {
                    sf = static_cast<double>(sp.safety_factor_q16) / 65536.0;
                    break;
                }
            }
            const auto tit = w.Rcal.regions.find(oc);
            const int tier_i = (tit != w.Rcal.regions.end()) ? static_cast<int>(tit->second.tier) : 0;
            std::int64_t biomass = 0;
            if (const auto lit = w.Lambda.regions.find(oc); lit != w.Lambda.regions.end()) {
                for (const std::int64_t b : lit->second.biomass_mg) {
                    biomass += b;
                }
            }
            char sbuf[140];
            std::snprintf(sbuf, sizeof(sbuf), "Hoek-Brown SF=%.2f | Tier=R%d | Surge=%s", sf, tier_i,
                          w.Hcal.surge_grids.count(oc) ? "ACTIVE" : "OFF");
            deck.text_line(sbuf);
            char ebuf[140];
            std::snprintf(ebuf, sizeof(ebuf), "Local Biomass=%lldmg | Holds=%zu | Eco=%zu | Fires=%zu",
                          static_cast<long long>(biomass), w.Xi.holds.size(), w.Lambda.regions.size(),
                          w.Rho.fires.size());
            deck.text_line(ebuf, 0.72f, 0.92f, 0.80f);
        }

        if (deck.button("Carve Dcal")) {
            const std::int64_t ex_mm = static_cast<std::int64_t>((lx + std::sin(yaw) * 3.0f) * 1000.0f);
            const std::int64_t ey_mm = static_cast<std::int64_t>(ly * 1000.0f);
            const std::int64_t ez_mm = static_cast<std::int64_t>((lz - std::cos(yaw) * 3.0f) * 1000.0f);
            apply_edit_undoable(
                oc, {geometry::SdfEditKind::CarveSphere, {ex_mm, ey_mm, ez_mm}, {}, 1400, 0, 0, w.Omega.now.ticks});
            editor_status = "Carved Dcal sphere in active chunk";
        }
        deck.same_line();
        if (deck.button("Undo")) {
            editor_status = undo_edit() ? "Undid last Dcal edit" : "Nothing to undo";
        }
        deck.same_line();
        if (deck.button("Redo")) {
            editor_status = redo_edit() ? "Redid Dcal edit" : "Nothing to redo";
        }
        deck.same_line();
        if (deck.button("Save World")) {
            (void)save_world_to(active_save_path, &editor_status);
        }
        deck.text_line(editor_status, 0.56f, 0.94f, 0.72f);
        deck.end_panel();

        vk.upload_glyph_atlas(atlas);

        const auto proj =
            render::make_vulkan_perspective(1.15f, static_cast<float>(ropts.width) / static_cast<float>(ropts.height));
        const auto view = render::make_look_at(lx, ly, lz, lx + std::sin(yaw) * std::cos(pitch), ly + std::sin(pitch),
                                               lz - std::cos(yaw) * std::cos(pitch), 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc frame{};
        runtime::ScenePresentationOptions sopts{};
        sopts.static_gpu_renderer = &vk;
        sopts.static_chunk_draws_out = &frame.static_chunk_draws;
        sopts.static_shadow_chunk_draws_out = &frame.static_shadow_chunk_draws;
        streamer.build_render_scene(capture_time_s, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, frame.world_vertices,
                                    frame.world_indices, frame.lights, &frame.shadow_index_count, &mvp, nullptr, 0.0f,
                                    0.0f, &sopts);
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
            if (!save_out_arg.empty()) (void)save_world_to(active_save_path, nullptr);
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
