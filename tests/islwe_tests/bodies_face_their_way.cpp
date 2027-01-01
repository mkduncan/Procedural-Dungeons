#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/render/render_types.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/population.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace islwe::tests {

namespace {

using runtime::InfiniteWorldStreamer;
using runtime::InteractiveKind;
using world::RealizationTier;
using Vertices = std::vector<render::GpuPresentationVertex>;

constexpr double kPi = 3.141592653589793;

struct Picture {
    Vertices verts;
    std::vector<std::uint32_t> indices;
};

// What the one body that stands in the picture `with` and not in `without` adds to it
Picture body_of(const Picture& with, const Picture& without) {
    Picture body;
    if (with.verts.size() <= without.verts.size()) return body;
    const std::size_t n = with.verts.size() - without.verts.size();
    std::size_t from = 0;
    while (from < without.verts.size() && with.verts[from].x == without.verts[from].x &&
           with.verts[from].y == without.verts[from].y && with.verts[from].z == without.verts[from].z)
        ++from;
    const auto begin = with.verts.begin() + static_cast<std::ptrdiff_t>(from);
    body.verts.assign(begin, begin + static_cast<std::ptrdiff_t>(n));
    for (const std::uint32_t i : with.indices)
        if (i >= from && i < from + n) body.indices.push_back(i - static_cast<std::uint32_t>(from));
    return body;
}

double off_by_deg(double a, double b) {
    return std::abs(std::remainder(a - b, 2.0 * kPi)) * 180.0 / kPi;
}

struct Place {
    world::World w;
    InfiniteWorldStreamer st;
    runtime::FpsControllerState ctrl{};
    float lx{16.384f}, ly{12.0f}, lz{16.384f};

    explicit Place(std::uint64_t seed)
        : w(world::World::create(seed128_from_u64(0ull, seed),
                                 *config::resolve_rule_stack("default", seed128_from_u64(0ull, seed)))),
          st(w.Omega.master_seed, 1u, 0u, 256u) {
        st.set_walk_tiles(true);
        st.set_attached_world(&w);
    }

    void go_to(ChunkCoord3D c) {
        st.teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, true);
        step();
        step();
    }

    void step() {
        st.update_player(lx, ly, lz, 0.0f, 0.0f, 0.0f, true);
        st.register_spawn_window();
        st.step_living_entities(lx, ly, lz, ctrl, 0.05f);
        w.Omega.now.ticks += kEnvStepTicks20Hz;
    }

    [[nodiscard]] Picture picture(float time_s = 2.5f) {
        Picture p;
        render::SceneLightsUbo lights{};
        st.build_render_scene(time_s, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, p.verts, p.indices, lights);
        return p;
    }
};

