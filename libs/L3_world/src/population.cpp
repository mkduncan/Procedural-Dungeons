#include "islwe/world/population.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>

namespace islwe::world {

namespace {

constexpr std::array<std::uint8_t, 4> kMagic{'P', 'P', 'L', '1'};

// Limits of what a save may say. They leave room for every sum of two of its numbers.
constexpr std::int64_t kFarthestChunk = 1LL << 40;
constexpr std::int64_t kFarthestMm = 1LL << 40; // From the room that a creature or a thing comes from
constexpr std::int64_t kLongestTicks = 1LL << 40;
constexpr std::uint64_t kMostRooms = 1'000'000;
constexpr std::uint64_t kMostInRoom = 4'096;
constexpr std::uint64_t kMostHeaps = 100'000;
constexpr std::uint64_t kMostWayPoints = 4'096;

Vec3Mm corner_of(ChunkCoord3D c) noexcept {
    return {c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
}

// Writes numbers in groups of seven bits, the lowest first. A signed one is doubled, and turned over if it is negative.
class Writer {
public:
    static constexpr bool kReads = false;
    std::vector<std::uint8_t> bytes;

    void count(std::uint64_t v) {
        for (; v >= 0x80u; v >>= 7)
            bytes.push_back(static_cast<std::uint8_t>(v | 0x80u));
        bytes.push_back(static_cast<std::uint8_t>(v));
    }
    void whole(std::int64_t v) { count((static_cast<std::uint64_t>(v) << 1) ^ static_cast<std::uint64_t>(v >> 63)); }

    void small(std::uint8_t v) { bytes.push_back(v); }
    void number(std::uint32_t v) { count(v); }
    void number(std::int32_t v) { whole(v); }
    void number(std::int64_t v) { whole(v); }
    void fine(Fine v) { whole(v.steps); }
    void vector(const Vec3Mm& v) {
        whole(v.x);
        whole(v.y);
        whole(v.z);
    }
    void place(const Vec3Mm& v, const Vec3Mm& from) { vector({v.x - from.x, v.y - from.y, v.z - from.z}); }

    // The marks of the next eight members stand in a byte in front of them.
    void begin() noexcept { marks_ = 8u; }
    void mark(bool set) {
        if (marks_ == 8u) {
            marks_at_ = bytes.size();
            marks_ = 0u;
            small(0);
        }
        if (set) bytes[marks_at_] = static_cast<std::uint8_t>(bytes[marks_at_] | (1u << marks_));
        ++marks_;
    }
    void end() noexcept {}

private:
    std::size_t marks_at_{0};
    unsigned marks_{8u};
};

class Reader {
public:
    static constexpr bool kReads = true;
    explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    [[nodiscard]] const char* wrong() const noexcept { return wrong_; }
    [[nodiscard]] bool good() const noexcept { return wrong_ == nullptr; }
    [[nodiscard]] std::size_t left() const noexcept { return bytes_.size() - at_; }
    void refuse(const char* why) noexcept {
        if (wrong_ == nullptr) wrong_ = why;
    }

    std::uint64_t count(std::uint64_t most, const char* why) {
        std::uint64_t v = 0;
        for (unsigned shift = 0; good(); shift += 7u) {
            if (left() == 0u) {
                refuse("it ends too early");
                break;
            }
            const std::uint8_t b = bytes_[at_++];
            const std::uint64_t part = b & 0x7Fu;
            if (shift == 63u && part > 1u) refuse("a number is too long");
            v |= part << shift;
            if ((b & 0x80u) != 0u) {
                if (shift == 63u) refuse("a number is too long");
                continue;
            }
            if (b == 0u && shift != 0u) refuse("a number has zeros in front of it");
            if (v > most) refuse(why);
            break;
        }
        return good() ? v : 0u;
    }
    std::int64_t whole(std::int64_t farthest, const char* why) {
        const std::uint64_t v = count(std::numeric_limits<std::uint64_t>::max(), why);
        const auto n = static_cast<std::int64_t>((v >> 1) ^ (~(v & 1u) + 1u));
        if (n > farthest || n < -farthest) refuse(why);
        return good() ? n : 0;
    }

    std::span<const std::uint8_t> part(std::uint64_t n) {
        if (n > left()) refuse("it ends too early");
        const auto part = bytes_.subspan(at_, good() ? static_cast<std::size_t>(n) : 0u);
        at_ += part.size();
        return part;
    }
    void small(std::uint8_t& v) { v = left() > 0u ? bytes_[at_++] : (refuse("it ends too early"), std::uint8_t{0}); }
    void number(std::uint32_t& v) {
        v = static_cast<std::uint32_t>(count(std::numeric_limits<std::uint32_t>::max(), "a number is too large"));
    }
    void number(std::int32_t& v) {
        v = static_cast<std::int32_t>(whole(std::numeric_limits<std::int32_t>::max(), "a number is too large"));
    }
    void number(std::int64_t& v) { v = whole(1LL << 62, "a number is too large"); }
    void fine(Fine& v) { v.steps = whole(1LL << 62, "a measure is too large"); }
    void vector(Vec3Mm& v) {
        v.x = whole(kFarthestMm, "a place is too far away");
        v.y = whole(kFarthestMm, "a place is too far away");
        v.z = whole(kFarthestMm, "a place is too far away");
    }
    void place(Vec3Mm& v, const Vec3Mm& from) {
        vector(v);
        v = {v.x + from.x, v.y + from.y, v.z + from.z};
    }

    void begin() noexcept { marks_ = 8u; }
    [[nodiscard]] bool mark() {
        if (marks_ == 8u) {
            small(marked_);
            marks_ = 0u;
        }
        return ((unsigned{marked_} >> marks_++) & 1u) != 0u;
    }
    void end() {
        if ((unsigned{marked_} >> marks_) != 0u) refuse("an unknown mark is set");
    }

private:
    std::uint8_t marked_{0};
    unsigned marks_{8u};
    std::span<const std::uint8_t> bytes_;
    std::size_t at_{0};
    const char* wrong_{nullptr};
};

// A member with its usual value takes only a mark.
template <typename Io, typename V, typename Usual, typename Rest>
void member(Io& io, V& v, const Usual& usual, Rest rest) {
    if constexpr (Io::kReads) {
        v = usual;
        if (!io.mark()) return;
        rest(v);
        if (v == usual) io.refuse("a usual value is written out");
    } else {
        io.mark(!(v == usual));
        if (!(v == usual)) rest(v);
    }
}

template <typename Io, typename Flag> void flag(Io& io, Flag& f) {
    if constexpr (Io::kReads)
        f = io.mark();
    else
        io.mark(f);
}

// One list of the members for both directions, so that none is written and not read
template <typename Io, typename State> void inhabitant(Io& io, State& s, Vec3Mm room) {
    const InhabitantState usual{};
    const auto place = [&](auto& p) { io.place(p, room); };
    const auto fine = [&](auto& f) { io.fine(f); };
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
            way.resize(static_cast<std::size_t>(
                io.count(std::min<std::uint64_t>(kMostWayPoints, io.left() / 3u), "a way has too many points")));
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
    for (auto m : {&InhabitantState::active, &InhabitantState::toggled, &InhabitantState::alerted_sight,
                   &InhabitantState::alerted_sound, &InhabitantState::hit_delivered_this_arc,
                   &InhabitantState::nav_on_tiles, &InhabitantState::changed})
        flag(io, s.*m);
    io.end();
}

template <typename Io, typename State> void loose_thing(Io& io, State& s, Vec3Mm room) {
    const LooseThingState usual{};
    const auto place = [&](auto& p) { io.place(p, room); };
    const auto fine = [&](auto& f) { io.fine(f); };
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
    for (auto m : {&LooseThingState::lit, &LooseThingState::active, &LooseThingState::grounded,
                   &LooseThingState::sleeping, &LooseThingState::changed})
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

void write_chunk(Writer& w, ChunkCoord3D c, ChunkCoord3D from) {
    w.whole(c.x - from.x);
    w.whole(c.y - from.y);
    w.whole(c.z - from.z);
}

ChunkCoord3D read_chunk(Reader& r, ChunkCoord3D from) {
    constexpr const char* kFar = "a room is too far away";
    ChunkCoord3D c{};
    c.x = from.x + r.whole(2 * kFarthestChunk, kFar);
    c.y = from.y + r.whole(2 * kFarthestChunk, kFar);
    c.z = from.z + r.whole(2 * kFarthestChunk, kFar);
    for (const std::int64_t v : {c.x, c.y, c.z})
        if (v > kFarthestChunk || v < -kFarthestChunk) r.refuse(kFar);
    return r.good() ? c : ChunkCoord3D{};
}

void write_heaps(Writer& w, const std::vector<RubbleHeap>& heaps) {
    w.count(heaps.size());
    ChunkCoord3D from{};
    for (const RubbleHeap& h : heaps) {
        write_chunk(w, h.chunk, from);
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
    return std::make_shared<const StoredRoom>(StoredRoom{std::move(w.bytes), digest});
}

Result<RoomChanges> read_room(ChunkCoord3D room, std::span<const std::uint8_t> bytes) {
    constexpr std::uint64_t kAnyId = std::numeric_limits<std::uint64_t>::max();
    Reader r(bytes);
    RoomChanges changes;
    // Nobody takes fewer than seven bytes, and nothing fewer than three.
    changes.inhabitants.resize(static_cast<std::size_t>(
        r.count(std::min<std::uint64_t>(kMostInRoom, r.left() / 7u), "a room has too many inhabitants")));
    StableId before{};
    for (InhabitantState& s : changes.inhabitants) {
        s.id.hi = r.count(kAnyId, "");
        s.id.lo = r.count(kAnyId, "");
        if (!(before < s.id)) r.refuse("its inhabitants are out of order");
        before = s.id;
        inhabitant(r, s, corner_of(room));
        if (!r.good()) break;
    }
    changes.things.resize(static_cast<std::size_t>(
        r.count(std::min<std::uint64_t>(kMostInRoom, r.left() / 3u), "a room has too many things")));
    std::uint32_t last = 0u; // The ids of things are drawn by lot, so two may be equal.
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

bool operator==(const Population& a, const Population& b) {
    return a.heaps == b.heaps && std::ranges::equal(a.away, b.away, [](const auto& x, const auto& y) {
               return x.first == y.first && x.second->bytes == y.second->bytes;
           });
}

std::vector<std::uint8_t> serialize_population(const Population& p) {
    Writer w;
    w.bytes.assign(kMagic.begin(), kMagic.end());
    w.count(p.away.size());
    ChunkCoord3D from{};
    for (const auto& [c, room] : p.away) {
        write_chunk(w, c, from);
        from = c;
        w.count(room->bytes.size());
        w.bytes.insert(w.bytes.end(), room->bytes.begin(), room->bytes.end());
    }
    write_heaps(w, p.heaps);
    return std::move(w.bytes);
}

Blake3Hash hash_population(const Population& p) {
    Writer w;
    w.count(p.away.size());
    for (const auto& [c, room] : p.away) {
        write_chunk(w, c, {});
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
    const std::uint64_t rooms = r.count(std::min<std::uint64_t>(kMostRooms, r.left() / 6u), "it has too many rooms");
    ChunkCoord3D from{};
    for (std::uint64_t i = 0; i < rooms && r.good(); ++i) {
        const ChunkCoord3D c = read_chunk(r, from);
        if (i > 0u && !(from < c)) r.refuse("its rooms are out of order");
        from = c;
        const std::span<const std::uint8_t> room = r.part(r.count(r.left(), "it ends too early"));
        if (!r.good()) break;
        if (const auto read = read_room(c, room); !read) return std::unexpected(read.error());
        p.away.emplace_hint(p.away.end(), c,
                            std::make_shared<const StoredRoom>(
                                StoredRoom{std::vector<std::uint8_t>(room.begin(), room.end()), blake3_hash(room)}));
    }
    p.heaps.resize(
        static_cast<std::size_t>(r.count(std::min<std::uint64_t>(kMostHeaps, r.left() / 8u), "it has too many heaps")));
    from = {};
    for (RubbleHeap& h : p.heaps) {
        from = h.chunk = read_chunk(r, from);
        heap(r, h);
        if (!r.good()) break;
    }
    if (r.good() && r.left() != 0u) r.refuse("something follows after its end");
    if (!r.good()) return refused(r.wrong());
    return p;
}

} // namespace islwe::world
