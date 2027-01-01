#include "test_harness.hpp"

#include "infinite_world.hpp"
#include "infinite_world_internal.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/geometry/sparse_volume.hpp"
#include "islwe/geometry/surface_nets.hpp"
#include "islwe/render/render_types.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/stream_director.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

using geometry::SurfaceNetMesh;
using runtime::InfiniteWorldStreamer;

constexpr std::uint32_t kUploadsPerFrame = 2u; // As in the game
constexpr std::size_t kFewMeshes = 48u;        // The places of the weakest tier

bool next_to(ChunkCoord3D c, ChunkCoord3D o) {
    return std::max({std::llabs(c.x - o.x), std::llabs(c.y - o.y), std::llabs(c.z - o.z)}) <= 1;
}

// Stands in for the graphics card: it knows which state of which chunk it has.
struct Card final : render::StaticGpuMeshSink {
    std::map<render::RenderChunkMeshKey, std::uint64_t> has;
    std::uint32_t uploads = 0;

    bool initialized() const noexcept override { return true; }
    Status upload_chunk_mesh(render::RenderChunkMeshKey key, std::uint64_t generation,
                             const std::vector<render::GpuPresentationVertex>&,
                             const std::vector<std::uint32_t>&) override {
        auto& state = has[key];
        uploads += state != generation;
        state = generation;
        return kStatusOk;
    }
    void evict_chunk_mesh(render::RenderChunkMeshKey key) override { has.erase(key); }
    void clear_chunk_meshes() override { has.clear(); }
    bool has_chunk_mesh(render::RenderChunkMeshKey key, std::uint64_t generation) const noexcept override {
        const auto it = has.find(key);
        return it != has.end() && (generation == 0u || it->second == generation);
    }
};

// A player in a world whose rock loads in the background while the pictures go on, as in the game
struct Play {
    world::World w;
    InfiniteWorldStreamer st;
    Card card;
    runtime::FpsControllerState ctrl{};
    float lx{16.384f}, ly{12.0f}, lz{16.384f};
    std::map<ChunkCoord3D, std::uint64_t> drawn; // The chunks next to the player in the last picture, and their state
    std::set<ChunkCoord3D> seen;                 // Those that were in one since they are next to the player
    std::set<ChunkCoord3D> everywhere;           // All chunks in the last picture
    std::size_t frames = 0, missing = 0, coarse = 0;
    std::uint32_t most_uploads = 0, uploads_per_frame;
    bool starts = false; // All that is in view goes to the card at once
    const std::array<float, 16>* view = nullptr;

    explicit Play(std::uint64_t seed, std::size_t meshes = kFewMeshes, std::uint32_t uploads = kUploadsPerFrame)
        : w(world::World::create(seed128_from_u64(0ull, seed),
                                 *config::resolve_rule_stack("default", seed128_from_u64(0ull, seed)))),
          st(w, 2u, meshes, 256u), uploads_per_frame(uploads) {
        st.set_attached_world(&w);
        ctrl.free_fly = true;
    }

    void frame() {
        st.update_player(lx, ly, lz, 0.0f, 0.0f, 0.0f, false);
        w.Omega.now.ticks += kEnvStepTicks20Hz;
        std::vector<render::GpuPresentationVertex> verts;
        std::vector<std::uint32_t> indices;
        std::vector<render::StaticChunkDraw> draws;
        render::SceneLightsUbo lights{};
        runtime::ScenePresentationOptions options{};
        options.max_static_gpu_uploads_per_frame = uploads_per_frame;
        options.all_in_view_at_once = starts;
        options.static_gpu_renderer = &card;
        options.static_chunk_draws_out = &draws;
        card.uploads = 0u;
        st.build_render_scene(2.5f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, verts, indices, lights, nullptr, view, nullptr,
                              0.0f, 0.0f, &options);
        most_uploads = std::max(most_uploads, card.uploads);
        ++frames;

        const ChunkCoord3D o = st.origin_chunk();
        drawn.clear();
        everywhere.clear();
        for (const auto& d : draws) {
            const ChunkCoord3D c{d.key.cx, d.key.cy, d.key.cz};
            const auto there = card.has.find(d.key);
            if (there == card.has.end()) continue;
            everywhere.insert(c);
            if (!next_to(c, o)) continue;
            drawn[c] = there->second;
            coarse += d.key.lod != 0u;
        }
        std::erase_if(seen, [&](ChunkCoord3D c) { return !next_to(c, o); });
        for (const ChunkCoord3D c : seen)
            missing += !drawn.contains(c);
        for (const auto& [c, state] : drawn)
            seen.insert(c);
        std::this_thread::sleep_for(std::chrono::milliseconds(2)); // So that the loading gets somewhere
    }

    // Digs where a ray from the player's eyes meets the rock.
    bool dig(float yaw, float pitch, ChunkCoord3D& where) {
        const float ux = std::cos(pitch) * std::cos(yaw), uy = std::sin(pitch), uz = std::cos(pitch) * std::sin(yaw);
        const auto inside = [](float v) { return v > 0.1f && v < 32.6f; };
        for (float far = 0.0f; far < 24.0f; far += 0.25f) {
            const float x = lx + far * ux, y = ly + far * uy, z = lz + far * uz;
            if (!inside(x) || !inside(y) || !inside(z)) return false;
            if (st.eval_local_sdf(x, y, z) > 0.8f) continue;
            const auto hit = st.strike_survey_hammer(x, y, z, ux, uy, uz, true, ctrl);
            where = hit.applied_chunk;
            return hit.carved_voxel;
        }
        return false;
    }
};

