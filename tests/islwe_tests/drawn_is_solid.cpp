#include "test_harness.hpp"

#include "infinite_world_internal.hpp"

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace islwe::tests {

namespace {

using runtime::ChunkArchetype;
using runtime::ChunkPlan;
using runtime::InfiniteWorldStreamer;
using Vertices = std::vector<render::GpuPresentationVertex>;

using Point = std::array<float, 3>; // Metres in the chunk

// One closed body among the triangles that stand in a room and are not its rock
struct DrawnPart {
    Point low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
    int material{0}; // As the shader knows it: 1 stone, 2 wood, 3 iron, 6 glowing things, 7 water
    bool turns{false};
    std::vector<std::array<Point, 3>> triangles;
};

std::int64_t mm(float m) {
    return std::llround(static_cast<double>(m) * 1000.0);
}

std::vector<DrawnPart> parts_of(const Vertices& vertices, const std::vector<std::uint32_t>& indices,
                                std::size_t first_vertex) {
    std::vector<std::uint32_t> group(vertices.size());
    std::iota(group.begin(), group.end(), 0u);
    const auto root = [&](std::uint32_t v) {
        while (group[v] != v)
            v = group[v] = group[group[v]];
        return v;
    };
    std::map<std::tuple<std::int64_t, std::int64_t, std::int64_t>, std::uint32_t> at;
    for (auto v = static_cast<std::uint32_t>(first_vertex); v < vertices.size(); ++v) {
        const auto [known, fresh] = at.try_emplace({mm(vertices[v].x), mm(vertices[v].y), mm(vertices[v].z)}, v);
        if (!fresh) group[root(v)] = root(known->second);
    }
    for (std::size_t i = 0; i + 2u < indices.size(); i += 3u) {
        if (indices[i] < first_vertex) continue;
        group[root(indices[i + 1u])] = root(indices[i]);
        group[root(indices[i + 2u])] = root(indices[i]);
    }
    std::map<std::uint32_t, DrawnPart> found;
    for (std::size_t i = 0; i + 2u < indices.size(); i += 3u) {
        if (indices[i] < first_vertex) continue;
        DrawnPart& part = found[root(indices[i])];
        part.material = static_cast<int>(std::lround(vertices[indices[i]].u)) % 20;
        auto& triangle = part.triangles.emplace_back();
        for (std::size_t k = 0; k < 3u; ++k) {
            const auto& v = vertices[indices[i + k]];
            triangle[k] = {v.x, v.y, v.z};
            for (std::size_t a = 0; a < 3u; ++a) {
                part.low[a] = std::min(part.low[a], triangle[k][a]);
                part.high[a] = std::max(part.high[a], triangle[k][a]);
            }
        }
    }
    std::vector<DrawnPart> parts;
    parts.reserve(found.size());
    for (auto& [id, part] : found)
        parts.push_back(std::move(part));
    return parts;
}

// What a wheel passes through in one turn, about the axis along which it is thinnest
struct Hull {
    Point low, high;

    [[nodiscard]] bool near(Point p, float within_m) const {
        Point half{};
        for (std::size_t a = 0; a < 3u; ++a)
            half[a] = 0.5f * (high[a] - low[a]);
        const auto axis = static_cast<std::size_t>(std::ranges::min_element(half) - half.begin());
        float d2 = 0.0f;
        for (std::size_t a = 0; a < 3u; ++a) {
            const float d = p[a] - low[a] - half[a];
            if (a == axis && std::fabs(d) > half[a] + within_m) return false;
            if (a != axis) d2 += d * d;
        }
        const float reach = std::ranges::max(half) + within_m;
        return d2 <= reach * reach;
    }
};

// Keeps the chunks' meshes out of the scene, as the renderer does that has them already
struct MeshesElsewhere final : render::StaticGpuMeshSink {
    bool initialized() const noexcept override { return true; }
    Status upload_chunk_mesh(render::RenderChunkMeshKey, std::uint64_t, const Vertices&,
                             const std::vector<std::uint32_t>&) override {
        return {};
    }
    void evict_chunk_mesh(render::RenderChunkMeshKey) override {}
    void clear_chunk_meshes() override {}
    bool has_chunk_mesh(render::RenderChunkMeshKey, std::uint64_t) const noexcept override { return true; }
};

// A room as a player sees it and as a body feels it
struct Room {
    InfiniteWorldStreamer& st;
    ChunkCoord3D chunk;
    std::shared_ptr<const ChunkPlan> plan;
    std::vector<DrawnPart> parts;                // What stands in its mesh, and what turns
    std::vector<std::vector<DrawnPart>> moments; // What the scene adds to it, at eight times of one turn of a spoke
    std::vector<Hull> wheels;
    Point arrives{}; // Where somebody stands who is put into the room
    InfiniteWorldStreamer::CollisionSurroundings around{};

    Room(InfiniteWorldStreamer& streamer, ChunkCoord3D c) : st(streamer), chunk(c) {
        plan = st.ensure_plan(c.x, c.y, c.z);
        around.may_use_prepared = true;
        around.has_box_domain = true;
        around.box_domain_mm = AabbMm{global({0.0f, 0.0f, 0.0f}), global({32.767f, 32.767f, 32.767f})};
        const std::size_t rock = st.extract_chunk_raw_surface(c, 0u).vertices.size();
        const auto mesh = st.build_chunk_mesh(c.x, c.y, c.z, 0u);
        parts = parts_of(mesh.vertices, mesh.indices, rock);
        float lx = plan->hub_lx, ly = plan->floor_ly + 1.9f, lz = plan->hub_lz;
        st.teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, true, true);
        arrives = {lx, ly - 1.68f, lz};
        MeshesElsewhere meshes;
        std::vector<render::StaticChunkDraw> draws;
        runtime::ScenePresentationOptions options{};
        options.static_gpu_renderer = &meshes;
        options.static_chunk_draws_out = &draws;
        // What turns in a room comes into the scene with the mesh of the room.
        bool is_there = false;
        std::string what_was_there;
        for (int k = 0; k < 8; ++k) {
            Vertices vertices;
            std::vector<std::uint32_t> indices;
            render::SceneLightsUbo lights{};
            draws.clear();
            st.build_render_scene(0.09f * static_cast<float>(k), lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, vertices, indices,
                                  lights, nullptr, nullptr, nullptr, 0.0f, 0.0f, &options);
            is_there = std::ranges::any_of(draws, [](const render::StaticChunkDraw& d) {
                return std::fabs(d.offset_m[0]) + std::fabs(d.offset_m[1]) + std::fabs(d.offset_m[2]) < 1.0f;
            });
            what_was_there = std::to_string(draws.size()) + " meshes and " + std::to_string(vertices.size()) +
                             " points in the picture";
            for (const auto& d : draws)
                what_was_there += " (" + std::to_string(d.key.cx) + "," + std::to_string(d.key.cy) + "," +
                                  std::to_string(d.key.cz) + " at " + std::to_string(d.offset_m[0]) + ")";
            moments.push_back(parts_of(vertices, indices, 0u));
            std::erase_if(moments.back(), [](const DrawnPart& p) {
                return std::max(p.low[0], p.low[2]) > 32.768f || std::min(p.high[0], p.high[2]) < 0.0f ||
                       p.low[1] > 32.768f || p.high[1] < 0.0f;
            });
        }
        CHECK_MSG(is_there, "4.71 the mesh of a room came into the scene: " + what_was_there);
        // What is longer than an arm and is not where it was 90 ms ago belongs to a wheel.
        for (const DrawnPart& p : moments[0]) {
            const bool rests =
                std::ranges::any_of(moments[1], [&](const DrawnPart& q) { return p.low == q.low && p.high == q.high; });
            if (rests || std::max({p.high[0] - p.low[0], p.high[1] - p.low[1], p.high[2] - p.low[2]}) < 0.9f) continue;
            parts.push_back(p);
            parts.back().turns = true;
            Hull whole{p.low, p.high};
            std::erase_if(wheels, [&](const Hull& h) {
                for (std::size_t a = 0; a < 3u; ++a)
                    if (whole.low[a] > h.high[a] || whole.high[a] < h.low[a]) return false;
                for (std::size_t a = 0; a < 3u; ++a) {
                    whole.low[a] = std::min(whole.low[a], h.low[a]);
                    whole.high[a] = std::max(whole.high[a], h.high[a]);
                }
                return true;
            });
            wheels.push_back(whole);
        }
        // A cart and a capstan are as solid as what stands in the mesh.
        for (const auto& e : st.snapshot_entities()) {
            if (!e.active || !(e.home_chunk == chunk) ||
                (e.kind != runtime::InteractiveKind::Minecart && e.kind != runtime::InteractiveKind::SluiceWheel))
                continue;
            const Point at = local(e.pos_mm);
            for (const DrawnPart& p : moments[0]) {
                const Point mid{0.5f * (p.low[0] + p.high[0]), 0.5f * (p.low[1] + p.high[1]),
                                0.5f * (p.low[2] + p.high[2])};
                if (p.low[0] > at[0] - 1.0f && p.high[0] < at[0] + 1.0f && p.low[2] > at[2] - 1.0f &&
                    p.high[2] < at[2] + 1.0f && p.low[1] > at[1] - 0.2f && p.high[1] < at[1] + 1.6f &&
                    !in_somebody(mid))
                    parts.push_back(p);
            }
        }
    }

    [[nodiscard]] Vec3Mm global(Point p) const {
        return {chunk.x * kChunkExtentMm + mm(p[0]), chunk.y * kChunkExtentMm + mm(p[1]),
                chunk.z * kChunkExtentMm + mm(p[2])};
    }
    [[nodiscard]] Point local(Vec3Mm g) const {
        const Vec3Mm o = global({0.0f, 0.0f, 0.0f});
        return {static_cast<float>(g.x - o.x) * 0.001f, static_cast<float>(g.y - o.y) * 0.001f,
                static_cast<float>(g.z - o.z) * 0.001f};
    }
    // People and animals walk about, each with room for its limbs around it, and are no part of what is built.
    [[nodiscard]] bool in_somebody(Point p) const {
        return std::ranges::any_of(st.snapshot_entities(), [&](const auto& e) {
            if (!e.active || (e.kind != runtime::InteractiveKind::NpcExplorer &&
                              e.kind != runtime::InteractiveKind::HostilePredator))
                return false;
            const Point at = local(e.pos_mm);
            const float r = static_cast<float>(e.radius_mm) * 0.001f, h = static_cast<float>(e.half_h_mm) * 0.002f;
            return std::hypot(p[0] - at[0], p[2] - at[2]) <= r && p[1] >= at[1] && p[1] <= at[1] + h;
        });
    }
    // Metres from everything that stops a body
    [[nodiscard]] float solid(float x, float y, float z) {
        return static_cast<float>(st.eval_collision_sdf_mm(global({x, y, z}), around)) * 0.001f;
    }
    // Metres from the rock alone
    [[nodiscard]] float rock(float x, float y, float z) {
        return static_cast<float>(st.eval_world_sdf_mm_exact(global({x, y, z}), around.plans) * 0.001);
    }
};

// Where a vertical line goes through a part: each time it enters and leaves
std::vector<float> crossings(const DrawnPart& part, float x, float z) {
    std::vector<float> ys;
    if (x < part.low[0] || x > part.high[0] || z < part.low[2] || z > part.high[2]) return ys;
    x += 0.00037f, z += 0.00023f; // Not along an edge
    for (const auto& [a, b, c] : part.triangles) {
        const float det = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
        if (std::fabs(det) < 1e-9f) continue;
        const float u = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / det;
        const float v = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / det;
        if (u < 0.0f || v < 0.0f || u + v > 1.0f) continue;
        ys.push_back(u * a[1] + v * b[1] + (1.0f - u - v) * c[1]);
    }
    std::ranges::sort(ys);
    if (ys.size() % 2u != 0u) ys.clear(); // Not closed here
    return ys;
}

// How much of the line from `low` to `high` at (x, z) is inside the part
float inside_m(const DrawnPart& part, float x, float z, float low, float high) {
    float sum = 0.0f;
    const auto ys = crossings(part, x, z);
    for (std::size_t i = 0; i + 1u < ys.size(); i += 2u)
        sum += std::max(0.0f, std::min(high, ys[i + 1u]) - std::max(low, ys[i]));
    return sum;
}

float distance_to_triangle(const std::array<Point, 3>& t, Point p) {
    const auto sub = [](Point a, Point b) { return Point{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    const auto dot = [](Point a, Point b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const auto to_edge = [&](Point a, Point b) {
        const Point ab = sub(b, a), ap = sub(p, a);
        const float s = std::clamp(dot(ap, ab) / std::max(dot(ab, ab), 1e-12f), 0.0f, 1.0f);
        const Point d = sub(ap, Point{ab[0] * s, ab[1] * s, ab[2] * s});
        return std::sqrt(dot(d, d));
    };
    const Point ab = sub(t[1], t[0]), ac = sub(t[2], t[0]), ap = sub(p, t[0]);
    const Point n{ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]};
    const float nn = dot(n, n);
    const auto cross_n = [&](Point e, Point q) {
        return Point{e[1] * q[2] - e[2] * q[1], e[2] * q[0] - e[0] * q[2], e[0] * q[1] - e[1] * q[0]};
    };
    if (nn > 1e-14f && dot(cross_n(ab, ap), n) >= 0.0f && dot(cross_n(ap, ac), n) >= 0.0f &&
        dot(cross_n(sub(t[2], t[1]), sub(p, t[1])), n) >= 0.0f)
        return std::fabs(dot(ap, n)) / std::sqrt(nn);
    return std::min({to_edge(t[0], t[1]), to_edge(t[1], t[2]), to_edge(t[2], t[0])});
}

bool drawn_near(const std::vector<DrawnPart>& parts, Point p, float within_m) {
    for (const DrawnPart& part : parts) {
        bool far = false;
        for (std::size_t a = 0; a < 3u; ++a)
            far = far || p[a] < part.low[a] - within_m || p[a] > part.high[a] + within_m;
        if (far) continue;
        if (inside_m(part, p[0], p[2], p[1] - 0.005f, p[1] + 0.005f) > 0.0f) return true;
        for (const auto& t : part.triangles)
            if (distance_to_triangle(t, p) <= within_m) return true;
    }
    return false;
}

// Mushrooms and the silk that hangs from a roof give way, a ladder is climbed, and small things lie about; the rest is
// built.
bool is_built(const Room& room, const DrawnPart& part) {
    constexpr int kSilk = 10;
    if (part.material == kSilk) return false;
    const float wide = std::min(part.high[0] - part.low[0], part.high[2] - part.low[2]);
    const float size = std::max({part.high[0] - part.low[0], part.high[1] - part.low[1], part.high[2] - part.low[2]});
    if (wide < 0.15f || size < 0.45f) return false;
    const ChunkPlan& plan = *room.plan;
    const float x = 0.5f * (part.low[0] + part.high[0]), z = 0.5f * (part.low[2] + part.high[2]);
    for (const auto& [open, sx, sz, r] :
         {std::tuple{plan.portal_down, plan.down_shaft_lx, plan.down_shaft_lz, plan.down_shaft_r},
          std::tuple{plan.portal_up, plan.up_shaft_lx, plan.up_shaft_lz, plan.up_shaft_r}})
        if (open && std::fabs(x - sx - r) < 0.9f && std::fabs(z - sz) < 0.9f) return false;
    return part.material != 6 || part.triangles.size() == 12u; // A mushroom is round, an ember in a forge is a box
}

struct Counts {
    std::size_t rooms{0}, parts{0}, low_parts{0}, walks{0}, through{0}, soft{0}, samples{0}, felt{0}, unseen{0};
    std::size_t ways{0}, open{0}, lost{0};
    std::size_t on_top{0}; // Rooms into which one is put on a beam or a roof
    std::size_t near{0}, not_listed{0};
    std::string wrong;
};

std::string at(Point p) {
    const auto two = [](float v) { return std::to_string(std::round(v * 100.0f) / 100.0f).substr(0, 6); };
    return "(" + two(p[0]) + "," + two(p[1]) + "," + two(p[2]) + ")";
}

// The floor under a place, if a body can stand on it
std::optional<float> floor_under(Room& room, float x, float from_y, float z, float down_m) {
    float y = from_y;
    if (room.solid(x, y, z) <= 0.0f) return std::nullopt;
    while (y > from_y - down_m) {
        const float d = room.solid(x, y, z);
        if (d <= 0.005f) {
            // A body of 340 mm, which takes a step of 450 mm
            const bool room_for_body = room.solid(x, y + 0.80f, z) >= 0.34f && room.solid(x, y + 1.10f, z) >= 0.34f &&
                                       room.solid(x, y + 1.45f, z) >= 0.34f;
            return room_for_body ? std::optional<float>(y) : std::nullopt;
        }
        y -= std::max(0.01f, 0.6f * d);
    }
    return std::nullopt;
}

// A player walks against each side of each drawn part that stands in the way of a body
void walk_against_parts(Room& room, const std::string& who, std::size_t every, Counts& n) {
    const float floor = room.plan->floor_ly;
    for (std::size_t nth = 0; nth < room.parts.size(); nth += every) {
        const DrawnPart& part = room.parts[nth];
        const Point mid{0.5f * (part.low[0] + part.high[0]), 0.5f * (part.low[1] + part.high[1]),
                        0.5f * (part.low[2] + part.high[2])};
        if (!is_built(room, part)) continue;
        bool in_the_way = false;
        for (const auto& [dx, dz] : std::array<std::array<float, 2>, 4>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}}) {
            const float out = 0.95f + 0.5f * ((dx != 0.0f) ? part.high[0] - part.low[0] : part.high[2] - part.low[2]);
            const float x = mid[0] + dx * out, z = mid[2] + dz * out;
            if (std::min(x, z) < 1.0f || std::max(x, z) > 31.7f) continue;
            const auto feet = floor_under(room, x, floor + 1.0f, z, 2.2f);
            if (!feet || part.low[1] > *feet + 1.4f || part.high[1] < *feet + 0.56f) continue;
            in_the_way = true;
            ++n.walks;
            runtime::FpsControllerState ctrl{};
            ctrl.grounded = true;
            float px = x, py = *feet + 1.7f, pz = z;
            room.st.sync_authoritative_body_from_local(px, py, pz, ctrl);
            bool went_through = false;
            for (int step = 0; step < 90 && !went_through; ++step) {
                room.st.step_fps_controller(px, py, pz, ctrl, -dx, -dz, 0.0f, false, false, false, false, 1.0f / 60.0f);
                const auto& whole = room.st.authoritative_character_body();
                const auto& body = whole.pos;
                const Vec3Mm o = room.global({0.0f, 0.0f, 0.0f});
                const float bx = static_cast<float>(body.x_mm - o.x) * 0.001f;
                const float by = static_cast<float>(body.y_mm - o.y) * 0.001f;
                const float bz = static_cast<float>(body.z_mm - o.z) * 0.001f;
                // Somebody who cannot stand crawls, and a hand wheel leaves room for that.
                const float crown = by + 1.6f * static_cast<float>(whole.height_mm) / 1'800.0f;
                went_through = inside_m(part, bx, bz, by + 0.5f, crown) > 0.05f;
            }
            if (went_through) {
                ++n.through;
                if (n.wrong.size() < 6'000u)
                    n.wrong += "\n  " + who + " walks through a part from " + at(part.low) + " to " + at(part.high) +
                               " material " + std::to_string(part.material);
            }
        }
        if (in_the_way)
            ++n.parts;
        else
            ++n.low_parts;
    }
}

// Whether what is drawn has a body, and whether what has a body is drawn
void compare_drawn_and_solid(Room& room, const std::string& who, float cell, Counts& n) {
    const float floor = room.plan->floor_ly;
    for (const DrawnPart& part : room.parts) {
        if (part.high[1] < floor + 0.5f || part.low[1] > floor + 4.0f || !is_built(room, part)) continue;
        std::size_t inside = 0u, soft = 0u;
        for (int i = 1; i < 6; ++i)
            for (int j = 1; j < 6; ++j)
                for (int k = 1; k < 6; ++k) {
                    const auto between = [&](std::size_t a, int s) {
                        return part.low[a] + (part.high[a] - part.low[a]) * static_cast<float>(s) / 6.0f;
                    };
                    const float x = between(0, i), y = between(1, j), z = between(2, k);
                    if (inside_m(part, x, z, y - 0.01f, y + 0.01f) < 0.019f) continue;
                    ++inside;
                    if (room.solid(x, y, z) > (part.turns ? 0.25f : 0.03f)) ++soft;
                }
        if (inside < 8u) continue;
        ++n.samples;
        if (soft * 4u > inside) {
            ++n.soft;
            if (n.wrong.size() < 6'000u)
                n.wrong += "\n  " + who + " drawn and not solid: " + at(part.low) + " to " + at(part.high) +
                           " material " + std::to_string(part.material) + " triangles " +
                           std::to_string(part.triangles.size());
        }
    }
    // Places that lie together, from where to where
    struct Unseen {
        Point low, high;
        std::size_t places;
    };
    std::vector<Unseen> unseen;
    for (float x = room.plan->hub_lx - 12.4f; x < room.plan->hub_lx + 12.4f; x += cell)
        for (float z = room.plan->hub_lz - 12.4f; z < room.plan->hub_lz + 12.4f; z += cell)
            for (float y = floor + 0.55f; y < floor + 4.0f; y += cell) {
                if (std::min(x, z) < 0.1f || std::max(x, z) > 32.6f) continue;
                // In the skin of what is solid: nobody comes to the middle of a crate, or between the rims of a wheel.
                const float deep = -room.solid(x, y, z);
                if (deep < 0.03f || deep > 0.16f || room.rock(x, y, z) < 0.2f) continue;
                ++n.felt;
                // A body is asked at three heights whether it stands free, so what is thin has a body that is thicker
                // upwards and downwards.
                const auto is_drawn = [&](Point p) {
                    return drawn_near(room.parts, p, 0.15f) ||
                           std::ranges::any_of(room.wheels, [&](const Hull& h) { return h.near(p, 0.15f); }) ||
                           std::ranges::any_of(room.moments,
                                               [&](const auto& seen) { return drawn_near(seen, p, 0.15f); });
                };
                if (is_drawn({x, y, z}) || is_drawn({x, y + 0.07f, z}) || is_drawn({x, y - 0.07f, z}) ||
                    room.in_somebody({x, y, z}))
                    continue;
                ++n.unseen;
                const Point p{x, y, z};
                Unseen here{p, p, 1u};
                std::erase_if(unseen, [&](const Unseen& u) {
                    for (std::size_t a = 0; a < 3u; ++a)
                        if (p[a] < u.low[a] - 1.6f * cell || p[a] > u.high[a] + 1.6f * cell) return false;
                    for (std::size_t a = 0; a < 3u; ++a) {
                        here.low[a] = std::min(here.low[a], u.low[a]);
                        here.high[a] = std::max(here.high[a], u.high[a]);
                    }
                    here.places += u.places;
                    return true;
                });
                unseen.push_back(here);
            }
    for (const Unseen& u : unseen) {
        if (n.wrong.size() > 12'000u) break;
        n.wrong += "\n  " + who + " solid and not drawn: " + std::to_string(u.places) + " places from " + at(u.low) +
                   " to " + at(u.high);
        for (const auto& c : room.plan->prop_colliders) {
            const Point mid = room.local(
                {room.global({}).x + c.local_mm.x, room.global({}).y + c.local_mm.y, room.global({}).z + c.local_mm.z});
            const Point half{static_cast<float>(c.half_extents_mm.x) * 0.001f,
                             static_cast<float>(c.half_extents_mm.y) * 0.001f,
                             static_cast<float>(c.half_extents_mm.z) * 0.001f};
            bool holds = true;
            for (std::size_t a = 0; a < 3u; ++a)
                holds = holds && std::fabs(u.low[a] - mid[a]) < half[a] + 0.01f;
            if (holds)
                n.wrong += ", in the body at " + at(mid) + " of " + at(half) + " shape " +
                           std::to_string(static_cast<int>(c.shape));
        }
        for (const auto& e : room.st.snapshot_entities()) {
            const Point feet = room.local(e.pos_mm);
            if (e.active && std::hypot(u.low[0] - feet[0], u.low[2] - feet[2]) < 1.0f)
                n.wrong += ", at " + e.name + " " + at(feet);
        }
    }
}

// A creature asks only the bodies in the list of the cell that it is in. So every body within 555 mm has to be there.
void look_into_lists(const Room& room, Counts& n) {
    runtime::detail::ChunkEvalAccelerator cells;
    cells.build(room.st.world_key(), room.st.macro_shift(), room.around.plans, room.around.box_domain_mm);
    for (float x = 0.3f; x < 32.6f; x += 0.7f)
        for (float z = 0.3f; z < 32.6f; z += 0.7f)
            for (float y = room.plan->floor_ly; y < std::min(room.plan->floor_ly + 6.0f, 32.6f); y += 0.6f) {
                const Vec3Mm p = room.global({x, y, z});
                const auto list = cells.props_near(p);
                if (!list) continue;
                const auto& listed = *list;
                for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(cells.flat_props.size()); ++i) {
                    const auto& body = cells.flat_props[i];
                    const Vec3Mm rel{p.x - body.origin_mm.x, p.y - body.origin_mm.y, p.z - body.origin_mm.z};
                    if (runtime::detail::eval_collider_mm_d(body.col, rel) >= 555.0) continue;
                    ++n.near;
                    if (std::ranges::find(listed, i) == listed.end()) ++n.not_listed;
                }
            }
}

struct Opening {
    bool open;
    int axis;
    float face, u;
    const char* name;
};

using Ways = std::array<std::array<bool, 6>, 4>;

// To which openings of a room one comes on foot from each of its sides
Ways ways_on_foot(Room& room, const std::array<Opening, 6>& openings) {
    constexpr float kCell = 0.25f;
    constexpr int kCells = 131;
    struct Place {
        int ix, iz;
        float y;
        std::vector<std::size_t> next;
    };
    std::map<std::tuple<int, int, int>, std::size_t> known;
    std::vector<Place> places;
    const auto enter = [&](int ix, int iz, float y) {
        const auto [it, fresh] = known.try_emplace({ix, iz, static_cast<int>(std::floor(y / 0.5f))}, places.size());
        if (fresh) places.push_back({ix, iz, y, {}});
        return it->second;
    };
    const auto is_at = [&](const Place& p, const Opening& o, float beside_m) {
        const float x = static_cast<float>(p.ix) * kCell, z = static_cast<float>(p.iz) * kCell;
        const float across = (o.axis == 0) ? x : ((o.axis == 1) ? p.y : z);
        const float along = (o.axis == 0) ? z : ((o.axis == 1) ? o.u : x);
        return std::fabs(across - o.face) < ((o.axis == 1) ? 3.0f : 0.6f) && std::fabs(along - o.u) < beside_m;
    };
    std::array<std::vector<std::size_t>, 4> first;
    for (std::size_t side = 0; side < first.size(); ++side) {
        const Opening& o = openings[side];
        for (int i = kCells; o.open && i < kCells * kCells; ++i) {
            const Place here{i % kCells, i / kCells, 0.0f, {}};
            if (here.ix == 0 || !is_at(here, o, 1.0f)) continue;
            for (const float up_m : {3.0f, 1.5f, 0.0f})
                if (const auto y = floor_under(room, static_cast<float>(here.ix) * kCell, room.plan->floor_ly + up_m,
                                               static_cast<float>(here.iz) * kCell, 1.6f))
                    first[side].push_back(enter(here.ix, here.iz, *y));
        }
    }
    for (std::size_t q = 0; q < places.size(); ++q) {
        const int ix = places[q].ix, iz = places[q].iz;
        const float y = places[q].y;
        if (y > 32.3f || y < 0.3f) continue;
        for (const auto& [dx, dz] : std::array<std::array<int, 2>, 4>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}}) {
            const int jx = ix + dx, jz = iz + dz;
            if (jx < 1 || jz < 1 || jx >= kCells || jz >= kCells) continue;
            const auto ny = floor_under(room, static_cast<float>(jx) * kCell, std::min(y + 0.45f, 32.76f),
                                        static_cast<float>(jz) * kCell, std::min(2.0f, y + 0.4f));
            if (!ny) continue;
            const std::size_t next = enter(jx, jz, *ny);
            places[q].next.push_back(next);
        }
    }
    Ways ways{};
    for (std::size_t side = 0; side < first.size(); ++side) {
        std::vector<bool> seen(places.size(), false);
        std::vector<std::size_t> queue;
        const auto go = [&](std::size_t place) {
            if (!seen[place]) queue.push_back(place);
            seen[place] = true;
        };
        for (const std::size_t place : first[side])
            go(place);
        for (std::size_t q = 0; q < queue.size(); ++q) {
            const Place& here = places[queue[q]];
            for (std::size_t o = 0; o < openings.size(); ++o)
                if (is_at(here, openings[o], 4.0f)) ways[side][o] = true;
            for (const std::size_t place : here.next)
                go(place);
        }
    }
    return ways;
}

std::array<Opening, 6> openings_of(const ChunkPlan& plan) {
    return {{{plan.portal_w, 0, 0.5f, plan.portal_w_u, "west"},
             {plan.portal_e, 0, 32.2f, plan.portal_e_u, "east"},
             {plan.portal_n, 2, 0.5f, plan.portal_n_u, "north"},
             {plan.portal_s, 2, 32.2f, plan.portal_s_u, "south"},
             {plan.portal_down, 1, 0.0f, 0.0f, "depth"},
             {plan.portal_up, 1, 32.7f, 0.0f, "height"}}};
}

// No building stands in a way that was free in the same room of 3.6.0.
void compare_ways(Room& room, InfiniteWorldStreamer& before, const std::string& who, Counts& n) {
    const auto openings = openings_of(*room.plan);
    const auto now = ways_on_foot(room, openings);
    Room old(before, room.chunk);
    (void)old.solid(16.384f, 16.384f, 16.384f);
    const auto then = ways_on_foot(old, openings);
    for (std::size_t from = 0; from < now.size(); ++from)
        for (std::size_t to = 0; to < openings.size(); ++to) {
            if (from == to || !openings[from].open || !openings[to].open) continue;
            ++n.ways;
            if (now[from][to]) ++n.open;
            if (now[from][to] || !then[from][to]) continue;
            ++n.lost;
            if (n.wrong.size() < 6'000u)
                n.wrong +=
                    "\n  " + who + " no way on foot any more from " + openings[from].name + " to " + openings[to].name;
        }
}

} // namespace

// What is drawn in settlements, mines and dungeons is what stops a body (§10.3, §12.1). `every_part` walks against each
// part, looks at the room every 0.2 m, and takes the ways on foot.
void drawn_is_solid(std::uint64_t first_seed, std::uint64_t last_seed, bool every_part) {
    constexpr std::array<const char*, 5> kKinds = {"settlement core", "settlement annex", "settlement", "mine",
                                                   "dungeon"};
    std::array<Counts, 5> n{};
    std::vector<ChunkCoord3D> near;
    for (std::int64_t y = -1; y <= 1; ++y)
        for (std::int64_t z = -4; z <= 4; ++z)
            for (std::int64_t x = -4; x <= 4; ++x)
                near.push_back({x, y, z});
    std::ranges::stable_sort(near, {}, [](const ChunkCoord3D& c) { return c.x * c.x + 4 * c.y * c.y + c.z * c.z; });
    for (std::uint64_t s = first_seed; s <= last_seed; ++s) {
        const Seed128 seed = seed128_from_u64(0x1517E2026ull, s); // As `--seed s` in the game
        const auto old_world =
            world::World::create(seed, *config::resolve_rule_stack("default", seed, config::WorldGenerator::V300));
        InfiniteWorldStreamer before(old_world, 1u, 64u, 1'024u);
        InfiniteWorldStreamer st(seed, 1u, 64u, 1'024u);
        std::array<std::optional<ChunkCoord3D>, 5> places{};
        for (const ChunkCoord3D& c : near) {
            const auto plan = st.ensure_plan(c.x, c.y, c.z);
            std::size_t kind = 5u;
            if (plan->archetype == ChunkArchetype::SubterraneanSettlement)
                kind = std::min<std::size_t>(plan->settlement_district_role, 2u);
            else if (plan->archetype == ChunkArchetype::DelverMine)
                kind = 3u;
            else if (plan->archetype == ChunkArchetype::AncientDungeon)
                kind = 4u;
            if (kind < 5u && !places[kind]) places[kind] = c;
            if (std::ranges::all_of(places, [](const auto& p) { return p.has_value(); })) break;
        }
        for (std::size_t kind = 0; kind < places.size(); ++kind) {
            const auto& place = places[kind];
            if (!place) continue;
            const ChunkCoord3D c = *place;
            const std::string who = "[seed=" + std::to_string(s) + " " + kKinds[kind] + " (" + std::to_string(c.x) +
                                    "," + std::to_string(c.y) + "," + std::to_string(c.z) + ")]";
            Room room(st, c);
            (void)room.solid(16.384f, 16.384f, 16.384f); // Gathers the plans around it, which rock() reads
            ++n[kind].rooms;
            if (room.arrives[1] > room.plan->floor_ly + 1.05f &&
                room.rock(room.arrives[0], room.arrives[1] - 0.12f, room.arrives[2]) > 0.0f) {
                ++n[kind].on_top;
                n[kind].wrong += "\n  " + who + " one is put on top of something, at " + at(room.arrives) + ", floor " +
                                 std::to_string(room.plan->floor_ly);
            }
            compare_drawn_and_solid(room, who, every_part ? 0.2f : 0.5f, n[kind]);
            walk_against_parts(room, who, every_part ? 1u : 4u, n[kind]);
            look_into_lists(room, n[kind]);
            if (every_part) compare_ways(room, before, who, n[kind]);
        }
    }
    std::size_t samples = 0u, walks = 0u, bodies = 0u;
    for (std::size_t kind = 0; kind < n.size(); ++kind) {
        const Counts& k = n[kind];
        const std::string summary =
            std::string(kKinds[kind]) + ": " + std::to_string(k.rooms) + " rooms; " + std::to_string(k.soft) + " of " +
            std::to_string(k.samples) + " drawn parts have no body; " + std::to_string(k.unseen) + " of " +
            std::to_string(k.felt) + " places that stop a body show nothing; " + std::to_string(k.through) + " of " +
            std::to_string(k.walks) + " walks against " + std::to_string(k.parts) + " parts go through; " +
            std::to_string(k.open) + " of " + std::to_string(k.ways) + " ways from a side to another opening, " +
            std::to_string(k.lost) + " fewer than in 3.6.0; " + std::to_string(k.on_top) +
            " times put on top of something; creatures miss " + std::to_string(k.not_listed) + " of " +
            std::to_string(k.near) + " bodies beside them";
        std::cout << "[INFO] 4.71 seeds " << first_seed << " to " << last_seed << " " << summary << k.wrong << "\n";
        // A mine may have a floor and a roof on which no frame stands, so one room alone need not show a part.
        CHECK_MSG(k.rooms > 0u && (!every_part || (k.samples > 0u && k.walks > 0u && k.near > 0u)) && k.soft == 0u &&
                      k.unseen == 0u && k.through == 0u && k.lost == 0u && k.on_top == 0u && k.not_listed == 0u,
                  "4.71 " + summary);
        samples += k.samples;
        walks += k.walks;
        bodies += k.near;
    }
    CHECK_MSG(samples > 0u && walks > 0u && bodies > 0u,
              "4.71 parts were looked at, walked against and found in lists");
}

} // namespace islwe::tests
