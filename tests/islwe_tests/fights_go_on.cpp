#include "test_harness.hpp"

#include "game_saves.hpp"
#include "infinite_world.hpp"
#include "infinite_world_internal.hpp"
#include "play_core.hpp"
#include "play_moment.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/population.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

using runtime::InfiniteWorldStreamer;
using runtime::InteractiveKind;
using runtime::WorldInteractiveEntity;

constexpr float kStepS = 0.05f;

struct ResumeCounts {
    std::size_t worlds{0};     // saved and loaded
    std::size_t fights{0};     // of them in which a predator was about to bite, biting, or drawing back
    std::size_t in_the_air{0}; // of them with something in the air
    std::size_t steps{0};      // that both went on
    std::size_t alike{0};      // in the same way
    std::size_t bites{0};      // in them,
    std::size_t blows{0};      // hits of the player,
    std::size_t defeated{0};   // creatures that died,
    std::size_t deaths{0};     // and deaths of the player
    std::size_t rooms{0};      // that the player went into
    std::size_t same_bytes{0}; // Worlds of which a save right after loading holds the same moment
    std::size_t same_end{0};   // Worlds that end with the same moment
    std::uint64_t bytes{0};    // All saves
    std::uint64_t moment_bytes{0};
    std::int64_t save_us{0}; // For all saves, and for all hashes right before them
    std::int64_t hash_us{0};
    std::string wrong;
};

std::int64_t aside_mm(Vec3Mm a, Vec3Mm b) {
    return std::llround(std::hypot(static_cast<double>(a.x - b.x), static_cast<double>(a.z - b.z)));
}

// The game without its screen and its sound, which begins a world or goes on with a save as main.cpp does. Its workers
// are as many and as late as one likes, which must not change anything.
class Game {
public:
    Game(std::uint64_t seed, std::uint32_t workers, std::uint32_t late_us, bool records = false,
         config::WorldGenerator made_by = config::WorldGenerator::V370)
        : workers_(workers), late_us_(late_us), records_(records) {
        const Seed128 s = seed128_from_u64(0ull, seed);
        const auto rules = config::resolve_rule_stack("default", s, made_by);
        w = world::World::create(s, *rules);
        simulation::run_world_genesis(w, 50u);
        attach();
        st->sync_chunk_to_world(w, {0, 0, 0});
        st->sync_world_edits_from_dcal(w, false);
        st->teleport_to_chunk(0, 0, 0, p.lx, p.ly, p.lz, true, false);
        st->sync_chunk_to_world(w, st->origin_chunk());
        st->sync_world_edits_from_dcal(w, false);
    }

    Game(const std::filesystem::path& file, std::uint32_t workers, std::uint32_t late_us)
        : workers_(workers), late_us_(late_us) {
        auto sc = persistence::open_or_migrate_world_container(file);
        if (!sc) return;
        auto loaded = sc->load_world_snapshot();
        const auto ps = sc->load_player_state();
        if (!loaded || !ps) return;
        w = std::move(*loaded);
        attach();
        resumed = game::restore_player_state_snapshot(*ps, w, *st, p);
        if (resumed) {
            // The first picture comes before the first step and looks at the rooms around. That brings no creatures.
            const ChunkCoord3D o = st->origin_chunk();
            for (std::int64_t i = 0; i < 125; ++i)
                (void)st->ensure_plan(o.x + i % 5 - 2, o.y + i / 5 % 5 - 2, o.z + i / 25 - 2);
            return;
        }
        st->sync_chunk_to_world(w, st->origin_chunk());
        st->sync_world_edits_from_dcal(w, false);
    }

    // Goes on with a save in the running game (F9)
    void load(const std::filesystem::path& file) {
        resumed = false;
        auto sc = persistence::open_or_migrate_world_container(file);
        if (!sc) return;
        auto loaded = sc->load_world_snapshot();
        const auto ps = sc->load_player_state();
        if (!loaded || !ps) return;
        w = std::move(*loaded);
        st->set_attached_world(&w);
        resumed = game::restore_player_state_snapshot(*ps, w, *st, p);
    }

    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    // Writes the save as the automatic one is written, and returns the moment that went into it
    std::vector<std::uint8_t> save(const std::filesystem::path& file) {
        const game::MomentToSave now = game::moment_to_save(w, *st, p);
        auto moment = now.player.write_moment();
        auto sc = persistence::SaveContainer::create_new(file, now.world);
        if (!sc || !sc->save_world_snapshot(now.world, true, &now.player, OperatingProfile::ULive)) return {};
        return moment;
    }

    void step(const game::MovementWish& wish) {
        const std::uint64_t n = p.next_step;
        for (int i = 0; i < 3; ++i)
            game::step_play_fixed_movement(wish, w, *st, p, kStepS / 3.0f);
        auto done = game::step_play_creatures(w, *st, p, false, n, kStepS);
        bitten = done.events.player_attacked;
        hit_by_rock = done.events.hit_by_rock;
        game::step_play_rooms(w, *st, p, false, records_, true, n);
        if (records_ && n > 0u && n % 2u == 0u) replay.checkpoints.push_back({w.Omega.now, hash_for_replay()});
        simulation::step_world_tick(w, kEnvStepTicks20Hz);
    }

    [[nodiscard]] Vec3Mm feet() const {
        const auto& at = st->authoritative_character_body().pos;
        return {at.x_mm, at.y_mm, at.z_mm};
    }

    [[nodiscard]] Blake3Hash hash_for_replay() const {
        return w.compute_authoritative_hash(world::World::HashScope::WithoutPopulation);
    }

    world::World w{};
    std::unique_ptr<InfiniteWorldStreamer> st;
    game::PlayCore p;
    simulation::ReplaySession replay; // What a game that records writes down
    bool resumed{false};
    bool bitten{false};
    bool hit_by_rock{false};

private:
    void attach() {
        st = std::make_unique<InfiniteWorldStreamer>(w, workers_, 0u, 256u);
        st->set_async_worker_delay_us(late_us_);
        st->set_walk_tiles(true);
        st->set_attached_world(&w);
        if (records_) st->set_world_command_sink([this](const auto& command) { replay.commands.push_back(command); });
    }

    std::uint32_t workers_;
    std::uint32_t late_us_;
    bool records_{false};
};