// 5.22a Fifty digs: the chunk stays in the picture as it was until its new rock is there, and never is one missing.
void dug_chunks_stay_in_the_picture() {
    std::size_t digs = 0, old_ones = 0, never = 0, frames = 0, missing = 0;
    std::uint32_t most_uploads = 0;
    for (const std::uint64_t seed : {42ull, 777ull}) {
        Play p(seed);
        p.st.teleport_to_chunk(0, 0, 0, p.lx, p.ly, p.lz, true);
        for (int i = 0; i < 30; ++i)
            p.frame();
        std::size_t here = 0;
        for (int i = 0; i < 200 && here < 25u; ++i) {
            ChunkCoord3D c{};
            if (!p.dig(static_cast<float>(i) * 2.4f, -0.9f + 0.35f * static_cast<float>(i % 5), c)) continue;
            ++here;
            const auto was = p.drawn.find(c);
            const std::uint64_t before = was == p.drawn.end() ? 0u : was->second;
            bool is_new = false;
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
            while (!is_new && std::chrono::steady_clock::now() < until) {
                p.frame();
                const auto now = p.drawn.find(c);
                is_new = now != p.drawn.end() && now->second > before;
                old_ones += now != p.drawn.end() && now->second == before;
            }
            never += !is_new;
        }
        digs += here;
        frames += p.frames;
        missing += p.missing;
        most_uploads = std::max(most_uploads, p.most_uploads);
    }
    std::cout << "[INFO] 5.22a " << digs << " digs in " << frames << " pictures, " << old_ones
              << " with the rock from before\n";
    CHECK_MSG(digs == 50u && never == 0u && missing == 0u && old_ones >= digs,
              "5.22a of " + std::to_string(digs) + " digs " + std::to_string(never) + " never come into the picture; " +
                  std::to_string(missing) + " times a chunk next to the player is missing in " +
                  std::to_string(frames) + " pictures; " + std::to_string(old_ones) + " show the rock from before");
    // The chunk of the player goes up at once, next to what the frame brings anyway.
    CHECK_MSG(most_uploads <= kUploadsPerFrame + 1u,
              "5.22a " + std::to_string(most_uploads) + " chunks go to the graphics card in one picture");
}

