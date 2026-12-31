#include "islwe/world/population.hpp"

#include "islwe/world/number_codec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace islwe::world {

using numbers::flag;
using numbers::member;
using numbers::Reader;
using numbers::Writer;

namespace {

constexpr std::array<std::uint8_t, 4> kMagic{'P', 'P', 'L', '1'};

// Limits of what a save may say. They leave room for every sum of two of its numbers.
constexpr std::int64_t kLongestTicks = 1LL << 40;
constexpr std::uint64_t kMostRooms = 1'000'000;
constexpr std::uint64_t kMostInRoom = 4'096;
constexpr std::uint64_t kMostHeaps = 100'000;
constexpr std::uint64_t kMostWayPoints = 4'096;

Vec3Mm corner_of(ChunkCoord3D c) noexcept {
    return {c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
}

// One list of the members for both directions, so that none is written and not read
template <typename Io, typename State> void inhabitant(Io& io, State& s, Vec3Mm room) {
    const InhabitantState usual{};
    const auto place = [&](auto& p) { io.place(p, room); };
    const auto fine = [&](auto& f) { io.number(f.steps); };
    const auto small = [&](auto& v) { io.small(v); };
    const auto number = [&](auto& v) { io.number(v); };
    io.begin();
    for (auto m : {&InhabitantState::pos_mm, &InhabitantState::base_mm, &InhabitantState::last_target_mm,
                   &InhabitantState::last_seen_feet_mm, &InhabitantState::nav_from_mm, &InhabitantState::nav_goal_mm,
                   &InhabitantState::scent_goal_mm})
        member(io, s.*m, usual.*m, place);
    for (auto m : {&InhabitantState::vx, &InhabitantState::vy, &InhabitantState::vz, &InhabitantState::yaw,
                   &InhabitantState::hp, &InhabitantState::windup_s, &InhabitantState::attack_cooldown_s,
                   &InhabitantState::vocal_cooldown_s, &InhabitantState::walk_cycle_phase,
                   &InhabitantState::alert_hold_s, &InhabitantState::idle_pause_s, &InhabitantState::nav_repath_timer_s,
                   &InhabitantState::nav_off_tiles_s, &InhabitantState::nav_follow_s, &InhabitantState::scent_hold_s})
        member(io, s.*m, usual.*m, fine);
    member(io, s.patrol_idx, usual.patrol_idx, small);
    member(io, s.nav_stuck, usual.nav_stuck, small);
    member(io, s.nav_wp_idx, usual.nav_wp_idx, [&](auto& v) {
        if constexpr (Io::kReads)
            v = static_cast<std::size_t>(io.count(kMostWayPoints, "a way has too many points"));
        else
            io.count(v);
    });
    member(io, s.nav_waypoints_mm, usual.nav_waypoints_mm, [&](auto& way) {
        if constexpr (Io::kReads)
            way.resize(io.count_of(kMostWayPoints, 3, "a way has too many points"));
        else
            io.count(way.size());
        Vec3Mm from = room;
        for (auto& p : way) {
            io.place(p, from);
            from = p;
        }
    });
    auto& swing = s.combat_swing;
    member(io, swing.phase, usual.combat_swing.phase, [&](auto& phase) {
        auto v = static_cast<std::uint8_t>(phase);
        io.small(v);
        if constexpr (Io::kReads) {
            if (v > static_cast<std::uint8_t>(physics::CombatPhase::Recovery))
                io.refuse("an unknown phase of a swing");
            else
                phase = static_cast<physics::CombatPhase>(v);
        }
    });
    member(io, swing.phase_start.ticks, usual.combat_swing.phase_start.ticks, number);
    for (auto m : {&physics::CombatSwingState::windup_ticks, &physics::CombatSwingState::active_ticks,
                   &physics::CombatSwingState::recovery_ticks}) {
        member(io, swing.*m, usual.combat_swing.*m, number);
        if constexpr (Io::kReads) {
            if (swing.*m < 0 || swing.*m > kLongestTicks) io.refuse("a swing takes too long");
        }
    }
    for (auto m :
         {&InhabitantState::active, &InhabitantState::toggled, &InhabitantState::alerted_sight,
          &InhabitantState::alerted_sound, &InhabitantState::hit_delivered_this_arc, &InhabitantState::nav_on_tiles})
        flag(io, s.*m);
    io.end();
}

template <typename Io, typename State> void loose_thing(Io& io, State& s, Vec3Mm room) {
    const LooseThingState usual{};
    const auto place = [&](auto& p) { io.place(p, room); };
    const auto fine = [&](auto& f) { io.number(f.steps); };
    const auto vector = [&](auto& v) { io.vector(v); };
    io.begin();
    member(io, s.pos_mm, usual.pos_mm, place);
    member(io, s.prev_pos_mm, s.pos_mm, place);
    member(io, s.vel_mm_s, usual.vel_mm_s, vector);
    member(io, s.ang_vel_mrad_s, usual.ang_vel_mrad_s, vector);
    member(io, s.orient_q16, usual.orient_q16, [&](auto& q) {
        for (auto* v : {&q.x, &q.y, &q.z, &q.w})
            io.number(*v);
    });
    for (auto m : {&LooseThingState::yaw, &LooseThingState::pitch_tilt, &LooseThingState::roll_tilt})
        member(io, s.*m, usual.*m, fine);
    member(io, s.tension_mN, usual.tension_mN, [&](auto& v) { io.number(v); });
    for (auto m :
         {&LooseThingState::lit, &LooseThingState::active, &LooseThingState::grounded, &LooseThingState::sleeping})
        flag(io, s.*m);
    io.end();
}

template <typename Io, typename Heap> void heap(Io& io, Heap& h) {
    io.place(h.pos_mm, corner_of(h.chunk));
    io.number(h.radius_mm);
    io.number(h.mass_mg);
    if constexpr (Io::kReads) {
        if (h.radius_mm <= 0 || h.radius_mm > kChunkExtentMm || h.mass_mg < 0) io.refuse("a heap has no size");
    }
}

std::uint64_t mark_of(const Writer& w) {
    const Blake3Hash digest = blake3_hash(w.bytes);
    std::uint64_t mark = 0;
    for (std::size_t i = 0; i < sizeof mark; ++i)
        mark = mark << 8 | digest[i];
    return mark;
}

std::uint64_t mark_of(const Inhabitant& e, Writer& w) {
    w.bytes.clear();
    inhabitant(w, e.state(), corner_of(e.home_chunk));
    return mark_of(w);
}

std::uint64_t mark_of(const LooseThing& t, Writer& w) {
    w.bytes.clear();
    const LooseThingState s = t.state();
    loose_thing(w, s, corner_of(t.home_chunk));
    return mark_of(w);
}

StableId id_of(const Inhabitant& e) {
    return e.id;
}

std::uint32_t id_of(const LooseThing& t) {
    return t.body.id;
}

// Those of the rooms of interest that differ from the plan, and their twins, as RoomChanges has them
template <typename T>
std::map<ChunkCoord3D, std::vector<const T*>> changed_among(const std::vector<T>& all,
                                                            const std::function<bool(ChunkCoord3D)>& of_interest) {
    std::map<ChunkCoord3D, std::vector<const T*>> rooms;
    std::vector<const T*> twins;
    Writer w;
    for (const T& x : all) {
        if (!of_interest(x.home_chunk)) continue;
        if constexpr (std::is_same_v<T, LooseThing>) {
            if (x.jolt_driven) continue;
        }
        if (mark_of(x, w) != x.planned)
            rooms[x.home_chunk].push_back(&x);
        else if (x.twin != 0u)
            twins.push_back(&x);
    }
    for (const T* x : twins) {
        const auto room = rooms.find(x->home_chunk);
        if (room != rooms.end() &&
            std::ranges::any_of(room->second, [x](const T* other) { return id_of(*other) == id_of(*x); }))
            room->second.push_back(x);
    }
    for (auto& [c, room] : rooms)
        std::ranges::sort(room, {}, [](const T* x) { return std::pair{id_of(*x), x->twin}; });
    return rooms;
}

// What differs from the plan in the rooms of interest
std::map<ChunkCoord3D, RoomChanges> changes_in(const Population& p,
                                               const std::function<bool(ChunkCoord3D)>& of_interest) {
    std::map<ChunkCoord3D, RoomChanges> rooms;
    for (const auto& [c, changed] : changed_among(p.inhabitants, of_interest))
        for (const Inhabitant* e : changed)
            rooms[c].inhabitants.push_back(e->state());
    for (const auto& [c, changed] : changed_among(p.things, of_interest))
        for (const LooseThing* t : changed)
            rooms[c].things.push_back(t->state());
    return rooms;
}

ChunkCoord3D room_at(Vec3Mm at) {
    return {floor_div(at.x, kChunkExtentMm), floor_div(at.y, kChunkExtentMm), floor_div(at.z, kChunkExtentMm)};
}

std::vector<ChunkCoord3D> strayed_from(ChunkCoord3D room, const RoomChanges& changes) {
    std::set<ChunkCoord3D> ways;
    const auto look = [&](const auto& s) {
        const ChunkCoord3D at = room_at(s.pos_mm);
        if (s.active && at != room) ways.insert({at.x - room.x, at.y - room.y, at.z - room.z});
    };
    std::ranges::for_each(changes.inhabitants, look);
    std::ranges::for_each(changes.things, look);
    return {ways.begin(), ways.end()};
}

// Numbers those with the same id, from the place `first` on.
template <typename T> void number_twins(std::vector<T>& all, std::size_t first) {
    for (std::size_t i = first; i < all.size(); ++i) {
        for (std::size_t k = i; k > first; --k) {
            T& before = all[k - 1u];
            if (id_of(before) != id_of(all[i])) continue;
            before.twin = std::max(before.twin, 1u);
            all[i].twin = before.twin + 1u;
            break;
        }
    }
}

void write_heaps(Writer& w, const std::vector<RubbleHeap>& heaps) {
    w.count(heaps.size());
    ChunkCoord3D from{};
    for (const RubbleHeap& h : heaps) {
        w.chunk(h.chunk, from);
        from = h.chunk;
        heap(w, h);
    }
}

std::unexpected<Error> refused(const char* why) {
    return std::unexpected(Error{FailureKind::SchemaMismatch, "population",
                                 std::string("the creatures and things of this save cannot be read: ") + why});
}

} // namespace

Fine::Fine(float v) noexcept {
    constexpr double kMost = 0x1p22;
    const double held = v > -kMost && v < kMost ? static_cast<double>(v) : v > 0.0f ? kMost : v < 0.0f ? -kMost : 0.0;
    steps = std::llround(held * 0x1p40);
}

std::shared_ptr<const StoredRoom> store_room(ChunkCoord3D room, const RoomChanges& changes) {
    Writer w;
    w.count(changes.inhabitants.size());
    for (const InhabitantState& s : changes.inhabitants) {
        w.count(s.id.hi);
        w.count(s.id.lo);
        inhabitant(w, s, corner_of(room));
    }
    w.count(changes.things.size());
    for (const LooseThingState& s : changes.things) {
        w.number(s.id);
        loose_thing(w, s, corner_of(room));
    }
    const Blake3Hash digest = blake3_hash(w.bytes);
    return std::make_shared<const StoredRoom>(StoredRoom{std::move(w.bytes), digest, strayed_from(room, changes)});
}

Result<RoomChanges> read_room(ChunkCoord3D room, std::span<const std::uint8_t> bytes) {
    constexpr std::uint64_t kAnyId = std::numeric_limits<std::uint64_t>::max();
    Reader r(bytes);
    RoomChanges changes;
    // Nobody takes fewer than seven bytes, and nothing fewer than three.
    changes.inhabitants.resize(r.count_of(kMostInRoom, 7, "a room has too many inhabitants"));
    StableId before{}; // Ids are drawn by lot, so two may be equal.
    for (InhabitantState& s : changes.inhabitants) {
        s.id.hi = r.count(kAnyId, "");
        s.id.lo = r.count(kAnyId, "");
        if (s.id < before) r.refuse("its inhabitants are out of order");
        before = s.id;
        inhabitant(r, s, corner_of(room));
        if (!r.good()) break;
    }
    changes.things.resize(r.count_of(kMostInRoom, 3, "a room has too many things"));
    std::uint32_t last = 0u;
    for (LooseThingState& s : changes.things) {
        r.number(s.id);
        if (s.id < last) r.refuse("its things are out of order");
        last = s.id;
        loose_thing(r, s, corner_of(room));
        if (!r.good()) break;
    }
    if (r.good() && changes.inhabitants.empty() && changes.things.empty()) r.refuse("a room is empty");
    if (r.good() && r.left() != 0u) r.refuse("something follows after the end of a room");
    if (!r.good()) return refused(r.wrong());
    return changes;
}

LooseThingState LooseThing::state() const noexcept {
    return {.id = body.id,
            .pos_mm = body.pos_mm,
            .prev_pos_mm = body.prev_pos_mm,
            .vel_mm_s = body.vel_mm_s,
            .orient_q16 = body.orient_q16,
            .ang_vel_mrad_s = body.ang_vel_mrad_s,
            .yaw = yaw,
            .pitch_tilt = pitch_tilt,
            .roll_tilt = roll_tilt,
            .tension_mN = tether.tension_mN,
            .lit = lit,
            .active = active,
            .grounded = body.grounded,
            .sleeping = body.sleeping};
}

void LooseThing::set_state(const LooseThingState& s) noexcept {
    body.id = s.id;
    body.pos_mm = s.pos_mm;
    body.prev_pos_mm = s.prev_pos_mm;
    body.vel_mm_s = s.vel_mm_s;
    body.orient_q16 = s.orient_q16;
    body.ang_vel_mrad_s = s.ang_vel_mrad_s;
    yaw = s.yaw;
    pitch_tilt = s.pitch_tilt;
    roll_tilt = s.roll_tilt;
    tether.tension_mN = s.tension_mN;
    lit = s.lit;
    active = s.active;
    body.grounded = s.grounded;
    body.sleeping = s.sleeping;
}

void Population::remember_plan(std::size_t first_inhabitant, std::size_t first_thing) {
    Writer w;
    for (std::size_t i = first_inhabitant; i < inhabitants.size(); ++i)
        inhabitants[i].planned = mark_of(inhabitants[i], w);
    for (std::size_t i = first_thing; i < things.size(); ++i)
        things[i].planned = mark_of(things[i], w);
    number_twins(inhabitants, first_inhabitant);
    number_twins(things, first_thing);
}

void Population::come_back(ChunkCoord3D room, std::size_t first_inhabitant, std::size_t first_thing) {
    const auto stored = away.find(room);
    if (stored == away.end()) return;
    // Who is no longer in the plan of the room, because another version made it, is gone.
    if (auto changes = read_room(room, stored->second->bytes)) {
        std::vector<bool> known(inhabitants.size() - first_inhabitant);
        for (InhabitantState& s : changes->inhabitants) {
            for (std::size_t i = first_inhabitant; i < inhabitants.size(); ++i) {
                if (known[i - first_inhabitant] || inhabitants[i].id != s.id) continue;
                inhabitants[i].state() = std::move(s);
                known[i - first_inhabitant] = true;
                break;
            }
        }
        known.assign(things.size() - first_thing, false);
        for (const LooseThingState& s : changes->things) {
            for (std::size_t i = first_thing; i < things.size(); ++i) {
                if (known[i - first_thing] || things[i].body.id != s.id) continue;
                things[i].set_state(s);
                known[i - first_thing] = true;
                break;
            }
        }
    }
    away.erase(stored);
}

void Population::send_away(const std::function<bool(ChunkCoord3D)>& leaves) {
    for (const auto& [c, room] : changes_in(*this, leaves))
        away[c] = store_room(c, room);
    std::erase_if(inhabitants, [&](const Inhabitant& e) { return leaves(e.home_chunk); });
    std::erase_if(things, [&](const LooseThing& t) { return leaves(t.home_chunk); });
}

std::set<ChunkCoord3D> Population::rooms_of_strays(const std::function<bool(ChunkCoord3D)>& near) const {
    std::set<ChunkCoord3D> rooms;
    for (const Inhabitant& e : inhabitants)
        if (e.active && !near(e.home_chunk) && near(room_at(e.pos_mm))) rooms.insert(e.home_chunk);
    for (const LooseThing& t : things)
        if (t.active && !near(t.home_chunk) && near(room_at(t.body.pos_mm))) rooms.insert(t.home_chunk);
    for (const auto& [c, room] : away)
        if (!near(c) && std::ranges::any_of(room->strayed, [&](ChunkCoord3D way) {
                return near({c.x + way.x, c.y + way.y, c.z + way.z});
            }))
            rooms.insert(c);
    return rooms;
}

Population Population::stored() const {
    Population p;
    p.away = away;
    p.heaps = heaps;
    for (const auto& [c, room] : changes_in(*this, [](ChunkCoord3D) { return true; }))
        p.away[c] = store_room(c, room);
    return p;
}

bool operator==(const Population& a, const Population& b) {
    if (!a.nobody_present() || !b.nobody_present()) return a.stored() == b.stored();
    return a.heaps == b.heaps && std::ranges::equal(a.away, b.away, [](const auto& x, const auto& y) {
               return x.first == y.first && x.second->bytes == y.second->bytes;
           });
}

std::vector<std::uint8_t> serialize_population(const Population& p) {
    if (!p.nobody_present()) return serialize_population(p.stored());
    Writer w;
    w.bytes.assign(kMagic.begin(), kMagic.end());
    w.count(p.away.size());
    ChunkCoord3D from{};
    for (const auto& [c, room] : p.away) {
        w.chunk(c, from);
        from = c;
        w.count(room->bytes.size());
        w.bytes.insert(w.bytes.end(), room->bytes.begin(), room->bytes.end());
    }
    write_heaps(w, p.heaps);
    return std::move(w.bytes);
}

Blake3Hash hash_population(const Population& p) {
    if (!p.nobody_present()) return hash_population(p.stored());
    Writer w;
    w.count(p.away.size());
    for (const auto& [c, room] : p.away) {
        w.chunk(c, {});
        w.bytes.insert(w.bytes.end(), room->digest.begin(), room->digest.end());
    }
    write_heaps(w, p.heaps);
    return blake3_hash(w.bytes);
}

Result<Population> deserialize_population(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < kMagic.size() || !std::equal(kMagic.begin(), kMagic.end(), bytes.begin()))
        return refused("they are not in a form that this version knows");
    Reader r(bytes.subspan(kMagic.size()));
    Population p;
    // A room takes six bytes or more.
    const std::uint64_t rooms = r.count_of(kMostRooms, 6, "it has too many rooms");
    ChunkCoord3D from{};
    for (std::uint64_t i = 0; i < rooms && r.good(); ++i) {
        ChunkCoord3D c;
        r.chunk(c, from);
        if (i > 0u && !(from < c)) r.refuse("its rooms are out of order");
        from = c;
        const std::span<const std::uint8_t> room = r.part(r.count(r.left(), "it ends too early"));
        if (!r.good()) break;
        const auto read = read_room(c, room);
        if (!read) return std::unexpected(read.error());
        p.away.emplace_hint(
            p.away.end(), c,
            std::make_shared<const StoredRoom>(StoredRoom{std::vector<std::uint8_t>(room.begin(), room.end()),
                                                          blake3_hash(room), strayed_from(c, *read)}));
    }
    p.heaps.resize(r.count_of(kMostHeaps, 8, "it has too many heaps"));
    from = {};
    for (RubbleHeap& h : p.heaps) {
        r.chunk(h.chunk, from);
        from = h.chunk;
        heap(r, h);
        if (!r.good()) break;
    }
    if (r.good() && r.left() != 0u) r.refuse("something follows after its end");
    if (!r.good()) return refused(r.wrong());
    return p;
}

} // namespace islwe::world