std::vector<WorldInteractiveEntity> predators_by_distance(const Game& g) {
    auto all = g.st->snapshot_entities();
    std::erase_if(all, [](const auto& e) { return !e.active || e.kind != InteractiveKind::HostilePredator; });
    const Vec3Mm at = g.feet();
    const auto far = [&](const auto& e) {
        return std::tuple{aside_mm(e.pos_mm, at) + std::llabs(e.pos_mm.y - at.y), e.id.hi, e.id.lo};
    };
    std::sort(all.begin(), all.end(), [&](const auto& a, const auto& b) { return far(a) < far(b); });
    return all;
}

// What the player does in a step follows from the world alone: they look for the nearest predator, go up to it and let
// it bite. Once hurt they go up to it and back from it, strike, throw a flare or a stone, and jump. They dig into the
// rock all the time.
void play_step(Game& g, int i) {
    game::MovementWish wish;
    const auto predators = predators_by_distance(g);
    const Vec3Mm at = g.feet();
    if (!predators.empty()) {
        const Vec3Mm to = predators.front().pos_mm;
        const double dx = static_cast<double>(to.x - at.x), dz = static_cast<double>(to.z - at.z);
        const double length = std::max(1.0, std::hypot(dx, dz));
        const float nx = static_cast<float>(dx / length), nz = static_cast<float>(dz / length);
        const bool hurt = g.p.fps_ctrl.health_hp < 45.0f;
        const float way = hurt ? (length < 1'200.0 || i % 100 < 24 ? -1.0f : 1.0f) : (length < 1'500.0 ? 0.0f : 1.0f);
        g.p.yaw = std::atan2(nx, -nz);
        wish.wish_x = nx * way;
        wish.wish_z = nz * way;
        wish.sprint = i % 160 < 60;
        wish.jump = hurt && i % 90 == 45;
        const bool dig = i % 130 == 65;
        if ((hurt && i % 14 == 0) || dig)
            (void)g.st->strike_survey_hammer(g.p.lx, g.p.ly, g.p.lz, nx, -0.1f, nz, dig, g.p.fps_ctrl);
        // A flare would drive it away.
        if (i % 37 == 5) g.st->throw_flare_or_stone(g.p.lx, g.p.ly, g.p.lz, nx, 0.3f, nz, hurt && i % 74 == 5);
    }
    g.step(wish);
}

// Puts the player at most six metres along the way from a predator to the middle of its room.
bool meet_a_predator(Game& g) {
    for (const auto& e : predators_by_distance(g)) {
        const ChunkCoord3D c = e.home_chunk;
        const auto plan = g.st->ensure_plan(c.x, c.y, c.z);
        const auto mm = [](float m) { return std::llround(static_cast<double>(m) * 1000.0); };
        const Vec3Mm hub{c.x * kChunkExtentMm + mm(plan->hub_lx), c.y * kChunkExtentMm + mm(plan->floor_ly),
                         c.z * kChunkExtentMm + mm(plan->hub_lz)};
        const auto tile = g.st->build_walk_tile(g.st->walk_ground_of(c));
        navigation::WalkMesh mesh;
        mesh.set_tile(tile);
        navigation::WalkQuery q;
        q.start_mm = e.pos_mm;
        q.goal_mm = hub;
        q.may_crawl = false;
        const auto way = mesh.find_way(q);
        if (!way.found || way.feet_mm.size() < 2u) continue;
        Vec3Mm at = way.feet_mm.front();
        std::int64_t left = 6'000;
        for (std::size_t i = 1; i < way.feet_mm.size() && left > 0; ++i) {
            const Vec3Mm to = way.feet_mm[i];
            const std::int64_t part = std::max<std::int64_t>(1, aside_mm(at, to)), go = std::min(part, left);
            at = {at.x + (to.x - at.x) * go / part, at.y + (to.y - at.y) * go / part, at.z + (to.z - at.z) * go / part};
            left -= go;
        }
        const ChunkCoord3D there{floor_div(at.x, kChunkExtentMm), floor_div(at.y, kChunkExtentMm),
                                 floor_div(at.z, kChunkExtentMm)};
        const auto set = [&] {
            g.p.lx = static_cast<float>(at.x - there.x * kChunkExtentMm) * 0.001f;
            g.p.ly = static_cast<float>(at.y - there.y * kChunkExtentMm) * 0.001f + g.p.fps_ctrl.eye_height_m + 0.05f;
            g.p.lz = static_cast<float>(at.z - there.z * kChunkExtentMm) * 0.001f;
        };
        set();
        g.st->teleport_to_chunk(there.x, there.y, there.z, g.p.lx, g.p.ly, g.p.lz, true);
        set();
        g.p.fps_ctrl.grounded = true;
        g.st->sync_authoritative_body_from_local(g.p.lx, g.p.ly, g.p.lz, g.p.fps_ctrl);
        return true;
    }
    return false;
}

bool in_a_fight(const Game& g) {
    const Vec3Mm at = g.feet();
    const auto all = predators_by_distance(g);
    return std::any_of(all.begin(), all.end(), [&](const auto& e) {
        return aside_mm(e.pos_mm, at) < 4'000 && std::llabs(e.pos_mm.y - at.y) < 3'000 &&
               (e.windup_s > 0.0f || e.attack_cooldown_s > 0.0f || e.combat_swing.phase != physics::CombatPhase::Idle);
    });
}

