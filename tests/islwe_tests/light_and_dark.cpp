#ifndef ISLWE_HEADLESS_ONLY
// The fixtures S01, S12 and S13 of §16.3 for light: the game's own renderer draws them off screen, the light is read
// before exposure and tone curve, and tools/islwe_lightcheck/path_tracer.hpp says what should have arrived.
#include "test_harness.hpp"

#include "../../tools/islwe_lightcheck/path_tracer.hpp"

#include "islwe/render/renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <span>
#include <string>
#include <vector>

namespace islwe::tests {

namespace {

using lightcheck::Vec;

constexpr double kLanternCandela = 800.0 / (4.0 * std::numbers::pi); // 800 lm in all directions (S01)
constexpr std::uint32_t kWidth = 192u, kHeight = 108u;
constexpr double kFov = 1.2;

struct Scene {
    std::vector<render::GpuPresentationVertex> vertices;
    std::vector<std::uint32_t> indices;

    void quad(const Vec& a, const Vec& b, const Vec& c, const Vec& d, float u = 0.0f) {
        const Vec n = lightcheck::unit(lightcheck::cross(lightcheck::sub(b, a), lightcheck::sub(c, a)));
        const auto first = static_cast<std::uint32_t>(vertices.size());
        for (const Vec& p : {a, b, c, d}) {
            render::GpuPresentationVertex v{};
            v.x = static_cast<float>(p[0]);
            v.y = static_cast<float>(p[1]);
            v.z = static_cast<float>(p[2]);
            v.nx = static_cast<float>(n[0]);
            v.ny = static_cast<float>(n[1]);
            v.nz = static_cast<float>(n[2]);
            v.u = u;
            v.v = 1.0f;
            v.r = v.g = v.b = 0.5f;
            vertices.push_back(v);
        }
        for (const std::uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u})
            indices.push_back(first + k);
    }

    void box(const Vec& lo, const Vec& hi) {
        const auto p = [&](int i) {
            return Vec{(i & 1) ? hi[0] : lo[0], (i & 2) ? hi[1] : lo[1], (i & 4) ? hi[2] : lo[2]};
        };
        quad(p(0), p(4), p(6), p(2));
        quad(p(1), p(3), p(7), p(5));
        quad(p(0), p(1), p(5), p(4));
        quad(p(2), p(6), p(7), p(3));
        quad(p(0), p(2), p(3), p(1));
        quad(p(4), p(5), p(7), p(6));
    }
};

struct Camera {
    Vec eye{}, at{};
};

struct Lamp {
    Vec at{};
    double candela{0.0}; // 0: the lamp is out
    double reach_m{24.0};
};

struct Bench {
    render::VulkanRenderer vk;
    render::LinearPicture picture;
    std::array<float, 4> pattern_origin{};
    decltype(render::SceneLightsUbo::water_levels) water_levels = render::SceneLightsUbo{}.water_levels;
    float eye_time_s{-1.0f};
    float brightness_stops{0.0f};

    bool start(std::uint32_t shadow_size) {
        render::RendererInitOptions o{};
        o.width = kWidth;
        o.height = kHeight;
        o.offscreen = true;
        o.enable_validation = true;
        o.shadow_cubemap_size = shadow_size;
        const Status st = vk.init(o);
        CHECK_MSG(st.ok(), std::string("light fixtures: ") + (st.message ? st.message : "init failed"));
        return st.ok();
    }

