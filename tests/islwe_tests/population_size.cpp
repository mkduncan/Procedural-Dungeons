// Experiment for 3.6.0, never merged: how many creatures, things and heaps
// there are, and what they cost in a save.
#include "test_harness.hpp"

#include "infinite_world.hpp"
#include "infinite_world_internal.hpp"

#include "islwe/config/config.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/population.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace islwe::runtime {

struct SizeExperiment {
    static void spawn(InfiniteWorldStreamer& st, ChunkCoord3D c, std::vector<WorldInteractiveEntity>& ents,
                      std::vector<LivePhysicsProp>& props) {
        const auto plan = st.ensure_plan(c.x, c.y, c.z);
        std::lock_guard<std::mutex> lk(st.cache_mtx_);
        auto e = std::exchange(st.entities_, {});
        auto p = std::exchange(st.physics_props_, {});
        auto s = std::exchange(st.spawned_entity_chunks_, {});
        const ChunkCoord3D o = std::exchange(st.origin_chunk_, c);
        st.spawn_chunk_entities_locked(*plan);
        ents = std::exchange(st.entities_, std::move(e));
        props = std::exchange(st.physics_props_, std::move(p));
        st.spawned_entity_chunks_ = std::move(s);
        st.origin_chunk_ = o;
    }
};

} // namespace islwe::runtime