// The parts of the world that differ, each by its share of the hash
std::string what_differs(const Game& a, const Game& b) {
    std::string out;
    const auto part = [&](const char* name, auto&& take) {
        world::World wa{}, wb{};
        take(wa, a.w);
        take(wb, b.w);
        if (wa.compute_authoritative_hash() != wb.compute_authoritative_hash()) out += std::string(" ") + name;
    };
    part("Omega", [](world::World& to, const world::World& w) { to.Omega = w.Omega; });
    part("Hcal", [](world::World& to, const world::World& w) { to.Hcal = w.Hcal; });
    part("Dcal", [](world::World& to, const world::World& w) { to.Dcal = w.Dcal; });
    part("A", [](world::World& to, const world::World& w) { to.A = w.A; });
    part("E.entities", [](world::World& to, const world::World& w) { to.E.entities = w.E.entities; });
    part("E.population", [](world::World& to, const world::World& w) { to.E.population = w.E.population; });
    part("Theta", [](world::World& to, const world::World& w) { to.Theta = w.Theta; });
    part("Kappa", [](world::World& to, const world::World& w) { to.Kappa = w.Kappa; });
    part("Lambda", [](world::World& to, const world::World& w) { to.Lambda = w.Lambda; });
    part("Xi", [](world::World& to, const world::World& w) { to.Xi = w.Xi; });
    part("Sigma", [](world::World& to, const world::World& w) { to.Sigma = w.Sigma; });
    part("Rho", [](world::World& to, const world::World& w) { to.Rho = w.Rho; });
    part("M", [](world::World& to, const world::World& w) { to.M = w.M; });
    part("S", [](world::World& to, const world::World& w) { to.S = w.S; });
    part("Rcal", [](world::World& to, const world::World& w) { to.Rcal = w.Rcal; });
    if (a.w.next_flux_tx_ordinal != b.w.next_flux_tx_ordinal) out += " flux";
    const auto& pa = a.w.E.population.inhabitants;
    const auto& pb = b.w.E.population.inhabitants;
    if (pa.size() != pb.size())
        return out + " inhabitants " + std::to_string(pa.size()) + "/" + std::to_string(pb.size());
    for (std::size_t i = 0; i < pa.size(); ++i) {
        const world::InhabitantState &x = pa[i], &y = pb[i];
        if (x == y) continue;
        out += " " + pa[i].name + " at (" + std::to_string(x.pos_mm.x) + "," + std::to_string(x.pos_mm.y) + "," +
               std::to_string(x.pos_mm.z) + ")/(" + std::to_string(y.pos_mm.x) + "," + std::to_string(y.pos_mm.y) +
               "," + std::to_string(y.pos_mm.z) + ")";
        if (out.size() > 600u) break;
    }
    return out;
}

// Names the first part of the moment that differs.
std::string which_part(const runtime::PlayMoment& a, const runtime::PlayMoment& b) {
    std::string out;
    // A moment with nothing in it but one part
    const auto part = [&](const char* name, auto&& take) {
        runtime::PlayMoment ma, mb;
        ma.world_key = a.world_key;
        mb.world_key = b.world_key;
        take(ma, a);
        take(mb, b);
        if (runtime::serialize_moment(ma) != runtime::serialize_moment(mb)) out += std::string(" ") + name;
    };
    using M = runtime::PlayMoment;
    part("player", [](M& to, const M& m) { to.player = m.player; });
    part("eyes", [](M& to, const M& m) {
        std::tie(to.lx, to.ly, to.lz, to.yaw, to.pitch) = std::tie(m.lx, m.ly, m.lz, m.yaw, m.pitch);
        to.origin = m.origin;
        to.held = m.held;
    });
    part("body", [](M& to, const M& m) {
        to.body = m.body;
        to.body_feet_mm = m.body_feet_mm;
        to.body_taken = m.body_taken;
    });
    part("step", [](M& to, const M& m) { to.step = m.step; });
    part("heard", [](M& to, const M& m) {
        to.recent_sounds = m.recent_sounds;
        to.recent_web_steps = m.recent_web_steps;
    });
    part("rooms", [](M& to, const M& m) { to.rooms = m.rooms; });
    part("thrown", [](M& to, const M& m) { to.thrown = m.thrown; });
    part("falls", [](M& to, const M& m) { to.falls = m.falls; });
    part("next_thing_id", [](M& to, const M& m) { to.next_thing_id = m.next_thing_id; });
    part("gates", [](M& to, const M& m) {
        to.gates_moving = m.gates_moving;
        to.gate_locks = m.gate_locks;
    });
    part("excavations", [](M& to, const M& m) { to.excavations = m.excavations; });
    part("water", [](M& to, const M& m) {
        to.water_m = m.water_m;
        to.water_goal_m = m.water_goal_m;
        to.water_drawn_m = m.water_drawn_m;
    });
    part("dripstones", [](M& to, const M& m) { to.dripstones_joined = m.dripstones_joined; });
    part("sound_rooms", [](M& to, const M& m) { to.sound_rooms = m.sound_rooms; });
    part("ground", [](M& to, const M& m) { to.ground = m.ground; });
    part("ground_wanted", [](M& to, const M& m) { to.ground_wanted = m.ground_wanted; });
    part("drawing", [](M& to, const M& m) { to.drawing = m.drawing; });
    part("joining", [](M& to, const M& m) {
        to.joining = m.joining;
        to.tiers = m.tiers;
        to.joined_around = m.joined_around;
    });
    part("passages", [](M& to, const M& m) { to.passages = m.passages; });
    part("fields", [](M& to, const M& m) { to.fields = m.fields; });
    part("acoustics", [](M& to, const M& m) { to.acoustics = m.acoustics; });
    return out;
}

// The rooms whose tiles are not the same, and what new tiles say about their ground
std::string which_ground(Game& a, Game& b, const runtime::PlayMoment& ma, const runtime::PlayMoment& mb) {
    std::string out;
    if (ma.ground.size() != mb.ground.size())
        return " with " + std::to_string(ma.ground.size()) + "/" + std::to_string(mb.ground.size()) + " tiles";
    for (std::size_t i = 0; i < ma.ground.size() && out.size() < 800u; ++i) {
        const auto &x = ma.ground[i], &y = mb.ground[i];
        const ChunkCoord3D c = x.tile->chunk;
        std::string what;
        if (c != y.tile->chunk) what += " another room";
        if (!std::ranges::equal(x.changed_mm, y.changed_mm,
                                [](const AabbMm& p, const AabbMm& q) { return p.min == q.min && p.max == q.max; }))
            what += " changed " + std::to_string(x.changed_mm.size()) + "/" + std::to_string(y.changed_mm.size());
        if (x.water_changed != y.water_changed) what += " water_changed";
        for (std::size_t k = 0; k < x.water_rise_m.size(); ++k)
            if (x.water_rise_m[k] != y.water_rise_m[k])
                what += " water " + std::to_string(k) + ": " + std::to_string(x.water_rise_m[k]) + "/" +
                        std::to_string(y.water_rise_m[k]);
        if (x.tile->hash() != y.tile->hash()) {
            const auto new_a = a.st->build_walk_tile(a.st->walk_ground_of(c));
            const auto new_b = b.st->build_walk_tile(b.st->walk_ground_of(c));
            what += " tile of " + std::to_string(x.tile->polygons.size()) + "/" +
                    std::to_string(y.tile->polygons.size()) + " polygons, " +
                    (new_a->hash() == x.tile->hash() ? "as" : "not as") + " a new one and " +
                    (new_b->hash() == y.tile->hash() ? "as" : "not as") + " a new one, which are " +
                    (new_a->hash() == new_b->hash() ? "the same" : "not the same");
        }
        if (!what.empty())
            out += " (" + std::to_string(c.x) + "," + std::to_string(c.y) + "," + std::to_string(c.z) + "):" + what;
    }
    return out;
}