    bool matter(const lightcheck::Surface& s) {
        const auto byte = [](double v) {
            return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0));
        };
        const std::uint8_t a = byte(std::pow(s.albedo, 1.0 / 2.2));
        const std::array<std::uint8_t, 4> albedo_ao{a, a, a, 255u};
        const std::array<std::uint8_t, 4> normal_rm{128u, 128u, byte(s.roughness), byte(s.metallic)};
        return vk.upload_pbr_textures(1u, 1u, albedo_ao.data(), normal_rm.data()).ok();
    }

    [[nodiscard]] render::RenderFrameDesc frame_of(const Scene& scene, const Camera& cam, const Lamp& lamp,
                                                   const std::vector<lightcheck::Light>& lights, bool materials = false,
                                                   double fov = kFov) const {
        render::RenderFrameDesc f{};
        f.world_vertices = scene.vertices;
        f.world_indices = scene.indices;
        const auto view =
            render::make_look_at(static_cast<float>(cam.eye[0]), static_cast<float>(cam.eye[1]),
                                 static_cast<float>(cam.eye[2]), static_cast<float>(cam.at[0]),
                                 static_cast<float>(cam.at[1]), static_cast<float>(cam.at[2]), 0.0f, 1.0f, 0.0f);
        f.push.mvp = render::mul_mat4(render::make_vulkan_perspective(
                                          static_cast<float>(fov), static_cast<float>(kWidth) / kHeight, 0.05f, 200.0f),
                                      view);
        f.push.camera_pos_mode = {static_cast<float>(cam.eye[0]), static_cast<float>(cam.eye[1]),
                                  static_cast<float>(cam.eye[2]), materials ? 1.0f : 0.0f};
        f.push.light_pos_radius = {static_cast<float>(lamp.at[0]), static_cast<float>(lamp.at[1]),
                                   static_cast<float>(lamp.at[2]), static_cast<float>(lamp.reach_m)};
        const auto c = static_cast<float>(lamp.candela);
        f.push.key_color_shade = {c, c, c, 0.0f};
        f.render_shadows = lamp.candela > 0.0;
        f.max_flicker_frac = 0.0f;
        f.eye_time_s = eye_time_s;
        f.brightness_stops = brightness_stops;
        f.lights.pattern_origin = pattern_origin;
        f.lights.water_levels = water_levels;
        f.lights.meta = {0.0f, 0.0f, -1000.0f, 0.0f};
        const std::size_t n = std::min(lights.size(), f.lights.pos_rad.size());
        f.lights.meta[0] = static_cast<float>(n);
        for (std::size_t i = 0; i < n; ++i) {
            const auto& l = lights[i];
            f.lights.pos_rad[i] = {static_cast<float>(l.at[0]), static_cast<float>(l.at[1]),
                                   static_cast<float>(l.at[2]), static_cast<float>(l.reach_m)};
            f.lights.col_int[i] = {1.0f, 1.0f, 1.0f, static_cast<float>(l.candela)};
        }
        return f;
    }

    // The mean of red, green and blue for each pixel
    std::vector<double> draw(const Scene& scene, const Camera& cam, const Lamp& lamp,
                             const std::vector<lightcheck::Light>& lights, bool materials = false, double fov = kFov) {
        CHECK(vk.render_frame(frame_of(scene, cam, lamp, lights, materials, fov)).ok());
        CHECK(vk.read_linear_light(picture).ok());
        std::vector<double> out(static_cast<std::size_t>(picture.width) * picture.height, 0.0);
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i] =
                (static_cast<double>(picture.rgb[i * 3u]) + picture.rgb[i * 3u + 1u] + picture.rgb[i * 3u + 2u]) / 3.0;
        }
        return out;
    }
};

double mean(const std::vector<double>& p) {
    double s = 0.0;
    for (const double v : p)
        s += v;
    return s / static_cast<double>(std::max<std::size_t>(p.size(), 1u));
}

std::vector<double> less(const std::vector<double>& a, const std::vector<double>& b) {
    std::vector<double> out(a.size());
    for (std::size_t i = 0; i < a.size(); ++i)
        out[i] = a[i] - b[i];
    return out;
}

double middle(const std::vector<double>& p) {
    double s = 0.0;
    for (std::uint32_t y = kHeight / 2u - 2u; y < kHeight / 2u + 2u; ++y) {
        for (std::uint32_t x = kWidth / 2u - 2u; x < kWidth / 2u + 2u; ++x)
            s += p[static_cast<std::size_t>(y) * kWidth + x];
    }
    return s / 16.0;
}

// Two rooms of 12 x 8 x 5 m in rock with 0.25 m of it between them, and a door of 1.2 x 2.2 m (S01)
enum class Between : std::uint8_t { Wall, OpenDoor, Nothing };

Scene two_rooms(Between between) {
    Scene s;
    const double x = 12.125, z = 4.0, y = 5.0, t = 0.5;
    s.box({-x - t, -t, -z - t}, {x + t, 0.0, z + t});
    s.box({-x - t, y, -z - t}, {x + t, y + t, z + t});
    s.box({-x - t, 0.0, -z - t}, {x + t, y, -z});
    s.box({-x - t, 0.0, z}, {x + t, y, z + t});
    s.box({-x - t, 0.0, -z}, {-x, y, z});
    s.box({x, 0.0, -z}, {x + t, y, z});
    if (between == Between::Nothing) return s;
    s.box({-0.125, 0.0, -z}, {0.125, y, -0.6});
    s.box({-0.125, 0.0, 0.6}, {0.125, y, z});
    s.box({-0.125, 2.2, -0.6}, {0.125, y, 0.6});
    if (between == Between::Wall) s.box({-0.125, 0.0, -0.6}, {0.125, 2.2, 0.6});
    return s;
}

