#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/simulation/realization.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/population.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

using runtime::InfiniteWorldStreamer;
using runtime::InteractiveKind;
using simulation::AnimalCount;
using simulation::RealizationCandidate;
using world::RealizationTier;

struct Border {
    RealizationTier level;
    std::int64_t from_q16;
};
constexpr std::array<Border, 3> kBorders{{{RealizationTier::R4, simulation::kR4FromQ16},
                                          {RealizationTier::R3, simulation::kR3FromQ16},
                                          {RealizationTier::R2, simulation::kR2FromQ16}}};

RealizationTier one_below(RealizationTier level) {
    return static_cast<RealizationTier>(static_cast<std::uint8_t>(level) - 1u);
}

RealizationTier level_of_one(std::int64_t priority_q16, RealizationTier now) {
    const RealizationCandidate c{.id = {1u, 1u}, .priority_q16 = priority_q16, .now = now};
    return simulation::assign_realization_levels({&c, 1u}).front();
}

void bonus_decides() {
    CHECK(simulation::kLevelBonusQ16 == 8'192);
    for (const Border& b : kBorders) {
        // Whoever has the level keeps it while they are short of it by no more than the bonus.
        CHECK(level_of_one(b.from_q16 - 8'191, b.level) == b.level);
        CHECK(level_of_one(b.from_q16 - 8'192, b.level) == b.level);
        CHECK(level_of_one(b.from_q16 - 8'193, b.level) == one_below(b.level));
        // Whoever has it not needs all of it.
        CHECK(level_of_one(b.from_q16 - 1, one_below(b.level)) == one_below(b.level));
        CHECK(level_of_one(b.from_q16, one_below(b.level)) == b.level);
        CHECK(level_of_one(b.from_q16, RealizationTier::R0) == b.level);
    }
    CHECK(level_of_one(simulation::kR1FromQ16, RealizationTier::R0) == RealizationTier::R1);
    CHECK(level_of_one(simulation::kR1FromQ16 - 1, RealizationTier::R1) == RealizationTier::R0);
    // In whole metres: 49.152 for R4, 57.344 for R3, 98.304 for R2 and 131.072 for R1
    CHECK(simulation::realization_priority_q16(49'152, false) == simulation::kR4FromQ16);
    CHECK(simulation::realization_priority_q16(57'344, false) == simulation::kR3FromQ16);
    CHECK(simulation::realization_priority_q16(98'304, false) == simulation::kR2FromQ16);
    CHECK(simulation::realization_priority_q16(131'072, false) == simulation::kR1FromQ16);

    // Someone who debugs can force one that is far away, and only the ground can keep it from being at work.
    RealizationCandidate far{.id = {1u, 1u}, .priority_q16 = -1'000'000, .forced = true};
    CHECK(simulation::assign_realization_levels({&far, 1u}).front() == RealizationTier::R4);
    far.may_be_active = false;
    CHECK(simulation::assign_realization_levels({&far, 1u}).front() == RealizationTier::R3);
    far.now = RealizationTier::R4;
    CHECK(simulation::assign_realization_levels({&far, 1u}).front() == RealizationTier::R4);
}

void full_budget_keeps_the_highest() {
    std::mt19937_64 draw(20261231u);
    const simulation::RealizationBudgets budgets{.r4 = 17u, .r3 = 23u, .r2 = 31u};
    std::size_t ties = 0, forced = 0, full = 0;
    for (int round = 0; round < 200; ++round) {
        std::vector<RealizationCandidate> all(150u);
        for (std::size_t i = 0; i < all.size(); ++i) {
            // Few priorities, so that many are equal
            all[i] = {.id = {draw() % 3u, i},
                      .priority_q16 = simulation::kR4FromQ16 + 4'096 * (static_cast<std::int64_t>(draw() % 24u) - 18),
                      .now = static_cast<RealizationTier>(draw() % 5u),
                      .forced = draw() % 40u == 0u,
                      .may_be_active = draw() % 5u != 0u};
        }
        // The same by hand: each level asks all who are left, and takes the first by (forced, priority, id).
        std::map<ObjectId, RealizationTier> expected;
        for (std::size_t level = 0; level < kBorders.size(); ++level) {
            const Border b = kBorders[level];
            std::vector<std::tuple<bool, std::int64_t, ObjectId>> asking;
            for (const auto& c : all) {
                if (expected.contains(c.id)) continue;
                if (b.level == RealizationTier::R4 && !c.may_be_active && c.now != RealizationTier::R4) continue;
                const std::int64_t p = c.priority_q16 + (c.now >= b.level ? 8'192 : 0);
                if (c.forced || p >= b.from_q16) asking.emplace_back(!c.forced, -p, c.id);
            }
            std::sort(asking.begin(), asking.end());
            const std::size_t most = level == 0 ? budgets.r4 : level == 1 ? budgets.r3 : budgets.r2;
            for (std::size_t i = 0; i < std::min(most, asking.size()); ++i) {
                expected[std::get<2>(asking[i])] = b.level;
                forced += !std::get<0>(asking[i]);
            }
            if (asking.size() > most) {
                ++full;
                ties += std::get<0>(asking[most - 1u]) == std::get<0>(asking[most]) &&
                        std::get<1>(asking[most - 1u]) == std::get<1>(asking[most]);
            }
        }
        bool same = true;
        for (int turn = 0; turn < 2; ++turn) {
            const auto levels = simulation::assign_realization_levels(all, budgets);
            for (std::size_t i = 0; i < all.size(); ++i) {
                const auto it = expected.find(all[i].id);
                const RealizationTier rest =
                    all[i].priority_q16 >= simulation::kR1FromQ16 ? RealizationTier::R1 : RealizationTier::R0;
                same = same && levels[i] == (it != expected.end() ? it->second : rest);
            }
            std::shuffle(all.begin(), all.end(), draw); // The order in which they come does not matter.
        }
        CHECK_MSG(same, "5.19 a full budget does not keep the highest priority in round " + std::to_string(round));
    }
    CHECK_MSG(full >= 200u && ties >= 100u && forced >= 200u, "5.19 budgets: full " + std::to_string(full) +
                                                                  ", ties at the end " + std::to_string(ties) +
                                                                  ", forced " + std::to_string(forced));
}

// Someone goes back and forth across the border of a level, by as much as the bonus is worth.
void walks_do_not_flicker() {
    std::mt19937_64 draw(7u);
    std::size_t changes = 0, without_bonus = 0;
    for (int walk = 0; walk < 1'000; ++walk) {
        const Border b = kBorders[static_cast<std::size_t>(walk) % kBorders.size()];
        const auto near = static_cast<std::int64_t>(draw() % 8'193u);
        const std::int64_t far = 8'192 - near;
        RealizationTier now = RealizationTier::R0, bare = RealizationTier::R0;
        std::size_t changed = 0;
        for (int turn = 0; turn < 20; ++turn) {
            const std::int64_t priority = b.from_q16 + (turn % 2 == 0 ? near : -far);
            const RealizationTier next = level_of_one(priority, now);
            changed += turn > 0 && next != now;
            now = next;
            const RealizationTier plain = level_of_one(priority, RealizationTier::R0);
            without_bonus += turn > 0 && plain != bare;
            bare = plain;
        }
        changes += changed;
    }
    CHECK_MSG(changes == 0u && without_bonus >= 15'000u, "5.19 walks: " + std::to_string(changes) +
                                                             " changes, without the bonus " +
                                                             std::to_string(without_bonus));
}

// 1,000 changes up and down in rooms on all sides of the middle of the world leave nothing over.
void books_come_out_even() {
    const Seed128 s = seed128_from_u64(0ull, 5ull);
    world::World w = world::World::create(s, *config::resolve_rule_stack("default", s));
    const Blake3Hash hash = w.compute_authoritative_hash();
    std::vector<ChunkCoord3D> rooms;
    for (const std::int64_t x : {-3, 3})
        for (const std::int64_t y : {-2, 2})
            for (const std::int64_t z : {-5, 5})
                rooms.push_back({x, y, z});
    std::map<std::pair<ChunkCoord3D, std::uint8_t>, AnimalCount> counts;
    std::map<std::pair<ChunkCoord3D, std::uint8_t>, std::int64_t> dead;
    std::mt19937_64 draw(11u);
    std::size_t up = 0, down = 0, booked = 0;
    for (const ChunkCoord3D c : rooms)
        for (std::uint8_t species = 0; species < 12u; ++species)
            counts[{c, species}] = {static_cast<std::int64_t>(draw() % 40u) + 1, 0};
    const auto start = counts;
    for (int change = 0; change < 1'000; ++change) {
        const ChunkCoord3D c = rooms[draw() % rooms.size()];
        const auto species = static_cast<std::uint8_t>(draw() % 12u);
        AnimalCount& n = counts[{c, species}];
        simulation::RealizationMove m{c, species, n, {}, 0};
        const std::int64_t alive = n.in_herd + n.one_by_one;
        m.died = alive > 0 && draw() % 10u == 0u ? 1 : 0;
        m.after.one_by_one = static_cast<std::int64_t>(draw() % static_cast<std::uint64_t>(alive - m.died + 1));
        m.after.in_herd = alive - m.died - m.after.one_by_one;
        up += m.after.one_by_one > n.one_by_one;
        down += m.after.one_by_one < n.one_by_one;
        dead[{c, species}] += m.died;
        n = m.after;
        booked += simulation::book_realization(w, {&m, 1u});
    }
    CHECK_MSG(booked == 1'000u && up >= 300u && down >= 300u, "5.19 books: " + std::to_string(booked) + " booked, " +
                                                                  std::to_string(up) + " up, " + std::to_string(down) +
                                                                  " down");
    std::size_t right = 0;
    for (const auto& [where, n] : counts)
        right += simulation::booked_animals(w, where.first, where.second).value_or(AnimalCount{start.at(where)}) == n;
    CHECK_MSG(right == counts.size(), "5.19 books: only " + std::to_string(right) + " of " +
                                          std::to_string(counts.size()) + " agree with the animals");

    // Everyone down again: the herds weigh what those that live weigh, and no milligram and no animal is left over.
    std::vector<simulation::RealizationMove> home;
    for (auto& [where, n] : counts) {
        if (n.one_by_one == 0) continue;
        home.push_back({where.first, where.second, n, {n.in_herd + n.one_by_one, 0}, 0});
        n = home.back().after;
    }
    CHECK(simulation::book_realization(w, home));
    std::int64_t left_over = 0;
    for (const auto& [where, n] : counts) {
        const auto held = simulation::booked_animals(w, where.first, where.second).value_or(start.at(where));
        const AnimalCount& first = start.at(where);
        left_over += std::llabs(held.one_by_one) + std::llabs(held.in_herd - (first.in_herd - dead[where]));
    }
    CHECK_MSG(left_over == 0, "5.19 books: " + std::to_string(left_over) + " animals are left over");
    // The receipts alone say the same in milligrams.
    std::map<std::pair<StableId, std::uint32_t>, std::int64_t> moved;
    std::int64_t died_mg = 0, all_dead_mg = 0;
    for (const auto& r : w.flux_gate.committed_receipts()) {
        moved[{r.from_owner, r.subtype_id}] -= r.amount;
        moved[{r.to_owner, r.subtype_id}] += r.amount;
        if (r.to_owner.is_null()) died_mg += r.amount;
    }
    for (const auto& [where, n] : dead)
        all_dead_mg += n * simulation::species_catalog()[where.second].adult_mass_mg;
    std::int64_t sum = 0;
    for (const auto& [owner, mg] : moved)
        sum += mg;
    CHECK_MSG(sum == 0 && died_mg == all_dead_mg && died_mg > 0, "5.19 books: " + std::to_string(sum) + " mg over, " +
                                                                     std::to_string(died_mg) + " mg of the dead for " +
                                                                     std::to_string(all_dead_mg));
    // To look at a place is no event in the world.
    CHECK(w.compute_authoritative_hash() == hash);
    // What the books do not have cannot be moved.
    const auto& [where, n] = *counts.begin();
    const simulation::RealizationMove none{where.first, where.second, n, {n.in_herd + 1, -1}, 0};
    CHECK(!simulation::book_realization(w, {&none, 1u}));
}

struct Seen {
    Vec3Mm at{};
    bool drawn{false};
    bool alive{false};
    bool before{false}; // As 3.5.0 drew them: everyone whose home is next to the room of the player
    std::int64_t priority_q16{0};
};
using Everyone = std::map<std::tuple<ChunkCoord3D, std::uint64_t, std::uint64_t>, Seen>;

class Walk {
public:
    // In frames as the game does it: workers plan the rooms ahead, and nobody waits for them.
    explicit Walk(std::uint64_t seed, bool in_frames = false) : in_frames_(in_frames) {
        const Seed128 s = seed128_from_u64(0ull, seed);
        w = world::World::create(s, *config::resolve_rule_stack("default", s));
        st = std::make_unique<InfiniteWorldStreamer>(s, 1u, 0u, 256u);
        st->set_attached_world(&w);
        ctrl.free_fly = true;
        go_to({0, 0, 0});
    }
    Walk(const Walk&) = delete;
    Walk& operator=(const Walk&) = delete;

    void go_to(ChunkCoord3D c) {
        lx = lz = 16.384f;
        ly = 12.0f;
        st->teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, true);
        // The rooms around join in the first step, and are looked at from the second on.
        step(0.0f, 0.0f, 0.0f);
        step(0.0f, 0.0f, 0.0f);
    }

    void step(float dx, float dy, float dz) {
        lx += dx;
        ly += dy;
        lz += dz;
        st->update_player(lx, ly, lz, 0.0f, 0.0f, 0.0f, !in_frames_);
        if (!in_frames_) plan_ahead();
        st->register_spawn_window();
        // The levels follow from where all are before they take their step.
        const Everyone now = everyone();
        st->step_living_entities(lx, ly, lz, ctrl, 0.05f);
        w.Omega.now.ticks += 6'000;
        after = now;
        for (const auto& e : w.E.population.inhabitants)
            if (const auto it = after.find({e.home_chunk, e.id.hi, e.id.lo}); it != after.end())
                it->second.drawn = e.active && e.level >= RealizationTier::R3;
    }

    // What the workers of the game do while the player walks
    void plan_ahead() {
        const ChunkCoord3D o = st->origin_chunk();
        if (planned && *planned == o) return;
        planned = o;
        for (std::int64_t z = -2; z <= 2; ++z)
            for (std::int64_t y = -2; y <= 2; ++y)
                for (std::int64_t x = -2; x <= 2; ++x)
                    (void)st->ensure_plan(o.x + x, o.y + y, o.z + z);
    }

    [[nodiscard]] Vec3Mm eyes() const {
        const ChunkCoord3D c = st->origin_chunk();
        return {c.x * kChunkExtentMm + static_cast<std::int64_t>(static_cast<double>(lx) * 1000.0),
                c.y * kChunkExtentMm + static_cast<std::int64_t>(static_cast<double>(ly) * 1000.0),
                c.z * kChunkExtentMm + static_cast<std::int64_t>(static_cast<double>(lz) * 1000.0)};
    }

    [[nodiscard]] static std::int64_t far_mm(Vec3Mm a, Vec3Mm b) {
        const auto square = [](std::int64_t d) { return static_cast<std::uint64_t>(d * d); };
        return isqrt64(square(a.x - b.x) + square(a.y - b.y) + square(a.z - b.z));
    }

    [[nodiscard]] Everyone everyone() const {
        Everyone out;
        const ChunkCoord3D o = st->origin_chunk();
        const Vec3Mm at = eyes();
        for (const auto& e : w.E.population.inhabitants) {
            const bool living = e.kind == InteractiveKind::NpcExplorer || e.kind == InteractiveKind::FaunaCreature ||
                                e.kind == InteractiveKind::HostilePredator;
            if (!living) continue;
            const ChunkCoord3D h = e.home_chunk;
            const bool at_work = e.alerted_sight || e.alerted_sound || e.alert_hold_s > 0.0f || e.scent_hold_s > 0.0f;
            out[{h, e.id.hi, e.id.lo}] = {
                .at = e.pos_mm,
                .drawn = false,
                .alive = e.hp > 0.0f,
                .before =
                    e.active && std::max({std::llabs(h.x - o.x), std::llabs(h.y - o.y), std::llabs(h.z - o.z)}) <= 1,
                .priority_q16 = simulation::realization_priority_q16(far_mm(e.pos_mm, at), at_work)};
        }
        return out;
    }

    world::World w{};
    std::unique_ptr<InfiniteWorldStreamer> st;
    runtime::FpsControllerState ctrl{};
    float lx{0.0f}, ly{0.0f}, lz{0.0f};
    std::optional<ChunkCoord3D> planned;
    Everyone after; // Where all were at the beginning of the last step, and whether it draws them

private:
    bool in_frames_;
};

struct Appearances {
    std::size_t steps{0};
    std::size_t came{0};
    std::size_t went{0};
    std::int64_t nearest_mm{std::numeric_limits<std::int64_t>::max()};
    std::size_t before{0}; // Those of 3.5.0, and the nearest of them
    std::int64_t before_nearest_mm{std::numeric_limits<std::int64_t>::max()};
    std::size_t back{0};     // Changes of one that had changed already,
    std::size_t flickers{0}; // and those of them that it had not moved far enough for
    std::string nearest;
    std::map<Everyone::key_type, std::int64_t> last_change_q16;

    void look(const Everyone& was, const Walk& walk) {
        ++steps;
        const Vec3Mm eyes = walk.eyes();
        const auto count = [&](const auto& key, const Seen* a, const Seen* b) {
            const Seen& any = b != nullptr ? *b : *a;
            const bool alive = (a == nullptr || a->alive) && (b == nullptr || b->alive);
            if (!alive) return;
            const std::int64_t far = Walk::far_mm(any.at, eyes);
            const bool drawn_a = a != nullptr && a->drawn, drawn_b = b != nullptr && b->drawn;
            if (drawn_a != drawn_b) {
                ++(drawn_b ? came : went);
                if (far < nearest_mm) {
                    const auto& [home, hi, lo] = key;
                    nearest_mm = far;
                    nearest = "\n  " + std::to_string(hi) + "/" + std::to_string(lo) + " of (" +
                              std::to_string(home.x) + "," + std::to_string(home.y) + "," + std::to_string(home.z) +
                              ") " + (drawn_b ? "came" : "went") + " at (" + std::to_string(any.at.x) + "," +
                              std::to_string(any.at.y) + "," + std::to_string(any.at.z) + ") in step " +
                              std::to_string(steps);
                }
                const auto [it, first] = last_change_q16.try_emplace(key, any.priority_q16);
                if (!first) {
                    ++back;
                    // The test takes the eyes of the player to be a millimetre off at most.
                    flickers += std::llabs(it->second - any.priority_q16) < simulation::kLevelBonusQ16 - 4;
                    it->second = any.priority_q16;
                }
            }
            if ((a != nullptr && a->before) != (b != nullptr && b->before)) {
                ++before;
                before_nearest_mm = std::min(before_nearest_mm, far);
            }
        };
        for (const auto& [key, a] : was) {
            const auto it = walk.after.find(key);
            count(key, &a, it != walk.after.end() ? &it->second : nullptr);
        }
        for (const auto& [key, b] : walk.after)
            if (!was.contains(key)) count(key, nullptr, &b);
    }
};

// The books agree with the animals of each room around the player.
void books_agree(const Walk& walk, const std::string& when) {
    std::map<std::pair<ChunkCoord3D, std::uint8_t>, AnimalCount> counted;
    for (const auto& e : walk.w.E.population.inhabitants) {
        constexpr std::array<std::uint8_t, 6> kFauna{6, 9, 4, 5, 10, 8};
        std::uint8_t species = 0;
        if (e.kind == InteractiveKind::HostilePredator)
            species = 11;
        else if (e.kind == InteractiveKind::FaunaCreature)
            species = kFauna.at(e.subtype);
        else
            continue;
        if (!e.active) continue;
        // The books count rooms from the middle of the world, whatever the province.
        const MacroCoord m = walk.st->macro_shift();
        const ChunkCoord3D room{e.home_chunk.x + m.x * kChunksPerMacroAxis, e.home_chunk.y + m.y * kChunksPerMacroAxis,
                                e.home_chunk.z + m.z * kChunksPerMacroAxis};
        AnimalCount& n = counted[{room, species}];
        ++(e.level >= RealizationTier::R3 ? n.one_by_one : n.in_herd);
    }
    std::size_t known = 0, right = 0, single = 0;
    for (const auto& [where, n] : counted) {
        single += n.one_by_one > 0;
        const auto held = simulation::booked_animals(walk.w, where.first, where.second);
        // A herd that nobody has come near yet stands in no book.
        known += held.has_value();
        right += held ? *held == n : n.one_by_one == 0;
    }
    CHECK_MSG(right == counted.size() && single >= 5u && known >= single,
              "5.19 " + when + ": " + std::to_string(right) + " of " + std::to_string(counted.size()) +
                  " herds are booked as they are, " + std::to_string(single) + " with animals one by one");
    CHECK(walk.st->level_counts().not_booked == 0u);
}

void nobody_appears_nearby(bool in_frames) {
    Appearances n;
    const float pace = in_frames ? 0.5f : 1.0f; // 14 m/s, and 7 m/s, at which nobody runs
    const auto steps_of = [&](int n) { return in_frames ? 2 * n : n; };
    std::size_t crossings = 0;
    for (const std::uint64_t seed : {42ull, 7ull}) {
        Walk walk(seed, in_frames);
        if (in_frames) // After a start the rooms above and below come within seven seconds.
            for (int i = 0; i < 140; ++i)
                walk.step(0.0f, 0.0f, 0.0f);
        n.last_change_q16.clear();
        const auto go = [&](int steps, float dx, float dy, float dz) {
            for (int i = 0; i < steps_of(steps); ++i) {
                const Everyone was = walk.after;
                const ChunkCoord3D room = walk.st->origin_chunk();
                walk.step(dx * pace, dy * pace, dz * pace);
                crossings += room != walk.st->origin_chunk();
                n.look(was, walk);
            }
        };
        go(100, 0.7f, 0.0f, 0.1f);
        go(70, 0.1f, 0.6f, 0.0f);
        go(130, -0.6f, -0.35f, -0.4f);
        books_agree(walk, "after a walk in world " + std::to_string(seed));
        // Another province gives every room another name, and moves no animal. The next step finds the way back.
        walk.st->shift_macro(1, 0, -1, true);
        CHECK(walk.st->macro_shift().x == 1 && walk.st->macro_shift().z == -1);
        books_agree(walk, "in the next province from world " + std::to_string(seed));
        walk.step(0.0f, 0.0f, 0.0f);
        CHECK(walk.st->macro_shift().x == 0 && walk.st->macro_shift().z == 0);
        books_agree(walk, "back from the next province in world " + std::to_string(seed));
    }
    std::cout << "[INFO] 5.19 " << n.steps << " steps through " << crossings << " borders of rooms: " << n.came
              << " creatures came and " << n.went << " went, the nearest at " << n.nearest_mm << " mm; before 3.6.0 "
              << n.before << ", the nearest at " << n.before_nearest_mm << " mm\n";
    CHECK_MSG(n.came >= 20u && n.went >= 20u && n.nearest_mm >= 40'000 && n.before >= 100u &&
                  n.before_nearest_mm < n.nearest_mm,
              "5.19 creatures come and go at " + std::to_string(n.nearest_mm) + " mm: " + std::to_string(n.came) +
                  " and " + std::to_string(n.went) + ", and by the old rule " + std::to_string(n.before) + " at " +
                  std::to_string(n.before_nearest_mm) + " mm" + n.nearest);
    CHECK_MSG(n.flickers == 0u, "5.19 " + std::to_string(n.flickers) + " of " + std::to_string(n.back) +
                                    " changes come too soon after another");
}

// 1,000 times across the border between two rooms and back
void crossings_do_not_flicker() {
    Walk walk(42u);
    walk.go_to({-1, 0, 0});
    while (walk.lx < 31.9f)
        walk.step(0.6f, 0.0f, 0.0f);
    Appearances n;
    std::size_t crossings = 0;
    for (int i = 0; i < 1'000; ++i) {
        const Everyone was = walk.after;
        const ChunkCoord3D room = walk.st->origin_chunk();
        walk.step(room.x == -1 ? 1.4f : -1.4f, 0.0f, 0.0f);
        crossings += room != walk.st->origin_chunk();
        n.look(was, walk);
    }
    std::cout << "[INFO] 5.19 " << crossings << " times across one border: " << n.came << " creatures came, " << n.went
              << " went, " << n.flickers << " too soon; before 3.6.0 " << n.before << "\n";
    CHECK_MSG(crossings == 1'000u && n.flickers == 0u && n.nearest_mm >= 40'000 && n.before >= 1'000u,
              "5.19 crossings: " + std::to_string(crossings) + ", " + std::to_string(n.flickers) + " flickers, " +
                  std::to_string(n.before) + " by the old rule" + n.nearest);
}

// A predator that followed the player out of its part of the world stays where it is: it is there when the player
// looks, gone when they are far away, and there once more when they come back, once each time.
void strays_stay() {
    std::size_t strays = 0, seen = 0, away = 0, again = 0, loaded = 0;
    std::string wrong;
    for (const ChunkCoord3D way : {ChunkCoord3D{4, 0, 0}, {-4, 0, 0}, {0, 0, 5}, {0, 0, -5}, {3, 1, -3}, {-3, -1, 3}}) {
        Walk walk(42u);
        world::Inhabitant* one = nullptr;
        for (auto& e : walk.w.E.population.inhabitants)
            if (one == nullptr && e.active && e.kind == InteractiveKind::HostilePredator && e.home_chunk.y == 0)
                one = &e;
        if (one == nullptr) continue;
        ++strays;
        const StableId id = one->id;
        const ChunkCoord3D home = one->home_chunk, there{home.x + way.x, home.y + way.y, home.z + way.z};
        const auto plan = walk.st->ensure_plan(there.x, there.y, there.z);
        const auto mm = [](float m) { return static_cast<std::int64_t>(static_cast<double>(m) * 1000.0); };
        one->pos_mm = {there.x * kChunkExtentMm + mm(plan->hub_lx),
                       there.y * kChunkExtentMm + mm(plan->floor_ly) + one->half_h_mm + 200,
                       there.z * kChunkExtentMm + mm(plan->hub_lz)};
        one->base_mm = one->pos_mm;
        one->hp = 12.5f;
        const auto count = [&](const world::World& w) {
            std::size_t n = 0;
            for (const auto& e : w.E.population.inhabitants)
                n += e.id == id && e.home_chunk == home && e.active && e.hp < 13.0f && e.level >= RealizationTier::R3 &&
                     floor_div(e.pos_mm.x, kChunkExtentMm) == there.x &&
                     floor_div(e.pos_mm.z, kChunkExtentMm) == there.z;
            return n;
        };
        const auto report = [&](const char* when, std::size_t n) {
            if (n != 1u)
                wrong += std::string("\n  ") + when + " (" + std::to_string(way.x) + "," + std::to_string(way.y) + "," +
                         std::to_string(way.z) + "): " + std::to_string(n) + " times";
            return n == 1u ? std::size_t{1} : std::size_t{0};
        };
        walk.go_to(there);
        seen += report("seen", count(walk.w));
        walk.go_to({there.x + 9 * (way.x < 0 ? -1 : 1), there.y, there.z + 9});
        const auto& stored = walk.w.E.population.away;
        const auto it = stored.find(home);
        away += it != stored.end() && std::ranges::find(it->second->strayed, way) != it->second->strayed.end();
        const auto bytes = world::serialize_population(walk.w.E.population);
        walk.go_to(there);
        again += report("again", count(walk.w));

        const Seed128 s = walk.w.Omega.master_seed;
        auto population = world::deserialize_population(bytes);
        CHECK(population.has_value());
        if (!population) continue;
        Walk later(42u);
        later.w = world::World::create(s, *config::resolve_rule_stack("default", s));
        later.w.E.population = std::move(*population);
        later.st->set_attached_world(&later.w);
        later.go_to(there);
        loaded += report("loaded", count(later.w));
    }
    CHECK_MSG(strays == 6u && seen == strays && away == strays && again == strays && loaded == strays,
              "5.19 strays: " + std::to_string(seen) + " seen, " + std::to_string(away) + " away, " +
                  std::to_string(again) + " back again, " + std::to_string(loaded) + " after loading, of " +
                  std::to_string(strays) + wrong);
}

} // namespace

// 5.19 How much of each creature and thing the game keeps at work follows from how far away it is (§11.4 item 3).
void levels_by_distance() {
    bonus_decides();
    full_budget_keeps_the_highest();
    walks_do_not_flicker();
    books_come_out_even();
    nobody_appears_nearby(false);
    nobody_appears_nearby(true);
    crossings_do_not_flicker();
    strays_stay();
}

} // namespace islwe::tests
