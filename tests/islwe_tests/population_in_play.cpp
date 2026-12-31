#include "test_harness.hpp"

#include "game_saves.hpp"
#include "infinite_world.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/population.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

using runtime::InfiniteWorldStreamer;
using runtime::InteractiveKind;

constexpr ChunkCoord3D kHome{0, 0, 0};
constexpr ChunkCoord3D kFarAway{9, 1, -7}; // No room within two of it is within two of the other.

struct StayCounts {
    std::size_t rooms{0};
    std::size_t hurt{0};
    std::size_t dead{0};
    std::size_t elsewhere{0}; // creatures and things
    std::size_t broken{0};
    std::size_t same_as_before{0}; // rooms, each time that they are looked at again
    std::size_t looks{0};
    std::string wrong;
};

// Everyone in a room as they are, in the order in which they take their turns
std::map<ChunkCoord3D, world::RoomChanges> rooms_of(const world::World& w) {
    std::map<ChunkCoord3D, world::RoomChanges> rooms;
    for (const auto& e : w.E.population.inhabitants)
        rooms[e.home_chunk].inhabitants.push_back(e.state());
    for (const auto& t : w.E.population.things)
        rooms[t.home_chunk].things.push_back(t.state());
    return rooms;
}

// What a player, or time, does to the rooms around them
void disturb(world::World& w, StayCounts& n) {
    std::size_t i = 0;
    for (auto& e : w.E.population.inhabitants) {
        if (e.kind == InteractiveKind::PortcullisLever || e.kind == InteractiveKind::SluiceWheel) continue;
        ++i;
        if (i % 5u == 0u) {
            e.hp *= 0.37f;
            ++n.hurt;
        }
        if (i % 7u == 1u) {
            e.hp = 0.0f;
            e.active = false;
            ++n.dead;
        }
        if (i % 3u == 0u) {
            e.pos_mm = {e.pos_mm.x + 700, e.pos_mm.y + 41, e.pos_mm.z - 333};
            e.yaw = -2.0f + 0.01f * static_cast<float>(i % 100u);
            ++n.elsewhere;
        }
        if (i % 11u == 2u) {
            e.alert_hold_s = 6.25f;
            e.alerted_sight = true;
            e.nav_goal_mm = {e.pos_mm.x - 40'000, e.pos_mm.y, e.pos_mm.z + 9'000};
            e.last_target_mm = e.last_seen_feet_mm = e.nav_goal_mm;
            e.nav_waypoints_mm = {e.pos_mm, {e.pos_mm.x - 20'000, e.pos_mm.y - 100, e.pos_mm.z}, e.nav_goal_mm};
            e.nav_wp_idx = 1u;
            e.nav_on_tiles = true;
        }
    }
    std::size_t j = 0;
    for (auto& t : w.E.population.things) {
        ++j;
        if (j % 2u == 0u) {
            t.body.pos_mm = {t.body.pos_mm.x - 1'250, t.body.pos_mm.y - 7, t.body.pos_mm.z + 90};
            t.body.prev_pos_mm = t.body.pos_mm;
            t.body.vel_mm_s = {0, -120, 3};
            t.yaw = 1.75f;
            ++n.elsewhere;
        }
        if (j % 5u == 1u) {
            t.active = false;
            ++n.broken;
        }
    }
    w.E.population.heaps.push_back({{-1, 0, 1}, {-20'000, 9'000, 40'000}, 1'900, 71'000'000'000});
}

struct Visit {
    explicit Visit(world::World world) : w(std::make_unique<world::World>(std::move(world))) {
        st = std::make_unique<InfiniteWorldStreamer>(w->Omega.master_seed, 1u, 0u, 256u);
        st->set_attached_world(w.get());
    }

    void go_to(ChunkCoord3D c) {
        float x = 16.384f, y = 12.4f, z = 16.384f;
        st->teleport_to_chunk(c.x, c.y, c.z, x, y, z, true);
        // The rooms around join when the player comes and their plans are there.
        for (std::int64_t dz = -2; dz <= 2; ++dz)
            for (std::int64_t dy = -1; dy <= 1; ++dy)
                for (std::int64_t dx = -2; dx <= 2; ++dx)
                    (void)st->ensure_plan(c.x + dx, c.y + dy, c.z + dz);
        st->teleport_to_chunk(c.x, c.y, c.z, x, y, z, true);
    }

    std::unique_ptr<world::World> w;
    std::unique_ptr<InfiniteWorldStreamer> st;
};

std::optional<world::World> saved_and_loaded(const world::World& w, const std::filesystem::path& file) {
    std::filesystem::remove(file);
    const world::World copy = game::clone_world_for_async_save(w);
    {
        auto sc = persistence::SaveContainer::create_new(file, w.Omega.world_id, w.Omega.master_seed);
        if (!sc || !sc->save_world_snapshot(copy, true)) return std::nullopt;
    }
    std::optional<world::World> out;
    if (auto sc = persistence::SaveContainer::open_existing(file)) {
        if (auto loaded = sc->load_world_snapshot()) out = std::move(*loaded);
    }
    std::filesystem::remove(file);
    return out;
}

void compare_rooms(const std::string& when, const std::map<ChunkCoord3D, world::RoomChanges>& before,
                   const world::World& w, StayCounts& n) {
    const auto now = rooms_of(w);
    for (const auto& [c, room] : before) {
        ++n.looks;
        const auto it = now.find(c);
        if (it != now.end() && it->second == room) {
            ++n.same_as_before;
            continue;
        }
        n.wrong += "\n  " + when + ": room (" + std::to_string(c.x) + "," + std::to_string(c.y) + "," +
                   std::to_string(c.z) + ") ";
        if (it == now.end()) {
            n.wrong += "is not there";
            continue;
        }
        const auto& a = room.inhabitants;
        const auto& b = it->second.inhabitants;
        n.wrong += std::to_string(a.size()) + "/" + std::to_string(b.size()) + " inhabitants";
        for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
            if (!(a[i] == b[i])) n.wrong += ", " + std::to_string(i) + " differs";
        n.wrong += it->second.things == room.things ? "" : ", things differ";
    }
    if (now.size() != before.size())
        n.wrong +=
            "\n  " + when + ": " + std::to_string(now.size()) + " rooms instead of " + std::to_string(before.size());
}

void stay_as_they_are(std::uint64_t seed, const std::filesystem::path& file, StayCounts& n) {
    const Seed128 s = seed128_from_u64(0ull, seed);
    const auto rules = config::resolve_rule_stack("default", s);
    CHECK(rules.has_value());
    if (!rules) return;
    const std::string who = "seed " + std::to_string(seed) + ", ";

    Visit first(world::World::create(s, *rules));
    first.go_to(kHome);
    // Rooms in which nothing has happened need no place in a save.
    CHECK_MSG(!first.w->E.population.nobody_present() && first.w->E.population.stored().empty(),
              "6.AC " + who + "an untouched world stores " +
                  std::to_string(first.w->E.population.stored().away.size()) + " rooms");
    const Blake3Hash untouched = first.w->compute_authoritative_hash();

    disturb(*first.w, n);
    const auto before = rooms_of(*first.w);
    n.rooms += before.size();
    const Blake3Hash disturbed = first.w->compute_authoritative_hash();
    CHECK(disturbed != untouched);

    // Saved where they are
    auto here = saved_and_loaded(*first.w, file);
    CHECK(here.has_value());
    if (here) {
        CHECK_MSG(here->compute_authoritative_hash() == disturbed,
                  "6.AC " + who + "the hash of a loaded world differs");
        Visit again(std::move(*here));
        again.go_to(kHome);
        compare_rooms(who + "loaded", before, *again.w, n);
        CHECK(again.w->compute_authoritative_hash() == disturbed);
        CHECK(again.w->E.population.heaps == first.w->E.population.heaps);
    }

    // Away, and back again
    first.go_to(kFarAway);
    const auto elsewhere = rooms_of(*first.w);
    CHECK_MSG(!elsewhere.empty() &&
                  std::ranges::none_of(elsewhere, [&](const auto& r) { return before.contains(r.first); }),
              "6.AC " + who + "rooms far away are still here");
    CHECK_MSG(first.w->compute_authoritative_hash() == disturbed, "6.AC " + who + "the hash changes with a walk");
    auto there = saved_and_loaded(*first.w, file);
    first.go_to(kHome);
    compare_rooms(who + "back again", before, *first.w, n);
    CHECK_MSG(first.w->E.population.away.empty(), "6.AC " + who + "a room is here and away");

    // Saved while they were away
    CHECK(there.has_value());
    if (there) {
        Visit again(std::move(*there));
        again.go_to(kFarAway);
        again.go_to(kHome);
        compare_rooms(who + "saved from far away", before, *again.w, n);
    }
}

} // namespace

// 6.AF The save of a player of 3.5.0, which its Linux package wrote after a walk of 23.7 m in world 42 when the game
// was closed (CI run 52920296618), opens with everything that it holds: creatures and things as their plans make them.
void save_of_3_5_0(const std::filesystem::path& dir) {
    const auto file = dir / "save_of_3_5_0.islwe";
    std::filesystem::copy_file(std::filesystem::path(ISLWE_TEST_FIXTURES_DIR) / "v350_played_seed42.islwe", file,
                               std::filesystem::copy_options::overwrite_existing);
    constexpr ChunkCoord3D kLeftAt{0, 0, -1};
    std::optional<world::World> w;
    {
        const auto sc = persistence::SaveContainer::open_existing(file);
        CHECK(sc.has_value());
        if (!sc) return;
        auto loaded = sc->load_world_snapshot();
        const auto ps = sc->load_player_state();
        CHECK(loaded.has_value() && ps.has_value());
        if (!loaded || !ps) return;
        w = std::move(*loaded);
        const auto& at = ps->auth_body_pos;
        CHECK(at.x_mm == 14'413 && std::llabs(at.y_mm + ps->auth_eye_offset_mm - 12'478) <= 2 &&
              at.z_mm == 23'568 - kChunkExtentMm);
        CHECK(ps->health_hp == 50 && w->Omega.now.ticks >= 1'338'000);
        CHECK(!sc->read_segment(persistence::SegmentTypeV2::Population, w->Omega.world_id).has_value());
        CHECK(w->E.population.empty());
    }
    const Seed128 s = seed128_from_u64(0x1517E2026ull, 42ull); // What the game makes of `--seed 42`
    CHECK(w->Omega.master_seed == s);
    const Blake3Hash hash = w->compute_authoritative_hash();

    StayCounts n{};
    Visit fresh(world::World::create(s, *config::resolve_rule_stack("default", s)));
    fresh.go_to(kLeftAt);
    const auto planned = rooms_of(*fresh.w);
    Visit old(std::move(*w));
    old.go_to(kLeftAt);
    compare_rooms("a save of 3.5.0", planned, *old.w, n);
    CHECK(old.w->compute_authoritative_hash() == hash);
    CHECK_MSG(n.looks >= 50u && n.same_as_before == n.looks && n.wrong.empty(), "6.AF" + n.wrong);

    // From here on it is a save of this version.
    disturb(*old.w, n);
    const auto before = rooms_of(*old.w);
    auto again = saved_and_loaded(*old.w, file);
    CHECK(again.has_value());
    if (!again) return;
    Visit later(std::move(*again));
    later.go_to(kLeftAt);
    compare_rooms("saved again", before, *later.w, n);
    CHECK_MSG(n.same_as_before == n.looks && n.wrong.empty(), "6.AF" + n.wrong);
}

// 6.AC What was done to creatures and things stays done, when the player walks away and comes back and when they save
// and load.
void population_in_play(const std::filesystem::path& dir) {
    StayCounts n{};
    for (const std::uint64_t seed : {1ull, 42ull})
        stay_as_they_are(seed, dir / "population_in_play.islwe", n);
    const std::string summary = std::to_string(n.rooms) + " rooms, " + std::to_string(n.hurt) + " hurt, " +
                                std::to_string(n.dead) + " dead, " + std::to_string(n.elsewhere) + " moved, " +
                                std::to_string(n.broken) + " broken; " + std::to_string(n.same_as_before) + "/" +
                                std::to_string(n.looks) + " rooms as they were";
    std::cout << "[INFO] 6.AC " << summary << "\n";
    CHECK_MSG(n.rooms >= 100u && n.hurt >= 100u && n.dead >= 100u && n.elsewhere >= 100u && n.broken >= 10u,
              "6.AC too little happened: " + summary);
    CHECK_MSG(n.looks == 3u * n.rooms && n.same_as_before == n.looks && n.wrong.empty(), "6.AC " + summary + n.wrong);
}

} // namespace islwe::tests
