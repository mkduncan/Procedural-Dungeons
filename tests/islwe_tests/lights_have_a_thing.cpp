#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/core/spatial.hpp"
#include "islwe/render/render_types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

// 5.25 No light comes or goes at once, also where there are more than a picture has place for: somebody walks through
// rooms with many lights, thirty centimetres from picture to picture.
void lights_come_by_and_by() {
    runtime::InfiniteWorldStreamer st(seed128_from_u64(42ull, 0ull), 0u);
    std::size_t rooms = 0u, steps = 0u, came_or_went = 0u, fewest_whole = 99u;
    float most = 0.0f;
    for (std::int64_t i = 0; i < 125 && rooms < 3u; ++i) {
        const ChunkCoord3D c{i % 5 - 2, i / 25 - 2, i / 5 % 5 - 2};
        if (st.ensure_plan(c.x, c.y, c.z)->lights.size() < 4u) continue;
        ++rooms;
        float x = 16.384f, y = 12.0f, z = 16.384f;
        st.teleport_to_chunk(c.x, c.y, c.z, x, y, z, true);
        const auto origin = st.origin_chunk();
        const auto sources = st.light_sources();
        const auto whole = [&](const std::array<float, 4>& p) { // What the light itself has
            const auto m = [](std::int64_t mm, std::int64_t chunk) {
                return static_cast<float>(mm - chunk * kChunkExtentMm) * 0.001f;
            };
            for (const auto& s : sources)
                if (std::hypot(m(s.at_mm.x, origin.x) - p[0], m(s.at_mm.y, origin.y) - p[1],
                               m(s.at_mm.z, origin.z) - p[2]) < 0.05f)
                    return s.shine.candela;
            return 0.001f;
        };
        std::map<std::uint64_t, float> before; // As a part of that
        for (int step = 0; step < 35; ++step) {
            std::vector<render::GpuPresentationVertex> vertices;
            std::vector<std::uint32_t> indices;
            render::SceneLightsUbo picture{};
            std::array<std::uint64_t, render::kMaxSceneLights> ids{};
            runtime::ScenePresentationOptions few{};
            few.max_point_lights = 12u;
            few.flicker_cap_frac = 0.0f;
            few.light_ids_out = &ids;
            st.build_render_scene(1.0f, 2.0f + 0.3f * static_cast<float>(step), y, z, 0.0f, 0.0f, 0.0f, 0.0f, vertices,
                                  indices, picture, nullptr, nullptr, nullptr, 0.0f, 0.0f, &few);
            std::map<std::uint64_t, float> now;
            for (std::size_t k = 0; k < static_cast<std::size_t>(picture.meta[0]); ++k)
                now[ids[k]] = picture.col_int[k][3] / whole(picture.pos_rad[k]);
            const auto change = [&](float by, bool comes_or_goes) {
                if (step == 0) return;
                came_or_went += comes_or_goes ? 1u : 0u;
                most = std::max(most, std::fabs(by));
            };
            for (const auto& [id, part] : now)
                change(part - (before.contains(id) ? before[id] : 0.0f), !before.contains(id));
            if (step == 0)
                fewest_whole = std::min(fewest_whole, static_cast<std::size_t>(std::ranges::count_if(
                                                          now, [](const auto& l) { return l.second > 0.9f; })));
            for (const auto& [id, part] : before)
                if (!now.contains(id)) change(part, true);
            before = std::move(now);
            ++steps;
        }
    }
    std::cout << "[5.25] " << steps << " steps in " << rooms << " rooms: " << came_or_went
              << " times a light came or went, and at most " << most
              << " of its strength changed in one step; where there are 12 places, " << fewest_whole
              << " lights or more have their full strength\n";
    CHECK(rooms == 3u && came_or_went >= 3u && most < 0.15f && fewest_whole >= 7u);
}

// What of the world is in a picture of 16 to 9 and 63 degrees of height, for an eye with this view
[[nodiscard]] std::array<float, 16> in_the_picture(const std::array<float, 16>& view) {
    constexpr float kNear = 0.10f, kFar = 256.0f;
    const float high = 1.0f / std::tan(0.55f);
    std::array<float, 16> m{};
    for (std::size_t c = 0; c < 16u; c += 4u) {
        m[c] = view[c] * high * 9.0f / 16.0f;
        m[c + 1u] = -view[c + 1u] * high;
        m[c + 2u] = (view[c + 2u] * kFar + (c == 12u ? kNear * kFar : 0.0f)) / (kNear - kFar);
        m[c + 3u] = -view[c + 2u];
    }
    return m;
}

