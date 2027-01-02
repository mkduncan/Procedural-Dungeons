#include "light_tour.hpp"

#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <fstream>
#include <iostream>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace islwe::game {
namespace {

using Vec3 = std::array<float, 3>;
using runtime::LightSource;
using runtime::RockCells;

constexpr float kChunkM = 32.768f;
constexpr float kBright = 1.05f;      // A vertex with more of a colour shines
constexpr float kThingM = 1.5f;       // So near its light is what shines
constexpr float kMoteM = 0.04f;       // What is smaller is dust in the light of the lamp, and no light comes from it
constexpr float kThingsSeenM = 88.0f; // So far a thing that shines has to be drawn
constexpr float kMarginM = 0.5f;      // The rock is drawn so exactly
constexpr float kRockM = 0.5f;        // So much of it stops a light without doubt
constexpr float kEyeM = 1.65f;
constexpr float kNearM = 20.0f; // So far two pictures from both sides of a border have the same meshes
constexpr int kAcross = RockCells::kAcross, kUp = RockCells::kUp;

[[nodiscard]] double metres(Vec3Mm a, Vec3Mm b) noexcept {
    return std::hypot(static_cast<double>(a.x - b.x), static_cast<double>(a.y - b.y), static_cast<double>(a.z - b.z)) *
           0.001;
}

[[nodiscard]] Vec3 local_m(Vec3Mm p, ChunkCoord3D c) noexcept {
    return {static_cast<float>(p.x - c.x * kChunkExtentMm) * 0.001f,
            static_cast<float>(p.y - c.y * kChunkExtentMm) * 0.001f,
            static_cast<float>(p.z - c.z * kChunkExtentMm) * 0.001f};
}

// The longest stretch of rock on a line between two places, without the last half metre at each end
[[nodiscard]] float rock_between(runtime::InfiniteWorldStreamer& streamer, Vec3Mm a, Vec3Mm b) {
    const double length = metres(a, b);
    float longest = 0.0f, here = 0.0f;
    for (double t = kMarginM; t < length - static_cast<double>(kMarginM); t += 0.1) {
        const double part = t / length;
        const Vec3Mm p{a.x + std::llround(static_cast<double>(b.x - a.x) * part),
                       a.y + std::llround(static_cast<double>(b.y - a.y) * part),
                       a.z + std::llround(static_cast<double>(b.z - a.z) * part)};
        here = streamer.eval_world_sdf_global_mm(p) < 0.0f ? here + 0.1f : 0.0f;
        longest = std::max(longest, here);
    }
    return longest;
}

struct Place {
    Vec3Mm eye{};
    float yaw{0.0f};
};
struct Places {
    std::vector<Place> dark;   // Out of the reach of each light
    std::vector<Place> behind; // Rock is between it and each light in reach, a metre of it to the nearest
    std::vector<Place> lit;
    std::vector<Place> borders; // Exactly on a border to the east
};

[[nodiscard]] float yaw_along(double east, double south) noexcept {
    return static_cast<float>(std::atan2(east, -south));
}

// Looks for them in the rock and at the lights of 5 x 3 x 5 chunks, the nearest first
[[nodiscard]] Places find_places(const world::World& w, ChunkCoord3D middle, std::size_t of_a_kind) {
    runtime::InfiniteWorldStreamer streamer(w, 1u, 32u, 1'200u);
    std::map<ChunkCoord3D, std::vector<LightSource>> lights;
    std::vector<ChunkCoord3D> chunks;
    for (std::int64_t z = -3; z <= 3; ++z)
        for (std::int64_t y = -2; y <= 2; ++y)
            for (std::int64_t x = -3; x <= 3; ++x) {
                const ChunkCoord3D c{middle.x + x, middle.y + y, middle.z + z};
                lights[c] = streamer.planned_lights(c);
                if (std::max(std::llabs(x), std::llabs(z)) <= 2 && std::llabs(y) <= 1) chunks.push_back(c);
            }
    const auto away = [&](ChunkCoord3D c) {
        return std::llabs(c.x - middle.x) + 2 * std::llabs(c.y - middle.y) + std::llabs(c.z - middle.z);
    };
    std::ranges::stable_sort(chunks, {}, away);

    Places places;
    for (const ChunkCoord3D c : chunks) {
        std::vector<LightSource> near;
        for (const auto& [o, of_chunk] : lights)
            if (std::max({std::llabs(o.x - c.x), std::llabs(o.y - c.y), std::llabs(o.z - c.z)}) <= 1)
                near.insert(near.end(), of_chunk.begin(), of_chunk.end());
        const RockCells rock = streamer.rock_cells(c);
        struct Stand {
            Vec3Mm eye{};
            float room_m{0.0f};
        };
        std::vector<Stand> stands;
        for (int z = 1; z < kAcross - 1; ++z)
            for (int x = 1; x < kAcross - 1; ++x)
                for (int y = 1; y + 4 < kUp; ++y) {
                    if (rock.at(x, y - 1, z) >= 0.0f || rock.at(x, y, z) < 0.0f) continue;
                    const float room = rock.at(x, y + 3, z);
                    if (room < 0.7f || rock.at(x, y + 1, z) < 0.3f) continue;
                    if (rock.water_ly_m && (static_cast<float>(y) + 3.0f) * 0.512f < *rock.water_ly_m) continue;
                    stands.push_back({{c.x * kChunkExtentMm + x * 1'024 + 512, c.y * kChunkExtentMm + y * 512 + 1'650,
                                       c.z * kChunkExtentMm + z * 1'024 + 512},
                                      std::min(room, 3.0f)});
                }

        if (places.dark.size() < of_a_kind) {
            std::optional<Stand> best;
            for (const auto& s : stands) {
                const bool reached = std::ranges::any_of(near, [&](const LightSource& l) {
                    return metres(l.at_mm, s.eye) < static_cast<double>(l.shine.reach_m) + 1.0;
                });
                if (!reached && (!best || s.room_m > best->room_m)) best = s;
            }
            if (best) places.dark.push_back({best->eye, 0.0f});
        }

        std::optional<std::pair<float, Place>> behind, lit;
        for (const auto& l : lights.at(c)) {
            for (const auto& s : stands) {
                const double far = metres(l.at_mm, s.eye);
                if (far < 3.0 || far > 0.7 * static_cast<double>(l.shine.reach_m)) continue;
                const float yaw =
                    yaw_along(static_cast<double>(s.eye.x - l.at_mm.x), static_cast<double>(s.eye.z - l.at_mm.z));
                const float thick = rock_between(streamer, l.at_mm, s.eye);
                if (thick <= 0.0f && s.room_m >= 1.5f) {
                    const float off = std::fabs(static_cast<float>(far) - 5.0f);
                    if (!lit || off < lit->first) lit = {off, {s.eye, yaw + std::numbers::pi_v<float>}};
                }
                const float off = std::fabs(thick - 1.0f);
                if (thick < kRockM || off > 1.0f || (behind && off >= behind->first)) continue;
                const bool hidden = std::ranges::all_of(near, [&](const LightSource& o) {
                    return metres(o.at_mm, s.eye) > static_cast<double>(o.shine.reach_m) ||
                           rock_between(streamer, o.at_mm, s.eye) >= kRockM;
                });
                if (hidden) behind = {off, {s.eye, yaw}};
            }
        }
        if (behind && places.behind.size() < of_a_kind) places.behind.push_back(behind->second);
        if (lit && places.lit.size() < of_a_kind) places.lit.push_back(lit->second);

        if (places.borders.size() >= of_a_kind) continue;
        for (int z = 2; z < kAcross - 2; ++z) {
            bool found = false;
            for (int y = 1; y + 4 < kUp && !found; ++y) {
                if (rock.at(kAcross - 1, y - 1, z) >= 0.0f || rock.at(kAcross - 1, y, z) < 0.0f) continue;
                const Vec3Mm eye{(c.x + 1) * kChunkExtentMm, c.y * kChunkExtentMm + y * 512 + 1'650,
                                 c.z * kChunkExtentMm + z * 1'024 + 512};
                if (streamer.eval_world_sdf_global_mm(eye) < 0.7f) continue;
                for (int k = 0; k < 16 && !found; ++k) {
                    const double angle = static_cast<double>(k) * std::numbers::pi / 8.0;
                    double t = 0.0;
                    while (t < 7.0) {
                        const float open = streamer.eval_world_sdf_global_mm(
                            {eye.x + std::llround(std::sin(angle) * t * 1000.0), eye.y,
                             eye.z - std::llround(std::cos(angle) * t * 1000.0)});
                        if (open < 0.02f) break;
                        t += std::max(static_cast<double>(open) * 0.8, 0.05);
                    }
                    if (t < 2.5 || t > 6.0) continue;
                    places.borders.push_back({eye, static_cast<float>(angle)});
                    found = true;
                }
            }
            if (found) break;
        }
    }
    return places;
}

[[nodiscard]] float luminance(const float* rgb) noexcept {
    return 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
}

// What the tone curve of tone.frag makes of it
[[nodiscard]] float on_screen(float light) noexcept {
    return std::clamp(light * (2.51f * light + 0.03f) / (light * (2.43f * light + 0.59f) + 0.14f), 0.0f, 1.0f);
}

class Tour {
public:
    Tour(const LightTour& tour, const world::World& w, render::VulkanRenderer& vk,
         runtime::InfiniteWorldStreamer& streamer, PlayState& st)
        : tour_(tour), world_(w), vk_(vk), streamer_(streamer), st_(st) {}

    [[nodiscard]] Status go();
    [[nodiscard]] bool write_report() const;

private:
    // Points of pictures, by what light can come to them
    struct Points {
        std::int64_t looked_at{0}, lit{0};
        double light{0.0}, most{0.0};
        void add(float l) noexcept {
            ++looked_at;
            lit += l > 0.0f ? 1 : 0;
            light += static_cast<double>(l);
            most = std::max(most, static_cast<double>(l));
        }
    };
    struct Seen {
        render::LinearPicture light, depth;
    };

    void stand(Vec3Mm eye, ChunkCoord3D in);
    [[nodiscard]] std::expected<Seen, Status> look(float yaw, float pitch, bool lamp, const std::string& name);
    void sort_points(const Seen& seen, const std::string& name);
    [[nodiscard]] Status turn_from_the_light(float yaw, const std::string& name);
    void note(const std::string& kind, std::string what) { notes_.push_back(kind + ": " + std::move(what)); }
    void note_share(const std::string& kind, double share, const std::string& name) {
        char what[48];
        std::snprintf(what, sizeof(what), "%.2f %% apart, in ", 100.0 * share);
        note(kind, what + name);
    }

    const LightTour& tour_;
    const world::World& world_;
    render::VulkanRenderer& vk_;
    runtime::InfiniteWorldStreamer& streamer_;
    PlayState& st_;
    render::RenderFrameDesc frame_;
    ThingsThatShine things_;
    Vec3 look_{};
    float time_s_{2.5f};
    bool eye_follows_{false}; // Otherwise the eye is used at once to what it sees, as from place to place
    float eye_time_s_{0.0f};  // Of the last picture of the light
    bool turns_{false};       // From a light to the dark side and back: all lights are there, and no depth is asked

    std::int64_t pictures_{0}, lights_{0}, lights_without_{0};
    std::int64_t dark_places_{0}, places_behind_{0}, lit_places_{0};
    Points out_of_reach_, behind_rock_, in_reach_;
    std::vector<double> borders_, still_; // Each a share of the mean
    struct Turned { // How much of what has light can be made out, and how long the eye takes, into the dark and back
        std::array<double, 2> at_once{}, in_the_end{}, took_s{};
    };
    std::vector<Turned> turned_;
    std::vector<std::string> notes_;
};

void Tour::stand(Vec3Mm eye, ChunkCoord3D in) {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    streamer_.teleport_to_chunk(in.x, in.y, in.z, x, y, z, true);
    const Vec3 at = local_m(eye, in);
    st_.lx = st_.prev_lx = at[0];
    st_.ly = st_.prev_ly = at[1];
    st_.lz = st_.prev_lz = at[2];
    st_.fps_ctrl.eye_height_m = kEyeM;
    streamer_.sync_authoritative_body_from_local(st_.lx, st_.ly, st_.lz, st_.fps_ctrl);
    streamer_.flush_streaming();
}

std::expected<Tour::Seen, Status> Tour::look(float yaw, float pitch, bool lamp, const std::string& name) {
    st_.yaw = yaw;
    st_.pitch = pitch;
    st_.fps_ctrl.lantern_lit = lamp;
    look_ = {std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
    Seen seen;
    // The depth first, without time for the eye: the light is then seen as the picture before it has left the eye.
    for (const bool depth : {true, false}) {
        if (depth && turns_) continue;
        tour_.gather(time_s_, look_, frame_);
        frame_.hud_vertices.clear();
        frame_.capture_screenshot_bmp_path.clear();
        if (depth) {
            frame_.push.key_color_shade[3] = 3.0f;
            frame_.render_shadows = false;
        } else {
            if (tour_.put_light_in) put_light_before_eye(frame_, look_);
            if (!name.empty()) frame_.capture_screenshot_bmp_path = tour_.out_dir / (name + ".bmp");
            const auto found = things_.lights_without(frame_, streamer_);
            lights_ += found.looked_at;
            for (const Vec3& at : found.without) {
                ++lights_without_;
                char what[96];
                std::snprintf(what, sizeof(what), "%.1f, %.1f, %.1f m from the eye, in %s",
                              static_cast<double>(at[0] - frame_.push.camera_pos_mode[0]),
                              static_cast<double>(at[1] - frame_.push.camera_pos_mode[1]),
                              static_cast<double>(at[2] - frame_.push.camera_pos_mode[2]), name.c_str());
                note("light without a thing", what);
            }
        }
        if (!eye_follows_ || turns_)
            frame_.lights_drawn_anew_each_picture = 0u; // At a new place all lights are there at once.
        frame_.eye_time_s = !eye_follows_ ? -1.0f : depth ? eye_time_s_ : time_s_;
        if (!depth) eye_time_s_ = time_s_;
        if (const Status drawn = vk_.render_frame(frame_); !drawn.ok()) return std::unexpected(drawn);
        if (const Status read = vk_.read_linear_light(depth ? seen.depth : seen.light); !read.ok())
            return std::unexpected(read);
    }
    ++pictures_;
    return seen;
}

// By the place of each point in the world and the lights there are: out of reach of all, behind rock from all in
// reach, or with one in sight.
void Tour::sort_points(const Seen& seen, const std::string& name) {
    const ChunkCoord3D origin = streamer_.origin_chunk();
    const auto lights = streamer_.light_sources();
    const Vec3 eye{frame_.push.camera_pos_mode[0], frame_.push.camera_pos_mode[1], frame_.push.camera_pos_mode[2]};
    const Vec3 right{std::cos(st_.yaw), 0.0f, std::sin(st_.yaw)};
    const Vec3 up{right[1] * look_[2] - right[2] * look_[1], right[2] * look_[0] - right[0] * look_[2],
                  right[0] * look_[1] - right[1] * look_[0]};
    const float tan_y =
        std::tan(std::clamp(st_.user_settings.fov_deg, 55.0f, 105.0f) * (std::numbers::pi_v<float> / 360.0f));
    const float tan_x = tan_y * tour_.aspect;
    const std::uint32_t width = seen.light.width, height = seen.light.height;
    Points out, behind;
    for (std::uint32_t y = 0; y < height; y += 2u)
        for (std::uint32_t x = 0; x < width; x += 2u) {
            const std::size_t at = (std::size_t{y} * width + x) * 3u;
            // The view of the depth holds exp(-0.042 * metres) to the power of 2.2.
            const float far = -std::log(std::max(seen.depth.rgb[at], 1.0e-7f)) / (2.2f * 0.042f);
            const float u = (2.0f * (static_cast<float>(x) + 0.5f) / static_cast<float>(width) - 1.0f) * tan_x;
            const float v = (1.0f - 2.0f * (static_cast<float>(y) + 0.5f) / static_cast<float>(height)) * tan_y;
            const float n = far / std::sqrt(1.0f + u * u + v * v);
            Vec3Mm p{};
            const auto axis = [&](std::size_t k) {
                return std::llround(static_cast<double>(eye[k] + (look_[k] + right[k] * u + up[k] * v) * n) * 1000.0);
            };
            p = {origin.x * kChunkExtentMm + axis(0), origin.y * kChunkExtentMm + axis(1),
                 origin.z * kChunkExtentMm + axis(2)};
            const float light = luminance(&seen.light.rgb[at]);
            std::vector<const LightSource*> near;
            for (const auto& l : lights)
                if (metres(l.at_mm, p) < static_cast<double>(l.shine.reach_m + kMarginM)) near.push_back(&l);
            if (near.empty()) {
                out.add(light);
                continue;
            }
            if (x % 16u != 0u || y % 16u != 0u) continue; // To look along each line takes long
            const bool hidden = std::ranges::all_of(
                near, [&](const LightSource* l) { return rock_between(streamer_, l->at_mm, p) >= kRockM; });
            (hidden ? behind : in_reach_).add(light);
        }
    for (auto [all, here] : {std::pair{&out_of_reach_, &out}, std::pair{&behind_rock_, &behind}}) {
        all->looked_at += here->looked_at;
        all->lit += here->lit;
        all->light += here->light;
        all->most = std::max(all->most, here->most);
    }
    char what[160];
    std::snprintf(what, sizeof(what), "%lld of %lld points out of reach are lit, %lld of %lld behind rock, in %s",
                  static_cast<long long>(out.lit), static_cast<long long>(out.looked_at),
                  static_cast<long long>(behind.lit), static_cast<long long>(behind.looked_at), name.c_str());
    note("points", what);
}

// The eye is used to what shines there, turns away from it, and after eight seconds back.
Status Tour::turn_from_the_light(float yaw, const std::string& name) {
    struct Shown {
        double brightness{0.0}, made_out{0.0};
    };
    const auto shown = [&](float at, const std::string& picture) -> std::expected<Shown, Status> {
        const auto seen = look(at, -0.05f, false, picture);
        if (!seen) return std::unexpected(seen.error());
        const float exposure = vk_.telemetry().eye.exposure;
        double sum = 0.0;
        std::int64_t has_light = 0, made_out = 0;
        for (std::size_t k = 0; k < seen->light.rgb.size(); k += 3u) {
            const float* l = &seen->light.rgb[k];
            if (luminance(l) <= 0.0f) continue;
            const Vec3 on{on_screen(l[0] * exposure), on_screen(l[1] * exposure), on_screen(l[2] * exposure)};
            const float y = luminance(on.data());
            sum += static_cast<double>(y);
            ++has_light;
            made_out += y > 0.0018f && y < 0.95f ? 1 : 0; // 6 and 249 of 255
        }
        return Shown{sum, has_light > 0 ? static_cast<double>(made_out) / static_cast<double>(has_light) : 1.0};
    };
    turns_ = true;
    if (const auto used_to_it = shown(yaw, {}); !used_to_it) return used_to_it.error();
    eye_follows_ = true;
    Turned t;
    for (const std::size_t back : {std::size_t{0}, std::size_t{1}}) {
        const int pictures = back == 0u ? 32 : 16;
        const float every_s = back == 0u ? 0.25f : 0.1f;
        std::vector<double> brightness;
        for (int i = 0; i < pictures; ++i) {
            time_s_ += every_s;
            const bool kept = i == 0 || i + 1 == pictures;
            const auto s = shown(back == 0u ? yaw + std::numbers::pi_v<float> : yaw,
                                 kept ? name + (back == 0u ? "-away-" : "-back-") + std::to_string(i) : std::string{});
            if (!s) return s.error();
            brightness.push_back(s->brightness);
            if (i == 0) t.at_once[back] = s->made_out;
            t.in_the_end[back] = s->made_out;
        }
        int used = pictures;
        while (used > 0 &&
               std::fabs(brightness[static_cast<std::size_t>(used - 1)] - brightness.back()) <= 0.1 * brightness.back())
            --used;
        t.took_s[back] = static_cast<double>(every_s) * static_cast<double>(used + 1);
    }
    turns_ = eye_follows_ = false;
    turned_.push_back(t);
    return kStatusOk;
}

Status Tour::go() {
    const Places places = find_places(world_, streamer_.origin_chunk(), tour_.places_of_a_kind);
    const auto chunk_of = [](Vec3Mm p) {
        return ChunkCoord3D{floor_div(p.x, kChunkExtentMm), floor_div(p.y, kChunkExtentMm),
                            floor_div(p.z, kChunkExtentMm)};
    };
    for (const auto& place : places.dark) {
        stand(place.eye, chunk_of(place.eye));
        for (int k = 0; k < 4; ++k) {
            const std::string name = "dark-" + std::to_string(dark_places_) + "-" + std::to_string(k);
            const auto seen = look(static_cast<float>(k) * std::numbers::pi_v<float> / 2.0f, -0.05f, false, name);
            if (!seen) return seen.error();
            sort_points(*seen, name);
        }
        ++dark_places_;
    }
    for (const auto& place : places.behind) {
        stand(place.eye, chunk_of(place.eye));
        const std::string name = "behind-rock-" + std::to_string(places_behind_++);
        const auto seen = look(place.yaw, -0.05f, false, name);
        if (!seen) return seen.error();
        sort_points(*seen, name);
    }
    for (const auto& place : places.lit) {
        stand(place.eye, chunk_of(place.eye));
        const std::string name = "lit-" + std::to_string(lit_places_++);
        double least = std::numeric_limits<double>::max(), most = 0.0;
        for (int i = 0; i < 20; ++i) { // A second
            const auto seen = look(place.yaw, -0.05f, false, i == 0 ? name : std::string{});
            if (!seen) return seen.error();
            if (i == 0) sort_points(*seen, name);
            const float exposure = vk_.telemetry().eye.exposure;
            double sum = 0.0;
            for (std::size_t k = 0; k < seen->light.rgb.size(); k += 3u) {
                const float* l = &seen->light.rgb[k];
                const Vec3 shown{on_screen(l[0] * exposure), on_screen(l[1] * exposure), on_screen(l[2] * exposure)};
                sum += static_cast<double>(luminance(shown.data()));
            }
            least = std::min(least, sum);
            most = std::max(most, sum);
            time_s_ += 0.05f;
            eye_follows_ = true;
        }
        eye_follows_ = false;
        still_.push_back(most > 0.0 ? (most - least) / most : 0.0);
        note_share("brightness of the picture within a second", still_.back(), name);
        if (const Status turned = turn_from_the_light(place.yaw, name); !turned.ok()) return turned;
    }
    for (const auto& place : places.borders) {
        const ChunkCoord3D east = chunk_of(place.eye), west{east.x - 1, east.y, east.z};
        const std::string name = "border-" + std::to_string(borders_.size());
        // Who lives on each side comes when one stands there. After a look from both, both see the same people and
        // things.
        stand(place.eye, west);
        stand(place.eye, east);
        stand(place.eye, west);
        const auto a = look(place.yaw, -0.05f, true, name + "-west");
        if (!a) return a.error();
        stand(place.eye, east);
        const auto b = look(place.yaw, -0.05f, true, name + "-east");
        if (!b) return b.error();
        double sum = 0.0, apart = 0.0;
        const float near = std::exp(-2.2f * 0.042f * kNearM);
        for (std::size_t k = 0; k < a->light.rgb.size(); k += 3u) {
            if (a->depth.rgb[k] < near || b->depth.rgb[k] < near) continue;
            const float one = luminance(&a->light.rgb[k]), other = luminance(&b->light.rgb[k]);
            sum += static_cast<double>(one + other) * 0.5;
            apart += static_cast<double>(std::fabs(one - other));
        }
        borders_.push_back(sum > 0.0 ? apart / sum : 0.0);
        note_share("light from both sides of a border", borders_.back(), name);
    }
    return kStatusOk;
}

bool Tour::write_report() const {
    const auto micro = [](double v) { return JsonValue(static_cast<std::int64_t>(std::llround(v * 1.0e6))); };
    const auto of_points = [&](const Points& p) {
        JsonValue j = JsonValue::object();
        j["points"] = p.looked_at;
        j["lit"] = p.lit;
        j["mean_micro"] = micro(p.looked_at > 0 ? p.light / static_cast<double>(p.looked_at) : 0.0);
        j["most_micro"] = micro(p.most);
        return j;
    };
    const auto of_shares = [&](const std::vector<double>& shares) {
        JsonValue j = JsonValue::object();
        double sum = 0.0;
        for (const double s : shares)
            sum += s;
        j["places"] = static_cast<std::int64_t>(shares.size());
        j["mean_micro"] = micro(shares.empty() ? 0.0 : sum / static_cast<double>(shares.size()));
        j["most_micro"] = micro(shares.empty() ? 0.0 : *std::ranges::max_element(shares));
        return j;
    };
    JsonValue root = JsonValue::object();
    root["version"] = std::string(kEngineVersion);
    root["seed"] = hex_encode(world_.Omega.master_seed);
    root["gpu"] = vk_.telemetry().gpu_name;
    root["tier"] = tour_.tier;
    root["pictures"] = pictures_;
    root["places"]["dark"] = dark_places_;
    root["places"]["behind_rock"] = places_behind_;
    root["places"]["lit"] = lit_places_;
    root["lights"]["in_view"] = lights_;
    root["lights"]["without_a_thing"] = lights_without_;
    root["out_of_reach"] = of_points(out_of_reach_);
    root["behind_rock"] = of_points(behind_rock_);
    root["in_reach"] = of_points(in_reach_);
    root["both_sides_of_a_border"] = of_shares(borders_);
    root["in_a_second"] = of_shares(still_);
    for (const std::size_t back : {std::size_t{0}, std::size_t{1}}) {
        std::vector<double> at_once, in_the_end, took_s;
        double least = 1.0;
        for (const auto& t : turned_) {
            at_once.push_back(t.at_once[back]);
            in_the_end.push_back(t.in_the_end[back]);
            took_s.push_back(t.took_s[back]);
            least = std::min(least, t.in_the_end[back]);
        }
        JsonValue& j = root[back == 0u ? "turned_from_the_light" : "turned_to_the_light"];
        j["made_out_at_once"] = of_shares(at_once);
        j["made_out_in_the_end"] = of_shares(in_the_end);
        j["made_out_in_the_end"]["least_micro"] = micro(least);
        j["took_s"] = of_shares(took_s);
    }
    JsonValue notes = JsonValue::array();
    for (const auto& n : notes_)
        notes.mutable_array().emplace_back(n);
    root["notes"] = std::move(notes);
    std::ofstream out(tour_.out_dir / "light.json", std::ios::binary);
    out << root.to_canonical_json() << "\n";
    return static_cast<bool>(out);
}

} // namespace

ThingsThatShine::Found ThingsThatShine::lights_without(const render::RenderFrameDesc& frame,
                                                       const runtime::InfiniteWorldStreamer& streamer) {
    const auto count = std::min(static_cast<std::size_t>(frame.lights.meta[0]), frame.lights.pos_rad.size());
    Found found;
    std::vector<Vec3>& without = found.without;
    const auto& m = frame.push.mvp;
    const auto& eye = frame.push.camera_pos_mode;
    for (std::size_t i = 0; i < count; ++i) {
        const Vec3 l{frame.lights.pos_rad[i][0], frame.lights.pos_rad[i][1], frame.lights.pos_rad[i][2]};
        const auto clip = [&](std::size_t row) {
            return m[row] * l[0] + m[row + 4u] * l[1] + m[row + 8u] * l[2] + m[row + 12u];
        };
        const float ahead = clip(3u); // Metres
        if (std::hypot(l[0] - eye[0], l[1] - eye[1], l[2] - eye[2]) < kThingsSeenM && ahead > 0.0f &&
            std::fabs(clip(0u)) < ahead && std::fabs(clip(1u)) < ahead)
            without.push_back(l);
    }
    found.looked_at = static_cast<std::int64_t>(without.size());
    const auto shines_at = [&](float x, float y, float z) {
        std::erase_if(without, [&](const Vec3& l) {
            return (l[0] - x) * (l[0] - x) + (l[1] - y) * (l[1] - y) + (l[2] - z) * (l[2] - z) < kThingM * kThingM;
        });
    };
    const auto& corners = frame.world_vertices;
    const auto bright = [](const render::GpuPresentationVertex& v) { return std::max({v.r, v.g, v.b}) > kBright; };
    const auto apart = [](const render::GpuPresentationVertex& p, const render::GpuPresentationVertex& q) {
        return std::hypot(p.x - q.x, p.y - q.y, p.z - q.z);
    };
    for (std::size_t i = 0; i + 2u < frame.world_indices.size(); i += 3u) {
        const auto &a = corners[frame.world_indices[i]], &b = corners[frame.world_indices[i + 1u]],
                   &c = corners[frame.world_indices[i + 2u]];
        if (!bright(a) && !bright(b) && !bright(c)) continue;
        if (std::max({apart(a, b), apart(b, c), apart(c, a)}) < kMoteM) continue;
        for (const auto* v : {&a, &b, &c})
            if (bright(*v)) shines_at(v->x, v->y, v->z);
    }
    const ChunkCoord3D origin = streamer.origin_chunk();
    std::erase_if(of_rock_, [](const auto& b) { return b.second.mesh.expired(); });
    for (const auto& d : frame.static_chunk_draws) {
        if (without.empty()) break;
        const ChunkCoord3D c{origin.x + std::lround(d.offset_m[0] / kChunkM),
                             origin.y + std::lround(d.offset_m[1] / kChunkM),
                             origin.z + std::lround(d.offset_m[2] / kChunkM)};
        const auto mesh = streamer.resident_mesh(c, d.key.lod); // The one that is drawn: a coarser one shows less.
        if (!mesh) continue;
        auto& bright = of_rock_[c];
        if (bright.mesh.lock() != mesh) {
            bright.mesh = mesh;
            bright.at.clear();
            for (const auto& v : mesh->vertices)
                if (std::max({v.r, v.g, v.b}) > kBright) bright.at.push_back({v.x, v.y, v.z});
        }
        for (const Vec3& p : bright.at)
            shines_at(p[0] + d.offset_m[0], p[1] + d.offset_m[1], p[2] + d.offset_m[2]);
    }
    return found;
}

void put_light_before_eye(render::RenderFrameDesc& frame, const Vec3& look) {
    auto& lights = frame.lights;
    const std::size_t i = std::min(static_cast<std::size_t>(lights.meta[0]), lights.pos_rad.size() - 1u);
    const auto& eye = frame.push.camera_pos_mode;
    lights.pos_rad[i] = {eye[0] + look[0] * 3.0f, eye[1] + look[1] * 3.0f, eye[2] + look[2] * 3.0f, 12.0f};
    lights.col_int[i] = {0.2f, 0.9f, 0.8f, 2.0f};
    lights.meta[0] = static_cast<float>(i + 1u); // Where all places are taken, the last light makes room.
}

int run_light_tour(const LightTour& tour, const world::World& w, render::VulkanRenderer& vk,
                   runtime::InfiniteWorldStreamer& streamer, PlayState& st) {
    std::error_code ec;
    std::filesystem::create_directories(tour.out_dir, ec);
    Tour there(tour, w, vk, streamer, st);
    if (const Status went = there.go(); !went.ok()) {
        std::cerr << "[islwe_game] The tour of lights ended: " << (went.message ? went.message : "unknown error")
                  << "\n";
        return 1;
    }
    if (!there.write_report()) {
        std::cerr << "[islwe_game] The report of the tour of lights could not be written\n";
        return 1;
    }
    return 0;
}

} // namespace islwe::game
