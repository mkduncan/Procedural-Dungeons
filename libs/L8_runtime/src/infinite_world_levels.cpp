#include "infinite_world_internal.hpp"

#include "islwe/core/checked_math.hpp"
#include "islwe/simulation/realization.hpp"

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <utility>
#include <vector>

namespace islwe::runtime {

using namespace detail;
using world::RealizationTier;

namespace {

ChunkCoord3D room_at(Vec3Mm at) noexcept {
    return {floor_div(at.x, kChunkExtentMm), floor_div(at.y, kChunkExtentMm), floor_div(at.z, kChunkExtentMm)};
}

std::int64_t rooms_between(ChunkCoord3D a, ChunkCoord3D b) noexcept {
    return std::max({std::llabs(a.x - b.x), std::llabs(a.y - b.y), std::llabs(a.z - b.z)});
}

std::int64_t distance_mm(Vec3Mm a, Vec3Mm b) noexcept {
    constexpr std::int64_t kFarthest = 1'000'000'000;
    const auto square = [](std::int64_t d) {
        const auto far = static_cast<std::uint64_t>(std::min(std::llabs(d), static_cast<long long>(kFarthest)));
        return far * far;
    };
    return isqrt64(square(a.x - b.x) + square(a.y - b.y) + square(a.z - b.z));
}

// Number of an animal in species_catalog(), or -1. A lurker counts as a stalker.
int species_of(const WorldInteractiveEntity& e) noexcept {
    constexpr std::array<int, 6> kFauna{6, 9, 4, 5, 10, 8};
    if (e.kind == InteractiveKind::HostilePredator) return 11;
    if (e.kind == InteractiveKind::FaunaCreature && e.subtype < kFauna.size()) return kFauna[e.subtype];
    return -1;
}

// The books of the world know a room by its place from the middle of the world, whatever the province.
ChunkCoord3D plus_province(ChunkCoord3D room, MacroCoord province, std::int64_t times) noexcept {
    const std::int64_t n = times * kChunksPerMacroAxis;
    return {room.x + province.x * n, room.y + province.y * n, room.z + province.z * n};
}

} // namespace

bool InfiniteWorldStreamer::belongs_here_locked(ChunkCoord3D room) const {
    return rooms_between(room, origin_chunk_) <= kRoomsAround || rooms_of_strays_.contains(room);
}

// Creatures are to stand in the rooms around the player before the player is near enough to see them. The rooms beside
// that of the player come at once. Those above and below come one in each step, the first a second after it was asked
// for. By then the workers have its plan; if they have not, the step waits for it, so that it comes when it should.
void InfiniteWorldStreamer::ask_for_rooms_locked(std::vector<ChunkCoord3D>& now, std::vector<ChunkCoord3D>& later) {
    constexpr std::uint8_t kLeadSteps = 20, kLatest = 250;
    const auto missing = [&](ChunkCoord3D c) {
        return !spawned_entity_chunks_.contains(c) && !pending_spawn_chunks_.contains(c);
    };
    std::erase_if(rooms_due_,
                  [&](const auto& room) { return !belongs_here_locked(room.first) || !missing(room.first); });
    std::uint8_t last = kLeadSteps - 1u;
    for (auto& [c, steps] : rooms_due_) {
        if (--steps == 0u) now.push_back(c);
        last = std::max(last, steps);
    }
    std::erase_if(rooms_due_, [](const auto& room) { return room.second == 0u; });

    std::vector<std::pair<std::int64_t, ChunkCoord3D>> asked;
    const ChunkCoord3D o = origin_chunk_;
    for (std::int64_t dz = -kRoomsAround; dz <= kRoomsAround; ++dz)
        for (std::int64_t dy = -kRoomsAround; dy <= kRoomsAround; ++dy)
            for (std::int64_t dx = -kRoomsAround; dx <= kRoomsAround; ++dx) {
                const ChunkCoord3D c{o.x + dx, o.y + dy, o.z + dz};
                if (dy != 0 && missing(c) && !rooms_due_.contains(c) && !std::ranges::contains(now, c))
                    asked.emplace_back(rooms_between(c, o), c);
            }
    std::ranges::sort(asked);
    for (const auto& [distance, c] : asked) {
        if (last < kLatest) ++last;
        rooms_due_[c] = last;
    }
    for (const auto& [c, steps] : rooms_due_)
        if (steps <= kLeadSteps) later.push_back(c);
}

void InfiniteWorldStreamer::find_strays_locked() {
    rooms_of_strays_ =
        population().rooms_of_strays([&](ChunkCoord3D c) { return rooms_between(c, origin_chunk_) <= kRoomsAround; });
}

// The levels that a save holds, for the rooms that are here
void InfiniteWorldStreamer::take_saved_levels_locked() {
    for (auto it = levels_to_come_.begin(); it != levels_to_come_.end();) {
        const ChunkCoord3D room = it->first;
        const bool here = spawned_entity_chunks_.contains(room);
        if (!here && belongs_here_locked(room)) {
            ++it;
            continue;
        }
        std::size_t next = 0;
        const auto take = [&](auto& x) {
            if (x.home_chunk == room && next < it->second.size())
                x.level = static_cast<RealizationTier>(it->second[next++]);
        };
        if (here) {
            std::ranges::for_each(population().inhabitants, take);
            for (LivePhysicsProp& t : population().things)
                if (!t.jolt_driven) take(t);
        }
        it = levels_to_come_.erase(it);
    }
}

std::map<ChunkCoord3D, std::vector<std::uint8_t>> InfiniteWorldStreamer::saved_levels_locked() const {
    std::map<ChunkCoord3D, std::vector<std::uint8_t>> rooms;
    const auto add = [&](const auto& x) { rooms[x.home_chunk].push_back(static_cast<std::uint8_t>(x.level)); };
    std::ranges::for_each(population().inhabitants, add);
    for (const LivePhysicsProp& t : population().things)
        if (!t.jolt_driven) add(t);
    // Those that are only counted get their level anew.
    std::erase_if(rooms, [](const auto& room) {
        return std::ranges::all_of(room.second, [](std::uint8_t l) { return l < 3u; });
    });
    rooms.insert(levels_to_come_.begin(), levels_to_come_.end());
    return rooms;
}

// The barrier at which the levels of all creatures and things around the player change (§11.4 item 3)
void InfiniteWorldStreamer::assign_levels_locked(Vec3Mm player_mm) {
    take_saved_levels_locked();
    world::Population& p = population();
    const ChunkCoord3D around = room_at(player_mm);
    std::vector<simulation::RealizationCandidate>& asking = level_candidates_;
    asking.clear();
    const auto ask = [&](ObjectId id, Vec3Mm at, RealizationTier now, bool at_work) {
        const std::int64_t rooms = rooms_between(room_at(at), around);
        // Ground is ready in the rooms next to the player. Whoever is at work already may walk one room farther.
        asking.push_back({id, simulation::realization_priority_q16(distance_mm(at, player_mm), at_work), now, false,
                          rooms <= 1 || (rooms <= kRoomsAround && now == RealizationTier::R4)});
    };
    for (const WorldInteractiveEntity& e : p.inhabitants)
        if (e.active)
            ask(e.id, e.pos_mm, e.level,
                e.alerted_sight || e.alerted_sound || e.alert_hold_s > 0.0f || e.scent_hold_s > 0.0f);
    for (const LivePhysicsProp& t : p.things)
        if (t.active) ask(ObjectId{0u, t.body.id}, t.body.pos_mm, t.level, false);

    const std::vector<RealizationTier> levels = simulation::assign_realization_levels(asking, level_budgets_);
    level_counts_.objects = {};
    std::size_t next = 0;
    const auto take = [&](auto& it) {
        it.level = it.active ? levels[next++] : RealizationTier::R0;
        if (it.active) ++level_counts_.objects[static_cast<std::size_t>(it.level)];
    };
    for (WorldInteractiveEntity& e : p.inhabitants)
        take(e);
    for (LivePhysicsProp& t : p.things)
        take(t);
    if (attached_world_ != nullptr) book_levels_locked();
}

std::vector<InfiniteWorldStreamer::RoomHerds> InfiniteWorldStreamer::count_herds_locked() const {
    std::vector<RoomHerds> rooms;
    for (const WorldInteractiveEntity& e : population().inhabitants) { // Room by room
        const int species = species_of(e);
        if (!e.active || species < 0) continue;
        const ChunkCoord3D room = plus_province(e.home_chunk, macro_shift_, 1);
        if (rooms.empty() || rooms.back().room != room) rooms.push_back({room, {}});
        simulation::AnimalCount& n = rooms.back().animals[static_cast<std::size_t>(species)];
        ++(e.level >= RealizationTier::R3 ? n.one_by_one : n.in_herd);
    }
    std::ranges::sort(rooms, {}, &RoomHerds::room);
    return rooms;
}

void InfiniteWorldStreamer::book_levels_locked() {
    std::vector<RoomHerds> now = count_herds_locked();
    if (now == herds_) return;
    const RoomHerds none{};
    std::vector<simulation::RealizationMove> moves;
    const auto compare = [&](ChunkCoord3D room, const RoomHerds* before, const RoomHerds* after) {
        for (std::size_t s = 0; s < none.animals.size(); ++s) {
            simulation::RealizationMove m{room, static_cast<std::uint8_t>(s), {}, {}, 0};
            if (before != nullptr) m.before = before->animals[s];
            if (after != nullptr) m.after = after->animals[s];
            // The animals of a room that comes were a herd, and those of a room that goes become one.
            if (before == nullptr)
                m.before = simulation::booked_animals(*attached_world_, room, m.species)
                               .value_or(simulation::AnimalCount{m.after.in_herd + m.after.one_by_one, 0});
            if (after == nullptr) m.after.in_herd = m.before.in_herd + m.before.one_by_one;
            if (m.before == m.after) continue;
            m.died = std::max<std::int64_t>(0, m.before.in_herd + m.before.one_by_one - m.after.in_herd -
                                                   m.after.one_by_one);
            moves.push_back(m);
        }
    };
    auto a = herds_.begin();
    auto b = now.begin();
    while (a != herds_.end() || b != now.end()) {
        if (b == now.end() || (a != herds_.end() && a->room < b->room)) {
            // The last animal of a room can have died while the room is still here.
            const bool still_here = spawned_entity_chunks_.contains(plus_province(a->room, macro_shift_, -1));
            compare(a->room, &*a, still_here ? &none : nullptr);
            ++a;
        } else if (a == herds_.end() || b->room < a->room) {
            compare(b->room, nullptr, &*b);
            ++b;
        } else {
            compare(a->room, &*a, &*b);
            ++a;
            ++b;
        }
    }
    herds_ = std::move(now);
    level_counts_.moves += moves.size();
    if (!moves.empty() && !simulation::book_realization(*attached_world_, moves)) ++level_counts_.not_booked;
}

InfiniteWorldStreamer::LevelCounts InfiniteWorldStreamer::level_counts() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return level_counts_;
}

} // namespace islwe::runtime