// The same for somebody who turns round where more lights are in view than a picture has place for: of a light that is
// in view in two pictures, one after the other, no more than a seventh may come or go between them.
void lights_stay_when_one_turns_round() {
    runtime::InfiniteWorldStreamer st(seed128_from_u64(42ull, 0ull), 0u);
    std::size_t rooms = 0u, looked_at = 0u, changed = 0u, two_with_one_name = 0u;
    float most = 0.0f;
    for (std::int64_t i = 0; i < 125 && rooms < 3u; ++i) {
        const ChunkCoord3D c{i % 5 - 2, i / 25 - 2, i / 5 % 5 - 2};
        if (st.ensure_plan(c.x, c.y, c.z)->lights.size() < 4u) continue;
        ++rooms;
        float x = 16.384f, y = 12.0f, z = 16.384f;
        st.teleport_to_chunk(c.x, c.y, c.z, x, y, z, true);
        struct Light {
            std::array<float, 3> at{};
            float candela{0.0f};
        };
        std::map<std::uint64_t, Light> before;
        std::map<std::uint64_t, float> whole; // The most that there ever was of it
        std::array<float, 16> view_before{};
        std::vector<std::pair<std::uint64_t, float>> changes;
        const auto in_view = [](const std::array<float, 16>& m, const std::array<float, 3>& p) {
            const auto row = [&](std::size_t r) {
                return m[r] * p[0] + m[r + 4u] * p[1] + m[r + 8u] * p[2] + m[r + 12u];
            };
            return row(3u) > 0.3f && std::fabs(row(0u)) < 0.95f * row(3u) && std::fabs(row(1u)) < 0.95f * row(3u);
        };
        for (int step = 0; step < 42; ++step) {
            const float yaw = 0.15f * static_cast<float>(step);
            const auto view = in_the_picture(
                render::make_look_at(x, y, z, x + std::sin(yaw), y, z - std::cos(yaw), 0.0f, 1.0f, 0.0f));
            std::vector<render::GpuPresentationVertex> vertices;
            std::vector<std::uint32_t> indices;
            render::SceneLightsUbo picture{};
            std::array<std::uint64_t, render::kMaxSceneLights> ids{};
            runtime::ScenePresentationOptions few{};
            few.max_point_lights = 32u;
            few.flicker_cap_frac = 0.0f;
            few.light_ids_out = &ids;
            st.build_render_scene(1.0f, x, y, z, 0.0f, 0.0f, 0.0f, 0.0f, vertices, indices, picture, nullptr, &view,
                                  nullptr, yaw, 0.0f, &few);
            std::map<std::uint64_t, Light> now;
            for (std::size_t k = 0; k < static_cast<std::size_t>(picture.meta[0]); ++k) {
                const auto& p = picture.pos_rad[k];
                now[ids[k]] = {{p[0], p[1], p[2]}, picture.col_int[k][3]};
                whole[ids[k]] = std::max(whole[ids[k]], picture.col_int[k][3]);
            }
            two_with_one_name += static_cast<std::size_t>(picture.meta[0]) - now.size();
            const auto change = [&](std::uint64_t id, const Light& l, float by) {
                if (step > 0 && in_view(view_before, l.at) && in_view(view, l.at)) changes.emplace_back(id, by);
            };
            for (const auto& [id, l] : now)
                change(id, l, std::fabs(l.candela - (before.contains(id) ? before[id].candela : 0.0f)));
            for (const auto& [id, l] : before)
                if (!now.contains(id)) change(id, l, l.candela);
            before = std::move(now);
            view_before = view;
        }
        for (const auto& [id, by] : changes) {
            const float part = by / std::max(whole[id], 0.001f);
            most = std::max(most, part);
            changed += part > 0.01f ? 1u : 0u;
        }
        looked_at += changes.size();
    }
    std::cout << "[5.25] turning round in " << rooms << " rooms: " << looked_at << " looks at a light in view, "
              << changed << " of them at one that was not as strong as before, at most " << most
              << " of a light came or went from picture to picture; " << two_with_one_name
              << " times two lights had one name\n";
    CHECK(rooms == 3u && looked_at >= 300u && changed >= 20u && most < 0.15f && two_with_one_name == 0u);
}