void light_behind_a_wall(Bench& b) {
    const lightcheck::Surface matte{0.5, 1.0, 0.0};
    CHECK(b.matter(matte));
    const Vec light{-5.0, 2.5, 0.5};
    const Camera lit{{-11.5, 1.6, 3.4}, {-2.0, 1.6, -1.0}}, dark{{11.5, 1.6, 3.4}, {1.0, 1.6, -1.0}};
    const Scene wall = two_rooms(Between::Wall), open = two_rooms(Between::OpenDoor), one = two_rooms(Between::Nothing);
    const double reach = 24.0;
    const std::vector<lightcheck::Light> brazier{{light, kLanternCandela, reach, 0.15}};
    const Lamp out{light, 0.0, reach}, lamp{light, kLanternCandela, reach};

    const auto nothing = b.draw(wall, dark, out, {});
    const double left_over = *std::max_element(nothing.begin(), nothing.end());
    std::printf("[S01] lights out: brightest pixel %.6f\n", left_over);

    const lightcheck::PathTracer tracer(wall.vertices, wall.indices);
    const auto truth = traced_picture(tracer, dark.eye, dark.at, kFov, 48u, 27u, brazier, matte, 4, 4);
    CHECK_MSG(mean(truth) == 0.0, "the path tracer finds light behind the wall");

    const auto share = [&](const char* name, const Lamp& l, const std::vector<lightcheck::Light>& w) {
        const double lit_mean = mean(less(b.draw(wall, lit, l, w), b.draw(wall, lit, out, {})));
        const double behind = mean(less(b.draw(wall, dark, l, w), nothing));
        const double free_way = mean(less(b.draw(one, dark, l, w), b.draw(one, dark, out, {})));
        std::printf("[S01] %s: behind the wall %.3f %% of the lit room, %.3f %% of what arrives without the wall\n",
                    name, 100.0 * behind / lit_mean, 100.0 * behind / free_way);
        return behind / lit_mean;
    };
    const double lamp_share = share("lamp", lamp, {});
    const double fire_share = share("fire", out, brazier);

    // Through the open door the light falls where a straight line leads to it, and nowhere else.
    const lightcheck::PathTracer door(open.vertices, open.indices);
    const auto wanted = traced_picture(door, dark.eye, dark.at, kFov, kWidth, kHeight, brazier, matte);
    const auto got = less(b.draw(open, dark, out, brazier), b.draw(open, dark, out, {}));
    double in_shade = 0.0, all_wanted = 0.0;
    for (std::size_t i = 0; i < got.size(); ++i) {
        all_wanted += wanted[i];
        if (wanted[i] <= 0.0) in_shade += got[i];
    }
    std::printf("[S01] fire, door open: in the shade %.2f times what falls through the door\n", in_shade / all_wanted);

    CHECK_MSG(left_over == 0.0, "S01: no light without a source");
    CHECK_MSG(lamp_share <= 0.01, "S01: at most 1 % of the lamp's light behind a wall");
    CHECK_MSG(fire_share <= 0.01, "S01: at most 1 % of a fire's light behind a wall");
    CHECK_MSG(in_shade <= 0.02 * all_wanted, "S01: light stops at the frame of a door");
}

// The floor behind a pillar gets nothing of a fire on its other side, and the floor beside it all.
void behind_a_pillar(Bench& b) {
    const lightcheck::Surface matte{0.5, 1.0, 0.0};
    CHECK(b.matter(matte));
    Scene s;
    s.box({-10.0, -0.5, -10.0}, {10.0, 0.0, 10.0});
    s.box({-0.4, 0.0, -0.4}, {0.4, 4.0, 0.4});
    const std::vector<lightcheck::Light> fire{{{-2.0, 1.2, 0.0}, 80.0, 24.0, 0.15}};
    const Camera from_above{{2.5, 9.0, 0.05}, {2.5, 0.0, 0.0}};
    const auto got = b.draw(s, from_above, {{}, 0.0}, fire);
    const lightcheck::PathTracer tracer(s.vertices, s.indices);
    const auto wanted = traced_picture(tracer, from_above.eye, from_above.at, kFov, kWidth, kHeight, fire, matte);
    double in_shade = 0.0, all = 0.0, off = 0.0;
    std::size_t shaded = 0;
    for (std::size_t i = 0; i < got.size(); ++i) {
        all += wanted[i];
        off += std::fabs(got[i] - wanted[i]);
        if (wanted[i] > 0.0) continue;
        in_shade += got[i];
        ++shaded;
    }
    std::printf("[S01] fire and pillar: %zu pixels in the shade with %.3f %% of the light, pixels off by %.1f %%\n",
                shaded, 100.0 * in_shade / all, 100.0 * off / all);
    CHECK(shaded > 300u);
    CHECK_MSG(in_shade <= 0.005 * all, "S01: a pillar throws its shadow");
    CHECK_MSG(off <= 0.05 * all, "S01: the light of a fire as the path tracer has it");
}

