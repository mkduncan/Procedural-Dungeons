// Experiment, never merged: pictures of somebody who walks across the view, to the east and to the west.
#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/render/renderer.hpp"
#include "islwe/text/text_shaper.hpp"
#include "islwe/ui/immediate_deck.hpp"
#include "islwe/world/channels.hpp"

#include <cmath>
#include <cstdio>
#include <iostream>
#include <map>

namespace islwe::tests {
int g_assertions = 0;
int g_failures = 0;
std::set<std::pair<std::string_view, int>> g_check_sites;
std::set<std::pair<std::string_view, int>> g_gate_check_sites;
}

int main(int, char** argv) {
    using namespace islwe;
    using runtime::InteractiveKind;
    const std::string out = argv[1];
    render::VulkanRenderer vk;
    render::RendererInitOptions opts{};
    opts.width = 1280u;
    opts.height = 720u;
    opts.offscreen = true;
    if (const auto st = vk.init(opts); !st.ok()) return std::cerr << st.message << "\n", 1;
    text::GlyphAtlas512 atlas;
    (void)vk.upload_glyph_atlas(atlas);
    int east = 0, west = 0;
    for (std::uint64_t seed : {42ull, 777ull, 2026ull, 7ull, 11ull, 13ull, 17ull, 19ull}) {
        auto w = world::World::create(seed128_from_u64(0ull, seed), *config::resolve_rule_stack("default", seed128_from_u64(0ull, seed)));
        runtime::InfiniteWorldStreamer st(w.Omega.master_seed, 2u);
        st.set_attached_world(&w);
        runtime::FpsControllerState ctrl{};
        ctrl.free_fly = true;
        float lx = 16.384f, ly = 12.0f, lz = 16.384f;
        st.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        std::map<StableId, Vec3Mm> before;
        for (int step = 0; step < 1500 && (east < 2 || west < 2); ++step) {
            st.update_player(lx, ly, lz, 0.0f, 0.0f, 0.0f, true);
            st.register_spawn_window();
            st.step_living_entities(lx, ly, lz, ctrl, 0.05f);
            w.Omega.now.ticks += 6'000;
            std::map<StableId, Vec3Mm> now;
            for (const auto& e : w.E.population.inhabitants) {
                if (e.kind != InteractiveKind::NpcExplorer || !e.active || e.level < world::RealizationTier::R3) continue;
                now[e.id] = e.pos_mm;
                const auto was = before.find(e.id);
                if (was == before.end()) continue;
                const double dx = double(e.pos_mm.x - was->second.x), dz = double(e.pos_mm.z - was->second.z);
                if (std::abs(dx) < 30.0 || std::abs(dx) < 5.0 * std::abs(dz) || std::abs(dx) > 300.0) continue;
                int& taken = dx > 0.0 ? east : west;
                if (taken >= 2) continue;
                const float px = float(e.pos_mm.x) * 0.001f, fy = float(e.pos_mm.y) * 0.001f, pz = float(e.pos_mm.z) * 0.001f;
                const float cx = px, cy = fy + 1.35f, cz = pz + 3.0f;
                bool open = true;
                for (float t = 0.15f; t <= 1.0f; t += 0.05f)
                    open = open && st.eval_local_sdf(px + (cx - px) * t, cy, pz + (cz - pz) * t) > 0.25f;
                for (const auto& o : w.E.population.inhabitants) {
                    if (!o.active || o.id == e.id || o.level < world::RealizationTier::R3) continue;
                    const float ox = float(o.pos_mm.x) * 0.001f - px, oz = float(o.pos_mm.z) * 0.001f - pz;
                    open = open && (std::abs(ox) > 1.7f || oz < -1.2f || oz > 3.6f);  // Nobody else in the picture
                }
                if (!open) continue;
                render::RenderFrameDesc fr{};
                st.build_render_scene(2.5f, cx, cy, cz, 0.0f, 0.0f, 0.0f, 0.0f, fr.world_vertices, fr.world_indices, fr.lights, &fr.shadow_index_count);
                fr.push.mvp = render::mul_mat4(render::make_vulkan_perspective(0.95f, 1280.0f / 720.0f, 0.10f, 256.0f),
                                               render::make_look_at(cx, cy, cz, px, fy + 0.95f, pz, 0.0f, 1.0f, 0.0f));
                fr.push.camera_pos_mode = {cx, cy, cz, 1.0f};
                fr.push.light_pos_radius = {cx - 0.8f, cy + 0.6f, cz - 0.6f, 18.0f};
                fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.022f};
                fr.push.key_color_shade = {1.00f, 0.78f, 0.46f, 0.0f};
                fr.render_shadows = true;
                render::HudCanvas hud(1280u, 720u, &atlas);
                hud.add_text(30.0f, 28.0f, 1.6f, dx > 0.0 ? "WALKS EAST  -->" : "<--  WALKS WEST", 0.96f, 0.92f, 0.82f, 1.0f);
                (void)vk.upload_glyph_atlas(atlas);
                fr.hud_vertices = hud.vertices();
                const std::string file = out + (dx > 0.0 ? "/east" : "/west") + std::to_string(++taken) + ".bmp";
                if (!vk.render_frame(fr).ok() || !vk.capture_screenshot_bmp(file).ok()) return 1;
                std::printf("PICTURE %s: seed %llu, step %d, goes %.0f mm east and %.0f mm south in a step, yaw %.2f\n", file.c_str(),
                            (unsigned long long)seed, step, dx, dz, double(e.yaw));
                break;
            }
            before = std::move(now);
        }
    }
    vk.shutdown();
    return east && west ? 0 : 1;
}