constexpr std::array<std::array<float, 3>, 5> kChalk{{{0.35f, 1.75f, 1.35f},
                                                      {1.85f, 1.45f, 0.25f},
                                                      {0.28f, 1.15f, 1.95f},
                                                      {1.95f, 0.45f, 0.22f},
                                                      {1.75f, 1.32f, 0.42f}}};

} // namespace

// 5.25 What shines in a picture is what the world says that shines there: the walk, the census and the creatures ask
// the same list as the picture. And where a light is, something bright is drawn: a flame, a lantern, a mushroom.
// Nothing else is bright by itself but the chalk of the marks on the walls, which one sees in the dark and which lights
// nothing (§12.3). One room of each kind near the start is looked at, with the lamp out and a flare thrown.
void lights_have_a_thing() {
    std::set<runtime::ChunkArchetype> seen;
    std::size_t lights = 0u, pictures = 0u, without_a_thing = 0u, bright = 0u, without_a_light = 0u;
    for (const std::uint64_t seed : {42ull, 777ull}) {
        runtime::InfiniteWorldStreamer st(seed128_from_u64(seed, 0ull), 0u);
        for (std::int64_t i = 0; i < 125 && pictures < 8u; ++i) {
            const ChunkCoord3D c{i % 5 - 2, i / 25 - 2, i / 5 % 5 - 2};
            if (!seen.insert(st.ensure_plan(c.x, c.y, c.z)->archetype).second) continue;
            float x = 16.384f, y = 12.0f, z = 16.384f;
            st.teleport_to_chunk(c.x, c.y, c.z, x, y, z, true);
            st.throw_flare_or_stone(x, y, z, 0.3f, 0.2f, -1.0f);
            std::vector<render::GpuPresentationVertex> vertices;
            std::vector<std::uint32_t> indices;
            render::SceneLightsUbo picture{};
            st.build_render_scene(1.0f, x, y, z, 0.0f, 0.0f, 0.0f, 0.0f, vertices, indices, picture);
            const auto origin = st.origin_chunk();
            const auto sources = st.light_sources();
            ++pictures;
            std::vector<render::GpuPresentationVertex> shining;
            for (const auto& v : vertices)
                if (std::max({v.r, v.g, v.b}) > 1.05f && std::hypot(v.x - x, v.y - y, v.z - z) < 90.0f &&
                    !std::ranges::contains(kChalk, std::array<float, 3>{v.r, v.g, v.b}))
                    shining.push_back(v);
            const auto apart = [](const auto& v, const auto& p) {
                return std::hypot(v.x - p[0], v.y - p[1], v.z - p[2]);
            };
            for (std::size_t k = 0; k < static_cast<std::size_t>(picture.meta[0]); ++k) {
                const auto& p = picture.pos_rad[k];
                if (std::hypot(p[0] - x, p[1] - y, p[2] - z) > 88.0f) continue; // Behind the veil, as its thing is
                const auto mm = [](std::int64_t chunk, float m) {
                    return chunk * kChunkExtentMm + std::llround(static_cast<double>(m) * 1000.0);
                };
                const Vec3Mm at{mm(origin.x, p[0]), mm(origin.y, p[1]), mm(origin.z, p[2])};
                ++lights;
                CHECK_MSG(std::ranges::any_of(sources,
                                              [&](const auto& s) {
                                                  return std::llabs(s.at_mm.x - at.x) < 50 &&
                                                         std::llabs(s.at_mm.y - at.y) < 50 &&
                                                         std::llabs(s.at_mm.z - at.z) < 50;
                                              }),
                          "a light of the picture at " + std::to_string(p[0]) + " " + std::to_string(p[1]) + " " +
                              std::to_string(p[2]) + " that is none of the world");
                if (std::ranges::any_of(shining, [&](const auto& v) { return apart(v, p) < 1.5f; })) continue;
                ++without_a_thing;
                CHECK_MSG(false, "nothing bright at the light " + std::to_string(p[0]) + " " + std::to_string(p[1]) +
                                     " " + std::to_string(p[2]) + " of " + std::to_string(picture.col_int[k][3]) +
                                     " cd in the room of kind " +
                                     std::to_string(static_cast<int>(st.ensure_plan(c.x, c.y, c.z)->archetype)));
            }
            bright += shining.size();
            float worst = 0.0f;
            std::size_t dark = 0u;
            render::GpuPresentationVertex example{};
            for (const auto& v : shining) {
                float nearest = 1.0e9f; // Of all the lights of the world: a picture takes no more than 128 of them.
                for (const auto& s : sources) {
                    const auto m = [](std::int64_t mm, std::int64_t chunk) {
                        return static_cast<float>(mm - chunk * kChunkExtentMm) * 0.001f;
                    };
                    nearest =
                        std::min(nearest, apart(v, std::array<float, 3>{m(s.at_mm.x, origin.x), m(s.at_mm.y, origin.y),
                                                                        m(s.at_mm.z, origin.z)}));
                }
                if (nearest < 2.5f) continue;
                ++dark;
                if (nearest > worst) worst = nearest, example = v;
            }
            without_a_light += dark;
            CHECK_MSG(dark == 0u, std::to_string(dark) + " bright corners without a light, for example " +
                                      std::to_string(example.x) + " " + std::to_string(example.y) + " " +
                                      std::to_string(example.z) + " colour " + std::to_string(example.r) + " " +
                                      std::to_string(example.g) + " " + std::to_string(example.b) +
                                      " in the room of kind " +
                                      std::to_string(static_cast<int>(st.ensure_plan(c.x, c.y, c.z)->archetype)));
        }
    }
    std::cout << "[5.25] " << lights << " lights in " << pictures << " pictures, " << without_a_thing
              << " of them without a thing; " << bright << " bright corners, " << without_a_light
              << " of them without a light\n";
    CHECK(pictures >= 5u && lights >= 3u * pictures);
    lights_come_by_and_by();
    lights_stay_when_one_turns_round();
}

