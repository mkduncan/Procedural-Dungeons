#include "test_harness.hpp"

#include "play_moment.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

using navigation::WalkTile;
using runtime::PlayMoment;

constexpr ChunkCoord3D kHere{-3, 1, 2}, kThere{2, -1, -4};

Vec3Mm at(ChunkCoord3D c, std::int64_t x, std::int64_t y, std::int64_t z) {
    return {c.x * kChunkExtentMm + x, c.y * kChunkExtentMm + y, c.z * kChunkExtentMm + z};
}

// Two floors of a room, the one a step above the other, and the way out of it
WalkTile a_tile(ChunkCoord3D c) {
    WalkTile t;
    t.chunk = c;
    t.vertices = {{0, 0, 900}, {0, 40, 900}, {64, 40, 1'000}, {64, 0, 1'000}, {128, 40, 1'250}, {128, 0, 1'250}};
    WalkTile::Polygon p;
    p.vertices = 4;
    p.area = navigation::WalkArea::Walk;
    p.vertex = {0, 1, 2, 3, 0, 0};
    p.neighbour = {WalkTile::kBorderEdge, WalkTile::kNoNeighbour, 1, WalkTile::kNoNeighbour, 0, 0};
    p.height_count = 2;
    t.polygons.push_back(p);
    p.area = navigation::WalkArea::ShallowWater;
    p.layer = 1;
    p.gate = true;
    p.vertex = {3, 2, 4, 5, 0, 0};
    p.neighbour = {0, WalkTile::kNoNeighbour, WalkTile::kNoNeighbour, WalkTile::kNoNeighbour, 0, 0};
    p.first_height = 2;
    p.height_count = 1;
    t.polygons.push_back(p);
    t.heights = {{{{0, 900, 0}, {0, 900, 10'240}, {16'384, 1'000, 10'240}}},
                 {{{0, 900, 0}, {16'384, 1'000, 10'240}, {16'384, 1'000, 0}}},
                 {{{16'384, 1'000, 0}, {16'384, 1'000, 10'240}, {32'768, 1'250, 10'240}}}};
    t.border = {{0, 0, 0, 3, {7, 8, WalkTile::kNoFloor, 6}}};
    t.slopes = {{10, 20, 1, 254, 257, 1}, {11, 20, 1, 1, -2, 0}};
    t.layers = 2;
    t.regions_beyond_layers = 1;
    return t;
}

// Something of all that a moment can hold
PlayMoment one_of_each() {
    PlayMoment m;
    auto& p = m.player;
    p.vx = -1.7f;
    p.vy = 0x1p-140f; // Even the smallest is kept
    p.vz = -0.0f;
    p.grounded = true;
    p.impact_mat_id = 7;
    p.footstep_db = 32;
    p.health_hp = 63.7f;
    p.hit_marks[2] = {{runtime::HitKind::Bite, at(kHere, 5'000, 1'200, -9'000)}, 0.4f};
    p.death_count = 2;
    p.last_death_cause = "a bite";
    p.body_temp_mK = 309'222;
    p.combat_clock_ms = 9'000'000'000;
    p.pending_melee_strike = true;
    p.completed_melee_report = "hit";
    p.hammer_combat_state.phase = physics::CombatPhase::Windup;
    p.hammer_combat_state.phase_start = WorldTime{123'456'789'000};
    p.hammer_combat_state.windup_ticks += 1;
    p.selected_blaze_symbol = 3;
    m.lx = 12.345f;
    m.ly = 2.62f;
    m.lz = 30.5f;
    m.yaw = 1.0f / 3.0f;
    m.pitch = -0.2f;
    m.origin = kHere;
    m.held = {false, true, false, true};
    m.body.pos = {at(kHere, 12'345, 900, 30'500).x, at(kHere, 12'345, 900, 30'500).y, at(kHere, 12'345, 900, 30'500).z};
    m.body.vel_mm_s = {-1'700, 0, 3};
    m.body.push_mm_s = {-900, 0, 1};
    m.body.mode = physics::LocomotionMode::Crawl;
    m.body.height_mm = 700;
    m.body.mantling = true;
    m.body.mantle_target_mm = at(kHere, 13'000, 1'700, 30'500);
    m.body.mantle_elapsed_ticks = 6'000;
    m.body_feet_mm = at(kHere, 12'345, 900, 30'500);
    m.body_taken = true;
    m.step = 72'001;
    m.recent_sounds[1][2] = 61;
    m.recent_web_steps[3] = true;
    m.rooms = {{kHere, 0u}, {ChunkCoord3D{}, 1u}, {kThere, 21u}};
    m.thrown.push_back({at(kHere, 14'000, 2'000, 29'000), 4.5f, 1.25f, -3.0f, 21.95f, false, true, false});
    m.next_thing_id = 400;
    m.falls.push_back({{7u, 8u}, 12, 388, {4u, 4u, 3u}, true});
    m.gates_moving[kHere] = 350'000;
    m.gate_locks[kThere] = 5;
    m.excavations[kHere] = 12;
    m.excavations[kThere] = 1;
    m.water_m[kHere] = 0.75f;
    m.water_goal_m[kHere] = 1.5f;
    m.water_drawn_m[kHere] = 0.5f;
    m.dripstones_joined = {kHere, kThere};
    m.sound_rooms[kHere] = {1, {{100, 200, 300}, {32'768, 1'000, 9'000}}, {-1, 1, -1, -1, 0, -1}, {{0, 1, true}}};
    PlayMoment::Ground g;
    g.tile = std::make_shared<const WalkTile>(a_tile(kHere));
    g.water_rise_m[13] = 0.75f;
    g.changed_mm = {{at(kHere, 2'048, 0, 4'096), at(kHere, 4'096, 2'048, 6'144)}};
    g.water_changed = true;
    m.ground.push_back(g);
    g = {};
    g.tile = std::make_shared<const WalkTile>(a_tile({kHere.x + 1, kHere.y, kHere.z}));
    m.ground.push_back(g);
    m.ground_wanted = {kThere};
    m.drawing.push_back({kThere, 0, 41, {}, {}});
    m.drawing.push_back({kHere, 1, 7, {}, {{at(kHere, 0, 0, 0), at(kHere, 2'048, 2'048, 2'048)}}});
    m.joining = {{kThere, 3}, {kHere, 0}};
    m.tiers = {{kThere, 2}};
    m.joined_around = kHere;
    m.passages.nodes.resize(2);
    m.passages.nodes[0].id = {1u, 2u};
    m.passages.nodes[0].chunk = kHere;
    m.passages.nodes[0].pos_mm = at(kHere, 16'000, 5'000, 16'000);
    m.passages.nodes[0].joined = true;
    m.passages.nodes[1].chunk = kThere;
    m.passages.nodes[1].kind = 2;
    m.passages.nodes[1].pos_mm = at(kThere, 1, 2, 3);
    m.passages.edges.push_back({1, 0, 88'000, 1'900, 2'400, 3, true, true, false, true});
    m.fields.chunks[kHere].chunk = kHere;
    m.fields.chunks[kHere].water_surface_y_mm = 40'000;
    m.fields.chunks[kHere].geology_root = 17;
    m.acoustics.chunks[kThere].chunk = kThere;
    m.acoustics.chunks[kThere].rt60_s = 2.75f;
    m.acoustics.chunks[kThere].last_tremor_active = true;
    return m;
}

} // namespace

// 6.AE The form of a moment of play: there is one way to write each, and a save with a damaged one opens without it.
void moment_in_saves(const std::filesystem::path& dir) {
    const auto read = [](std::span<const std::uint8_t> bytes) { return runtime::deserialize_moment({}, bytes); };
    const std::vector<std::uint8_t> written = runtime::serialize_moment(one_of_each());
    const auto same = read(written);
    CHECK_MSG(same.has_value() && runtime::serialize_moment(*same) == written, same ? "" : same.error().message);
    const std::vector<std::uint8_t> empty = runtime::serialize_moment({});
    CHECK(read(empty).has_value() && runtime::serialize_moment(*read(empty)) == empty);
    PlayMoment long_game; // The layers of rock of rooms above and below stay when the player goes away.
    for (int i = 0; i < 1'500; ++i)
        long_game.fields.chunks[{i, 0, 0}].chunk = {i, 0, 0};
    CHECK(read(runtime::serialize_moment(long_game)).has_value());
    if (same) {
        CHECK(same->player.last_death_cause == "a bite" && same->player.vy == 0x1p-140f);
        CHECK(same->ground.size() == 2u && same->ground[0].tile->hash() == a_tile(kHere).hash());
        CHECK((same->passages.nodes.size() == 2u && same->passages.nodes[0].id == StableId{1u, 2u}));
    }

    std::size_t cuts_read = 0, other_read = 0, wrong = 0;
    for (std::size_t n = 0; n < written.size(); ++n)
        if (read(std::span(written).first(n))) ++cuts_read;
    for (std::size_t i = 0; i < written.size(); ++i) {
        for (unsigned bit = 0; bit < 8u; ++bit) {
            auto bad = written;
            bad[i] = static_cast<std::uint8_t>(bad[i] ^ (1u << bit));
            const auto m = read(bad);
            if (!m) continue;
            ++other_read;
            if (runtime::serialize_moment(*m) != bad) ++wrong;
        }
    }
    CHECK_MSG(cuts_read == 0u, std::to_string(cuts_read) + " of the cuts were read");
    CHECK_MSG(other_read > 0u && wrong == 0u, std::to_string(wrong) + " of " + std::to_string(other_read));
    auto longer = written;
    longer.push_back(0u);
    CHECK(!read(longer));

    // What cannot be is refused by its name.
    const auto is_refused = [&](const std::string& why, auto change) {
        PlayMoment m = one_of_each();
        change(m);
        const auto r = read(runtime::serialize_moment(m));
        const bool ok = !r && r.error().message.find(why) != std::string::npos;
        CHECK_MSG(ok, "'" + why + "' expected, but " + (r ? std::string("it was read") : r.error().message));
    };
    const auto with_tile = [](PlayMoment& m, auto change) {
        WalkTile t = *m.ground[0].tile;
        change(t);
        m.ground[0].tile = std::make_shared<const WalkTile>(std::move(t));
    };
    is_refused("a measure is no number", [](PlayMoment& m) { m.yaw = std::numeric_limits<float>::quiet_NaN(); });
    is_refused("the player is far from their room", [](PlayMoment& m) { m.lz = 40'000.0f; });
    is_refused("the player is too fast", [](PlayMoment& m) { m.player.vz = -1e30f; });
    is_refused("the creatures of a room come at no such time", [](PlayMoment& m) { m.rooms[kHere] = 252u; });
    is_refused("a thing in the air is too fast", [](PlayMoment& m) { m.thrown[0].vx = 1e30f; });
    is_refused("the player has no size", [](PlayMoment& m) { m.body.radius_mm = 0; });
    is_refused("a climb takes no time", [](PlayMoment& m) { m.body.mantle_duration_ticks = 0; });
    is_refused("an unknown way to move",
               [](PlayMoment& m) { m.body.mode = static_cast<physics::LocomotionMode>(250); });
    is_refused("a room for sound has no such point", [](PlayMoment& m) { m.sound_rooms[kHere].legs[0].b = 2; });
    is_refused("a polygon has no such corner",
               [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.polygons[1].vertex[2] = 6; }); });
    is_refused("a polygon has no such neighbour",
               [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.polygons[0].neighbour[1] = 2; }); });
    is_refused("a polygon has no such number of corners",
               [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.polygons[1].vertices = 2; }); });
    is_refused("a tile has too many or too few heights",
               [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.heights.pop_back(); }); });
    is_refused("a tile has no such edge",
               [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.border[0].from = 125; }); });
    is_refused("a tile has no such edge",
               [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.border[0].edge = 1; }); });
    is_refused("an edge of a tile has no such floor",
               [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.border[0].floors[1] = 256; }); });
    is_refused("a tile has too many layers", [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.layers = 17; }); });
    is_refused("a tile has too many layers",
               [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.regions_beyond_layers = 1u << 16u; }); });
    is_refused("a polygon has no such layer",
               [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.polygons[1].layer = 2; }); });
    is_refused("a polygon has no such area", [&](PlayMoment& m) {
        with_tile(m, [](WalkTile& t) { t.polygons[1].area = static_cast<navigation::WalkArea>(5); });
    });
    for (const auto& change : std::vector<std::function<void(WalkTile::Slope&)>>{
             [](WalkTile::Slope& s) { s.polygon = 2; }, [](WalkTile::Slope& s) { s.x = 128; },
             [](WalkTile::Slope& s) { s.side = 4; }, [](WalkTile::Slope& s) { s.y = 256; },
             [](WalkTile::Slope& s) { s.other_y = 255; }, [](WalkTile::Slope& s) { s.other_y = 258; }}) {
        is_refused("a tile has no such slope",
                   [&](PlayMoment& m) { with_tile(m, [&](WalkTile& t) { change(t.slopes[0]); }); });
    }
    is_refused("the slopes of a tile are out of order",
               [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { std::swap(t.slopes[0], t.slopes[1]); }); });
    is_refused("a tile is too large",
               [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.heights[0][1].x = 1 << 30; }); });
    is_refused("a tile is too large", [&](PlayMoment& m) { with_tile(m, [](WalkTile& t) { t.vertices[0].x = 129; }); });
    is_refused("its rooms are out of order", [](PlayMoment& m) { std::swap(m.ground[0], m.ground[1]); });
    is_refused("two tiles are drawn in one lane", [](PlayMoment& m) { m.drawing[1].lane = 0; });
    is_refused("something is due at no such time", [](PlayMoment& m) { m.joining[0].due_in = 1'001; });
    is_refused("a room has no such level", [](PlayMoment& m) { m.tiers[0].second = 9; });
    is_refused("a passage leads to no room", [](PlayMoment& m) { m.passages.edges[0].from = 2; });
    is_refused("rock has been falling for too long", [](PlayMoment& m) { m.falls[0].steps = 2'401; });
    is_refused("somebody has no such level", [](PlayMoment& m) { m.falls[0].levels[1] = 5; });

    // In a save: with its world it is found, with another it is not, and a damaged one takes nothing else with it.
    const Seed128 seed = seed128_from_u64(0x3600ull, 43ull);
    world::World w = world::World::create(seed, *config::resolve_rule_stack("default", seed));
    const WorldId wid = w.Omega.world_id;
    const auto path = dir / "moment.islwe";
    persistence::PlayerStateSnapshot ps;
    ps.health_hp = 64;
    ps.write_moment = [&] { return std::vector<std::uint8_t>(written); };
    auto sc = persistence::SaveContainer::create_new(path, wid, seed);
    CHECK(sc.has_value() && sc->save_world_snapshot(w, true, &ps, OperatingProfile::ULive).has_value());
    if (!sc) return;
    const auto player_of = [&](const persistence::SaveContainer& c) {
        const auto p = c.load_player_state();
        return p && p->health_hp == 64 ? p->moment : std::vector<std::uint8_t>{0xFFu};
    };
    CHECK(player_of(*sc) == written);
    CHECK(player_of(*persistence::SaveContainer::open_existing(path)) == written);

    // An older version, which does not know the moment, has saved the world since.
    persistence::SegmentWriteSpec s{};
    world::World later = world::World::create(seed, *config::resolve_rule_stack("default", seed));
    later.Omega.now = WorldTime{6'000};
    auto alone = persistence::SaveContainer::create_new(dir / "moment_later.islwe", wid, seed);
    CHECK(alone.has_value() && alone->save_world_snapshot(later, true).has_value());
    s.segment_type = persistence::SegmentTypeV2::Checkpoint;
    s.scope_id = wid;
    s.logical_sequence = 6'001u;
    s.state_class = world::StateClass::Authoritative;
    s.codec = persistence::CodecIdV2::ZstdFrame;
    s.raw_payload = alone->read_segment(persistence::SegmentTypeV2::Checkpoint, wid).value();
    std::vector<persistence::SegmentWriteSpec> segments;
    segments.push_back(std::move(s));
    CHECK(sc->commit_transaction(segments).has_value());
    CHECK(sc->read_segment(persistence::SegmentTypeV2::PlayMoment, wid).has_value());
    CHECK(player_of(*sc).empty());

    // Saved again without one
    CHECK(sc->save_world_snapshot(w, true, &ps, OperatingProfile::ULive).has_value() && player_of(*sc) == written);
    ps.write_moment = nullptr;
    w.Omega.now = WorldTime{12'000};
    CHECK(sc->save_world_snapshot(w, true, &ps, OperatingProfile::ULive).has_value() && player_of(*sc).empty());
}

} // namespace islwe::tests