// Two rooms as a game has them: meshes that stay on the card. The fire burns in one, and somebody digs through the
// wall.
void through_a_dug_hole(Bench& b) {
    CHECK(b.matter({0.5, 1.0, 0.0}));
    const render::RenderChunkMeshKey key{0, 0, 0, 0, 0, 0, 0u};
    const Scene wall = two_rooms(Between::Wall), open = two_rooms(Between::OpenDoor);
    CHECK(b.vk.upload_chunk_mesh(key, 1u, wall.vertices, wall.indices).ok());
    const Camera dark{{11.5, 1.6, 3.4}, {1.0, 1.0, -1.0}};
    render::RenderFrameDesc f = b.frame_of(Scene{}, dark, {{-5.0, 2.5, 0.5}, 0.0}, {});
    f.static_chunk_draws.push_back({key, {0.0f, 0.0f, 0.0f}});
    f.static_shadow_chunk_draws = f.static_chunk_draws;
    f.lights_drawn_anew_each_picture = 1u;
    constexpr std::size_t kFires = 12u;
    f.lights.meta[0] = static_cast<float>(kFires);
    for (std::size_t i = 0; i < kFires; ++i) {
        f.lights.pos_rad[i] = {-11.0f + 0.9f * static_cast<float>(i), 1.2f, (i % 2u) ? 2.5f : -0.2f, 24.0f};
        f.lights.col_int[i] = {1.0f, 1.0f, 1.0f, 80.0f};
        f.light_ids[i] = 1000u + i;
    }
    const auto light = [&] {
        CHECK(b.vk.render_frame(f).ok());
        CHECK(b.vk.read_linear_light(b.picture).ok());
        double sum = 0.0;
        for (const float v : b.picture.rgb)
            sum += static_cast<double>(v);
        return sum;
    };
    double before = 0.0;
    for (int i = 0; i < 20; ++i)
        before = std::max(before, light());
    CHECK_MSG(before == 0.0, "no light comes through the wall, also while the rock around it is not drawn yet");
    CHECK(b.vk.telemetry().last_lights_waiting == 0u && b.vk.telemetry().last_lights_drawn_anew == 0u);
    CHECK(b.vk.telemetry().last_lights_in_picture == kFires && b.vk.telemetry().last_shadow_meshes == 0u);

    CHECK(b.vk.upload_chunk_mesh(key, 2u, open.vertices, open.indices).ok());
    int first = -1;
    std::vector<double> after;
    for (int i = 0; i < 30; ++i) {
        after.push_back(light());
        if (after.back() > 0.0 && first < 0) first = i;
        CHECK(b.vk.telemetry().last_lights_drawn_anew <= 1u);
    }
    const double through = light();
    CHECK(b.vk.telemetry().last_lights_waiting == 0u && b.vk.telemetry().last_lights_drawn_anew == 0u);
    for (auto& id : f.light_ids) // For other lights everything is drawn from the start.
        id += 100000u;
    f.lights_drawn_anew_each_picture = 0u;
    const double as_new = light();
    const auto whole = std::ranges::find_if(after, [&](double v) { return v >= 0.99 * as_new; }) - after.begin();
    std::printf(
        "[S01] dug through: the first light after %d pictures, all of it after %d, %.4f of what there should be "
        "after 30\n",
        first, static_cast<int>(whole), through / as_new);
    // Half a second of thirty pictures, with the time that the new mesh of the rock takes
    CHECK(first >= 0 && whole <= 12 && as_new > 0.0 && std::fabs(through / as_new - 1.0) < 1e-4);

    // The lamp: when nothing moves, the rock around it is not drawn again, and the picture is the same.
    f.lights.meta[0] = 0.0f;
    f.push.light_pos_radius = {-5.0f, 2.5f, 0.5f, 24.0f};
    f.push.key_color_shade = {15.0f, 15.0f, 15.0f, 0.0f};
    f.render_shadows = true;
    const double at_first = light();
    CHECK(b.vk.telemetry().last_shadow_meshes >= 1u);
    for (int i = 0; i < 3; ++i)
        CHECK(std::fabs(light() / at_first - 1.0) < 1e-4);
    CHECK(at_first > 0.0 && b.vk.telemetry().last_shadow_meshes == 0u);

    // While it moves, only the sides are drawn that look at something in the picture. All the way round and up and
    // down, that is the picture with all of them.
    std::uint32_t sides = 0u, looks = 0u;
    float most = 0.0f;
    for (int turn = 0; turn < 36; ++turn) {
        const int row = turn / 12 - 1;
        const double yaw = 0.5235988 * turn + 0.1, pitch = 0.45 * row;
        const Camera hand{
            {-4.0, 1.6, 1.0},
            {-4.0 + std::cos(yaw) * std::cos(pitch), 1.6 + std::sin(pitch), 1.0 + std::sin(yaw) * std::cos(pitch)}};
        render::RenderFrameDesc g = b.frame_of(
            Scene{}, hand, {{-4.0 - 0.3 * std::sin(yaw), 1.4, 1.0 + 0.3 * std::cos(yaw)}, kLanternCandela}, {});
        g.static_chunk_draws = f.static_chunk_draws;
        g.static_shadow_chunk_draws = f.static_shadow_chunk_draws;
        CHECK(b.vk.render_frame(g).ok() && b.vk.read_linear_light(b.picture).ok());
        sides += b.vk.telemetry().last_shadow_meshes; // One mesh to a side
        ++looks;
        const std::vector<float> some = b.picture.rgb;
        for (int i = 0; i < 2; ++i) // Now the lamp stands, and all sides of the rock are there.
            CHECK(b.vk.render_frame(g).ok() && b.vk.read_linear_light(b.picture).ok());
        for (std::size_t i = 0; i < some.size(); ++i)
            most = std::max(most, std::fabs(some[i] - b.picture.rgb[i]));
    }
    std::printf("[S01] the lamp in the hand: %.1f of 6 sides to a picture, pixels off by %g at most\n",
                static_cast<double>(sides) / looks, static_cast<double>(most));
    CHECK(sides >= 2u * looks && sides <= 5u * looks && most == 0.0f);
    b.vk.evict_chunk_mesh(key);
}