// The rooms that come at another time, or in one of the two only, and when they come
std::string which_rooms(const runtime::PlayMoment& a, const runtime::PlayMoment& b) {
    std::map<ChunkCoord3D, std::pair<int, int>> turns;
    for (const auto& [c, turn] : a.rooms)
        turns[c] = {turn, -1};
    for (const auto& [c, turn] : b.rooms)
        turns.try_emplace(c, -1, -1).first->second.second = turn;
    std::string out;
    for (const auto& [c, turn] : turns)
        if (turn.first != turn.second && out.size() < 400u)
            out += " room (" + std::to_string(c.x) + "," + std::to_string(c.y) + "," + std::to_string(c.z) + ") " +
                   std::to_string(turn.first) + "/" + std::to_string(turn.second);
    return out;
}

std::string differ(Game& a, Game& b, const std::vector<std::uint8_t>& bytes_a,
                   const std::vector<std::uint8_t>& bytes_b) {
    const auto ma = runtime::deserialize_moment(a.w.Omega.world_key, bytes_a);
    const auto mb = runtime::deserialize_moment(a.w.Omega.world_key, bytes_b);
    if (!ma) return " the first cannot be read: " + ma.error().message;
    if (!mb) return " the second cannot be read: " + mb.error().message;
    return which_part(*ma, *mb) + which_rooms(*ma, *mb) + which_ground(a, b, *ma, *mb);
}

void save_and_go_on(std::uint64_t seed, const std::filesystem::path& dir, ResumeCounts& n) {
    const std::string who = "\n  seed " + std::to_string(seed) + ": ";
    Game a(seed, 1u, 0u);
    if (!meet_a_predator(a)) return;
    int i = 0;
    // At least two seconds, so that something is in the air or on its way
    while (i < 40 || (i < 400 && !in_a_fight(a)))
        play_step(a, i++);
    ++n.worlds;
    n.fights += in_a_fight(a);

    const auto file = dir / ("fight_" + std::to_string(seed) + ".islwe");
    std::filesystem::remove(file);
    using Clock = std::chrono::steady_clock;
    const auto us_since = [](Clock::time_point t) {
        return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t).count();
    };
    const auto before_hash = Clock::now();
    (void)a.w.compute_authoritative_hash();
    n.hash_us += us_since(before_hash);
    const auto before_save = Clock::now();
    const std::vector<std::uint8_t> kept = a.save(file);
    n.save_us += us_since(before_save);
    Game b(file, 3u, 2'000u);
    if (kept.empty() || !b.resumed) {
        const auto m = runtime::deserialize_moment(a.w.Omega.world_key, kept);
        n.wrong += who + "the moment was not taken up: " +
                   (m ? "feet at " + std::to_string(a.feet().y) + " mm" : m.error().message);
        return;
    }
    n.bytes += std::filesystem::file_size(file);
    n.moment_bytes += kept.size();
    if (const auto m = runtime::deserialize_moment(a.w.Omega.world_key, kept)) n.in_the_air += !m->thrown.empty();
    std::filesystem::remove(file);
    const std::vector<std::uint8_t> again = b.save(file);
    std::filesystem::remove(file);
    if (again == kept)
        ++n.same_bytes;
    else
        n.wrong += who + "right after loading the moment differs:" + differ(a, b, kept, again);
    if (a.w.compute_authoritative_hash() != b.w.compute_authoritative_hash())
        n.wrong += who + "right after loading the world differs:" + what_differs(a, b);

    const auto blows = a.p.fps_ctrl.melee_hits_total, defeated = a.p.fps_ctrl.defeated_predators,
               deaths = a.p.fps_ctrl.death_count;
    ChunkCoord3D room = a.st->origin_chunk();
    for (int k = 0; k < 600; ++k, ++i) {
        play_step(a, i);
        play_step(b, i);
        ++n.steps;
        n.bites += a.bitten;
        n.rooms += room != a.st->origin_chunk();
        room = a.st->origin_chunk();
        const Vec3Mm fa = a.feet(), fb = b.feet();
        if (fa == fb && a.w.compute_authoritative_hash() == b.w.compute_authoritative_hash()) {
            ++n.alike;
            continue;
        }
        n.wrong += who + "step " + std::to_string(k) + " differs: feet (" + std::to_string(fa.x) + "," +
                   std::to_string(fa.y) + "," + std::to_string(fa.z) + ")/(" + std::to_string(fb.x) + "," +
                   std::to_string(fb.y) + "," + std::to_string(fb.z) + ")" + what_differs(a, b);
        break;
    }
    n.blows += a.p.fps_ctrl.melee_hits_total - blows;
    n.defeated += a.p.fps_ctrl.defeated_predators - defeated;
    n.deaths += a.p.fps_ctrl.death_count - deaths;
    const auto end_a = game::build_player_state_snapshot(a.w, *a.st, a.p).write_moment();
    const auto end_b = game::build_player_state_snapshot(b.w, *b.st, b.p).write_moment();
    if (end_a == end_b)
        ++n.same_end;
    else
        n.wrong += who + "at the end the moment differs:" + differ(a, b, end_a, end_b);
}

} // namespace