// The picture of a body that looks to the east is that of one that looks to the north, a quarter turn clockwise. The
// same for every other way, and for everybody who walks, swims or flies.
void bodies_turn_as_the_camera_does() {
    Place p(42u);
    p.ctrl.free_fly = true;
    p.go_to({0, 0, 0});
    auto& all = p.w.E.population.inhabitants;
    CHECK(!all.empty());
    world::Inhabitant body = all.front();
    all.clear();
    p.w.E.population.things.clear();
    const ChunkCoord3D o = p.st.origin_chunk();
    const float at_x = p.lx, at_y = p.ly - 1.2f, at_z = p.lz - 3.0f;
    body.pos_mm = {o.x * kChunkExtentMm + std::llround(at_x * 1000.0),
                   o.y * kChunkExtentMm + std::llround(at_y * 1000.0),
                   o.z * kChunkExtentMm + std::llround(at_z * 1000.0)};
    body.id = {1u, 1u}; // Nobody whom the world has seen before
    body.active = true;
    body.level = RealizationTier::R4;
    const Picture empty = p.picture();

    std::size_t compared = 0;
    for (const auto& [kind, subtypes] : {std::pair{InteractiveKind::NpcExplorer, 3},
                                         {InteractiveKind::HostilePredator, 2},
                                         {InteractiveKind::FaunaCreature, 6}}) {
        for (int subtype = 0; subtype < subtypes; ++subtype) {
            Vertices north;
            float worst_mm = 0.0f;
            for (int turn = 0; turn < 16; ++turn) {
                body.kind = kind;
                body.subtype = static_cast<std::uint8_t>(subtype);
                body.yaw = static_cast<float>(turn) * static_cast<float>(kPi / 8.0);
                all.assign(1, body);
                const Vertices drawn = body_of(p.picture(), empty).verts;
                CHECK(!drawn.empty() && (turn == 0 || drawn.size() == north.size()));
                if (drawn.empty() || (turn > 0 && drawn.size() != north.size())) return;
                if (turn == 0) north = drawn;
                const float c = std::cos(body.yaw), s = std::sin(body.yaw);
                for (std::size_t i = 0; i < drawn.size(); ++i) {
                    const float x = north[i].x - at_x, z = north[i].z - at_z;
                    worst_mm = std::max({worst_mm, 1000.0f * std::abs(drawn[i].x - at_x - (x * c - z * s)),
                                         1000.0f * std::abs(drawn[i].z - at_z - (x * s + z * c)),
                                         1000.0f * std::abs(drawn[i].y - north[i].y)});
                }
                compared += drawn.size();
            }
            CHECK_MSG(worst_mm <= 2.0f, "5.21 a body of kind " + std::to_string(static_cast<int>(kind)) + "/" +
                                            std::to_string(subtype) +
                                            " does not turn as the camera: " + std::to_string(worst_mm) + " mm off");
        }
    }
    CHECK(compared > 10'000u);

    // A fish and a salamander bend as they swim, and their skin does not tear.
    for (int subtype = 0; subtype < 2; ++subtype) {
        body.subtype = static_cast<std::uint8_t>(subtype);
        body.yaw = 0.0f;
        std::vector<std::pair<float, float>> lengths; // The shortest and the longest of each edge over one beat
        for (int k = 0; k < 12; ++k) {
            const float time_s = 2.5f + 0.07f * static_cast<float>(k);
            all.clear();
            const Picture without = p.picture(time_s);
            all.assign(1, body);
            const Picture fish = body_of(p.picture(time_s), without);
            CHECK(!fish.indices.empty() && (k == 0 || fish.indices.size() == lengths.size()));
            if (fish.indices.empty() || (k > 0 && fish.indices.size() != lengths.size())) return;
            lengths.resize(fish.indices.size(), {1e9f, 0.0f});
            for (std::size_t i = 0; i < lengths.size(); ++i) {
                const auto& a = fish.verts[fish.indices[i]];
                const auto& b = fish.verts[fish.indices[i % 3u == 2u ? i - 2u : i + 1u]];
                const float far = std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
                lengths[i] = {std::min(lengths[i].first, far), std::max(lengths[i].second, far)};
            }
        }
        float worst_mm = 0.0f;
        for (const auto& [shortest, longest] : lengths)
            worst_mm = std::max(worst_mm, 1000.0f * (longest - shortest));
        std::cout << "[INFO] 5.21 the skin of fauna " << subtype << " stretches by " << worst_mm << " mm at most\n";
        CHECK_MSG(worst_mm <= 40.0f, "5.21 the skin of fauna " + std::to_string(subtype) + " tears: an edge gets " +
                                         std::to_string(worst_mm) + " mm longer");
    }
}

// Whoever walks looks where it goes, in the pictures between two steps too, and goes there bit by bit.
void bodies_look_where_they_go() {
    constexpr int kPictures = 4; // For each step
    std::size_t walking = 0, turned = 0, jumps = 0;
    double worst_deg = 0.0;
    std::string where;
    for (const std::uint64_t seed : {42ull, 777ull, 2026ull}) {
        Place p(seed);
        for (const ChunkCoord3D c : {ChunkCoord3D{0, 0, 0}, {0, -1, 1}, {-1, 0, -1}}) {
            p.ctrl.free_fly = c.y == 0; // In the others they hunt
            p.ctrl.health_hp = 100.0f;
            p.ctrl.is_dead = false;
            p.go_to(c);
            std::map<StableId, Vec3Mm> before;
            for (int step = 0; step < 80; ++step) {
                p.step();
                std::map<StableId, Vec3Mm> now;
                for (const auto& e : p.w.E.population.inhabitants) {
                    const bool living = e.kind == InteractiveKind::NpcExplorer ||
                                        e.kind == InteractiveKind::FaunaCreature ||
                                        e.kind == InteractiveKind::HostilePredator;
                    if (!living || !e.active || e.level < RealizationTier::R3) continue;
                    now[e.id] = e.pos_mm;
                    const auto was = before.find(e.id);
                    if (was == before.end()) continue;
                    const double dx = static_cast<double>(e.pos_mm.x - was->second.x),
                                 dy = static_cast<double>(e.pos_mm.y - was->second.y),
                                 dz = static_cast<double>(e.pos_mm.z - was->second.z);
                    const double far_mm = std::sqrt(dx * dx + dy * dy + dz * dz), ground_mm = std::hypot(dx, dz);
                    if (far_mm > 300.0) continue; // Somebody put it there
                    Vec3Mm last = was->second;
                    for (int k = 1; k <= kPictures; ++k) {
                        const auto at = p.st.body_in_picture(e.id, static_cast<float>(k) / kPictures);
                        if (!at) {
                            ++jumps;
                            continue;
                        }
                        const double sx = static_cast<double>(at->at_mm.x - last.x),
                                     sy = static_cast<double>(at->at_mm.y - last.y),
                                     sz = static_cast<double>(at->at_mm.z - last.z);
                        jumps += std::sqrt(sx * sx + sy * sy + sz * sz) > far_mm / kPictures + 2.0;
                        last = at->at_mm;
                        if (ground_mm < 20.0) continue; // 0.4 m/s
                        const double off = off_by_deg(at->front, std::atan2(dx, -dz));
                        ++walking;
                        turned += off > 10.0;
                        if (off > worst_deg) {
                            worst_deg = off;
                            where = " in seed " + std::to_string(seed) + ", step " + std::to_string(step);
                        }
                    }
                    jumps += !(last == e.pos_mm);
                }
                before = std::move(now);
            }
        }
    }
    std::cout << "[INFO] 5.21 " << walking << " pictures of bodies that walk: the front is off their way by "
              << worst_deg << " degrees at most" << where << "\n";
    CHECK_MSG(walking >= 5'000u && turned == 0u && jumps == 0u,
              "5.21 of " + std::to_string(walking) + " pictures " + std::to_string(turned) +
                  " show a body that looks away from its way, by " + std::to_string(worst_deg) + " degrees" + where +
                  ", and " + std::to_string(jumps) + " one that jumps");
}

} // namespace

// 5.21 People and animals look where they go, and their pictures between two steps lie on their way (§12.2).
void bodies_face_their_way() {
    bodies_turn_as_the_camera_does();
    bodies_look_where_they_go();
}

} // namespace islwe::tests