// The book about the sides: who has them, and whose turn it is.
void sides_in_turn() {
    render::LightSlots book;
    std::vector<render::LightAsks> lights(100);
    for (std::size_t i = 0; i < lights.size(); ++i) {
        lights[i].id = 7u + i;
        lights[i].at_m = {static_cast<float>(i), 0.0f, 0.0f};
        lights[i].reach_m = 20.0f;
        lights[i].surroundings = 1u;
        lights[i].in_view = i < 40u;
    }
    const std::array<std::int64_t, 3> here{5, -3, 2};
    const std::array<float, 3> eye{};
    std::vector<std::size_t> order;
    for (int picture = 0; picture < 100; ++picture) {
        const auto now = book.ask(lights, here, eye, 1u);
        CHECK(now.size() == 1u);
        for (std::size_t i = 0; i < lights.size(); ++i)
            if (book.slot_of(i) == now[0]) order.push_back(i);
    }
    CHECK(order.size() == 100u && order.front() == 0u && order[39] < 40u && order[40] >= 40u);
    // What had to wait comes up in ten pictures. What was drawn before it came into view is there at once.
    CHECK(book.slot(book.slot_of(0)).share == 1.0f && book.slot(book.slot_of(70)).share == 1.0f);
    render::LightSlots other;
    for (int picture = 1; picture <= 12; ++picture) {
        (void)other.ask(std::span(lights).first(1), here, eye, 1u);
        CHECK(std::fabs(other.slot(other.slot_of(0)).share - std::min(0.1f * static_cast<float>(picture), 1.0f)) <
              1e-4f);
    }
    CHECK(book.ask(lights, here, eye, 1u).empty() && book.waiting() == 0u);
    // Somebody digs beside two of them, one of them moves a hand's breadth, and the origin goes one chunk on.
    lights[3].surroundings = lights[70].surroundings = 2u;
    lights[9].at_m[1] = 0.10f;
    lights[10].at_m[1] = 0.05f;
    const std::array<std::int64_t, 3> there{6, -3, 2};
    for (auto& l : lights)
        l.at_m[0] -= render::kPictureChunkM;
    const auto all = book.ask(lights, there, eye, 8u);
    CHECK(all.size() == 3u);
    for (const std::size_t i : {3u, 9u, 70u})
        CHECK(std::find(all.begin(), all.end(), book.slot_of(i)) != all.end());
    // More lights than there are places: those that nobody asks for make room.
    for (auto& l : lights)
        l.id += 1000u;
    for (int picture = 0; picture < 100; ++picture)
        (void)book.ask(lights, there, eye, 4u);
    for (std::size_t i = 0; i < lights.size(); ++i)
        CHECK(book.slot_of(i) < render::kMaxSceneLights && book.slot(book.slot_of(i)).id == lights[i].id);
    // With no limit everything that is in view is drawn at once, and the rest when it comes into view.
    book.forget();
    CHECK(book.ask(lights, there, eye, 0u).size() == 40u);
}