namespace islwe::tests {

namespace {

using namespace runtime;

world::InhabitantState state_of(const WorldInteractiveEntity& e) {
    world::InhabitantState s;
    s.id = e.id;
    s.pos_mm = e.pos_mm;
    s.base_mm = e.base_mm;
    s.vx = e.vx;
    s.vy = e.vy;
    s.vz = e.vz;
    s.yaw = e.yaw;
    s.hp = e.hp;
    s.windup_s = e.windup_s;
    s.attack_cooldown_s = e.attack_cooldown_s;
    s.vocal_cooldown_s = e.vocal_cooldown_s;
    s.walk_cycle_phase = e.walk_cycle_phase;
    s.alert_hold_s = e.alert_hold_s;
    s.idle_pause_s = e.idle_pause_s;
    s.nav_repath_timer_s = e.nav_repath_timer_s;
    s.last_target_mm = e.last_target_mm;
    s.patrol_idx = e.patrol_idx;
    s.nav_wp_idx = e.nav_wp_idx;
    s.nav_waypoints_mm = e.nav_waypoints_mm;
    s.nav_on_tiles = e.nav_on_tiles;
    s.nav_off_tiles_s = e.nav_off_tiles_s;
    s.nav_stuck = e.nav_stuck;
    s.nav_follow_s = e.nav_follow_s;
    s.nav_from_mm = e.nav_from_mm;
    s.nav_goal_mm = e.nav_goal_mm;
    s.last_seen_feet_mm = e.last_seen_feet_mm;
    s.active = e.active;
    s.toggled = e.toggled;
    s.alerted_sight = e.alerted_sight;
    s.alerted_sound = e.alerted_sound;
    s.scent_hold_s = e.scent_hold_s;
    s.scent_goal_mm = e.scent_goal_mm;
    s.combat_swing = e.combat_swing;
    s.hit_delivered_this_arc = e.hit_delivered_this_arc;
    return s;
}

world::LooseThingState state_of(const LivePhysicsProp& p) {
    world::LooseThingState s;
    s.id = p.body.id;
    s.pos_mm = p.body.pos_mm;
    s.prev_pos_mm = p.body.prev_pos_mm;
    s.vel_mm_s = p.body.vel_mm_s;
    s.orient_q16 = p.body.orient_q16;
    s.ang_vel_mrad_s = p.body.ang_vel_mrad_s;
    s.yaw = p.yaw;
    s.pitch_tilt = p.pitch_tilt;
    s.roll_tilt = p.roll_tilt;
    s.tension_mN = p.tether.tension_mN;
    s.lit = p.lit;
    s.active = p.active;
    s.grounded = p.body.grounded;
    s.sleeping = p.body.sleeping;
    return s;
}

struct Counts {
    std::size_t chunks{0}, people{0}, predators{0}, animals{0}, flora{0}, finds{0}, machines{0}, lanterns{0}, crates{0},
        boulders{0};
    void add(const std::vector<WorldInteractiveEntity>& ents, const std::vector<LivePhysicsProp>& props) {
        ++chunks;
        for (const auto& e : ents) {
            switch (e.kind) {
            case InteractiveKind::NpcExplorer:
                ++people;
                break;
            case InteractiveKind::HostilePredator:
                ++predators;
                break;
            case InteractiveKind::FaunaCreature:
                ++animals;
                break;
            case InteractiveKind::HarvestableFlora:
                ++flora;
                break;
            case InteractiveKind::CollectibleArtifact:
            case InteractiveKind::CollectibleMap:
            case InteractiveKind::CollectibleOre:
            case InteractiveKind::CollectibleOil:
                ++finds;
                break;
            default:
                ++machines;
            }
        }
        for (const auto& p : props)
            ++(p.kind == PhysicsPropKind::HangingLantern ? lanterns
               : p.kind == PhysicsPropKind::SupplyCrate  ? crates
                                                         : boulders);
    }
    [[nodiscard]] std::size_t ents() const { return people + predators + animals + flora + finds + machines; }
    [[nodiscard]] std::size_t movers() const { return people + predators + animals; }
    [[nodiscard]] std::size_t props() const { return lanterns + crates + boulders; }
};

std::string text(const Counts& n) {
    return std::to_string(n.chunks) + " rooms: people=" + std::to_string(n.people) +
           " predators=" + std::to_string(n.predators) + " animals=" + std::to_string(n.animals) +
           " flora=" + std::to_string(n.flora) + " finds=" + std::to_string(n.finds) +
           " machines=" + std::to_string(n.machines) + " lanterns=" + std::to_string(n.lanterns) +
           " crates=" + std::to_string(n.crates) + " boulders=" + std::to_string(n.boulders);
}

constexpr double kSprintMPerS = 5.4;
constexpr double kWalkMPerS = 3.2;

} // namespace

void population_size(std::uint64_t first, std::uint64_t last) {
    for (std::uint64_t seed = first; seed <= last; ++seed) {
        InfiniteWorldStreamer st(seed128_from_u64(0ull, seed), 1u, 0u, 256u);
        std::vector<WorldInteractiveEntity> ents;
        std::vector<LivePhysicsProp> props;
        Counts window, near;
        for (std::int64_t z = -2; z <= 2; ++z)
            for (std::int64_t y = -2; y <= 2; ++y)
                for (std::int64_t x = -2; x <= 2; ++x) {
                    SizeExperiment::spawn(st, {x, y, z}, ents, props);
                    window.add(ents, props);
                    if (std::max({std::llabs(x), std::llabs(y), std::llabs(z)}) <= 1) near.add(ents, props);
                }
        std::cout << "[WINDOW] seed " << seed << " " << text(window) << "\n[NEAR] seed " << seed << " " << text(near)
                  << "\n";

        // An hour through open passages, to the room that was seen least
        const auto borders = static_cast<int>(3600.0 * kSprintMPerS / 32.768);
        std::map<ChunkCoord3D, int> seen;
        std::set<ChunkCoord3D> stepped, streamed;
        std::vector<ChunkCoord3D> path;
        ChunkCoord3D c{};
        std::uint64_t r = seed * 0x9E3779B97F4A7C15ull;
        for (int i = 0; i <= borders; ++i) {
            ++seen[c];
            path.push_back(c);
            for (std::int64_t z = -2; z <= 2; ++z)
                for (std::int64_t y = -2; y <= 2; ++y)
                    for (std::int64_t x = -2; x <= 2; ++x) {
                        streamed.insert({c.x + x, c.y + y, c.z + z});
                        if (std::max({std::llabs(x), std::llabs(y), std::llabs(z)}) <= 1)
                            stepped.insert({c.x + x, c.y + y, c.z + z});
                    }
            const auto p = st.ensure_plan(c.x, c.y, c.z);
            std::vector<ChunkCoord3D> next;
            if (p->portal_e) next.push_back({c.x + 1, c.y, c.z});
            if (p->portal_w) next.push_back({c.x - 1, c.y, c.z});
            if (p->portal_s) next.push_back({c.x, c.y, c.z + 1});
            if (p->portal_n) next.push_back({c.x, c.y, c.z - 1});
            if (p->portal_up) next.push_back({c.x, c.y + 1, c.z});
            if (p->portal_down) next.push_back({c.x, c.y - 1, c.z});
            if (next.empty()) break;
            r = (r ^ (r >> 29)) * 0xBF58476D1CE4E5B9ull;
            std::rotate(next.begin(), next.begin() + static_cast<std::ptrdiff_t>((r >> 40) % next.size()), next.end());
            c = *std::min_element(next.begin(), next.end(), [&](auto a, auto b) { return seen[a] < seen[b]; });
        }
        Counts way;
        const std::size_t every = std::max<std::size_t>(1u, path.size() / 60u);
        for (std::size_t i = 0; i < path.size(); i += every) {
            SizeExperiment::spawn(st, path[i], ents, props);
            way.add(ents, props);
        }
        std::cout << "[HOUR] seed " << seed << " crossed=" << path.size() - 1u << " rooms=" << seen.size()
                  << " stepped=" << stepped.size() << " streamed=" << streamed.size() << " " << text(way) << "\n";

        if (seed % 10u != 0u) continue;
        // What a record takes after creatures have walked and hunted
        st.set_walk_tiles(true);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        st.teleport_to_chunk(0, 0, 0, lx, ly, lz, false);
        FpsControllerState ctrl{};
        ctrl.grounded = true;
        for (int i = 0; i < 600; ++i) {
            ctrl.health_hp = ctrl.max_health_hp;
            st.step_fps_controller(lx, ly, lz, ctrl, 0.0f, i % 200 < 100 ? 1.0f : -1.0f, 0.0f, false, false, false,
                                   false, 0.05f);
            ctrl.footstep_this_frame = true;
            ctrl.footstep_db = std::max(ctrl.footstep_db, 60);
            ctrl.combat_clock_ms += 50;
            LivingWorldAudioEvents events{};
            st.step_living_entities(lx, ly, lz, ctrl, 0.05f, nullptr, nullptr, &events);
        }
        std::map<std::string, std::pair<std::size_t, std::size_t>> bytes;
        const auto size_of = [](const world::Population& p) { return serialize_population(p).size(); };
        for (const auto& e : st.snapshot_entities()) {
            const ChunkCoord3D o = st.origin_chunk(), h = e.home_chunk;
            if (std::max({std::llabs(h.x - o.x), std::llabs(h.y - o.y), std::llabs(h.z - o.z)}) > 1) continue;
            world::Population one, none;
            one.changes[h].inhabitants.push_back(state_of(e));
            world::Population two = one;
            two.changes[h].inhabitants.push_back(state_of(e));
            auto& [n, b] = bytes[e.kind == InteractiveKind::NpcExplorer       ? "people"
                                 : e.kind == InteractiveKind::HostilePredator ? "predators"
                                 : e.kind == InteractiveKind::FaunaCreature   ? "animals"
                                                                              : "others"];
            ++n;
            b += size_of(two) - size_of(one);
        }
        for (const auto& p : st.snapshot_physics_props()) {
            world::Population one;
            one.changes[p.home_chunk].things.push_back(state_of(p));
            world::Population two = one;
            two.changes[p.home_chunk].things.push_back(state_of(p));
            auto& [n, b] = bytes["things"];
            ++n;
            b += size_of(two) - size_of(one);
        }
        for (const auto& [kind, nb] : bytes)
            std::cout << "[BYTES] seed " << seed << " " << kind << " n=" << nb.first << " bytes=" << nb.second << "\n";
    }
}

void population_cost() {
    const Seed128 seed = seed128_from_u64(0ull, 42ull);
    world::World w = world::World::create(seed, *config::resolve_rule_stack("determinism_reference", seed));
    InfiniteWorldStreamer st(seed, 4u, 0u, 256u);
    st.set_attached_world(&w);
    for (std::int64_t z = -1; z <= 1; ++z)
        for (std::int64_t y = -1; y <= 1; ++y)
            for (std::int64_t x = -1; x <= 1; ++x)
                st.sync_chunk_to_world(w, {x, y, z});
    std::vector<world::InhabitantState> kinds;
    std::vector<WorldInteractiveEntity> ents;
    std::vector<LivePhysicsProp> props;
    for (std::int64_t x = -1; x <= 1; ++x) {
        SizeExperiment::spawn(st, {x, 0, 0}, ents, props);
        for (auto& e : ents) {
            auto s = state_of(e);
            s.pos_mm = {e.pos_mm.x - x * kChunkExtentMm, e.pos_mm.y, e.pos_mm.z};
            s.base_mm = {e.base_mm.x - x * kChunkExtentMm, e.base_mm.y, e.base_mm.z};
            if (e.kind == InteractiveKind::HostilePredator || e.kind == InteractiveKind::NpcExplorer)
                for (int i = 0; i < 8; ++i)
                    s.nav_waypoints_mm.push_back({s.pos_mm.x + i * 733, s.pos_mm.y + i * 41, s.pos_mm.z - i * 911});
            kinds.push_back(std::move(s));
        }
    }
    const auto now = [] { return std::chrono::steady_clock::now(); };
    const auto median_ms = [&](auto&& f) {
        std::vector<double> ms;
        for (int i = 0; i < 9; ++i) {
            const auto t0 = now();
            f();
            ms.push_back(std::chrono::duration<double, std::milli>(now() - t0).count());
        }
        std::sort(ms.begin(), ms.end());
        return ms[4];
    };
    const auto dir = std::filesystem::temp_directory_path();
    for (const std::size_t n : {0u, 200u, 1'000u, 2'500u, 5'000u, 10'000u, 20'000u, 40'000u, 80'000u}) {
        world::Population p;
        std::uint64_t r = 88172645463325252ull;
        const auto next = [&] {
            r ^= r << 13;
            r ^= r >> 7;
            r ^= r << 17;
            return r;
        };
        for (std::size_t i = 0; i < n; ++i) {
            const ChunkCoord3D c{static_cast<std::int64_t>(i / 8u) % 100, static_cast<std::int64_t>(i / 800u) % 7,
                                 static_cast<std::int64_t>(i / 5'600u)};
            auto s = kinds[i % kinds.size()];
            const Vec3Mm o{c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
            const auto moved = [&](Vec3Mm v) {
                return Vec3Mm{v.x + o.x + static_cast<std::int64_t>(next() % 9'000u), v.y + o.y,
                              v.z + o.z + static_cast<std::int64_t>(next() % 9'000u)};
            };
            s.id = {0x10000u * (i % 8u + 1u), i};
            s.pos_mm = moved(s.pos_mm);
            s.base_mm = moved(s.base_mm);
            for (auto* v : {&s.last_target_mm, &s.last_seen_feet_mm, &s.nav_from_mm, &s.nav_goal_mm, &s.scent_goal_mm})
                *v = moved(*v);
            for (auto& v : s.nav_waypoints_mm)
                v = moved(v);
            const auto some = [&] { return static_cast<float>(next() % 1'000'003u) * 1.234567e-5f; };
            for (auto* f : {&s.vx, &s.vz, &s.yaw, &s.walk_cycle_phase, &s.vocal_cooldown_s, &s.nav_repath_timer_s})
                *f = some();
            p.changes[c].inhabitants.push_back(std::move(s));
        }
        w.E.population = p;
        const auto bytes = world::serialize_population(p);
        CHECK(world::deserialize_population(bytes).value() == p);
        Blake3Hash h{};
        world::Population copy;
        const double write = median_ms([&] { (void)world::serialize_population(w.E.population); });
        const double read = median_ms([&] { (void)world::deserialize_population(bytes); });
        const double cloned = median_ms([&] { copy = w.E.population; });
        const double hash = median_ms([&] { h = w.compute_authoritative_hash(); });
        std::uintmax_t file = 0;
        int at = 0;
        const double save = median_ms([&] {
            const auto path = dir / ("population_" + std::to_string(n) + "_" + std::to_string(at++) + ".islwe");
            std::filesystem::remove(path);
            auto sc = persistence::SaveContainer::create_new(path, w.Omega.world_id, seed);
            CHECK(sc.has_value() && sc->save_world_snapshot(w, true).has_value());
            file = std::filesystem::file_size(path);
        });
        std::cout << "[COST] records=" << n << " raw_bytes=" << bytes.size() << " write_ms=" << write
                  << " read_ms=" << read << " copy_ms=" << cloned << " hash_ms=" << hash << " save_ms=" << save
                  << " file_bytes=" << file << " hash=" << hex_encode(std::span(h).first(4)) << "\n";
    }
}

} // namespace islwe::tests

#include "islwe/persistence/zstd_codec.hpp"

namespace islwe::tests {

// How large the walkable tiles would be in a save
void tile_sizes(std::uint64_t first, std::uint64_t last) {
    for (std::uint64_t seed = first; seed <= last; seed += 10) {
        runtime::InfiniteWorldStreamer st(seed128_from_u64(0ull, seed), 1u, 0u, 256u);
        st.set_walk_tiles(true);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        st.teleport_to_chunk(0, 0, 0, lx, ly, lz, false);
        runtime::FpsControllerState ctrl{};
        std::vector<std::uint8_t> raw;
        const auto put = [&](std::int64_t v) {
            std::uint64_t u = (static_cast<std::uint64_t>(v) << 1) ^ static_cast<std::uint64_t>(v >> 63);
            for (; u >= 0x80u; u >>= 7)
                raw.push_back(static_cast<std::uint8_t>(u | 0x80u));
            raw.push_back(static_cast<std::uint8_t>(u));
        };
        for (int steps = 1; steps <= 3'000; ++steps) {
            ctrl.health_hp = ctrl.max_health_hp;
            ctrl.is_dead = false;
            st.step_living_entities(lx, ly, lz, ctrl, 0.05f);
            if (steps != 200 && steps != 1'000 && steps != 3'000) continue;
            raw.clear();
            std::size_t vertices = 0, polygons = 0, heights = 0, floors = 0, height_bytes = 0;
            for (const ChunkCoord3D c : st.walk_mesh().chunks()) {
                const navigation::WalkTile& t = *st.walk_mesh().tile(c);
                vertices += t.vertices.size();
                polygons += t.polygons.size();
                heights += t.heights.size();
                std::int64_t x = 0, y = 0, z = 0;
                for (const auto& v : t.vertices) {
                    put(v.x - x);
                    put(v.y_mm - y);
                    put(v.z - z);
                    x = v.x, y = v.y_mm, z = v.z;
                }
                for (const auto& p : t.polygons) {
                    raw.push_back(p.vertices);
                    raw.push_back(p.layer);
                    raw.push_back(static_cast<std::uint8_t>(static_cast<int>(p.area) * 2 + p.gate));
                    std::int64_t last_v = p.vertex[0];
                    for (std::size_t i = 0; i < p.vertices; ++i) {
                        put(p.vertex[i] - last_v);
                        last_v = p.vertex[i];
                        put(static_cast<std::int16_t>(p.neighbour[i]));
                    }
                    put(p.height_count);
                }
                const std::size_t before = raw.size();
                x = y = z = 0;
                for (const auto& tri : t.heights) {
                    for (const auto& q : tri) {
                        put(q.x - x);
                        put(q.y - y);
                        put(q.z - z);
                        x = q.x, y = q.y, z = q.z;
                    }
                }
                height_bytes += raw.size() - before;
                for (const auto& b : t.border) {
                    raw.push_back(b.side);
                    raw.push_back(b.edge);
                    put(b.polygon);
                    put(b.from);
                    put(static_cast<std::int64_t>(b.floors.size()));
                    std::int64_t f = 0;
                    for (const std::int16_t v : b.floors) {
                        put(v - f);
                        f = v;
                    }
                    floors += b.floors.size();
                }
            }
            const auto z = persistence::zstd_compress(raw);
            std::cout << "[TILES] seed " << seed << " step=" << steps << " tiles=" << st.walk_mesh().tiles()
                      << " vertices=" << vertices << " polygons=" << polygons << " heights=" << heights
                      << " floors=" << floors << " height_bytes=" << height_bytes << " raw=" << raw.size()
                      << " zstd=" << (z ? z->size() : 0u) << std::endl;
        }
    }
}

} // namespace islwe::tests
