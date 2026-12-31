#include "test_harness.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/population.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace islwe::tests {

namespace {

using world::Fine;
using world::Population;

constexpr StableId kStalker{0x7001u, 42u}, kExplorer{0x7001u, 43u};

// What is in the rooms, before it is stored
struct Rooms {
    std::map<ChunkCoord3D, world::RoomChanges> changes;
    std::vector<world::RubbleHeap> heaps;

    [[nodiscard]] Population stored() const {
        Population p;
        for (const auto& [c, room] : changes)
            p.away[c] = world::store_room(c, room);
        p.heaps = heaps;
        return p;
    }
};

// Two creatures in the middle of a fight and a crate on its way down, in rooms on both sides of the origin
Rooms a_fight() {
    Rooms p;
    const ChunkCoord3D here{-3, 1, 2}, there{2, -1, -4};
    const auto at = [](ChunkCoord3D c, std::int64_t x, std::int64_t y, std::int64_t z) {
        return Vec3Mm{c.x * kChunkExtentMm + x, c.y * kChunkExtentMm + y, c.z * kChunkExtentMm + z};
    };

    world::InhabitantState stalker;
    stalker.id = kStalker;
    stalker.pos_mm = at(here, 4'211, 903, 30'112);
    stalker.base_mm = at(here, 9'000, 900, 21'000);
    stalker.vx = 1.37f;
    stalker.vy = -0.0625f;
    stalker.vz = -2.91f;
    stalker.yaw = -3.0517578e-5f;
    stalker.hp = 38.3f;
    stalker.windup_s = 0.21f;
    stalker.attack_cooldown_s = 0.85f;
    stalker.alert_hold_s = 7.45f;
    stalker.last_target_mm = at(here, -5'000, 1'700, 40'000);
    stalker.last_seen_feet_mm = at(here, -5'000, 900, 40'000);
    stalker.nav_waypoints_mm = {at(here, 4'500, 900, 31'000), at(here, 120, 950, 35'333),
                                at(here, -4'800, 1'010, 39'800)};
    stalker.nav_wp_idx = 1u;
    stalker.nav_on_tiles = true;
    stalker.nav_stuck = 1u; // One bit from its usual value, which is not to be written
    stalker.nav_goal_mm = at(here, -5'000, 900, 40'000);
    stalker.alerted_sight = true;
    stalker.scent_hold_s = 2.0f;
    stalker.scent_goal_mm = at(here, 1, 2, 3);
    stalker.combat_swing.phase = physics::CombatPhase::ActiveArc;
    stalker.combat_swing.phase_start = WorldTime{123'456'789'000};
    p.changes[here].inhabitants.push_back(stalker);

    world::InhabitantState dead;
    dead.id = kExplorer;
    dead.pos_mm = at(here, 12'000, -340, 12'000);
    dead.hp = 0.0f;
    dead.active = false;
    dead.toggled = true;
    dead.alerted_sound = true;
    dead.hit_delivered_this_arc = true;
    p.changes[here].inhabitants.push_back(dead);

    world::LooseThingState crate;
    crate.id = 77u;
    crate.pos_mm = at(there, 16'000, 5'120, 7'001);
    crate.prev_pos_mm = at(there, 16'003, 5'190, 7'002);
    crate.vel_mm_s = {-60, -1'400, 20};
    crate.orient_q16 = {120, -45'000, 7, 47'600};
    crate.ang_vel_mrad_s = {900, -31, 12};
    crate.yaw = 0.7853982f;
    crate.pitch_tilt = -0.125f;
    crate.tension_mN = -9'810'000;
    crate.lit = false;
    crate.sleeping = true;
    p.changes[there].things.push_back(crate);
    crate.id = 78u;
    crate.active = false;
    crate.grounded = true;
    p.changes[there].things.push_back(crate);

    p.heaps.push_back({here, at(here, 20'000, 0, 9'000), 1'350, 18'400'000'000});
    p.heaps.push_back({there, at(there, 1'000, -200, 31'000), 2'100, 0});
    return p;
}

std::vector<std::uint8_t> bytes_of(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// What the save at `path` says about creatures and things, or nothing if it does not open
std::optional<Population> population_in(std::span<const std::uint8_t> file) {
    const auto sc = persistence::SaveContainer::open_from_bytes(file);
    if (!sc) return std::nullopt;
    auto w = sc->load_world_snapshot();
    if (!w) return std::nullopt;
    return std::move(w->E.population);
}

} // namespace

void population_in_saves(const std::filesystem::path& dir) {
    const Rooms rooms = a_fight();
    const Population fight = rooms.stored();
    const auto is_refused = [](const Rooms& bad, const std::string& why) {
        const auto read = world::deserialize_population(world::serialize_population(bad.stored()));
        return !read && read.error().message.find(why) != std::string::npos;
    };

    // A number of the game becomes the same number again, bit for bit
    {
        std::uint64_t r = 88'172'645'463'325'252ull;
        int odd = 0;
        for (int i = 0; i < 100'000; ++i) {
            r ^= r << 13;
            r ^= r >> 7;
            r ^= r << 17;
            const float v = std::ldexp(static_cast<float>(static_cast<std::int32_t>(r >> 40)) - 8'388'608.0f,
                                       static_cast<int>(r % 40u) - 41);
            const Fine f = v;
            if (std::fabs(v) >= 0x1p-17f && static_cast<float>(f) != v) ++odd;
            if (std::fabs(static_cast<float>(f) - v) > 0x1p-41f) ++odd;
        }
        CHECK(odd == 0);
        CHECK(Fine(std::numeric_limits<float>::infinity()).steps == 1LL << 62);
        CHECK(Fine(-std::numeric_limits<float>::infinity()).steps == -(1LL << 62));
        CHECK(Fine(std::numeric_limits<float>::quiet_NaN()).steps == 0);
        Fine f = 1.5f;
        f += 0.25f;
        f -= 1.0f;
        f *= 3.0f;
        CHECK(f == Fine(2.25f) && f > 2.0f);
    }

    // There is one way to write a population: what is cut or changed is refused, or it says something else.
    const std::vector<std::uint8_t> written = world::serialize_population(fight);
    {
        const auto read = world::deserialize_population(written);
        CHECK(read.has_value() && *read == fight);
        CHECK(world::deserialize_population(world::serialize_population({})).value() == Population{});
        std::size_t cuts_read = 0, other_read = 0, same_read = 0;
        for (std::size_t n = 0; n < written.size(); ++n)
            if (world::deserialize_population(std::span(written).first(n))) ++cuts_read;
        for (std::size_t i = 0; i < written.size(); ++i) {
            for (unsigned bit = 0; bit < 8u; ++bit) {
                auto bad = written;
                bad[i] = static_cast<std::uint8_t>(bad[i] ^ (1u << bit));
                const auto p = world::deserialize_population(bad);
                if (!p) continue;
                ++other_read;
                if (*p == fight || world::serialize_population(*p) != bad) ++same_read;
            }
        }
        CHECK_MSG(cuts_read == 0u, std::to_string(cuts_read) + " of the cuts were read");
        CHECK_MSG(other_read > 0u && same_read == 0u, std::to_string(same_read) + " of " + std::to_string(other_read));
        auto longer = written;
        longer.push_back(0u);
        CHECK(!world::deserialize_population(longer));

        for (const auto& [c, room] : rooms.changes) {
            const auto again = world::read_room(c, read->away.at(c)->bytes);
            CHECK(again.has_value() && *again == room);
            CHECK(read->away.at(c)->digest == fight.away.at(c)->digest);
        }

        Rooms bad = rooms;
        std::swap(bad.changes.begin()->second.inhabitants[0], bad.changes.begin()->second.inhabitants[1]);
        CHECK(is_refused(bad, "its inhabitants are out of order"));
        bad = rooms;
        std::swap(bad.changes.rbegin()->second.things[0], bad.changes.rbegin()->second.things[1]);
        CHECK(is_refused(bad, "its things are out of order"));
        bad = rooms;
        bad.changes[{9, 9, 9}] = {};
        CHECK(is_refused(bad, "a room is empty"));
        bad = rooms;
        bad.changes.begin()->second.inhabitants[0].pos_mm.x += 1LL << 41;
        CHECK(is_refused(bad, "a place is too far away"));
        bad = rooms;
        bad.heaps[0].radius_mm = 0;
        CHECK(is_refused(bad, "a heap has no size"));
        Rooms twins = rooms;
        auto& things = twins.changes.rbegin()->second.things;
        things.push_back(things.back()); // Two may have drawn the same id
        auto& inhabitants = twins.changes.begin()->second.inhabitants;
        inhabitants.push_back(inhabitants.back());
        const auto both = world::deserialize_population(world::serialize_population(twins.stored()));
        CHECK(both.has_value() && *both == twins.stored());
    }

    // Whichever of three with the same id has changed, each finds its own state again, in whatever order they stand.
    {
        const ChunkCoord3D c{4, -2, 0};
        const auto as_planned = [&] {
            Population p;
            for (const std::uint64_t lo : {8u, 9u, 9u, 9u}) {
                world::Inhabitant e;
                e.id = {5u, lo};
                e.home_chunk = c;
                p.inhabitants.push_back(e);
                world::LooseThing t;
                t.body.id = static_cast<std::uint32_t>(lo);
                t.home_chunk = c;
                p.things.push_back(t);
            }
            p.remember_plan(0u, 0u);
            return p;
        };
        CHECK(as_planned().stored() == Population{});
        std::size_t own = 0, kept = 0;
        for (std::size_t who = 0; who < 4u; ++who) {
            Population p = as_planned();
            p.inhabitants[who].hp = 12.5f;
            p.things[who].active = false;
            std::ranges::reverse(p.inhabitants);
            std::ranges::reverse(p.things);
            const auto saved = world::deserialize_population(world::serialize_population(p));
            CHECK(saved.has_value() && saved->away.size() == 1u);
            p.send_away([](ChunkCoord3D) { return true; });
            kept += saved == p;
            Population again = as_planned();
            again.away = p.away;
            again.come_back(c, 0u, 0u);
            for (std::size_t i = 0; i < 4u; ++i)
                own +=
                    again.inhabitants[i].hp == Fine(i == who ? 12.5f : 80.0f) && again.things[i].active == (i != who);
            kept += again.stored() == p;
        }
        CHECK_MSG(own == 16u && kept == 8u,
                  std::to_string(own) + " of 16 with their own state, " + std::to_string(kept) + " of 8 stored alike");
    }

    // Each member that changes makes another hash and comes back from the save.
    {
        const ChunkCoord3D c = rooms.changes.begin()->first;
        const auto differs = [&](auto change) {
            world::RoomChanges room;
            room.inhabitants.resize(1);
            room.things.resize(1);
            const auto before = world::store_room(c, room);
            change(room.inhabitants[0], room.things[0]);
            const auto after = world::store_room(c, room);
            const auto read = world::read_room(c, after->bytes);
            return after->digest != before->digest && read.has_value() && *read == room;
        };
        using S = world::InhabitantState;
        using T = world::LooseThingState;
        for (auto m : {&S::pos_mm, &S::base_mm, &S::last_target_mm, &S::nav_from_mm, &S::nav_goal_mm,
                       &S::last_seen_feet_mm, &S::scent_goal_mm})
            CHECK(differs([m](S& s, T&) { (s.*m).y += 7; }));
        for (auto m : {&S::vx, &S::vy, &S::vz, &S::yaw, &S::hp, &S::windup_s, &S::attack_cooldown_s,
                       &S::vocal_cooldown_s, &S::walk_cycle_phase, &S::alert_hold_s, &S::idle_pause_s,
                       &S::nav_repath_timer_s, &S::nav_off_tiles_s, &S::nav_follow_s, &S::scent_hold_s})
            CHECK(differs([m](S& s, T&) { s.*m -= 0.1f; }));
        for (auto m : {&S::nav_on_tiles, &S::active, &S::toggled, &S::alerted_sight, &S::alerted_sound,
                       &S::hit_delivered_this_arc})
            CHECK(differs([m](S& s, T&) { s.*m = !(s.*m); }));
        CHECK(differs([](S& s, T&) { s.id.hi = ~0ull; }));
        CHECK(differs([](S& s, T&) { s.patrol_idx = 200u; }));
        CHECK(differs([](S& s, T&) { s.nav_stuck = 9u; }));
        CHECK(differs([](S& s, T&) { s.nav_wp_idx = 300u; }));
        CHECK(differs([](S& s, T&) { s.nav_waypoints_mm = {{0, 0, 0}, {1, -2, 3}}; }));
        CHECK(differs([](S& s, T&) { s.combat_swing.phase = physics::CombatPhase::Windup; }));
        CHECK(differs([](S& s, T&) { s.combat_swing.phase_start.ticks = 5; }));
        CHECK(differs([](S& s, T&) { ++s.combat_swing.windup_ticks; }));
        CHECK(differs([](S& s, T&) { ++s.combat_swing.active_ticks; }));
        CHECK(differs([](S& s, T&) { ++s.combat_swing.recovery_ticks; }));
        for (auto m : {&T::pos_mm, &T::prev_pos_mm, &T::vel_mm_s, &T::ang_vel_mrad_s})
            CHECK(differs([m](S&, T& t) { (t.*m).z -= 9; }));
        for (auto m : {&T::yaw, &T::pitch_tilt, &T::roll_tilt})
            CHECK(differs([m](S&, T& t) { t.*m += 0.3f; }));
        for (auto m : {&T::lit, &T::active, &T::grounded, &T::sleeping})
            CHECK(differs([m](S&, T& t) { t.*m = !(t.*m); }));
        CHECK(differs([](S&, T& t) { t.id = ~0u; }));
        CHECK(differs([](S&, T& t) { t.orient_q16.w = -1; }));
        CHECK(differs([](S&, T& t) { t.tension_mN = 1; }));
    }

    // The save
    const Seed128 seed = seed128_from_u64(0x3600ull, 42ull);
    const auto rules = *config::resolve_rule_stack("default", seed);
    world::World w = world::World::create(seed, rules);
    w.Omega.now = WorldTime{7'000'000};
    const WorldId wid = w.Omega.world_id;
    const Blake3Hash planned_hash = w.compute_authoritative_hash();
    const auto path = dir / "population.islwe";
    auto sc = persistence::SaveContainer::create_new(path, wid, seed);
    CHECK(sc.has_value() && sc->save_world_snapshot(w, true).has_value());
    if (!sc) return;
    // Without changes the save is what it was before 3.6.0.
    CHECK(!sc->read_segment(persistence::SegmentTypeV2::Population, wid).has_value());
    const std::vector<std::uint8_t> planned_file = bytes_of(path);

    w.E.population = fight;
    const Blake3Hash fight_hash = w.compute_authoritative_hash();
    CHECK(fight_hash != planned_hash);
    Rooms weaker = rooms;
    weaker.changes.begin()->second.inhabitants[0].hp -= 0x1p-10f;
    w.E.population = weaker.stored();
    CHECK(w.compute_authoritative_hash() != fight_hash);
    w.E.population = fight;
    w.E.population.heaps[0].mass_mg += 1;
    CHECK(w.compute_authoritative_hash() != fight_hash);
    w.E.population = fight;
    CHECK(sc->save_world_snapshot(w, true).has_value());
    const std::vector<std::uint8_t> fight_file = bytes_of(path);
    {
        const auto open = persistence::SaveContainer::open_existing(path);
        const auto loaded = open ? open->load_world_snapshot() : Result<world::World>(std::unexpected(open.error()));
        CHECK(loaded.has_value() && loaded->E.population == fight &&
              loaded->compute_authoritative_hash() == fight_hash);
    }
    CHECK(population_in(planned_file) == Population{});
    // What could not be read again does not take the world with it.
    {
        Rooms far = rooms;
        far.changes.begin()->second.inhabitants[0].pos_mm.x += 1LL << 41;
        w.E.population = far.stored();
        auto other = persistence::SaveContainer::create_new(dir / "population_unreadable.islwe", wid, seed);
        CHECK(other.has_value() && other->save_world_snapshot(w, true).has_value());
        const auto loaded = other->load_world_snapshot();
        CHECK(loaded.has_value() && loaded->Omega.now == w.Omega.now && loaded->E.population.empty());
        w.E.population = fight;
        w.E.population.heaps.assign(90'000u, rooms.heaps[0]); // Over a megabyte
        ParserLimits small{};
        small.max_record_raw_bytes = 1u << 20;
        auto full = persistence::SaveContainer::open_existing(dir / "population_unreadable.islwe", small);
        CHECK(full.has_value() && full->save_world_snapshot(w, true).has_value());
        const auto still = full->load_world_snapshot();
        CHECK(still.has_value() && still->Omega.now == w.Omega.now && still->E.population.empty());
        w.E.population = fight;
    }

    // Each byte of the record turned over, and the file cut at each of its bytes: the save does not open, or the older
    // state is found, or it is the fight as it was. None makes other creatures.
    {
        const auto open = persistence::SaveContainer::open_from_bytes(fight_file);
        std::uint64_t from = 0, to = 0;
        for (const auto& e : open->directory()) {
            if (e.segment_type != static_cast<std::uint32_t>(persistence::SegmentTypeV2::Population)) continue;
            CHECK((e.flags & persistence::kRecordFlagSafeToSkip) != 0u);
            from = e.record_offset;
            to = e.record_offset + e.record_length;
        }
        CHECK(from >= planned_file.size() && to > from + 64u && to <= fight_file.size());
        int refused = 0, older = 0, same = 0, other = 0;
        const auto count = [&](std::span<const std::uint8_t> file) {
            const auto p = population_in(file);
            ++(!p ? refused : *p == fight ? same : p->empty() ? older : other);
        };
        for (std::uint64_t i = from; i < to; ++i) {
            auto bad = fight_file;
            bad[static_cast<std::size_t>(i)] ^= 0x20u;
            count(bad);
        }
        CHECK_MSG(other == 0 && refused + older > static_cast<int>(to - from) / 2,
                  std::to_string(refused) + " refused, " + std::to_string(same) + " unchanged, " +
                      std::to_string(older) + " older, " + std::to_string(other) + " others");
        refused = older = same = other = 0;
        for (std::size_t n = planned_file.size(); n < fight_file.size(); n += n < to ? 1u : 7u)
            count(std::span(fight_file).first(n));
        CHECK_MSG(other == 0 && older > 0, std::to_string(refused) + " refused, " + std::to_string(older) + " older, " +
                                               std::to_string(same) + " unchanged");
    }

    // A version before 3.6.0 has saved into the same file since: its world counts, with creatures as they are planned.
    {
        const auto old_path = dir / "population_then_older.islwe";
        std::filesystem::copy_file(path, old_path, std::filesystem::copy_options::overwrite_existing);
        const WorldTime at = w.Omega.now;
        const WorldTime later{at.ticks + 6'000};
        w.E.population = {};
        w.Omega.now = later;
        const auto later_path = dir / "population_older_alone.islwe";
        auto alone = persistence::SaveContainer::create_new(later_path, wid, seed);
        CHECK(alone.has_value() && alone->save_world_snapshot(w, true).has_value());
        w.E.population = fight;
        w.Omega.now = at;
        auto old = persistence::SaveContainer::open_existing(old_path);
        std::vector<persistence::SegmentWriteSpec> segments;
        for (const auto type : {persistence::SegmentTypeV2::RuleConfig, persistence::SegmentTypeV2::Checkpoint}) {
            persistence::SegmentWriteSpec s{};
            s.segment_type = type;
            s.scope_id = wid;
            s.logical_sequence = static_cast<std::uint64_t>(at.ticks) + 1u; // Even at the same time
            s.state_class = world::StateClass::Authoritative;
            s.codec = persistence::CodecIdV2::ZstdFrame;
            s.raw_payload = alone->read_segment(type, wid).value();
            segments.push_back(std::move(s));
        }
        CHECK(old.has_value() && old->commit_transaction(segments).has_value());
        CHECK(old->read_segment(persistence::SegmentTypeV2::Population, wid).has_value());
        const auto loaded = old->load_world_snapshot();
        CHECK(loaded.has_value() && loaded->Omega.now == later && loaded->E.population.empty());
        // And when this version saves again, that is what is found.
        CHECK(loaded.has_value() && old->save_world_snapshot(*loaded, true).has_value());
        const auto again = old->load_world_snapshot();
        CHECK(again.has_value() && again->E.population.empty());
        CHECK(old->save_world_snapshot(w, true).has_value() && old->compact().has_value());
        const auto compacted = old->load_world_snapshot();
        CHECK(compacted.has_value() && compacted->E.population == fight);
    }
}

} // namespace islwe::tests