void many_lights(Bench& b) {
    const lightcheck::Surface matte{0.5, 1.0, 0.0};
    CHECK(b.matter(matte));
    Scene hall;
    hall.box({-26.0, -0.5, -18.0}, {26.0, 0.0, 18.0});
    hall.box({-26.0, 5.0, -18.0}, {26.0, 5.5, 18.0});
    hall.box({-26.0, 0.0, -18.5}, {26.0, 5.0, -18.0});
    hall.box({-26.0, 0.0, 18.0}, {26.0, 5.0, 18.5});
    hall.box({-26.5, 0.0, -18.0}, {-26.0, 5.0, 18.0});
    hall.box({26.0, 0.0, -18.0}, {26.5, 5.0, 18.0});
    for (int i = -2; i <= 2; ++i) {
        for (int k = -1; k <= 1; ++k)
            hall.box({i * 9.0 - 0.6, 0.0, k * 9.0 - 0.6}, {i * 9.0 + 0.6, 5.0, k * 9.0 + 0.6});
    }
    std::vector<lightcheck::Light> lights;
    for (int i = 0; i < 128; ++i) {
        const int across = i % 16, down = i / 16;
        const double x = -24.0 + 48.0 * across / 15.0, z = -16.0 + 32.0 * down / 7.0;
        lights.push_back({{x, 1.2 + 0.3 * (i % 5), z}, 12.0, 7.0, 0.15});
    }
    const Camera cam{{-25.0, 1.7, 17.0}, {0.0, 1.5, 0.0}};
    const Lamp out{{0.0, 1.0, 0.0}, 0.0, 10.0};
    const auto got = less(b.draw(hall, cam, out, lights), b.draw(hall, cam, out, {}));
    const lightcheck::PathTracer tracer(hall.vertices, hall.indices);
    const auto wanted = traced_picture(tracer, cam.eye, cam.at, kFov, kWidth, kHeight, lights, matte);
    const double level = mean(wanted);
    double off = 0.0;
    for (std::size_t i = 0; i < got.size(); ++i)
        off += std::fabs(got[i] - wanted[i]);
    off /= static_cast<double>(got.size()) * level;
    std::printf("[S12] 128 lights: %.1f %% of the light that should arrive, pixels off by %.1f %% on average\n",
                100.0 * mean(got) / level, 100.0 * off);
    CHECK_MSG(off <= 0.05, "S12: 128 lights as the path tracer has them");
}

void falls_with_the_square(Bench& b) {
    CHECK(b.matter({0.5, 1.0, 0.0}));
    const double reach = 24.0;
    for (const bool of_the_lamp : {true, false}) {
        double at_two = 0.0, worst = 0.0;
        for (const double d : {1.0, 2.0, 3.0, 4.0, 5.0, 6.4, 8.4, 12.0}) {
            Scene wall;
            wall.quad({-40.0, -40.0, -d}, {40.0, -40.0, -d}, {40.0, 40.0, -d}, {-40.0, 40.0, -d});
            const Camera cam{{0.3 * d, 0.0, 0.0}, {0.0, 0.0, -d}};
            const Lamp lamp{{0.0, 0.0, 0.0}, of_the_lamp ? 50.0 : 0.0, reach}, out{{0.0, 0.0, 0.0}, 0.0, reach};
            std::vector<lightcheck::Light> lights;
            if (!of_the_lamp) lights.push_back({{0.0, 0.0, 0.0}, 50.0, reach, 0.15});
            const double lit =
                middle(b.draw(wall, cam, lamp, lights, false, 0.2)) - middle(b.draw(wall, cam, out, {}, false, 0.2));
            if (d == 2.0) at_two = lit;
            if (d < 2.0) continue;
            const double off = lit * d * d / (at_two * 4.0);
            if (d <= 0.35 * reach) worst = std::max(worst, std::fabs(off - 1.0));
            std::printf("[S13] %s at %.1f m: %.2f times the light of an inverse square\n",
                        of_the_lamp ? "lamp" : "fire", d, off);
        }
        CHECK_MSG(worst <= 0.03, "S13: inverse square within 3 %");
    }
}

