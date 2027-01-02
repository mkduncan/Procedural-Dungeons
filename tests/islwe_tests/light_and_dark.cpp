#ifndef ISLWE_HEADLESS_ONLY
// The fixtures S01, S12 and S13 of §16.3 for light: the game's own renderer
// draws them off screen, the light is read before exposure and tone curve, and
// tools/islwe_lightcheck/path_tracer.hpp says what should have arrived.
#include "test_harness.hpp"

#include "../../tools/islwe_lightcheck/path_tracer.hpp"

#include "islwe/render/renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>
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
    double reach_m{18.5};
};

// How much of what a light of one candela sends arrives at this distance, as
// the shader has it. §14.4 asks for lightcheck::arriving instead.
double light_falls(double d, double reach) {
    const double wn = d / reach, sc = std::clamp(1.0 - wn * wn * 0.19, 0.0, 1.0);
    return std::numbers::pi * sc * sc / (1.0 + 5.6 * wn * wn);
}

struct Bench {
    render::VulkanRenderer vk;
    render::LinearPicture picture;
    std::array<float, 4> pattern_origin{};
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

    // The mean of red, green and blue for each pixel
    std::vector<double> draw(const Scene& scene, const Camera& cam, const Lamp& lamp,
                             const std::vector<lightcheck::Light>& lights, bool materials = false, double fov = kFov) {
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
        f.lights.meta = {0.0f, 0.0f, -1000.0f, 0.0f};
        const std::size_t n = std::min(lights.size(), f.lights.pos_rad.size());
        f.lights.meta[0] = static_cast<float>(n);
        for (std::size_t i = 0; i < n; ++i) {
            const auto& l = lights[i];
            f.lights.pos_rad[i] = {static_cast<float>(l.at[0]), static_cast<float>(l.at[1]),
                                   static_cast<float>(l.at[2]), static_cast<float>(l.reach_m)};
            f.lights.col_int[i] = {1.0f, 1.0f, 1.0f, static_cast<float>(l.candela)};
        }
        CHECK(vk.render_frame(f).ok());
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

// Two rooms of 12 x 8 x 5 m in rock with 0.25 m of it between them, and a door
// of 1.2 x 2.2 m (S01)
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

// A rule that does not hold yet says so, and fails on the day it does, so that
// it is turned round then.
void known_red(bool holds, const char* rule) {
    CHECK_MSG(!holds, std::string(rule) + " holds now: make it a rule");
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
        std::printf("[S01] %s: behind the wall %.3f %% of the lit room, %.3f %% of "
                    "what arrives without the wall\n",
                    name, 100.0 * behind / lit_mean, 100.0 * behind / free_way);
        return behind / lit_mean;
    };
    const double lamp_share = share("lamp", lamp, {});
    const double fire_share = share("fire", out, brazier);

    // Through the open door the light falls where a straight line leads to it,
    // and nowhere else.
    const lightcheck::PathTracer door(open.vertices, open.indices);
    const auto wanted = traced_picture(door, dark.eye, dark.at, kFov, kWidth, kHeight, brazier, matte);
    const auto got = less(b.draw(open, dark, out, brazier), b.draw(open, dark, out, {}));
    double in_shade = 0.0, all_wanted = 0.0;
    for (std::size_t i = 0; i < got.size(); ++i) {
        all_wanted += wanted[i];
        if (wanted[i] <= 0.0) in_shade += got[i];
    }
    std::printf("[S01] fire, door open: in the shade %.2f times what falls "
                "through the door\n",
                in_shade / all_wanted);

    known_red(left_over == 0.0, "S01: no light without a source");
    known_red(lamp_share <= 0.01, "S01: at most 1 % of the lamp's light behind a wall");
    known_red(fire_share <= 0.01, "S01: at most 1 % of a fire's light behind a wall");
    known_red(in_shade <= 0.02 * all_wanted, "S01: light stops at the frame of a door");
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
    std::printf("[S12] 128 lights: %.1f %% of the light that should arrive, "
                "pixels off by %.1f %% on average\n",
                100.0 * mean(got) / level, 100.0 * off);
    known_red(off <= 0.05, "S12: 128 lights as the path tracer has them");
}

void falls_with_the_square(Bench& b) {
    CHECK(b.matter({0.5, 1.0, 0.0}));
    const double reach = 18.5;
    for (const bool of_the_lamp : {true, false}) {
        double at_two = 0.0, worst = 0.0;
        for (const double d : {1.0, 2.0, 3.0, 4.0, 5.0, 6.4, 8.0, 12.0}) {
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
        known_red(worst <= 0.03, "S13: inverse square within 3 %");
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
                // Half of the directions by the cosine, half by how the surface
                // mirrors, each weighed by its chance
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
                    lights.push_back(
                        {lightcheck::mul(l, d), 1.0 / (chance * kSamples * light_falls(d, reach)), reach, 0.15});
                    if (lights.size() == 16u) flush();
                }
                flush();
                std::printf("[S13] furnace: %s, roughness %.2f, cosine %.2f: %.1f %% "
                            "returned\n",
                            metallic > 0.5 ? "metal" : "stone", rough, ndotv, 100.0 * returned);
                double& worst = metallic > 0.5 ? worst_metal : worst_other;
                worst = std::max(worst, std::fabs(returned - 1.0));
            }
        }
    }
    known_red(worst_metal <= 0.02, "S13: white metal returns all light within 2 %");
    known_red(worst_other <= 0.02, "S13: white stone returns all light within 2 %");
}

// Every material in every level of detail, with no light anywhere: nothing may
// be seen of them.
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
    known_red(most == 0.0, "S01: no material shines by itself");
}

// A wall of all materials across the border of two parts of the world, drawn from one place with the origin of the
// picture first in the one and then in the other. The second border is the one at which the patterns begin again.
void patterns_go_on(Bench& b) {
    constexpr double kPart = 32.768;
    for (const int border : {1, static_cast<int>(render::kPatternChunks)}) {
        std::array<std::vector<double>, 2> seen;
        for (const int side : {0, 1}) {
            const int origin = border - 1 + side;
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
        std::printf("[Eye] %s: nine tenths of the way after %.2f s\n", into_the_dark ? "into the dark" : "into the light",
                    took_s);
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
    light_behind_a_wall(b);
    many_lights(b);
    falls_with_the_square(b);
    white_furnace(b);
    nothing_shines_by_itself(b);
    patterns_go_on(b);
    the_eye(b);
    CHECK(b.vk.telemetry().validation_errors == 0u);
}

} // namespace islwe::tests
#endif