// 5.22b The player goes through the world. What comes next to them is in the picture as it was seen from afar until its
// finer rock is there, on a machine that is slow to make it too. Each of the four borders on the way brings nine
// chunks, and between two borders the player waits until they are in the picture, however long this machine takes for
// them.
void chunks_stay_when_they_come_near() {
    for (const std::uint32_t slow_us : {0u, 20'000u}) {
        Play p(42u);
        p.st.teleport_to_chunk(0, 0, 0, p.lx, p.ly, p.lz, true);
        for (int i = 0; i < 30; ++i)
            p.frame();
        p.st.set_async_worker_delay_us(slow_us);
        const ChunkCoord3D first = p.st.origin_chunk();
        std::set<ChunkCoord3D> been{first}, came;
        const auto picture = [&] {
            p.frame();
            been.insert(p.st.origin_chunk());
            for (const auto& [c, state] : p.drawn)
                if (!next_to(c, first)) came.insert(c);
        };
        for (std::size_t i = 0; i < 400u; ++i) {
            p.lx += i < 200u ? 0.4f : 0.0f;
            p.lz += i < 200u ? 0.0f : 0.4f;
            picture();
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(120);
            while (i % 100u == 99u && came.size() < 9u * (i / 100u + 1u) && std::chrono::steady_clock::now() < until)
                picture();
        }
        std::cout << "[INFO] 5.22b " << been.size() << " chunks, " << p.frames << " pictures, " << came.size()
                  << " chunks come next to the player, " << p.coarse << " times one is drawn as from afar\n";
        CHECK_MSG(been.size() == 5u && came.size() == 36u && p.missing == 0u && (slow_us == 0u || p.coarse >= 20u),
                  "5.22b on a way through " + std::to_string(been.size()) + " chunks " + std::to_string(came.size()) +
                      " come next to the player, " + std::to_string(p.missing) + " times one vanishes, " +
                      std::to_string(p.coarse) + " times one is drawn as from afar");
    }

    // The same when all the finer rock is ready at once and waits for the graphics card, and there is no place for what
    // it replaces.
    std::size_t places = 256u;
    for (const bool full : {false, true}) {
        Play p(42u, places, 16u);
        p.st.teleport_to_chunk(0, 0, 0, p.lx, p.ly, p.lz, true);
        for (int i = 0; i < 60; ++i)
            p.frame();
        p.uploads_per_frame = 1u;
        places = p.everywhere.size();
        std::size_t came = 0, gone = 0;
        p.coarse = 0;
        for (const ChunkCoord3D to : {ChunkCoord3D{-1, 0, 0}, {0, 0, 0}, {1, 0, 0}, {0, 0, 0}, {0, 0, -1}, {0, 0, 0}}) {
            const auto before = p.everywhere;
            const ChunkCoord3D from = p.st.origin_chunk();
            p.st.teleport_to_chunk(to.x, to.y, to.z, p.lx, p.ly, p.lz, true);
            for (int i = 0; i < 20; ++i) {
                p.frame();
                for (const ChunkCoord3D c : before) {
                    if (!next_to(c, to)) continue;
                    came += i == 0 && !next_to(c, from);
                    gone += !p.drawn.contains(c);
                }
            }
        }
        std::cout << "[INFO] 5.22b " << places << " chunks, " << came << " come next to the player at once, "
                  << p.coarse << " times one is drawn as from afar\n";
        CHECK_MSG(came >= 10u && p.coarse >= 10u && gone == 0u,
                  "5.22b of " + std::to_string(came) + " chunks that come next to the player at once, one vanishes " +
                      std::to_string(gone) + " times, and " + std::to_string(p.coarse) +
                      " times one is drawn as from afar" + (full ? ", with all places taken" : ""));
    }
}

using Point = std::array<float, 3>;
using Triangle = std::array<Point, 3>;

// Adds the triangles of a mesh that lie near a border, moved to where its chunk is.
void add_triangles(std::vector<Triangle>& all, const SurfaceNetMesh& m, Point move, std::size_t axis, float border) {
    for (std::size_t i = 0; i + 2u < m.indices.size(); i += 3u) {
        Triangle t{};
        for (std::size_t k = 0; k < 3u; ++k) {
            const auto& v = m.vertices[m.indices[i + k]];
            t[k] = {v.x + move[0], v.y + move[1], v.z + move[2]};
        }
        if (std::abs(t[0][axis] - border) < 12.0f) all.push_back(t);
    }
}

bool ray_meets(const std::vector<Triangle>& all, Point from, Point way) {
    const auto sub = [](Point a, Point b) { return Point{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    const auto cross = [](Point a, Point b) {
        return Point{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    };
    const auto dot = [](Point a, Point b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    for (const Triangle& t : all) {
        const Point e1 = sub(t[1], t[0]), e2 = sub(t[2], t[0]), p = cross(way, e2), s = sub(from, t[0]);
        const float det = dot(e1, p);
        if (std::abs(det) < 1e-7f) continue;
        const float u = dot(s, p) / det;
        const Point q = cross(s, e1);
        const float v = dot(way, q) / det;
        if (u >= -1e-4f && v >= -1e-4f && u + v <= 1.0001f && dot(e2, q) / det > 0.0f) return true;
    }
    return false;
}

// A wavy wall across the border: along `axis` and `beside` it goes on, and `up` is the way out of it.
struct Wall {
    std::size_t axis, beside, up;

    static float rock(void* wall, Vec3Mm at) {
        const auto& w = *static_cast<const Wall*>(wall);
        const std::array<double, 3> m{static_cast<double>(at.x) * 0.001, static_cast<double>(at.y) * 0.001,
                                      static_cast<double>(at.z) * 0.001};
        const double high = 16.2 + 0.9 * std::sin(0.7 * m[w.axis] + 0.4) + 0.7 * std::sin(0.9 * m[w.beside]);
        return static_cast<float>(0.7 * (m[w.up] - high));
    }
};

// 5.22c Where chunks of two levels meet, no ray goes through between them, on any of the six sides.
void levels_meet_without_a_gap() {
    constexpr float kExtent = static_cast<float>(kChunkExtentMm) * 0.001f;
    std::size_t rays = 0;
    for (const auto& [fine, coarse] : {std::pair<std::uint8_t, std::uint8_t>{0u, 1u}, {1u, 2u}}) {
        for (std::size_t axis = 0; axis < 3u; ++axis) {
            const std::size_t up = axis == 1u ? 0u : 1u, beside = 3u - axis - up;
            Wall wall{axis, beside, up};
            for (const int side : {-1, 1}) {
                std::array<std::int64_t, 3> next{};
                next[axis] = side;
                const auto a = geometry::extract_chunk_surface({}, {}, fine, Wall::rock, &wall);
                const auto b = geometry::extract_chunk_surface(
                    {next[0], next[1], next[2]},
                    {next[0] * kChunkExtentMm, next[1] * kChunkExtentMm, next[2] * kChunkExtentMm}, coarse, Wall::rock,
                    &wall);
                Point move{};
                move[axis] = static_cast<float>(side) * kExtent;
                const float border = side > 0 ? kExtent : 0.0f;
                std::vector<Triangle> both;
                add_triangles(both, a, {}, axis, border);
                add_triangles(both, b, move, axis, border);
                std::size_t through = 0;
                float where = 0.0f;
                for (float off = -2.3f; off <= 2.3f; off += 0.1f) {
                    for (float along = 6.05f; along < 26.0f; along += 1.3f) {
                        for (const float lean : {-0.8f, 0.0f, 0.8f}) {
                            Point from{}, way{};
                            from[axis] = border + off - lean * 4.0f;
                            from[beside] = along;
                            from[up] = 20.2f;
                            way[axis] = lean;
                            way[up] = -1.0f;
                            ++rays;
                            if (ray_meets(both, from, way)) continue;
                            ++through;
                            where = off;
                        }
                    }
                }
                CHECK_MSG(through == 0u, "5.22c between level " + std::to_string(fine) +
                                             " and its neighbour of level " + std::to_string(coarse) + " on side " +
                                             std::to_string(side) + " of axis " + std::to_string(axis) + " " +
                                             std::to_string(through) + " rays go through, as " + std::to_string(where) +
                                             " m from the border");
            }
        }
    }
    CHECK(rays > 20'000u);
}

// 5.22d What the player sees is loaded first, and of that the nearest: the plans, then the rock next to them, then the
// rock far away.
void near_and_in_view_first() {
    using world::streaming::StreamableKind;
    using world::streaming::StreamItemKey;
    world::streaming::StreamDirector director(96u, 64u);
    director.begin_frame(1u);
    const world::streaming::StreamView view{{5, 0, -3}, {0.9f, 0.5f, 0.2f}, {1.0f, 0.0f, 0.0f}};
    director.set_view(view);
    std::size_t asked = 0;
    for (std::int64_t z = -3; z <= 3; ++z) {
        for (std::int64_t y = -3; y <= 3; ++y) {
            for (std::int64_t x = -3; x <= 3; ++x) {
                const std::int64_t r = std::max({std::llabs(x), std::llabs(y), std::llabs(z)});
                const std::uint8_t lod = r <= 1 ? 0u : (r == 2 ? 1u : 2u);
                const StreamableKind kind = lod == 0u   ? StreamableKind::ChunkMeshLod0
                                            : lod == 1u ? StreamableKind::ChunkMeshLod1
                                                        : StreamableKind::ChunkMeshLod2;
                director.request(StreamItemKey{.kind = kind, .chunk = {5 + x, y, -3 + z}, .lod = lod});
                asked += 1u;
            }
        }
    }
    director.request(StreamItemKey{.kind = StreamableKind::ChunkPlan, .chunk = {2, 3, -6}});
    const auto order = director.pop_queued(1000u);
    CHECK(order.size() == asked + 1u && order.front().kind == StreamableKind::ChunkPlan);
    const auto turn = [&](const StreamItemKey& k) {
        const std::array<float, 3> d{static_cast<float>(k.chunk.x - 5) + 0.5f - view.in_chunk[0],
                                     static_cast<float>(k.chunk.y) + 0.5f - view.in_chunk[1],
                                     static_cast<float>(k.chunk.z + 3) + 0.5f - view.in_chunk[2]};
        return std::tuple{k.kind == StreamableKind::ChunkMeshLod0 ? 0 : 1, !director.in_view(k.chunk),
                          d[0] * d[0] + d[1] * d[1] + d[2] * d[2]};
    };
    std::size_t seen = 0, late = 0;
    for (std::size_t i = 1; i < order.size(); ++i) {
        seen += director.in_view(order[i].chunk);
        late += i > 1u && turn(order[i]) < turn(order[i - 1u]);
    }
    CHECK_MSG(late == 0u && seen > asked / 5u && seen < asked / 2u, "5.22d of " + std::to_string(asked) + " chunks " +
                                                                        std::to_string(seen) + " are in view, and " +
                                                                        std::to_string(late) + " are loaded too late");
    CHECK(director.in_view({8, 0, -3}) && director.in_view({5, 0, -3}) && director.in_view({8, 2, -1}));
    CHECK(!director.in_view({2, 0, -3}) && !director.in_view({5, 3, -3}) && !director.in_view({5, 0, 0}));
}

// 5.22e Who digs into masonry or flowstone sees the rock behind it.
void dug_rock_shows_what_is_inside() {
    constexpr std::uint16_t kRock = 0u, kOre = 8u, kIce = 12u;
    std::size_t places = 0, inside = 0, other = 0, around = 0, changed_around = 0;
    for (const std::uint64_t seed : {42ull, 777ull, 2026ull}) {
        const Seed128 s = seed128_from_u64(0ull, seed);
        InfiniteWorldStreamer before(s, 0u), after(s, 0u);
        for (const ChunkCoord3D c : {ChunkCoord3D{0, 0, 0}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}, {0, -1, 0}, {1, 0, 1}}) {
            const auto mesh = before.extract_chunk_raw_surface(c);
            const auto masonry = std::find_if(mesh.vertices.begin(), mesh.vertices.end(), [](const auto& v) {
                const auto within = [](float at) { return at > 4.0f && at < 28.0f; };
                return v.mat_id != kRock && v.mat_id != kOre && v.mat_id != kIce && within(v.x) && within(v.y) &&
                       within(v.z);
            });
            if (masonry == mesh.vertices.end()) continue;
            ++places;
            geometry::SdfEditDelta dig{};
            dig.kind = geometry::SdfEditKind::CarveSphere;
            dig.local_center_mm = {std::llround(1000.0f * masonry->x), std::llround(1000.0f * masonry->y),
                                   std::llround(1000.0f * masonry->z)};
            dig.radius_mm = 1500;
            after.apply_chunk_edit(c, dig);
            std::map<std::array<float, 3>, std::uint16_t> was_there;
            for (const auto& v : mesh.vertices)
                was_there[{v.x, v.y, v.z}] = v.mat_id;
            const auto& rock = runtime::detail::rock_palette(before.ensure_plan(c.x, c.y, c.z)->geo.rock_id);
            for (const auto& v : after.extract_chunk_raw_surface(c).vertices) {
                const Vec3Mm at{c.x * kChunkExtentMm + std::llround(1000.0f * v.x),
                                c.y * kChunkExtentMm + std::llround(1000.0f * v.y),
                                c.z * kChunkExtentMm + std::llround(1000.0f * v.z)};
                std::uint16_t was = 0u;
                const float deep_mm = -1000.0f * before.eval_world_sdf_global_mm(at, &was);
                const float far = std::hypot(v.x - masonry->x, v.y - masonry->y, v.z - masonry->z);
                if (far > 3.0f) {
                    const auto same = was_there.find({v.x, v.y, v.z});
                    if (same == was_there.end()) continue;
                    ++around;
                    changed_around += same->second != v.mat_id;
                } else if (far < 1.7f && deep_mm > 300.0f && was != kOre && was != kIce) {
                    ++inside;
                    other += v.mat_id != kRock || v.r != rock[0] || v.g != rock[1] || v.b != rock[2];
                }
            }
        }
    }
    std::cout << "[INFO] 5.22e " << places << " places with masonry or flowstone, " << inside << " points inside\n";
    CHECK_MSG(places >= 5u && inside >= 50u && other == 0u && around >= 10'000u && changed_around == 0u,
              "5.22e in " + std::to_string(places) + " places, of " + std::to_string(inside) + " points inside " +
                  std::to_string(other) + " do not show the rock, and of " + std::to_string(around) + " around them " +
                  std::to_string(changed_around) + " show another material than before");
}

// What a picture shows of the rock around the eyes: triangles that turn their front to them
struct AroundTheEyes {
    std::vector<Triangle> near;

    AroundTheEyes(Play& p, float reach_m) {
        std::vector<render::GpuPresentationVertex> verts;
        std::vector<std::uint32_t> indices;
        render::SceneLightsUbo lights{};
        p.st.build_render_scene(2.5f, p.lx, p.ly, p.lz, 0.0f, 0.0f, 0.0f, 0.0f, verts, indices, lights);
        const Point eye{p.lx, p.ly, p.lz};
        for (std::size_t i = 0; i + 2u < indices.size(); i += 3u) {
            Triangle t{};
            for (std::size_t k = 0; k < 3u; ++k) {
                const auto& v = verts[indices[i + k]];
                t[k] = {v.x - eye[0], v.y - eye[1], v.z - eye[2]};
            }
            bool beside = false;
            for (std::size_t a = 0; a < 3u; ++a)
                beside = beside || std::min({t[0][a], t[1][a], t[2][a]}) > reach_m ||
                         std::max({t[0][a], t[1][a], t[2][a]}) < -reach_m;
            if (!beside) near.push_back(t);
        }
    }

    // How far from `eye`, seen from the eyes of the player, each of them is that lies on the way
    template <typename Take> void along(Point eye, Point way, Take take) const {
        for (const auto& [a, b, c] : near) {
            const Point e1{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            const Point p{way[1] * e2[2] - way[2] * e2[1], way[2] * e2[0] - way[0] * e2[2],
                          way[0] * e2[1] - way[1] * e2[0]};
            const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
            if (det < 1e-7f) continue; // From behind, or along it
            const Point s{eye[0] - a[0], eye[1] - a[1], eye[2] - a[2]};
            const float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) / det;
            const Point q{s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
            const float v = (way[0] * q[0] + way[1] * q[1] + way[2] * q[2]) / det;
            const float far = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
            // In the corner of a picture what is nearer than this is cut off
            constexpr float kFrom = 1.66f * render::kPlayerNearPlaneM;
            if (u >= -1e-4f && v >= -1e-4f && u + v <= 1.0001f && far > kFrom) take(far);
        }
    }
};

// Looks to all sides from places around the eyes of the player, and how many of them go through the rock
struct Looks {
    static constexpr float kNear = 1.3f, kReach = 2.5f;
    std::size_t eyes = 0, rays = 0, through = 0;
    std::size_t fine = 0; // Something is drawn within 6 cm of where the rock begins, as cells of 256 mm do

    using Places = std::array<bool, 27>;
    static Point place(std::size_t i) {
        const auto aside = [](std::size_t k) { return 0.3f * (static_cast<float>(k % 3u) - 1.0f); };
        return {aside(i), aside(i / 3u), aside(i / 9u)};
    }
    static Places open_places(Play& p) {
        Places open{};
        for (std::size_t i = 0; i < open.size(); ++i) {
            const Point x = place(i);
            open[i] = p.st.eval_local_sdf(p.lx + x[0], p.ly + x[1], p.lz + x[2]) >= 0.16f; // The body keeps that
        }
        return open;
    }

    static Places only_the_eyes() {
        Places one{};
        one[13] = true;
        return one;
    }

    void around(Play& p) { around(p, 50, open_places(p)); }
    void around(Play& p, int count, const Places& places) {
        const AroundTheEyes picture(p, kReach);
        for (std::size_t e = 0; e < places.size(); ++e)
            if (places[e]) from(p, picture, place(e), count);
    }

    // Places up to `wide` metres from the player that are as near to the rock as the body comes
    template <typename Take> static void close_to_rock(Play& p, double wide, int most, Take take) {
        const auto spread = [&](int k, double by) {
            return static_cast<float>(2.0 * wide * (std::fmod(k * by, 1.0) - 0.5));
        };
        for (int k = 1, found = 0; k < 2'000 && found < most; ++k) {
            const Point x{spread(k, 0.8191725134), spread(k, 0.6710436067), spread(k, 0.5497004779)};
            const float open = p.st.eval_local_sdf(p.lx + x[0], p.ly + x[1], p.lz + x[2]);
            if (open < 0.16f || open > 0.19f) continue;
            ++found;
            take(x);
        }
    }

    // To all sides from where the picture is taken when the eyes are at `x`, seen from the player
    void from(Play& p, const AroundTheEyes& picture, Point x, int count) {
        const auto open_at = [&](Point at) { return p.st.eval_local_sdf(p.lx + at[0], p.ly + at[1], p.lz + at[2]); };
        const auto view = p.st.view_from(p.lx + x[0], p.ly + x[1], p.lz + x[2]);
        const Point eye{view[0] - p.lx, view[1] - p.ly, view[2] - p.lz};
        ++eyes;
        for (int i = 0; i < count; ++i) {
            const float h = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
            const float r = std::sqrt(1.0f - h * h), turn = 2.3999632f * static_cast<float>(i);
            const Point look{r * std::cos(turn), h, r * std::sin(turn)};
            // The rock it meets, when that is 60 cm thick: a thinner sheet slips through cells of 256 mm.
            const auto open_on = [&](float far) {
                return open_at({eye[0] + far * look[0], eye[1] + far * look[1], eye[2] + far * look[2]});
            };
            float rock = 0.0f, open = 1.0f;
            while (rock < kNear && (open = open_on(rock)) > 0.0f)
                rock += std::max(0.8f * open, 0.01f);
            float deep = open, thin = open;
            for (float in = 0.1f; in < 0.65f; in += 0.1f) {
                const float there = open_on(rock + in);
                deep = std::min(deep, there);
                thin = std::max(thin, there);
            }
            if (thin > 0.0f || deep > -0.3f) continue;
            ++rays;
            float seen = kReach, beside = kReach;
            picture.along(eye, look, [&](float far) {
                seen = std::min(seen, far);
                beside = std::min(beside, std::fabs(far - rock));
            });
            through += seen > rock + 0.5f;
            fine += beside < 0.06f;
        }
    }
};

// 5.22f Who stands in a hole that they dug, or less than a metre beside it, sees its rock all around, and not through
// it into the next room: when all is there, while they dig on, and on the way from one chunk into the next.
void who_digs_stands_in_rock() {
    Looks settled, beside, digging, close_by, before, behind;
    std::size_t holes = 0, borders = 0;
    double slowest_ms = 0.0;
    for (const std::uint64_t seed : {42ull, 777ull, 2026ull}) {
        Play p(seed);
        InfiniteWorldStreamer untouched(seed128_from_u64(0ull, seed), 0u);
        const auto go_on = [&] { p.st.update_player(p.lx, p.ly, p.lz, 0.0f, 0.0f, 0.0f, false); };
        const auto settle = [&] {
            go_on();
            const auto from = std::chrono::steady_clock::now();
            p.st.flush_streaming();
            const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - from;
            slowest_ms = std::max(slowest_ms, took.count());
        };
        p.st.teleport_to_chunk(0, 0, 0, p.lx, p.ly, p.lz, true);
        const Point from{p.lx, p.ly, p.lz};
        for (std::size_t i = 0, here = 0; i < 12u && here < 3u; ++i) {
            const float yaw = 0.3f + 2.4f * static_cast<float>(i);
            const Point way{std::cos(0.1f) * std::cos(yaw), std::sin(0.1f), std::cos(0.1f) * std::sin(yaw)};
            const auto stand = [&](float at) {
                p.lx = from[0] + at * way[0];
                p.ly = from[1] + at * way[1];
                p.lz = from[2] + at * way[2];
            };
            stand(0.0f);
            ChunkCoord3D c{};
            for (int digs = 0; digs < 4 && p.dig(yaw, 0.1f, c);)
                ++digs;
            // As deep in what was rock as the player can stand
            const auto was = [&](Point x) {
                return untouched.eval_world_sdf_global_mm(
                    {std::llround(1000.0f * x[0]), std::llround(1000.0f * x[1]), std::llround(1000.0f * x[2])});
            };
            float deep = 0.0f, mouth = 0.0f;
            for (float at = 0.5f; at < 26.0f; at += 0.1f) {
                const Point x{from[0] + at * way[0], from[1] + at * way[1], from[2] + at * way[2]};
                if (std::min({x[0], x[1], x[2]}) < 0.5f || std::max({x[0], x[1], x[2]}) > 32.2f) break;
                if (p.st.eval_local_sdf(x[0], x[1], x[2]) < 0.35f) {
                    if (deep > 0.0f) break;
                    continue;
                }
                if (mouth == 0.0f && was(x) < 0.0f) mouth = at;
                if (was(x) < -0.4f) deep = at;
            }
            if (deep == 0.0f) continue;
            ++here;
            ++holes;
            for (const float back : {0.7f, 0.0f}) {
                stand(deep - back);
                settle();
                settled.around(p);
            }
            // Before its mouth: in a brick that the digging did not touch, less than a metre from one that it did
            stand(mouth);
            const Point rim{p.lx, p.ly, p.lz};
            const auto as_it_was = [&](Point x) { return p.st.eval_local_sdf(x[0], x[1], x[2]) == was(x); };
            const auto in_untouched_brick = [&](Point x) {
                constexpr float kBrickM = static_cast<float>(kBrickExtentMm) * 0.001f;
                bool untouched_there = true;
                for (int point = 0; point < 27 && untouched_there; ++point) {
                    const auto in = [&](std::size_t axis, int n) {
                        return (std::floor(x[axis] / kBrickM) + 0.25f * static_cast<float>(1 + n % 3)) * kBrickM;
                    };
                    untouched_there = as_it_was({in(0u, point), in(1u, point / 3), in(2u, point / 9)});
                }
                return untouched_there;
            };
            for (int k = 0, looked = 0; k < 1331 && looked < 5; ++k) {
                const int at = k * 300 % 1331;
                const auto aside = [](int n) { return 0.5f * static_cast<float>(n % 11 - 5); };
                const Point x{rim[0] + aside(at), rim[1] + aside(at / 11), rim[2] + aside(at / 121)};
                if (std::min({x[0], x[1], x[2]}) < 1.6f || std::max({x[0], x[1], x[2]}) > 31.1f) continue;
                if (was(x) < 0.35f || was(x) > 0.8f || !in_untouched_brick(x)) continue;
                bool changed = false;
                for (int corner = 0; corner < 8; ++corner) {
                    const auto by = [&](int bit) { return (corner & bit) != 0 ? 0.95f : -0.95f; };
                    changed = changed || !as_it_was({x[0] + by(1), x[1] + by(2), x[2] + by(4)});
                }
                if (!changed) continue;
                ++looked;
                p.lx = x[0];
                p.ly = x[1];
                p.lz = x[2];
                settle();
                beside.around(p, 500, Looks::only_the_eyes());
            }
            stand(deep);
            settle();
            const Looks::Places stood_in = Looks::open_places(p); // What they dig now is open later
            if (!p.dig(yaw + 1.0f, 0.1f, c)) continue;
            for (int k = 0; k < 8; ++k) {
                go_on();
                digging.around(p, 12, stood_in);
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            }
            std::vector<Point> places;
            Looks::close_to_rock(p, 1.2, 3,
                                 [&](Point x) { places.push_back({p.lx + x[0], p.ly + x[1], p.lz + x[2]}); });
            for (const Point x : places) {
                p.lx = x[0];
                p.ly = x[1];
                p.lz = x[2];
                settle();
                const AroundTheEyes picture(p, Looks::kReach);
                Looks::close_to_rock(p, 0.3, 20, [&](Point at) { close_by.from(p, picture, at, 60); });
            }
        }

        // A hole through the border to the next chunk, in rock that is whole for two metres around it
        for (std::int64_t i = 0; i < 81; ++i) {
            const Vec3Mm mid{kChunkExtentMm, 4'000 + 3'000 * (i % 9), 4'000 + 3'000 * (i / 9)};
            if (untouched.eval_world_sdf_global_mm(mid) > -3.2f) continue;
            ++borders;
            p.st.teleport_to_chunk(0, 0, 0, p.lx, p.ly, p.lz, true);
            geometry::SdfEditDelta dig{};
            dig.kind = geometry::SdfEditKind::CarveSphere;
            dig.radius_mm = 1150;
            dig.local_center_mm = {kChunkExtentMm - 500, mid.y, mid.z};
            p.st.apply_chunk_edit({0, 0, 0}, dig);
            dig.local_center_mm = {500, mid.y, mid.z};
            p.st.apply_chunk_edit({1, 0, 0}, dig);
            p.lx = static_cast<float>(kChunkExtentMm) * 0.001f - 0.2f;
            p.ly = static_cast<float>(mid.y) * 0.001f;
            p.lz = static_cast<float>(mid.z) * 0.001f;
            settle();
            before.around(p);
            p.lx += 0.4f;
            go_on(); // The patch is still that of the last chunk
            CHECK(p.st.origin_chunk().x == 1);
            behind.around(p);
            break;
        }
    }
    const auto fine_of = [](const Looks& l) {
        return 100.0 * static_cast<double>(l.fine) / static_cast<double>(std::max<std::size_t>(l.rays, 1u));
    };
    std::cout << "[INFO] 5.22f in " << holes << " holes, of " << settled.rays << " looks at the rock from "
              << settled.eyes << " places " << settled.through << " go through it, " << fine_of(settled)
              << " % meet it where it is; of " << beside.rays << " from " << beside.eyes << " places beside them "
              << beside.through << " go through it, " << fine_of(beside) << " %, of " << close_by.rays << " from "
              << close_by.eyes << " places close to the rock " << close_by.through << "; while digging on "
              << digging.through << " of " << digging.rays << "; before a border " << before.through << " of "
              << before.rays << ", " << fine_of(before) << " %, behind it " << behind.through << " of " << behind.rays
              << ", " << fine_of(behind) << " %; the rock is there after " << slowest_ms << " ms\n";
    CHECK_MSG(holes >= 8u && settled.rays >= 6'000u && settled.through == 0u && digging.rays >= 2'000u &&
                  digging.through == 0u && beside.rays >= 2'000u && beside.through == 0u && fine_of(beside) > 80.0 &&
                  close_by.rays >= 5'000u && close_by.through == 0u,
              "5.22f in " + std::to_string(holes) + " holes that the player dug, of " + std::to_string(settled.rays) +
                  " looks at the rock around " + std::to_string(settled.through) + " go through it, of " +
                  std::to_string(beside.rays) + " beside them " + std::to_string(beside.through) + " (" +
                  std::to_string(fine_of(beside)) + " % meet it where it is), of " + std::to_string(close_by.rays) +
                  " close to the rock " + std::to_string(close_by.through) + ", while they dig on " +
                  std::to_string(digging.through) + " of " + std::to_string(digging.rays));
    CHECK_MSG(borders >= 2u && before.rays >= 500u && behind.rays >= 500u && before.through + behind.through == 0u &&
                  fine_of(before) > 70.0 && fine_of(behind) > 70.0,
              "5.22f in " + std::to_string(borders) + " holes through a border " +
                  std::to_string(before.through + behind.through) + " of " + std::to_string(before.rays + behind.rays) +
                  " looks go through the rock; of those before it " + std::to_string(fine_of(before)) +
                  " % meet the rock where it is, of those behind it " + std::to_string(fine_of(behind)) + " %");
}

// 5.22g What is in view goes to the graphics card first, at the start all of it in one picture. What only throws its
// shadow into the view, or lies behind the player, waits for it, and then follows two in a picture.
void in_view_goes_up_first() {
    Play p(42u);
    for (int i = 0; i < 4; ++i) {
        p.frame();
        p.st.flush_streaming();
    }
    p.uploads_per_frame = 0u;
    p.frame();
    const auto all = p.card.has;
    // To the east, 90 degrees wide
    constexpr float kNearM = 0.1f, kFarM = 256.0f, kDepth = kFarM / (kFarM - kNearM);
    std::array<float, 16> view{};
    view[8] = -1.0f, view[12] = p.lz;
    view[5] = -1.0f, view[13] = p.ly;
    view[2] = kDepth, view[14] = -kDepth * (p.lx + kNearM);
    view[3] = 1.0f, view[15] = -p.lx;
    p.view = &view;
    p.uploads_per_frame = kUploadsPerFrame;
    const ChunkCoord3D o = p.st.origin_chunk();
    const auto count = [&](const auto& chunks, bool ahead) {
        return std::count_if(chunks.begin(), chunks.end(), [&](const auto& state) {
            const auto& k = state.first;
            const std::int64_t x = k.cx - o.x;
            return ahead ? x >= 1 && std::max(std::llabs(k.cy - o.y), std::llabs(k.cz - o.z)) <= x : x <= -1;
        });
    };
    const auto ahead = count(all, true), behind = count(all, false);
    for (const bool starts : {true, false}) {
        p.card = {};
        p.starts = starts;
        int pictures = 0, first_ahead = 0, too_many = 0, too_early = 0;
        for (; pictures < 100 && count(p.card.has, false) < behind; ++pictures) {
            p.frame();
            const auto there = count(p.card.has, true);
            if (pictures == 0) first_ahead = static_cast<int>(there);
            too_many += (pictures > 0 || !starts) && p.card.uploads > kUploadsPerFrame;
            too_early += there < ahead && count(p.card.has, false) > 0;
        }
        const std::string text = std::string(starts ? "at the start " : "later ") + std::to_string(first_ahead) +
                                 " of " + std::to_string(ahead) + " chunks ahead go up in the first picture, all and " +
                                 std::to_string(behind) + " behind in " + std::to_string(pictures) + "; in " +
                                 std::to_string(too_many) + " pictures too many go up, in " +
                                 std::to_string(too_early) + " one behind before all ahead";
        std::cout << "[INFO] 5.22g " << text << "\n";
        CHECK_MSG(ahead >= 5 && behind >= 5 && (!starts || first_ahead == ahead) && too_many == 0 && too_early == 0 &&
                      count(p.card.has, true) == ahead && count(p.card.has, false) == behind,
                  "5.22g " + text);
    }
}

// 5.22h What was let go of is forgotten, so that a step takes as long after an hour of walking as after a minute.
void what_is_gone_is_forgotten() {
    using world::streaming::StreamableKind;
    using world::streaming::StreamItemKey;
    world::streaming::StreamDirector director(8u, 8u);
    std::size_t evicted = 0u, most = 0u;
    for (std::uint64_t step = 1; step <= 300u; ++step) {
        director.begin_frame(step);
        most = std::max(most, director.known());
        const ChunkCoord3D here{static_cast<std::int64_t>(step), 0, 0};
        director.request(StreamItemKey{.kind = StreamableKind::ChunkPlan, .chunk = here});
        director.request(StreamItemKey{.kind = StreamableKind::ChunkMeshLod1, .chunk = here, .lod = 1u});
        for (const StreamItemKey& key : director.pop_queued(4u))
            director.mark_ready_to_commit(key, 1'024u);
        (void)director.commit_barrier();
        evicted += director.evict_to_budget().size();
    }
    CHECK_MSG(evicted == 2u * (300u - 8u) && most == 16u, "5.22h " + std::to_string(evicted) +
                                                              " are let go of, and at most " + std::to_string(most) +
                                                              " are known");
}

} // namespace

// 5.22 The player sees no holes in the rock: not where they dig, not where levels of detail meet, and not while the
// world loads (§7.2, §7.4).
void rock_without_holes() {
    dug_chunks_stay_in_the_picture();
    chunks_stay_when_they_come_near();
    levels_meet_without_a_gap();
    near_and_in_view_first();
    in_view_goes_up_first();
    dug_rock_shows_what_is_inside();
    who_digs_stands_in_rock();
    what_is_gone_is_forgotten();
}

} // namespace islwe::tests