void white_furnace(Bench& b) {
    Scene plate;
    plate.quad({-5.0, 0.0, 5.0}, {5.0, 0.0, 5.0}, {5.0, 0.0, -5.0}, {-5.0, 0.0, -5.0});
    constexpr int kSamples = 1024;
    double worst_metal = 0.0, worst_other = 0.0;
    for (const double metallic : {1.0, 0.0}) {
        for (const int rough_byte : {51, 128, 204, 255}) {
            const double rough = rough_byte / 255.0;
            CHECK(b.matter({1.0, rough, metallic}));
            for (const double ndotv : {0.2, 0.5, 0.95}) {
                const Vec v{std::sqrt(1.0 - ndotv * ndotv), ndotv, 0.0};
                const Camera cam{lightcheck::mul(v, 4.0), {0.0, 0.0, 0.0}};
                const Lamp out{{0.0, 5.0, 0.0}, 0.0, 10.0};
                const double dark = middle(b.draw(plate, cam, out, {}, false, 0.01));
                const double a2 = std::pow(rough, 4.0);
                double returned = 0.0;
                std::vector<lightcheck::Light> lights;
                const auto flush = [&] {
                    if (lights.empty()) return;
                    returned += middle(b.draw(plate, cam, out, lights, false, 0.01)) - dark;
                    lights.clear();
                };
                // Half of the directions by the cosine, half by how the surface mirrors, each weighed by its chance
                for (int i = 0; i < kSamples; ++i) {
                    const int pair = i / 2;
                    const double u1 = (pair + 0.5) / (0.5 * kSamples),
                                 phi = 2.0 * std::numbers::pi * std::fmod(0.5 + i * 0.6180339887498949, 1.0);
                    const bool mirrored = (i % 2) != 0;
                    const double ct = mirrored ? std::sqrt((1.0 - u1) / (1.0 + (a2 - 1.0) * u1)) : std::sqrt(1.0 - u1);
                    const double st = std::sqrt(std::max(0.0, 1.0 - ct * ct));
                    Vec l{st * std::cos(phi), ct, st * std::sin(phi)};
                    if (mirrored) l = lightcheck::sub(lightcheck::mul(l, 2.0 * lightcheck::dot(v, l)), v);
                    if (l[1] <= 1e-3) continue;
                    const Vec h = lightcheck::unit(lightcheck::add(v, l));
                    const double chance = 0.5 * l[1] / std::numbers::pi +
                                          0.5 * lightcheck::ggx_d(h[1], a2) * h[1] / (4.0 * lightcheck::dot(v, h));
                    const double d = 10.0, reach = 1000.0;
                    lights.push_back({lightcheck::mul(l, d),
                                      1.0 / (chance * kSamples * lightcheck::arriving({{}, 1.0, reach}, d)), reach,
                                      0.15});
                    if (lights.size() == render::kMaxSceneLights) flush();
                }
                flush();
                std::printf("[S13] furnace: %s, roughness %.2f, cosine %.2f: %.1f %% returned\n",
                            metallic > 0.5 ? "metal" : "stone", rough, ndotv, 100.0 * returned);
                double& worst = metallic > 0.5 ? worst_metal : worst_other;
                worst = std::max(worst, std::fabs(returned - 1.0));
            }
        }
    }
    CHECK_MSG(worst_metal <= 0.02, "S13: white metal returns all light within 2 %");
    CHECK_MSG(worst_other <= 0.02, "S13: white stone returns all light within 2 %");
}

// Every material in every level of detail, with no light anywhere: nothing may be seen of them.
void nothing_shines_by_itself(Bench& b) {
    Scene samples;
    for (int lod = 0; lod < 3; ++lod) {
        for (int mat = 0; mat <= 12; ++mat) {
            const double x = -6.5 + mat, y = lod;
            samples.quad({x, y, 0.0}, {x + 0.9, y, 0.0}, {x + 0.9, y + 0.9, 0.0}, {x, y + 0.9, 0.0},
                         static_cast<float>(100 + mat + 20 * lod));
        }
    }
    const Camera cam{{0.0, 1.5, 6.5}, {0.0, 1.5, 0.0}};
    (void)b.draw(samples, cam, {{0.0, 1.5, 3.0}, 0.0, 18.5}, {}, true);
    std::array<double, 13> brightest{};
    double most = 0.0;
    for (std::size_t i = 0; i < b.picture.rgb.size(); ++i) {
        const double x = (static_cast<double>(i / 3u % b.picture.width) + 0.5) / b.picture.width * 2.0 - 1.0;
        const double at = x * std::tan(kFov * 0.5) * kWidth / kHeight * 6.5 + 6.5;
        const double v = std::fabs(static_cast<double>(b.picture.rgb[i]));
        most = std::max(most, v);
        if (at >= 0.0 && at < 13.0) {
            auto& m = brightest[static_cast<std::size_t>(at)];
            m = std::max(m, v);
        }
    }
    std::printf("[S01] no light at all, brightest pixel of each material:");
    for (const double v : brightest)
        std::printf(" %.4f", v);
    std::printf("\n");
    CHECK_MSG(most == 0.0, "S01: no material shines by itself");
}

