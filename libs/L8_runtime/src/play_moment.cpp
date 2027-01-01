#include "play_moment.hpp"

#include "islwe/world/number_codec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

namespace islwe::runtime {

namespace {

using navigation::WalkTile;
using world::numbers::flag;
using world::numbers::member;
using world::numbers::Reader;
using world::numbers::Writer;

constexpr std::array<std::uint8_t, 4> kMagic{'P', 'M', 'T', '1'};
constexpr std::uint64_t kMostRooms = 1'000;
constexpr std::uint64_t kMostInRoom = 100'000;
constexpr std::uint8_t kLatestTurn = 251;
constexpr std::uint64_t kMostExcavations = 1'000'000;
constexpr std::uint64_t kMostThrown = 10'000;
constexpr std::uint64_t kMostFalls = 8;
constexpr std::uint64_t kMostPiecesOfRock = 24;
// Comes on top of the steps of a fall that has hit the player. In saves of 3.6.0 none had.
constexpr std::uint32_t kHasHitPlayer = 4'096;
static_assert(PlayMoment::kMostFallSteps < kHasHitPlayer);
constexpr std::uint64_t kMostPartsOfTile = 0xFFFF;
constexpr std::uint64_t kMostBricks = 1'000'000;
constexpr std::uint64_t kMostPassages = 2'000'000;
constexpr std::uint32_t kLongestWait = 1'000;
constexpr float kFastest = 10'000.0f; // m/s

template <typename Io, typename V> void value(Io& io, V& v) {
    using T = std::remove_cv_t<V>;
    if constexpr (std::is_same_v<T, float>) {
        io.real(v);
    } else if constexpr (std::is_same_v<T, std::string>) {
        io.text(v);
    } else if constexpr (std::is_same_v<T, Vec3Mm>) {
        io.vector(v);
    } else if constexpr (std::is_same_v<T, std::uint8_t>) {
        io.small(v);
    } else if constexpr (std::is_same_v<T, std::uint64_t>) {
        if constexpr (Io::kReads)
            v = io.count(~std::uint64_t{0}, "");
        else
            io.count(v);
    } else if constexpr (std::is_same_v<T, std::uint16_t>) {
        if constexpr (Io::kReads)
            v = static_cast<std::uint16_t>(io.count(0xFFFFu, "a number is too large"));
        else
            io.count(v);
    } else {
        io.number(v);
    }
}

// Each member after its mark; a flag is its mark.
template <typename Io, typename S, typename... Members>
void members(Io& io, S& s, const std::remove_cv_t<S>& usual, Members... of) {
    const auto one = [&](auto m) {
        if constexpr (std::is_same_v<std::remove_cvref_t<decltype(s.*m)>, bool>)
            flag(io, s.*m);
        else
            member(io, s.*m, usual.*m, [&](auto& v) { value(io, v); });
    };
    (one(of), ...);
}

template <typename Io, typename E>
void choice(Io& io, E& e, std::remove_const_t<E> usual, std::remove_const_t<E> last, const char* why) {
    member(io, e, usual, [&](auto& v) {
        auto n = static_cast<std::uint8_t>(v);
        io.small(n);
        if constexpr (Io::kReads) {
            if (n > static_cast<std::uint8_t>(last))
                io.refuse(why);
            else
                v = static_cast<E>(n);
        }
    });
}

template <typename Io, typename Swing> void swing(Io& io, Swing& s) {
    using S = physics::CombatSwingState;
    const S usual{};
    choice(io, s.phase, usual.phase, physics::CombatPhase::Recovery, "an unknown phase of a swing");
    member(io, s.phase_start.ticks, usual.phase_start.ticks, [&](auto& v) { io.number(v); });
    members(io, s, usual, &S::windup_ticks, &S::active_ticks, &S::recovery_ticks);
}

template <typename Io, typename Player> void player(Io& io, Player& p) {
    using P = FpsControllerState;
    const P usual{};
    members(io, p, usual, &P::vx, &P::vy, &P::vz, &P::eye_height_m, &P::radius_m, &P::grounded, &P::free_fly,
            &P::crouching, &P::crawling, &P::climbing, &P::swimming, &P::diving, &P::in_water, &P::submergence,
            &P::landed_this_frame, &P::impact_speed_mps, &P::impact_energy_joules, &P::impact_mat_id,
            &P::entered_water_this_frame, &P::water_entry_speed_mps, &P::exited_water_this_frame,
            &P::footstep_this_frame, &P::footstep_mat_id, &P::footstep_wading, &P::footstep_db, &P::stride_accum_m,
            &P::camera_dip_m, &P::camera_dip_vel, &P::camera_roll_rad, &P::walk_bob_phase, &P::stagger_timer_s,
            &P::health_hp, &P::max_health_hp, &P::regen_delay_s, &P::damage_flash_s, &P::is_dead,
            &P::just_died_this_frame, &P::just_respawned_this_frame, &P::death_timer_s, &P::death_count,
            &P::last_death_cause, &P::stamina, &P::breath_o2_s, &P::lamp_oil, &P::body_temp_mK, &P::body_temp_rem_uK,
            &P::body_temp_c, &P::wetness, &P::lantern_sway_x, &P::lantern_sway_vx, &P::lantern_sway_y,
            &P::lantern_sway_vy, &P::dynamic_silt_turbidity, &P::lantern_lit, &P::safety_lamp_intact,
            &P::hammer_swing_phase, &P::combat_clock_ms, &P::pending_melee_strike, &P::pending_strike_hit_delivered,
            &P::pending_strike_had_target, &P::queued_melee_swing, &P::pending_strike_dx, &P::pending_strike_dy,
            &P::pending_strike_dz, &P::has_completed_melee_result, &P::completed_melee_hit_enemy,
            &P::completed_melee_defeated_enemy, &P::completed_melee_report, &P::collected_artifacts, &P::collected_maps,
            &P::collected_ore, &P::collected_flora, &P::melee_hits_total, &P::defeated_predators, &P::piton_count,
            &P::flare_count, &P::chalk_charges, &P::shoring_timbers, &P::rope_remaining_mm, &P::selected_blaze_symbol,
            &P::view_sway_x, &P::view_sway_y, &P::stepped_mycelium_this_frame);
    swing(io, p.hammer_combat_state);
    for (auto& mark : p.hit_marks) {
        choice(io, mark.source.kind, HitKind::Bite, HitKind::FallingRock, "an unknown kind of hit");
        members(io, mark.source, HitSource{}, &HitSource::from_mm);
        members(io, mark, HitMark{}, &HitMark::left_s);
    }
}

template <typename Io, typename Body> void body(Io& io, Body& b) {
    using B = physics::CharacterBody;
    const B usual{};
    for (auto m : {&QuantizedWorldPoint::x_mm, &QuantizedWorldPoint::y_mm, &QuantizedWorldPoint::z_mm})
        member(io, b.pos.*m, std::int64_t{0}, [&](auto& v) {
            if constexpr (Io::kReads)
                v = io.whole(world::numbers::kFarthestMm, "a place is too far away");
            else
                io.whole(v);
        });
    choice(io, b.mode, usual.mode, physics::LocomotionMode::Fly, "an unknown way to move");
    members(io, b, usual, &B::vel_mm_s, &B::push_mm_s, &B::radius_mm, &B::height_mm, &B::eye_offset_mm,
            &B::stamina_ticks, &B::pulmonary_o2_ticks, &B::silt_turbidity_q16, &B::breathing_gas_zone, &B::footstep_db,
            &B::impact_speed_mm_s, &B::grounded, &B::mantled_this_step, &B::silt_plume_triggered, &B::mantling,
            &B::mantle_start_mm, &B::mantle_target_mm, &B::mantle_elapsed_ticks, &B::mantle_duration_ticks);
    if constexpr (Io::kReads) {
        constexpr std::int32_t kTallest = 10'000;
        for (const std::int32_t mm : {b.radius_mm, b.height_mm, b.eye_offset_mm})
            if (mm <= 0 || mm > kTallest) io.refuse("the player has no size");
        if (b.mantle_duration_ticks <= 0) io.refuse("a climb takes no time");
    }
}

template <typename Io, typename Thrown> void thrown(Io& io, Thrown& t) {
    using T = ThrownProjectile;
    io.begin();
    members(io, t, T{}, &T::pos_mm, &T::vx, &T::vy, &T::vz, &T::life_s, &T::is_flare, &T::in_water, &T::settled);
    io.end();
    if constexpr (Io::kReads) {
        for (const float speed : {t.vx, t.vy, t.vz})
            if (std::fabs(speed) > kFastest) io.refuse("a thing in the air is too fast");
    }
}

// Rooms in their order, each with what `rest` writes or reads
template <typename Io, typename Map, typename Rest>
void rooms(Io& io, Map& map, std::uint64_t most, std::size_t bytes_each, Rest rest) {
    ChunkCoord3D from{};
    if constexpr (Io::kReads) {
        const std::size_t n = io.count_of(most, bytes_each, "it has too many rooms");
        for (std::size_t i = 0; i < n && io.good(); ++i) {
            ChunkCoord3D c{};
            io.chunk(c, from);
            if (i > 0u && !(from < c)) io.refuse("its rooms are out of order");
            from = c;
            rest(map.emplace_hint(map.end(), c, typename Map::mapped_type{})->second);
        }
    } else {
        io.count(map.size());
        for (auto& [c, v] : map) {
            io.chunk(c, from);
            from = c;
            rest(v);
        }
    }
}

template <typename Io, typename List, typename Rest>
void list(Io& io, List& l, std::uint64_t most, std::size_t bytes_each, Rest rest) {
    if constexpr (Io::kReads)
        l.resize(io.count_of(most, bytes_each, "a list is too long"));
    else
        io.count(l.size());
    for (auto& v : l) {
        rest(v);
        if constexpr (Io::kReads) {
            if (!io.good()) return;
        }
    }
}

// A number as its difference from the one before
template <typename Io, typename V> void step_from(Io& io, V& v, std::int64_t& before) {
    if constexpr (Io::kReads) {
        const std::int64_t now = before + io.whole(1LL << 32, "a number is too large");
        if (now < std::numeric_limits<V>::min() || now > std::numeric_limits<V>::max())
            io.refuse("a number is too large");
        v = io.good() ? static_cast<V>(now) : V{};
    } else {
        io.whole(std::int64_t{v} - before);
    }
    before = v;
}

template <typename Io, typename Room> void sound_room(Io& io, Room& r) {
    value(io, r.edit_epoch);
    list(io, r.points_mm, SoundRoom::kMaxPoints, 3, [&](auto& p) { io.vector(p); });
    for (auto& m : r.mouth)
        value(io, m);
    list(io, r.legs, SoundRoom::kMaxPoints * SoundRoom::kMaxPoints, 3, [&](auto& leg) {
        io.small(leg.a);
        io.small(leg.b);
        io.begin();
        flag(io, leg.through_gate);
        io.end();
    });
    if constexpr (Io::kReads) {
        const auto points = static_cast<int>(r.points_mm.size());
        for (const int m : r.mouth)
            if (m < -1 || m >= points) io.refuse("a room for sound has no such point");
        for (const auto& leg : r.legs)
            if (leg.a >= points || leg.b >= points) io.refuse("a room for sound has no such point");
        if (r.edit_epoch > 1u) io.refuse("a room for sound has no such state");
    }
}

template <typename Io, typename Tile> void tile(Io& io, Tile& t) {
    std::int64_t x = 0, y = 0, z = 0;
    list(io, t.vertices, kMostPartsOfTile, 3, [&](auto& v) {
        step_from(io, v.x, x);
        step_from(io, v.z, z);
        step_from(io, v.y_mm, y);
    });
    std::int64_t vertex = 0;
    std::uint32_t heights = 0;
    list(io, t.polygons, kMostPartsOfTile, 5, [&](auto& p) {
        io.small(p.vertices);
        io.small(p.layer);
        auto area = static_cast<std::uint8_t>(p.area);
        io.small(area);
        io.begin();
        flag(io, p.gate);
        io.end();
        if constexpr (Io::kReads) {
            if (p.vertices < 3u || p.vertices > p.vertex.size()) {
                io.refuse("a polygon has no such number of corners");
                p.vertices = 0;
            }
            p.area = static_cast<navigation::WalkArea>(area);
            p.first_height = heights;
        }
        for (std::size_t i = 0; i < p.vertices; ++i)
            step_from(io, p.vertex[i], vertex);
        for (std::size_t i = 0; i < p.vertices; ++i)
            value(io, p.neighbour[i]);
        value(io, p.height_count);
        heights += p.height_count;
    });
    x = y = z = 0;
    list(io, t.heights, 0xF'FFFF, 9, [&](auto& triangle) {
        for (auto& p : triangle) {
            step_from(io, p.x, x);
            step_from(io, p.y, y);
            step_from(io, p.z, z);
        }
    });
    list(io, t.border, kMostPartsOfTile, 5, [&](auto& b) {
        io.small(b.side);
        io.small(b.edge);
        value(io, b.polygon);
        std::int64_t before = 0;
        step_from(io, b.from, before);
        before = 0;
        list(io, b.floors, WalkTile::kCells, 1, [&](auto& f) { step_from(io, f, before); });
    });
    y = vertex = 0;
    list(io, t.slopes, kMostPartsOfTile, 6, [&](auto& s) {
        io.small(s.x);
        io.small(s.z);
        io.small(s.side);
        step_from(io, s.y, y);
        step_from(io, s.other_y, y);
        step_from(io, s.polygon, vertex);
    });
    io.small(t.layers);
    value(io, t.regions_beyond_layers);
}

// Everything that the search for a way takes for granted
const char* wrong_with(const WalkTile& t) {
    if (t.layers > navigation::kWalkProfile.max_layers_per_tile || t.regions_beyond_layers > kMostPartsOfTile)
        return "a tile has too many layers";
    for (const auto& v : t.vertices)
        if (v.x > WalkTile::kCells || v.z > WalkTile::kCells) return "a tile is too large";
    constexpr std::int32_t kFarthest = 8 * kChunkExtentMm;
    const auto far = [](std::int32_t v) { return v > kFarthest || v < -kFarthest; };
    if (std::ranges::any_of(t.vertices, [&](const auto& v) { return far(v.y_mm); }) ||
        std::ranges::any_of(t.heights, [&](const auto& triangle) {
            return std::ranges::any_of(triangle, [&](const auto& p) { return far(p.x) || far(p.y) || far(p.z); });
        }))
        return "a tile is too large";
    std::uint64_t heights = 0;
    for (const auto& p : t.polygons) {
        if (p.area > navigation::WalkArea::ShallowWater) return "a polygon has no such area";
        if (p.area != navigation::WalkArea::None && p.layer >= t.layers) return "a polygon has no such layer";
        for (std::size_t i = 0; i < p.vertices; ++i) {
            const std::uint16_t n = p.neighbour[i];
            const bool border = (n & WalkTile::kBorderEdge) != 0u;
            if (p.vertex[i] >= t.vertices.size()) return "a polygon has no such corner";
            if (n != WalkTile::kNoNeighbour && (border ? (n & 0x7FFFu) > 3u : n >= t.polygons.size()))
                return "a polygon has no such neighbour";
        }
        heights += p.height_count;
    }
    if (heights != t.heights.size()) return "a tile has too many or too few heights";
    const auto in_chunk = [](int level) { return level >= 0 && level <= 255; };
    for (const auto& b : t.border) {
        if (b.side > 3u || b.polygon >= t.polygons.size() || b.edge >= t.polygons[b.polygon].vertices ||
            t.polygons[b.polygon].neighbour[b.edge] != (WalkTile::kBorderEdge | b.side) || b.from < 0 ||
            b.from + static_cast<std::int64_t>(b.floors.size()) > WalkTile::kCells)
            return "a tile has no such edge";
        if (std::ranges::any_of(b.floors, [&](int f) { return f != WalkTile::kNoFloor && !in_chunk(f); }))
            return "an edge of a tile has no such floor";
    }
    for (std::size_t i = 0; i < t.slopes.size(); ++i) {
        const auto& s = t.slopes[i];
        if (s.x >= WalkTile::kCells || s.z >= WalkTile::kCells || s.side > 3u || !in_chunk(s.y) ||
            in_chunk(s.other_y) || s.polygon >= t.polygons.size() ||
            std::abs(s.y - s.other_y) > navigation::kWalkProfile.max_climb_cells)
            return "a tile has no such slope";
        if (i > 0u && !(t.slopes[i - 1u] < s)) return "the slopes of a tile are out of order";
    }
    return nullptr;
}

template <typename Io, typename Bricks> void bricks(Io& io, Bricks& l, ChunkCoord3D room) {
    Vec3Mm corner{room.x * kChunkExtentMm, room.y * kChunkExtentMm, room.z * kChunkExtentMm};
    list(io, l, kMostBricks, 6, [&](auto& box) {
        io.place(box.min, corner);
        corner = box.min;
        io.place(box.max, box.min);
        if constexpr (Io::kReads) {
            if (box.max.x <= box.min.x || box.max.y <= box.min.y || box.max.z <= box.min.z)
                io.refuse("changed ground has no size");
        }
    });
}

template <typename Io, typename Set> void room_set(Io& io, Set& set, std::uint64_t most) {
    ChunkCoord3D from{};
    if constexpr (Io::kReads) {
        const std::size_t n = io.count_of(most, 3, "it has too many rooms");
        for (std::size_t i = 0; i < n && io.good(); ++i) {
            ChunkCoord3D c{};
            io.chunk(c, from);
            if (i > 0u && !(from < c)) io.refuse("its rooms are out of order");
            from = c;
            set.insert(set.end(), c);
        }
    } else {
        io.count(set.size());
        for (const ChunkCoord3D c : set) {
            io.chunk(c, from);
            from = c;
        }
    }
}

template <typename Io> void due(Io& io, std::uint32_t& steps) {
    io.number(steps);
    if (steps > kLongestWait) io.refuse("something is due at no such time");
}
template <typename Io> void due(Io& io, const std::uint32_t& steps) {
    io.number(steps);
}

template <typename Io, typename Rise> void water_rise(Io& io, Rise& rise_m) {
    for (auto& rise : rise_m)
        member(io, rise, 0.0f, [&](auto& v) { io.real(v); });
}

template <typename Io, typename Ground> void ground(Io& io, Ground& g, ChunkCoord3D& from) {
    if constexpr (Io::kReads) {
        auto t = std::make_shared<WalkTile>();
        io.chunk(t->chunk, from);
        from = t->chunk;
        tile(io, *t);
        if (const char* wrong = io.good() ? wrong_with(*t) : nullptr) io.refuse(wrong);
        g.tile = std::move(t);
    } else {
        io.chunk(g.tile->chunk, from);
        from = g.tile->chunk;
        tile(io, *g.tile);
    }
    io.begin();
    water_rise(io, g.water_rise_m);
    flag(io, g.water_changed);
    io.end();
    bricks(io, g.changed_mm, from);
}

StableId id_of_room(const WorldKey& key, ChunkCoord3D c) {
    std::array<std::uint8_t, 24> scope{};
    encode_u64_le(scope.data() + 0, static_cast<std::uint64_t>(c.x));
    encode_u64_le(scope.data() + 8, static_cast<std::uint64_t>(c.y));
    encode_u64_le(scope.data() + 16, static_cast<std::uint64_t>(c.z));
    return derive_stable_id(key, "GAMMA_NODE", scope, 0u);
}

template <typename Io, typename Passages> void passages(Io& io, Passages& p, const WorldKey& key) {
    using N = world::TopologyNode;
    using E = world::TopologyEdge;
    ChunkCoord3D from{};
    list(io, p.nodes, kMostPassages, 7, [&](auto& n) {
        io.chunk(n.chunk, from);
        from = n.chunk;
        io.begin();
        const StableId usual = id_of_room(key, n.chunk);
        member(io, n.id, usual, [&](auto& id) {
            value(io, id.hi);
            value(io, id.lo);
        });
        members(io, n, N{}, &N::radius_mm, &N::kind, &N::joined);
        io.end();
        io.place(n.pos_mm, Vec3Mm{from.x * kChunkExtentMm, from.y * kChunkExtentMm, from.z * kChunkExtentMm});
    });
    std::int64_t node = 0;
    list(io, p.edges, kMostPassages, 3, [&](auto& e) {
        step_from(io, e.from, node);
        step_from(io, e.to, node);
        io.begin();
        members(io, e, E{}, &E::length_mm, &E::min_width_mm, &E::min_height_mm, &E::capabilities, &E::blocked,
                &E::has_door, &E::door_open, &E::realized);
        io.end();
        if constexpr (Io::kReads) {
            if (e.from >= p.nodes.size() || e.to >= p.nodes.size()) io.refuse("a passage leads to no room");
        }
    });
}

template <typename Io, typename Level> void level(Io& io, Level& l) {
    io.small(l);
    if constexpr (Io::kReads) {
        if (l > static_cast<std::uint8_t>(world::RealizationTier::R4)) io.refuse("somebody has no such level");
    }
}

template <typename Io, typename Moment> void moment(Io& io, Moment& m) {
    using M = PlayMoment;
    const M usual{};
    io.begin();
    player(io, m.player);
    members(io, m, usual, &M::lx, &M::ly, &M::lz, &M::yaw, &M::pitch, &M::body_feet_mm, &M::body_taken, &M::step,
            &M::next_thing_id);
    body(io, m.body);
    for (auto& sound : m.recent_sounds)
        for (auto& db : sound)
            member(io, db, 0, [&](auto& v) { io.number(v); });
    for (auto* flags : {&m.recent_web_steps, &m.held})
        for (auto& f : *flags)
            flag(io, f);
    io.end();
    io.chunk(m.origin, ChunkCoord3D{});
    if constexpr (Io::kReads) {
        for (const float at_m : {m.lx, m.ly, m.lz})
            if (std::fabs(at_m) > 1'000.0f) io.refuse("the player is far from their room");
        for (const float speed : {m.player.vx, m.player.vy, m.player.vz})
            if (std::fabs(speed) > kFastest) io.refuse("the player is too fast");
    }

    rooms(io, m.rooms, kMostRooms, 4, [&](auto& turn) {
        io.small(turn);
        if constexpr (Io::kReads) {
            if (turn > kLatestTurn) io.refuse("the creatures of a room come at no such time");
        }
    });
    list(io, m.thrown, kMostThrown, 2, [&](auto& t) { thrown(io, t); });
    rooms(io, m.gates_moving, kMostRooms, 4, [&](auto& v) { io.number(v); });
    rooms(io, m.levels, kMostRooms, 5,
          [&](auto& levels) { list(io, levels, kMostInRoom, 1, [&](auto& l) { level(io, l); }); });
    rooms(io, m.gate_locks, kMostExcavations, 4, [&](auto& v) { io.small(v); });
    rooms(io, m.excavations, kMostExcavations, 4, [&](auto& v) { io.number(v); });
    for (auto* water : {&m.water_m, &m.water_goal_m, &m.water_drawn_m})
        rooms(io, *water, kMostExcavations, 7, [&](auto& v) { io.real(v); });
    room_set(io, m.dripstones_joined, kMostPassages);
    rooms(io, m.sound_rooms, kMostRooms, 11, [&](auto& r) { sound_room(io, r); });

    ChunkCoord3D from{};
    list(io, m.ground, kMostRooms, 10, [&](auto& g) { ground(io, g, from); });
    if constexpr (Io::kReads) {
        for (std::size_t i = 1; i < m.ground.size() && io.good(); ++i)
            if (!(m.ground[i - 1].tile->chunk < m.ground[i].tile->chunk)) io.refuse("its rooms are out of order");
    }
    room_set(io, m.ground_wanted, kMostRooms);
    list(io, m.drawing, 2, 10, [&](auto& d) {
        io.chunk(d.chunk, ChunkCoord3D{});
        io.small(d.lane);
        due(io, d.due_in);
        io.begin();
        water_rise(io, d.water_rise_m);
        io.end();
        bricks(io, d.changed_mm, d.chunk);
        if constexpr (Io::kReads) {
            if (d.lane > 1u) io.refuse("a tile is drawn in no such lane");
        }
    });
    if constexpr (Io::kReads) {
        if (m.drawing.size() == 2u && m.drawing[0].lane >= m.drawing[1].lane)
            io.refuse("two tiles are drawn in one lane");
    }

    from = {};
    list(io, m.joining, kMostRooms, 4, [&](auto& j) {
        io.chunk(j.chunk, from);
        from = j.chunk;
        due(io, j.due_in);
    });
    list(io, m.tiers, kMostRooms, 4, [&](auto& t) {
        io.chunk(t.first, from);
        from = t.first;
        io.small(t.second);
        if constexpr (Io::kReads) {
            if (t.second > static_cast<std::uint8_t>(world::RealizationTier::R4)) io.refuse("a room has no such level");
        }
    });
    io.chunk(m.joined_around, ChunkCoord3D{});

    passages(io, m.passages, m.world_key);
    rooms(io, m.fields.chunks, kMostExcavations, 4, [&](auto& f) {
        using F = world::ChunkSdfLayers;
        io.begin();
        members(io, f, F{}, &F::geology_root, &F::natural_void_root, &F::constructed_void_root, &F::water_surface_y_mm);
        io.end();
    });
    rooms(io, m.acoustics.chunks, kMostExcavations, 4, [&](auto& a) {
        using A = world::ChamberAcoustics;
        io.begin();
        members(io, a, A{}, &A::volume_m3, &A::surface_area_m2, &A::mean_absorption, &A::rt60_s, &A::last_echo_delay_s,
                &A::last_drumminess_ratio, &A::last_drip_rate_hz, &A::last_tremor_active, &A::precursor_pop_this_tick,
                &A::rockburst_this_tick, &A::steam_hiss_this_tick, &A::wind_speed_mps, &A::wind_whistle_hz,
                &A::wind_whistle_gain, &A::blast_shockwave_this_tick, &A::blast_overpressure_Pa);
        io.end();
    });
    if constexpr (Io::kReads) {
        for (auto& [c, f] : m.fields.chunks)
            f.chunk = c;
        for (auto& [c, a] : m.acoustics.chunks)
            a.chunk = c;
    }

    list(io, m.falls, kMostFalls, 5, [&](auto& f) {
        value(io, f.collapse_id.hi);
        value(io, f.collapse_id.lo);
        std::uint32_t steps = f.steps + (f.hit_player ? kHasHitPlayer : 0u);
        io.number(steps);
        io.number(f.first_thing_id);
        if constexpr (Io::kReads) {
            f.hit_player = steps >= kHasHitPlayer;
            f.steps = f.hit_player ? steps - kHasHitPlayer : steps;
            if (f.steps > M::kMostFallSteps) io.refuse("rock has been falling for too long");
        }
        list(io, f.levels, kMostPiecesOfRock, 1, [&](auto& l) { level(io, l); });
    });
}

} // namespace

std::vector<std::uint8_t> serialize_moment(const PlayMoment& m) {
    Writer w;
    w.bytes.assign(kMagic.begin(), kMagic.end());
    moment(w, m);
    return std::move(w.bytes);
}

Result<PlayMoment> deserialize_moment(const WorldKey& world_key, std::span<const std::uint8_t> bytes) {
    const auto refused = [](const char* why) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "play_moment",
                                     std::string("the moment of play in this save cannot be read: ") + why});
    };
    if (bytes.size() < kMagic.size() || !std::equal(kMagic.begin(), kMagic.end(), bytes.begin()))
        return refused("it is not in a form that this version knows");
    Reader r(bytes.subspan(kMagic.size()));
    PlayMoment m;
    m.world_key = world_key;
    moment(r, m);
    if (r.good() && r.left() != 0u) r.refuse("something follows after its end");
    if (!r.good()) return refused(r.wrong());
    return m;
}

} // namespace islwe::runtime