void fights_go_on(std::uint64_t first_seed, std::uint64_t last_seed, const std::filesystem::path& dir) {
    ResumeCounts n{};
    for (std::uint64_t s = first_seed; s <= last_seed; ++s)
        save_and_go_on(s, dir, n);
    const std::string summary =
        std::to_string(n.worlds) + " worlds saved and loaded, " + std::to_string(n.fights) + " in a fight, " +
        std::to_string(n.in_the_air) + " with something in the air; " + std::to_string(n.alike) + "/" +
        std::to_string(n.steps) + " steps alike, with " + std::to_string(n.bites) + " bites, " +
        std::to_string(n.blows) + " blows, " + std::to_string(n.defeated) + " defeated, " + std::to_string(n.deaths) +
        " deaths, " + std::to_string(n.rooms) + " changes of room; " + std::to_string(n.same_bytes) +
        " the same moment after loading, " + std::to_string(n.same_end) + " at the end; " +
        std::to_string(n.bytes / std::max<std::size_t>(1u, n.worlds)) + " bytes a save, " +
        std::to_string(n.moment_bytes / std::max<std::size_t>(1u, n.worlds)) + " the moment before packing, " +
        std::to_string(n.save_us / static_cast<std::int64_t>(std::max<std::size_t>(1u, n.worlds))) +
        " us to save and " +
        std::to_string(n.hash_us / static_cast<std::int64_t>(std::max<std::size_t>(1u, n.worlds))) + " us to hash";
    std::cout << "[INFO] 6.AD seeds " << first_seed << " to " << last_seed << ": " << summary << "\n";
    const std::size_t seeds = static_cast<std::size_t>(last_seed - first_seed + 1u);
    CHECK_MSG(n.worlds * 10u >= seeds * 7u && n.fights * 2u >= seeds && n.bites >= seeds && n.blows >= seeds,
              "6.AD fights: " + summary + n.wrong);
    CHECK_MSG(n.steps == n.worlds * 600u && n.alike == n.steps, "6.AD steps: " + summary + n.wrong);
    CHECK_MSG(n.same_bytes == n.worlds && n.same_end == n.worlds, "6.AD moments: " + summary + n.wrong);
}