// A wall of all materials across the border of two parts of the world, drawn from one place with the origin of the
// picture first in the one and then in the other. The second border is the one at which the patterns begin again.
void patterns_go_on(Bench& b) {
    constexpr double kPart = 32.768;
    for (const int border : {1, static_cast<int>(render::kPatternChunks)}) {
        std::array<std::vector<double>, 2> seen;
        for (const int side : {0, 1}) {
            const int origin = border - 1 + side;
            b.water_levels = render::SceneLightsUbo{}.water_levels; // On the one side there is water.
            b.water_levels[3][side == 0 ? 2u : 1u] = 5.4f;
            const double x0 = side == 0 ? kPart : 0.0;
            Scene samples;
            for (int lod = 0; lod < 3; ++lod) {
                for (int mat = 0; mat <= 12; ++mat) {
                    const double x = x0 - 2.0 + 0.3 * mat, y = 5.0 + lod;
                    samples.quad({x, y, 7.0}, {x + 0.3, y, 7.0}, {x + 0.3, y + 1.0, 7.0}, {x, y + 1.0, 7.0},
                                 static_cast<float>(100 + mat + 20 * lod));
                }
            }
            b.pattern_origin = {static_cast<float>((origin % static_cast<int>(render::kPatternChunks)) * kPart), 0.0f,
                                0.0f, 0.0f};
            const Camera cam{{x0, 6.5, 10.0}, {x0, 6.5, 7.0}};
            seen[static_cast<std::size_t>(side)] = b.draw(samples, cam, {{x0 + 1.0, 7.0, 9.5}, 15.0, 18.5}, {}, true);
        }
        b.pattern_origin = {};
        b.water_levels = render::SceneLightsUbo{}.water_levels;
        double off = 0.0;
        for (std::size_t i = 0; i < seen[0].size(); ++i)
            off += std::fabs(seen[0][i] - seen[1][i]);
        off /= static_cast<double>(seen[0].size()) * mean(seen[0]);
        std::printf("[S13] one wall from both sides of border %d: %.3f %% apart\n", border, 100.0 * off);
        CHECK_MSG(off <= 0.005, "a wall looks different from the two sides of a border: " + std::to_string(off));
    }
}

// The eye gets used to the light within a second and to the dark within seconds, never goes past it, and shows nothing
// where there is no light.
void the_eye(Bench& b) {
    CHECK(b.matter({0.5, 1.0, 0.0}));
    const Scene room = two_rooms(Between::Wall);
    const Camera cam{{-11.5, 1.6, 3.4}, {-2.0, 1.6, -1.0}};
    const auto look = [&](double candela) {
        (void)b.draw(room, cam, {{-5.0, 2.5, 0.5}, candela, 24.0}, {});
        return std::log2(static_cast<double>(b.vk.telemetry().eye.exposure));
    };
    const double in_light = look(60.0), in_dark = look(0.6);
    std::printf("[Eye] exposure in the light %.3f, in the dark %.3f\n", std::exp2(in_light), std::exp2(in_dark));
    CHECK(in_dark > in_light + 2.0);
    for (const float stops : {2.0f, -2.0f, 5.0f}) { // More than two stops is two stops
        b.brightness_stops = stops;
        CHECK(std::fabs(look(60.0) - in_light - std::clamp(stops, -2.0f, 2.0f)) < 0.001);
    }
    b.brightness_stops = 0.0f;
    for (const bool into_the_dark : {true, false}) {
        const double from = into_the_dark ? in_light : in_dark, to = into_the_dark ? in_dark : in_light;
        b.eye_time_s = -1.0f;
        (void)look(into_the_dark ? 60.0 : 0.6);
        double way = 0.0, took_s = 0.0;
        bool steady = true;
        for (int i = 1; i <= 600 && way < 0.9; ++i) {
            b.eye_time_s = static_cast<float>(i) / 60.0f;
            const double now = (look(into_the_dark ? 0.6 : 60.0) - from) / (to - from);
            steady = steady && now >= way - 1e-4 && now <= 1.0 + 1e-4;
            way = now;
            took_s = b.eye_time_s;
        }
        std::printf("[Eye] %s: nine tenths of the way after %.2f s\n",
                    into_the_dark ? "into the dark" : "into the light", took_s);
        CHECK(steady && way >= 0.9);
        CHECK(into_the_dark ? (took_s >= 2.5 && took_s <= 6.0) : (took_s >= 0.3 && took_s <= 1.5));
    }
    b.eye_time_s = -1.0f;
    b.brightness_stops = render::kBrightnessStops;
    (void)b.draw(Scene{}, cam, {{0.0, 0.0, 0.0}, 0.0, 24.0}, {});
    CHECK(std::all_of(b.picture.rgb.begin(), b.picture.rgb.end(), [](float v) { return v == 0.0f; }));
    CHECK(b.vk.telemetry().eye.lit_share == 0.0f);
    b.brightness_stops = 0.0f;
}

} // namespace

void light_and_dark() {
    Bench b;
    if (!b.start(512u)) return;
    for (const std::uint32_t size : {512u, 256u}) { // As on High, and as on Low
        CHECK(b.vk.reconfigure_shadow_cubemap(size).ok());
        std::printf("[S01] shadows of %u:\n", size);
        light_behind_a_wall(b);
        behind_a_pillar(b);
        through_a_dug_hole(b);
    }
    sides_in_turn();
    many_lights(b);
    falls_with_the_square(b);
    white_furnace(b);
    nothing_shines_by_itself(b);
    patterns_go_on(b);
    the_eye(b);
    CHECK(b.vk.set_render_scale(192u).ok());
    CHECK(!b.vk.read_linear_light(b.picture).ok()); // The new target holds no picture yet
    CHECK(b.vk.telemetry().validation_errors == 0u);
}

} // namespace islwe::tests
#endif
