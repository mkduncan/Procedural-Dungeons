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
    template <std::size_t N> void bits(const std::array<const bool*, N>& flags) {
        unsigned v = 0u;
        for (std::size_t i = 0; i < N; ++i)
            v |= *flags[i] ? 1u << i : 0u;
        small(static_cast<std::uint8_t>(v));
    }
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
    template <std::size_t N> void bits(const std::array<bool*, N>& flags) {
        std::uint8_t v = 0;
        small(v);
        if ((v >> N) != 0u) refuse("an unknown mark is set");
        for (std::size_t i = 0; i < N; ++i)
            *flags[i] = ((v >> i) & 1u) != 0u;
    }

private:
    std::span<const std::uint8_t> bytes_;
    std::size_t at_{0};
    const char* wrong_{nullptr};
};

template <typename... Flags> auto marks(Flags&... flags) {
    return std::array{&flags...};
}

// One list of the members for both directions, so that none is written and not read
template <typename Io, typename State> void inhabitant(Io& io, State& s, Vec3Mm room) {
    io.place(s.pos_mm, room);
    io.place(s.base_mm, room);
    for (auto* f : {&s.vx, &s.vy, &s.vz, &s.yaw, &s.hp, &s.windup_s, &s.attack_cooldown_s, &s.vocal_cooldown_s,
                    &s.walk_cycle_phase, &s.alert_hold_s, &s.idle_pause_s, &s.nav_repath_timer_s, &s.nav_off_tiles_s,
                    &s.nav_follow_s, &s.scent_hold_s})
        io.fine(*f);
    for (auto* p : {&s.last_target_mm, &s.last_seen_feet_mm, &s.nav_from_mm, &s.nav_goal_mm, &s.scent_goal_mm})
        io.place(*p, room);
    io.small(s.patrol_idx);
    io.small(s.nav_stuck);
    if constexpr (Io::kReads) {
        s.nav_wp_idx = static_cast<std::size_t>(io.count(kMostWayPoints, "a way has too many points"));
        s.nav_waypoints_mm.resize(static_cast<std::size_t>(
            io.count(std::min<std::uint64_t>(kMostWayPoints, io.left() / 3u), "a way has too many points")));
    } else {
        io.count(s.nav_wp_idx);
        io.count(s.nav_waypoints_mm.size());
    }
    Vec3Mm from = room;
    for (auto& p : s.nav_waypoints_mm) {
        io.place(p, from);
        from = p;
    }
    io.bits(marks(s.active, s.toggled, s.alerted_sight, s.alerted_sound, s.hit_delivered_this_arc, s.nav_on_tiles));
    auto phase = static_cast<std::uint8_t>(s.combat_swing.phase);
    io.small(phase);
    io.number(s.combat_swing.phase_start.ticks);
    for (auto* t : {&s.combat_swing.windup_ticks, &s.combat_swing.active_ticks, &s.combat_swing.recovery_ticks})
        io.number(*t);
    if constexpr (Io::kReads) {
        if (phase > static_cast<std::uint8_t>(physics::CombatPhase::Recovery)) io.refuse("an unknown phase of a swing");
        s.combat_swing.phase = static_cast<physics::CombatPhase>(phase);
        for (const std::int64_t t :
             {s.combat_swing.windup_ticks, s.combat_swing.active_ticks, s.combat_swing.recovery_ticks})
            if (t < 0 || t > kLongestTicks) io.refuse("a swing takes too long");
    }
}

template <typename Io, typename State> void loose_thing(Io& io, State& s, Vec3Mm room) {
    io.place(s.pos_mm, room);
    io.place(s.prev_pos_mm, room);
    io.vector(s.vel_mm_s);
    for (auto* q : {&s.orient_q16.x, &s.orient_q16.y, &s.orient_q16.z, &s.orient_q16.w})
        io.number(*q);
    io.vector(s.ang_vel_mrad_s);
    for (auto* f : {&s.yaw, &s.pitch_tilt, &s.roll_tilt})
        io.fine(*f);
    io.number(s.tension_mN);
    io.bits(marks(s.lit, s.active, s.grounded, s.sleeping));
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

} // namespace

Fine::Fine(float v) noexcept {
    constexpr double kMost = 0x1p22;
    const double held = v > -kMost && v < kMost ? static_cast<double>(v) : v > 0.0f ? kMost : v < 0.0f ? -kMost : 0.0;
    steps = std::llround(held * 0x1p40);
}

std::vector<std::uint8_t> serialize_population(const Population& p) {
    Writer w;
    w.bytes.assign(kMagic.begin(), kMagic.end());
    w.count(p.changes.size());
    ChunkCoord3D from{};
    for (const auto& [c, room] : p.changes) {
        write_chunk(w, c, from);
        from = c;
        w.count(room.inhabitants.size());
        for (const InhabitantState& s : room.inhabitants) {
            w.count(s.id.hi);
            w.count(s.id.lo);
            inhabitant(w, s, corner_of(c));
        }
        w.count(room.things.size());
        for (const LooseThingState& s : room.things) {
            w.number(s.id);
            loose_thing(w, s, corner_of(c));
        }
    }
    w.count(p.heaps.size());
    from = {};
    for (const RubbleHeap& h : p.heaps) {
        write_chunk(w, h.chunk, from);
        from = h.chunk;
        heap(w, h);
    }
    return std::move(w.bytes);
}

Result<Population> deserialize_population(std::span<const std::uint8_t> bytes) {
    const auto refused = [](const char* why) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "population",
                                     std::string("the creatures and things of this save cannot be read: ") + why});
    };
    if (bytes.size() < kMagic.size() || !std::equal(kMagic.begin(), kMagic.end(), bytes.begin()))
        return refused("they are not in a form that this version knows");
    Reader r(bytes.subspan(kMagic.size()));
    Population p;
    constexpr std::uint64_t kAnyId = std::numeric_limits<std::uint64_t>::max();
    // A room takes five bytes or more, and nobody and nothing in it fewer than thirty.
    const std::uint64_t rooms = r.count(std::min<std::uint64_t>(kMostRooms, r.left() / 5u), "it has too many rooms");
    ChunkCoord3D from{};
    for (std::uint64_t i = 0; i < rooms && r.good(); ++i) {
        const ChunkCoord3D c = read_chunk(r, from);
        if (i > 0u && !(from < c)) r.refuse("its rooms are out of order");
        from = c;
        RoomChanges room;
        room.inhabitants.resize(static_cast<std::size_t>(
            r.count(std::min<std::uint64_t>(kMostInRoom, r.left() / 30u), "a room has too many inhabitants")));
        StableId before{};
        for (InhabitantState& s : room.inhabitants) {
            s.id.hi = r.count(kAnyId, "");
            s.id.lo = r.count(kAnyId, "");
            if (!(before < s.id)) r.refuse("its inhabitants are out of order");
            before = s.id;
            inhabitant(r, s, corner_of(c));
            if (!r.good()) break;
        }
        room.things.resize(static_cast<std::size_t>(
            r.count(std::min<std::uint64_t>(kMostInRoom, r.left() / 20u), "a room has too many things")));
        std::uint32_t last = 0u;
        for (LooseThingState& s : room.things) {
            r.number(s.id);
            if (s.id <= last) r.refuse("its things are out of order");
            last = s.id;
            loose_thing(r, s, corner_of(c));
            if (!r.good()) break;
        }
        if (r.good() && room.inhabitants.empty() && room.things.empty()) r.refuse("nothing has changed in a room");
        p.changes.emplace_hint(p.changes.end(), c, std::move(room));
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