namespace {

// 6.AG A player's save of 3.5.0 holds no moment of play. The game opens it where they stood, goes on, and what it saves
// from then on goes on as one that was not left.
void save_of_3_5_0_goes_on(const std::filesystem::path& dir) {
    const auto file = dir / "save_of_3_5_0_goes_on.islwe";
    std::filesystem::copy_file(std::filesystem::path(ISLWE_TEST_FIXTURES_DIR) / "v350_played_seed42.islwe", file,
                               std::filesystem::copy_options::overwrite_existing);
    Game a(file, 1u, 0u);
    CHECK(a.w.Omega.now.ticks >= 1'338'000);
    if (a.w.Omega.now.ticks == 0) return;
    const Vec3Mm at = a.feet();
    constexpr ChunkCoord3D kLeftAt{0, 0, -1};
    CHECK_MSG(!a.resumed && a.st->origin_chunk() == kLeftAt && at.x == 14'413 && at.z == 23'568 - kChunkExtentMm &&
                  a.p.fps_ctrl.health_hp == 50.0f,
              "6.AG the save of 3.5.0 opens at (" + std::to_string(at.x) + "," + std::to_string(at.y) + "," +
                  std::to_string(at.z) + ") with " + std::to_string(a.p.fps_ctrl.health_hp) + " health");
    const auto start = a.w.Omega.now.ticks;
    const std::size_t about = a.w.E.population.inhabitants.size();
    int i = 0;
    std::size_t bites = 0;
    for (; i < 300; ++i) {
        play_step(a, i);
        bites += a.bitten;
    }
    CHECK(a.w.Omega.now.ticks - start == 300LL * kEnvStepTicks20Hz && about >= 100u);
    CHECK(aside_mm(a.feet(), at) >= 1'000);

    std::filesystem::remove(file);
    CHECK(!a.save(file).empty());
    Game b(file, 3u, 2'000u);
    std::filesystem::remove(file);
    CHECK(b.resumed);
    if (!b.resumed) return;
    int alike = 0;
    for (; i < 500; ++i) {
        play_step(a, i);
        play_step(b, i);
        alike += a.feet() == b.feet() && a.w.compute_authoritative_hash() == b.w.compute_authoritative_hash();
    }
    CHECK_MSG(alike == 200, "6.AG only " + std::to_string(alike) + " of 200 steps are alike, after " +
                                std::to_string(bites) + " bites:" + what_differs(a, b));
}

// 6.AI A replay has no creatures, so what the game does and books for them must not change the rest of its world.
void replay_goes_as_the_game_did() {
    for (const std::uint64_t seed : {2026ull, 42ull, 7ull}) {
        Game g(seed, 2u, 0u, true);
        game::MovementWish wish;
        wish.wish_z = -1.0f;
        for (int i = 0; i < 40; ++i)
            g.step(wish);
        auto& r = g.replay;
        r.master_seed = g.w.Omega.master_seed;
        r.history_years = 50u;
        r.identity_hash = g.w.Omega.rules.identity_hash;
        r.gameplay_hash = g.w.Omega.rules.gameplay_hash;
        r.end_tick = g.w.Omega.now;
        r.expected_final_hash = g.hash_for_replay();
        const auto done = simulation::run_verified_replay(r);
        CHECK_MSG(done.ok && done.checkpoints_verified == 19u && g.w.level_bookings > 0u,
                  "6.AI seed " + std::to_string(seed) + ": " + done.error + ", " +
                      std::to_string(done.checkpoints_verified) + " of 19 checkpoints, " +
                      std::to_string(g.w.level_bookings) + " bookings of levels, " +
                      std::to_string(done.final_world.next_flux_tx_ordinal) + "/" +
                      std::to_string(g.w.next_flux_tx_ordinal) + " receipts");
    }
}

// 6.AJ A room that the player falls or jumps into counts as visited at once. It used to count when they next looked
// around, which is three times a second, and no save keeps when.
void rooms_are_visited_in_the_air_too() {
    for (const int before : {0, 5}) { // The player looks around in the first of these parts of a step.
        Game g(42ull, 2u, 0u);
        for (int i = 0; i < before; ++i)
            game::step_play_fixed_movement({}, g.w, *g.st, g.p, kStepS / 3.0f);
        auto& knowledge = g.w.Kappa.agent_knowledge;
        knowledge.clear();
        g.p.ly += 1.0f;
        g.p.fps_ctrl.grounded = false;
        g.st->sync_authoritative_body_from_local(g.p.lx, g.p.ly, g.p.lz, g.p.fps_ctrl);
        game::step_play_fixed_movement({}, g.w, *g.st, g.p, kStepS / 3.0f);
        CHECK_MSG(!g.p.fps_ctrl.grounded && knowledge.size() == 1u &&
                      std::ranges::contains(knowledge.begin()->second.visited_chunks, ChunkCoord3D{}),
                  "6.AJ after " + std::to_string(before) + " parts of a step, in the air " +
                      std::to_string(!g.p.fps_ctrl.grounded) + ": " + std::to_string(knowledge.size()) +
                      " know a room");
    }
}

// 6.AK The player is in the room of their eyes. Their feet can be in the one below, on a slope through the level
// between two layers of rooms for example. A save from there goes on as any other.
void a_save_between_two_layers_goes_on(const std::filesystem::path& dir) {
    Game a(42ull, 2u, 0u);
    for (int i = 0; i < 10; ++i)
        a.step({});
    a.p.ly = 0.5f;
    a.p.fps_ctrl.grounded = false;
    a.st->sync_authoritative_body_from_local(a.p.lx, a.p.ly, a.p.lz, a.p.fps_ctrl);
    const auto file = dir / "between_layers.islwe";
    const std::vector<std::uint8_t> kept = a.save(file);
    Game b(file, 2u, 0u);
    std::filesystem::remove(file);
    const std::vector<std::uint8_t> again = b.resumed ? b.save(file) : std::vector<std::uint8_t>{};
    std::filesystem::remove(file);
    CHECK_MSG(a.feet().y < 0 && a.st->origin_chunk().y == 0 && b.resumed && !kept.empty() && again == kept,
              "6.AK feet at " + std::to_string(a.feet().y) + " mm, eyes in room " +
                  std::to_string(a.st->origin_chunk().y) + ", taken up " + std::to_string(b.resumed));
}

// 6.AM A save is loaded into the game that wrote it and went on. Nothing stays of what happened since: the game holds
// the moment of the save again, and goes the same way as after the save.
void a_save_loads_into_the_running_game(const std::filesystem::path& dir) {
    Game a(1ull, 1u, 0u);
    CHECK(meet_a_predator(a));
    int i = 0;
    while (i < 40 || (i < 400 && !in_a_fight(a)))
        play_step(a, i++);
    const auto file = dir / "loaded_while_running.islwe", second = dir / "loaded_while_running_2.islwe";
    const std::vector<std::uint8_t> kept = a.save(file);
    std::vector<Blake3Hash> went;
    for (int k = 0; k < 600; ++k) {
        play_step(a, i + k);
        went.push_back(a.w.compute_authoritative_hash());
    }
    const auto next_thing = [&](const std::vector<std::uint8_t>& bytes) {
        const auto m = runtime::deserialize_moment(a.w.Omega.world_key, bytes);
        return m ? m->next_thing_id : 0u;
    };
    const auto then = next_thing(kept), since = next_thing(a.save(second));
    std::filesystem::remove(second);
    a.load(file);
    std::filesystem::remove(file);
    const std::vector<std::uint8_t> again = a.resumed ? a.save(second) : std::vector<std::uint8_t>{};
    std::filesystem::remove(second);
    CHECK_MSG(a.resumed && since > then && !kept.empty() && again == kept,
              "6.AM taken up " + std::to_string(a.resumed) + ", next piece of rock " + std::to_string(then) +
                  " in the save, " + std::to_string(since) + " before loading, " + std::to_string(next_thing(again)) +
                  " after");
    std::size_t alike = 0;
    while (alike < went.size()) {
        play_step(a, i + static_cast<int>(alike));
        if (a.w.compute_authoritative_hash() != went[alike]) break;
        ++alike;
    }
    CHECK_MSG(alike == went.size(), "6.AM goes the same way for " + std::to_string(alike) + " of 600 steps");
}

// 6.AL A creature leans on a shut gate when the game is saved. The gate stays shut in the loaded game. The player's
// body has not followed their eyes yet, as in the step in which they come back to life, and does so in the next one.
void a_gate_stays_shut_after_loading(const std::filesystem::path& dir) {
    constexpr ChunkCoord3D kRoom{0, 0, 1};
    Game a(80ull, 2u, 0u);
    const auto plan = a.st->ensure_plan(kRoom.x, kRoom.y, kRoom.z);
    const auto* shut = runtime::detail::shut_gate_of(*plan);
    auto& all = a.w.E.population.inhabitants;
    const auto one = std::ranges::find_if(all, [](const WorldInteractiveEntity& e) {
        return e.active && (e.kind == InteractiveKind::HostilePredator || e.kind == InteractiveKind::NpcExplorer);
    });
    CHECK(shut != nullptr && one != all.end());
    if (shut == nullptr || one == all.end()) return;
    const StableId id = one->id;
    one->pos_mm = Vec3Mm{shut->local_mm.x, shut->local_mm.y - shut->half_extents_mm.y,
                         kRoom.z * kChunkExtentMm + shut->local_mm.z + shut->half_extents_mm.z + one->radius_mm - 20};
    const auto leans = [&](const Game& g) {
        return std::ranges::any_of(g.w.E.population.inhabitants, [&](const WorldInteractiveEntity& e) {
            const Vec3Mm at{e.pos_mm.x, e.pos_mm.y, e.pos_mm.z - kRoom.z * kChunkExtentMm};
            return e.id == id && runtime::detail::stands_in_gate(*shut, at, e.radius_mm, 2LL * e.half_h_mm);
        });
    };
    const auto file = dir / "shut_gate.islwe";
    const std::vector<std::uint8_t> kept = a.save(file);
    Game b(file, 2u, 0u);
    std::filesystem::remove(file);
    const std::vector<std::uint8_t> again = b.resumed ? b.save(file) : std::vector<std::uint8_t>{};
    std::filesystem::remove(file);
    const auto moving = [&](const Game& g, const std::vector<std::uint8_t>& bytes) {
        const auto m = runtime::deserialize_moment(g.w.Omega.world_key, bytes);
        return m ? static_cast<int>(m->gates_moving.size()) : -1;
    };
    CHECK_MSG(leans(a) && leans(b) && moving(a, kept) == 0 && moving(b, again) == 0 && again == kept,
              "6.AL gates that move: " + std::to_string(moving(a, kept)) + ", after loading " +
                  std::to_string(moving(b, again)) + "; the creature leans on it: " + std::to_string(leans(a)) +
                  " and " + std::to_string(leans(b)) + "; another moment:" + differ(a, b, kept, again));
}

std::size_t heaps_in_first_room(const Game& g) {
    return static_cast<std::size_t>(
        std::ranges::count(g.w.E.population.heaps, ChunkCoord3D{}, &world::RubbleHeap::chunk));
}

// 6.AN Rock comes down when the game is saved: in the step in which the world let the roof go, before anybody has
// looked there, right after the player broke it, or half a second later. In the loaded game it goes on from there: the
// pieces are in the same places after each step, and the heap lies there after the same step.
void a_fall_of_rock_goes_on(const std::filesystem::path& dir) {
    const auto pieces = [](const Game& g) {
        std::vector<std::tuple<std::uint32_t, Vec3Mm, Vec3Mm, world::RealizationTier>> all;
        for (const auto& t : g.st->snapshot_physics_props())
            if (t.jolt_driven) all.emplace_back(t.body.id, t.body.pos_mm, t.body.prev_pos_mm, t.level);
        return all;
    };
    for (const int later : {-1, 0, 10}) {
        const bool by_itself = later < 0;
        Game a(by_itself ? 42ull : 63ull, 1u, 0u); // In both the roof of the first room holds until then.
        if (by_itself) {
            // One of the roofs there, so that one heap lies there at the end
            const auto roof = std::ranges::find(a.w.Rho.spans, ChunkCoord3D{}, &world::StructuralSpan::chunk);
            if (roof != a.w.Rho.spans.end()) {
                roof->span_mm = 32'000;
                roof->arch_thickness_mm = 350;
                roof->gsi = 15;
            }
            a.step({});
        } else {
            for (int i = 0; i < 12; ++i) {
                const float turn = static_cast<float>(i) * 0.785f;
                const auto hit = a.st->strike_survey_hammer(a.p.lx, a.p.ly, a.p.lz, 0.55f * std::cos(turn), -0.82f,
                                                            0.55f * std::sin(turn), true, a.p.fps_ctrl);
                if (hit.triggered_collapse) break;
            }
        }
        CHECK_MSG(a.w.Rho.falls.empty() != by_itself, "6.AN " + std::to_string(a.w.Rho.falls.size()) +
                                                          " roofs that gave way wait for the room, " +
                                                          std::to_string(later));
        for (int i = 0; i < later; ++i)
            a.step({});
        const auto file = dir / "fall_of_rock.islwe";
        const std::vector<std::uint8_t> kept = a.save(file);
        Game b(file, 2u, 0u);
        std::filesystem::remove(file);
        const std::vector<std::uint8_t> again = b.resumed ? b.save(file) : std::vector<std::uint8_t>{};
        std::filesystem::remove(file);
        const std::size_t there = pieces(a).size(), heaps = heaps_in_first_room(a);
        const bool same = !kept.empty() && again == kept && pieces(a) == pieces(b) &&
                          a.w.compute_authoritative_hash() == b.w.compute_authoritative_hash();
        CHECK_MSG(there >= 2u && same, "6.AN " + std::to_string(later) + " steps after the roof broke, " +
                                           std::to_string(there) + " and " + std::to_string(pieces(b).size()) +
                                           " pieces come down; another moment:" + differ(a, b, kept, again));
        int steps = 0;
        bool alike = b.resumed;
        for (; alike && steps < 240 && heaps_in_first_room(a) == heaps; ++steps) {
            a.step({});
            b.step({});
            alike = pieces(a) == pieces(b) && a.feet() == b.feet() &&
                    a.w.compute_authoritative_hash() == b.w.compute_authoritative_hash();
        }
        CHECK_MSG(alike && heaps_in_first_room(a) == heaps + 1u && pieces(a).empty(),
                  "6.AN " + std::to_string(later) + " steps after the roof broke, step " + std::to_string(steps) +
                      (alike ? " after loading: " : " after loading, no longer alike: ") +
                      std::to_string(pieces(a).size()) + " and " + std::to_string(pieces(b).size()) +
                      " pieces come down;" + what_differs(a, b));
    }
}

// 6.AN Whom a falling roof has hit before the game was saved, it does not hit again after loading.
void a_hit_by_rock_is_remembered(const std::filesystem::path& dir) {
    Game a(42ull, 1u, 0u);
    const auto roof = std::ranges::find(a.w.Rho.spans, ChunkCoord3D{}, &world::StructuralSpan::chunk);
    if (roof != a.w.Rho.spans.end()) {
        roof->span_mm = 32'000;
        roof->arch_thickness_mm = 350;
        roof->gsi = 15;
    }
    Vec3Mm under{};
    std::int64_t pieces = 0;
    for (int i = 0; i < 4 && pieces == 0; ++i) {
        a.step({});
        for (const auto& t : a.st->snapshot_physics_props()) {
            if (!t.jolt_driven) continue;
            under.x += t.body.pos_mm.x, under.y += t.body.pos_mm.y, under.z += t.body.pos_mm.z;
            ++pieces;
        }
    }
    CHECK_MSG(pieces > 0, "6.AN no roof comes down");
    if (pieces == 0) return;
    under = {under.x / pieces, under.y / pieces - 1'200LL, under.z / pieces};
    for (int i = 0; i < 1'000 && a.st->eval_world_sdf_global_mm(under) > 0.0f; ++i)
        under.y -= 10LL;
    const ChunkCoord3D o = a.st->origin_chunk();
    a.p.lx = static_cast<float>(under.x - o.x * kChunkExtentMm) * 0.001f;
    a.p.ly = static_cast<float>(under.y - o.y * kChunkExtentMm) * 0.001f + 1.72f;
    a.p.lz = static_cast<float>(under.z - o.z * kChunkExtentMm) * 0.001f;
    a.st->sync_authoritative_body_from_local(a.p.lx, a.p.ly, a.p.lz, a.p.fps_ctrl);
    int steps = 0;
    for (; steps < 80 && !a.hit_by_rock; ++steps)
        a.step({});
    const bool was_hit = a.hit_by_rock;
    const auto file = dir / "hit_by_rock.islwe";
    const bool saved = !a.save(file).empty();
    Game b(file, 2u, 0u);
    std::filesystem::remove(file);
    int again_here = 0, again_loaded = 0;
    for (int i = 0; i < 60 && saved && b.resumed; ++i) {
        a.step({});
        b.step({});
        again_here += a.hit_by_rock ? 1 : 0;
        again_loaded += b.hit_by_rock ? 1 : 0;
    }
    CHECK_MSG(was_hit && saved && b.resumed && again_here == 0 && again_loaded == 0 &&
                  a.p.fps_ctrl.health_hp == b.p.fps_ctrl.health_hp,
              "6.AN a roof " + std::string(was_hit ? "hit" : "missed") + " the player after " + std::to_string(steps) +
                  " steps, then " + std::to_string(again_here) + " times more, and after loading " +
                  std::to_string(again_loaded) + "; health " + std::to_string(a.p.fps_ctrl.health_hp) + " and " +
                  std::to_string(b.p.fps_ctrl.health_hp));
}

// 6.AO The world itself lets a roof fall, and the player digs on in that room before the streamer has looked there
// again. The rubble lies there all the same. It used to be missing until the game was loaded. In a world of 3.6.0 it is
// there at once, in a new one the roof comes down in pieces first.
void rubble_is_there_when_the_player_digs_on(const std::filesystem::path& dir) {
    constexpr ChunkCoord3D kRoom{};
    for (const auto made_by : {config::WorldGenerator::V300, config::WorldGenerator::V370}) {
        const bool in_pieces = made_by == config::WorldGenerator::V370;
        const std::string who = in_pieces ? "6.AO new world: " : "6.AO world of 3.6.0: ";
        Game a(42ull, 1u, 0u, false, made_by);
        for (auto& roof : a.w.Rho.spans) {
            if (roof.chunk != kRoom) continue;
            roof.span_mm = 32'000;
            roof.arch_thickness_mm = 350;
            roof.gsi = 15;
        }
        const auto changes = [&] {
            const auto in_room = a.w.Dcal.sdf_edits.find(kRoom);
            return in_room != a.w.Dcal.sdf_edits.end() ? in_room->second.size() : 0u;
        };
        const std::size_t heaps = heaps_in_first_room(a), before = changes();
        a.step({}); // The roof gives way at its end.
        const std::size_t edits = changes() - before, falls = a.w.Rho.falls.size();
        const auto hit = a.st->strike_survey_hammer(a.p.lx, a.p.ly, a.p.lz, 0.55f, -0.82f, 0.0f, true, a.p.fps_ctrl);
        int steps = 0;
        do {
            a.step({});
            ++steps;
        } while (in_pieces && steps < 240 && heaps_in_first_room(a) == heaps);
        CHECK_MSG((in_pieces ? edits == 0u && falls > 0u && steps > 5 : edits >= 2u && falls == 0u) &&
                      hit.carved_voxel && heaps_in_first_room(a) == heaps + 1u,
                  who + std::to_string(edits) + " changes of the rock by the roof, " + std::to_string(falls) +
                      " roofs to come down, dug " + std::to_string(hit.carved_voxel) + ", heaps of rubble " +
                      std::to_string(heaps) + " and " + std::to_string(steps) + " steps later " +
                      std::to_string(heaps_in_first_room(a)));
        const auto file = dir / "rubble.islwe";
        const bool saved = !a.save(file).empty();
        Game b(file, 2u, 0u);
        std::filesystem::remove(file);
        int alike = 0;
        while (saved && b.resumed && alike < 20 && a.feet() == b.feet() &&
               a.w.compute_authoritative_hash() == b.w.compute_authoritative_hash()) {
            a.step({});
            b.step({});
            ++alike;
        }
        CHECK_MSG(alike == 20, who + "goes on alike for " + std::to_string(alike) +
                                   " of 20 steps after loading:" + what_differs(a, b));
    }
}

// 6.AH When the air of a room gets a grid of its own, its heat is booked in one receipt or in two. That depends on the
// balance of the room, which no save keeps: a loaded world must count its receipts on as one that was not left.
void receipts_count_alike_after_loading() {
    constexpr auto kEnergy = tx::ConservedQuantity::EnergyMilliJ;
    const Seed128 s = seed128_from_u64(0ull, 42ull);
    world::World w = world::World::create(s, *config::resolve_rule_stack("default", s));
    simulation::run_world_genesis(w, 50u);
    simulation::step_world_tick(w, kEnvStepTicks20Hz);
    const ChunkCoord3D c = w.Hcal.chambers.front().chunk;
    w.Hcal.gas_grids.clear(); // The first step gave the room a grid.
    world::World loaded = game::clone_world_for_async_save(w);
    CHECK(loaded.compute_authoritative_hash() == w.compute_authoritative_hash());
    // The room had 5 mJ in the books, and pyrite has warmed it since.
    const StableId room = simulation::hydro_chamber_flux_owner(w, 0u);
    CHECK(w.flux_gate.set_balance(room, kEnergy, simulation::kEnergySubtypeThermal, 5).has_value());
    CHECK(w.flux_gate.set_balance(room, kEnergy, simulation::kEnergySubtypeAmdExotherm, 1).has_value());
    const auto booked = [&](world::World& in) {
        const std::size_t before = in.flux_gate.committed_receipts().size();
        (void)simulation::enable_spatial_gas_grid(in, c, 0u, 300, 0);
        const auto& all = in.flux_gate.committed_receipts();
        return std::count_if(all.begin() + static_cast<std::ptrdiff_t>(before), all.end(),
                             [&](const tx::FluxReceipt& r) { return r.quantity == kEnergy; });
    };
    const auto here = booked(w), there = booked(loaded);
    CHECK_MSG(here == 2 && there == 1, "6.AH receipts for the heat of a room: " + std::to_string(here) + " and " +
                                           std::to_string(there) + " after loading");
    CHECK_MSG(w.compute_authoritative_hash() == loaded.compute_authoritative_hash(),
              "6.AH the loaded world goes on with receipt " + std::to_string(loaded.next_flux_tx_ordinal) +
                  ", the other with " + std::to_string(w.next_flux_tx_ordinal));
}

} // namespace

// The long tests of gate 6: games that are saved, loaded and gone on with
void games_go_on() {
    const auto dir = std::filesystem::temp_directory_path() / "islwe_games_go_on";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    old_worlds_keep_what_they_have(dir);
    save_of_3_5_0_goes_on(dir);
    receipts_count_alike_after_loading();
    replay_goes_as_the_game_did();
    rooms_are_visited_in_the_air_too();
    a_save_between_two_layers_goes_on(dir);
    a_gate_stays_shut_after_loading(dir);
    a_save_loads_into_the_running_game(dir);
    a_fall_of_rock_goes_on(dir);
    a_hit_by_rock_is_remembered(dir);
    rubble_is_there_when_the_player_digs_on(dir);
    // The CI job of the 200 seeds takes all of them (islwe_tests --fights)
    fights_go_on(1ull, 4ull, dir);
    std::filesystem::remove_all(dir, ec);
}

} // namespace islwe::tests