// 5.26 Without a lamp, a lurker sees the player who stands beside a brazier, and not in the dark next to it (§11.4).
// The first twelve rooms with a brazier and a lurker near the start of four worlds: a step beside the fire, and at up
// to four places within 12 m of it that its light does not reach and where there is less than one lux, a fortieth of
// what falls on somebody beside the fire. All of them are in a clear line from the lurker's head, the dark ones 4 m
// from it or more: from less far away it makes out somebody in the last light (§11.4).
void seen_beside_a_brazier() {
    std::size_t beside = 0u, beside_missed = 0u, dark = 0u, dark_seen = 0u, both = 0u, rooms = 0u;
    for (const std::uint64_t seed : {42ull, 777ull, 2026ull, 99999ull}) {
        runtime::InfiniteWorldStreamer st(seed128_from_u64(seed, 0ull), 1u, 16u, 320u);
        for (std::int64_t i = 0; i < 245 && rooms < 12u; ++i) {
            const ChunkCoord3D c{i % 7 - 3, i / 49 - 2, i / 7 % 7 - 3};
            const auto plan = st.ensure_plan(c.x, c.y, c.z);
            std::vector<Vec3Mm> fires;
            for (const auto& l : plan->lights)
                if (l.of == runtime::PlaceLight::Fire) {
                    const auto mm = [](std::int64_t chunk, float m) {
                        return chunk * kChunkExtentMm + std::llround(static_cast<double>(m) * 1000.0);
                    };
                    fires.push_back({mm(c.x, l.lx), mm(c.y, l.ly), mm(c.z, l.lz)});
                }
            if (fires.empty()) continue;
            float x = 16.384f, y = 12.4f, z = 16.384f;
            st.teleport_to_chunk(c.x, c.y, c.z, x, y, z, false);
            st.flush_streaming();
            const auto lurker = [&] {
                for (const auto& e : st.snapshot_entities())
                    if (e.active && e.home_chunk == c && e.kind == runtime::InteractiveKind::HostilePredator &&
                        e.subtype == 1u)
                        return e;
                return runtime::WorldInteractiveEntity{};
            };
            if (!lurker().active) continue;
            ++rooms;
            bool seen_here = false;
            std::size_t hidden_here = 0u;
            const auto sources = st.light_sources();
            const auto apart = [](const Vec3Mm& a, const Vec3Mm& b) {
                return std::hypot(static_cast<double>(a.x - b.x), static_cast<double>(a.y - b.y),
                                  static_cast<double>(a.z - b.z));
            };
            // Whether nothing stands between two places. `who` does not stand in its own way.
            const auto free_way = [&](const Vec3Mm& from, const Vec3Mm& to, StableId who) {
                const double whole = apart(from, to);
                for (double way = 0.0; way < whole;) {
                    const double part = way / whole;
                    const auto between = [&](std::int64_t a, std::int64_t b) {
                        return a + std::llround(static_cast<double>(b - a) * part);
                    };
                    const std::int64_t room = st.eval_collision_sdf_mm(
                        {between(from.x, to.x), between(from.y, to.y), between(from.z, to.z)}, nullptr, nullptr, who);
                    if (room <= 60) return false;
                    way += std::clamp(0.5 * static_cast<double>(room), 30.0, 400.0);
                }
                return true;
            };
            for (const Vec3Mm& fire : fires) {
                for (std::int64_t k = 0; k < 516; ++k) {
                    if (k >= 12 && hidden_here >= 4u) break;
                    const std::int64_t ring = (k - 12) / 24;
                    const double away = k < 12 ? 1'400.0 : 1'500.0 + 500.0 * static_cast<double>(ring);
                    const double turn =
                        k < 12 ? 0.5235988 * static_cast<double>(k)
                               : 0.2617994 * static_cast<double>((k - 12) % 24) + 0.11 * static_cast<double>(ring);
                    const Vec3Mm eye{fire.x + std::llround(std::cos(turn) * away), fire.y - 220,
                                     fire.z + std::llround(std::sin(turn) * away)};
                    const Vec3Mm body{eye.x, eye.y - 840, eye.z};
                    if (st.eval_collision_sdf_mm(eye) <= 300 || st.eval_collision_sdf_mm(body) <= 300) continue;
                    const auto e = lurker();
                    const Vec3Mm head{e.pos_mm.x, e.pos_mm.y + e.half_h_mm * 17 / 10, e.pos_mm.z};
                    const double far_mm = apart(eye, head);
                    if (far_mm > 15'000.0 || far_mm < 1'500.0 || !free_way(head, eye, e.id)) continue;
                    if (k >= 12) {
                        if (far_mm < 4'000.0 || free_way(eye, fire, {})) continue;
                        double lux = 0.0;
                        for (const auto& s : sources) {
                            const double m = 0.001 * apart(s.at_mm, body);
                            if (lux < 0.9 && m < static_cast<double>(s.shine.reach_m) && free_way(body, s.at_mm, {}))
                                lux += static_cast<double>(s.shine.candela) / std::max(m * m, 0.01);
                        }
                        if (lux >= 0.9) continue;
                    }
                    runtime::FpsControllerState quiet{};
                    quiet.lantern_lit = false;
                    const auto origin = st.origin_chunk();
                    st.step_living_entities(static_cast<float>(eye.x - origin.x * kChunkExtentMm) * 0.001f,
                                            static_cast<float>(eye.y - origin.y * kChunkExtentMm) * 0.001f,
                                            static_cast<float>(eye.z - origin.z * kChunkExtentMm) * 0.001f, quiet,
                                            0.05f);
                    const auto after = lurker();
                    const bool sees = after.alerted_sight && after.alert_hold_s > 3.19f;
                    const std::int64_t mlx = st.last_perception().player_mlx;
                    if (k < 12 && mlx >= 20'000) {
                        ++(sees ? beside : beside_missed);
                        seen_here = seen_here || sees;
                    } else if (k >= 12 && mlx < 1'000) {
                        ++(sees ? dark_seen : dark);
                        hidden_here += sees ? 0u : 1u;
                    }
                }
            }
            if (seen_here && hidden_here > 0u) ++both;
        }
    }
    const std::string said = "beside a brazier " + std::to_string(beside) + " times seen and " +
                             std::to_string(beside_missed) + " times not, in the dark next to it " +
                             std::to_string(dark_seen) + " times seen and " + std::to_string(dark) +
                             " times not; both in " + std::to_string(both) + " of " + std::to_string(rooms) + " rooms";
    CHECK_MSG(beside >= 10u && beside_missed == 0u && dark >= 10u && dark_seen == 0u && both >= 2u, "5.26: " + said);
    std::cout << "[5.26] " << said << "\n";
}

} // namespace islwe::tests
