#include "test_harness.hpp"

#include "air_words.hpp"
#include "infinite_world.hpp"
#include "play_core.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace islwe::tests {

namespace {

using runtime::ChunkArchetype;
using runtime::ChunkPlan;
using runtime::InfiniteWorldStreamer;
using runtime::InteractiveKind;
using world::GasSpecies;
using Grid = world::SpatialGasGrid;

constexpr float kStepS = 0.05f;
constexpr std::int64_t kCellUmol = 1'000'000'000LL;

std::string name_of(ChunkCoord3D c) {
    return "(" + std::to_string(c.x) + "," + std::to_string(c.y) + "," + std::to_string(c.z) + ")";
}

// Somebody in a room, as the game has them
struct Play {
    world::World w;
    std::unique_ptr<InfiniteWorldStreamer> st;
    game::PlayCore p;
    game::PlayStep seen;
    ChunkCoord3D room{};
    std::uint64_t steps{0};

    explicit Play(std::uint64_t s) {
        const Seed128 seed = seed128_from_u64(0x1517E2026ull, s); // As `--seed s` in the game
        w = world::World::create(seed, *config::resolve_rule_stack("default", seed));
        simulation::run_world_genesis(w, 50u);
        st = std::make_unique<InfiniteWorldStreamer>(w, 1u, 0u, 1'024u);
        st->set_attached_world(&w);
    }

    // The first room around the start that is like this
    [[nodiscard]] std::optional<ChunkCoord3D> find(const std::function<bool(const ChunkPlan&)>& like_this) const {
        std::vector<ChunkCoord3D> rooms;
        for (std::int64_t i = 0; i < 98; ++i) {
            const ChunkCoord3D c{i % 7 - 3, -(i / 49), (i / 7) % 7 - 3};
            if (like_this(*st->ensure_plan(c.x, c.y, c.z))) rooms.push_back(c);
        }
        return rooms.empty() ? std::nullopt : std::optional(rooms.front());
    }

    void enter(ChunkCoord3D c) {
        room = c;
        st->sync_chunk_to_world(w, c);
        st->sync_world_edits_from_dcal(w, false);
        st->teleport_to_chunk(c.x, c.y, c.z, p.lx, p.ly, p.lz, true, true);
        step(1);
    }

    // Nobody takes the blow of a hammer, or attacks somebody who stands for a minute to see how the air changes.
    void leave_alone() {
        std::erase_if(w.E.population.inhabitants, [](const auto& e) {
            return e.kind == InteractiveKind::HostilePredator || e.kind == InteractiveKind::FaunaCreature ||
                   e.kind == InteractiveKind::NpcExplorer;
        });
    }

    void creatures() {
        seen = game::step_play_creatures(w, *st, p, false, steps, kStepS);
        ++steps;
    }

    void step(int count, const game::MovementWish& wish = {}) {
        for (int i = 0; i < count; ++i) {
            for (int k = 0; k < 3; ++k)
                game::step_play_fixed_movement(wish, w, *st, p, kStepS / 3.0f);
            creatures();
            game::step_play_rooms(w, *st, p, false, true, true, steps - 1u);
            simulation::step_world_tick(w, kEnvStepTicks20Hz);
        }
    }

    [[nodiscard]] std::string spoken() {
        return game::air_around_in_words(*st, seen.env.air, p.lx, p.ly, p.lz);
    } // By `V`

    [[nodiscard]] std::int64_t permille(int layer, GasSpecies sp) const {
        const auto& grid = w.Hcal.gas_grids.at(room);
        std::int64_t all = 0, of_it = 0;
        for (int z = 0; z < Grid::kDimZ; ++z)
            for (int x = 0; x < Grid::kDimX; ++x) {
                const auto& cell = grid.gas_umol[Grid::cell_index(x, layer, z)];
                for (const std::int64_t n : cell)
                    all += n;
                of_it += cell[static_cast<std::size_t>(sp)];
            }
        return all > 0 ? of_it * 1'000LL / all : 0LL;
    }

    // Puts other air where `in` says so. Only for what happens without a step of the world, whose books know nothing.
    void fill(std::int64_t o2_permille, std::int64_t ch4_permille, const std::function<bool(int, int, int)>& in) {
        auto& grid = w.Hcal.gas_grids.at(room);
        for (int y = 0; y < Grid::kDimY; ++y)
            for (int z = 0; z < Grid::kDimZ; ++z)
                for (int x = 0; x < Grid::kDimX; ++x) {
                    if (!in(x, y, z)) continue;
                    auto& cell = grid.gas_umol[Grid::cell_index(x, y, z)];
                    cell = {};
                    cell[static_cast<std::size_t>(GasSpecies::O2)] = kCellUmol / 1'000LL * o2_permille;
                    cell[static_cast<std::size_t>(GasSpecies::CH4)] = kCellUmol / 1'000LL * ch4_permille;
                    cell[static_cast<std::size_t>(GasSpecies::N2)] =
                        kCellUmol / 1'000LL * (1'000LL - o2_permille - ch4_permille);
                }
    }

    [[nodiscard]] std::optional<Vec3Mm> last_blast() const {
        const auto& events = w.Theta.events;
        const auto it = std::find_if(events.rbegin(), events.rend(),
                                     [](const auto& e) { return e.type == world::WorldEventType::FiredampBlast; });
        return it == events.rend() ? std::nullopt : std::optional(it->location_mm);
    }

    [[nodiscard]] std::size_t blasts() const {
        return static_cast<std::size_t>(std::ranges::count_if(
            w.Theta.events, [](const auto& e) { return e.type == world::WorldEventType::FiredampBlast; }));
    }
};

bool everywhere(int, int, int) {
    return true;
}

double apart_m(Vec3Mm a, Vec3Mm b) {
    return std::hypot(static_cast<double>(a.x - b.x), static_cast<double>(a.y - b.y), static_cast<double>(a.z - b.z)) *
           0.001;
}

// Five airs, and where one ends and the next begins
void words_tell_airs_apart() {
    const auto words = [](std::int64_t o2, std::int64_t ch4, std::int64_t co2) {
        world::HydroChamberNode room{};
        room.gas_umol[1][static_cast<std::size_t>(GasSpecies::O2)] = o2 * 1'000LL;
        room.gas_umol[1][static_cast<std::size_t>(GasSpecies::CH4)] = ch4 * 1'000LL;
        room.gas_umol[1][static_cast<std::size_t>(GasSpecies::CO2)] = co2 * 1'000LL;
        room.gas_umol[1][static_cast<std::size_t>(GasSpecies::N2)] = (1'000LL - o2 - ch4 - co2) * 1'000LL;
        return game::air_in_words(simulation::evaluate_safety_lamp(room, 1u));
    };
    struct Case {
        std::int64_t o2, ch4, co2;
        const char* says;
    };
    for (const Case& c :
         std::array<Case, 14>{{{209, 0, 1, "Good air: twenty point nine percent oxygen."},
                               {165, 9, 1, "Good air: sixteen point five percent"},
                               {164, 0, 20, "Stale air: sixteen point four percent"},
                               {125, 0, 50, "Stale air: twelve point five percent"},
                               {124, 0, 66, "Chokedamp: twelve point four percent oxygen, six point six"},
                               {99, 0, 80, "Chokedamp: nine point nine percent"},
                               {200, 10, 1, "Thin firedamp: one percent methane."},
                               {200, 49, 1, "Thin firedamp: four point nine percent"},
                               {200, 50, 1, "Firedamp: five percent methane. A flame"},
                               {190, 82, 1, "Firedamp: eight point two percent methane. A flame"},
                               {120, 150, 1, "Firedamp: fifteen percent methane. A flame"},
                               {170, 151, 1, "Firedamp: fifteen point one percent methane, too much"},
                               {119, 82, 1, "Chokedamp: eleven point nine percent"},
                               {210, 330, 0, "Firedamp: thirty three percent methane, too much"}}}) {
        const std::string got = words(c.o2, c.ch4, c.co2);
        CHECK_MSG(got.starts_with(c.says), "4.73: O2 " + std::to_string(c.o2) + " CH4 " + std::to_string(c.ch4) +
                                               " in a thousand: \"" + got + "\", and not \"" + c.says + "\"");
    }
    CHECK(words(99, 0, 80).ends_with("and you suffocate.") && !words(101, 0, 80).ends_with("and you suffocate."));
    std::set<std::string> kinds;
    for (const auto& text :
         {words(209, 0, 1), words(150, 0, 20), words(110, 0, 60), words(200, 18, 1), words(190, 82, 1)})
        kinds.insert(text.substr(0, text.find(':')));
    CHECK_MSG(kinds.size() == 5u, "4.73: five airs have " + std::to_string(kinds.size()) + " names");
}

struct Tally {
    std::size_t rooms{0}, without{0}, low{0}, lit{0}, caught{0};
};

// Somebody enters a room with firedamp, asks what is in the air, and throws a flare at the roof.
void flare_at_the_roof(std::uint64_t s, int wait_steps, Tally& n) {
    Play g(s);
    const auto room = g.find([](const ChunkPlan& p) { return p.gas_hazard; });
    if (!room) {
        ++n.without;
        return;
    }
    g.enter(*room);
    const std::string who = "4.73 seed " + std::to_string(s) + " room " + name_of(*room) + ": ";
    g.step(40);
    const auto plan = g.st->ensure_plan(room->x, room->y, room->z);
    const float roof_y = plan->floor_ly + 4.2f;
    const auto body = [&] {
        const auto& at = g.st->authoritative_character_body().pos;
        return Vec3Mm{at.x_mm, at.y_mm, at.z_mm};
    };
    if (g.st->eval_world_sdf_global_mm(
            {body().x, room->y * kChunkExtentMm + std::llround(static_cast<double>(roof_y) * 1'000.0), body().z}) <
        0.3f) {
        ++n.low;
        return;
    }
    ++n.rooms;
    std::string over_time;
    for (int i = 0; i < wait_steps; i += 200) {
        over_time += " " + std::to_string(g.permille(0, GasSpecies::CH4)) + "/" +
                     std::to_string(g.permille(1, GasSpecies::CH4)) + "/" +
                     std::to_string(g.permille(2, GasSpecies::CH4));
        g.leave_alone();
        g.step(200);
    }
    if (wait_steps > 0) std::cout << "[INFO] " << who << "methane in a thousand, every 10 s:" << over_time << "\n";
    const std::string standing = g.spoken();
    CHECK_MSG(standing.find("nder the roof, firedamp: ") != std::string::npos && standing.ends_with("sets it off."),
              who + "standing: " + standing);
    const std::int64_t before = g.permille(2, GasSpecies::CH4);
    const float hp = g.p.fps_ctrl.health_hp;
    const Vec3Mm stood = body();
    g.st->throw_flare_or_stone(g.p.lx, g.p.ly, g.p.lz, 0.0f, 1.0f, 0.05f, true);
    bool heard = false;
    for (int i = 0; i < 40 && !heard; ++i) {
        g.step(1);
        heard = g.seen.events.firedamp_deflagration;
    }
    const std::int64_t after = g.permille(2, GasSpecies::CH4);
    const auto blast = g.last_blast();
    const double away = blast ? apart_m(*blast, stood) : -1.0;
    std::cout << "[INFO] " << who << standing << " | flare: " << away << " m away, harm " << hp - g.p.fps_ctrl.health_hp
              << ", methane under the roof " << before << " to " << after << " in a thousand\n";
    CHECK_MSG(heard && blast && after * 4 <= before, who + "the flare at the roof lit nothing");
    if (!heard) return;
    ++n.lit;
    if (g.p.fps_ctrl.health_hp < hp) ++n.caught;
    CHECK_MSG(g.p.fps_ctrl.health_hp < hp || away > 9.0, who + "no harm");
}

// Air that explodes only in one corner of a layer: a flame there lights that corner, a flame elsewhere nothing.
void a_pocket_burns_alone() {
    Play g(1u);
    g.enter({0, 0, 0});
    const auto pocket = [](int x, int y, int z) { return y == 2 && x >= 2 && x <= 4 && z >= 2 && z <= 4; };
    g.fill(209, 0, everywhere);
    g.fill(190, 90, pocket);
    const auto plan = g.st->ensure_plan(0, 0, 0);
    const std::size_t none = g.blasts();
    const auto flare_in_cell = [&](int x, int z) {
        g.st->throw_flare_or_stone((static_cast<float>(x) + 0.5f) * 2.048f, plan->floor_ly + 5.0f,
                                   (static_cast<float>(z) + 0.5f) * 2.048f, 0.0f, 1.0f, 0.0f, true);
        g.creatures();
    };
    flare_in_cell(10, 10);
    CHECK_MSG(g.blasts() == none, "4.73: a flare in good air lit firedamp nine cells away");
    flare_in_cell(3, 3);
    CHECK_MSG(g.blasts() == none + 1u, "4.73: a flare in a pocket of firedamp lit nothing");
    const auto& grid = g.w.Hcal.gas_grids.at({0, 0, 0});
    std::size_t burnt = 0u, touched = 0u;
    for (int y = 0; y < Grid::kDimY; ++y)
        for (int z = 0; z < Grid::kDimZ; ++z)
            for (int x = 0; x < Grid::kDimX; ++x) {
                const auto& cell = grid.gas_umol[Grid::cell_index(x, y, z)];
                if (pocket(x, y, z))
                    burnt += cell[static_cast<std::size_t>(GasSpecies::CH4)] == 0LL ? 1u : 0u;
                else
                    touched += cell[static_cast<std::size_t>(GasSpecies::H2O_vapor)] > kCellUmol / 20LL ? 1u : 0u;
            }
    CHECK_MSG(burnt == 9u && touched == 0u, "4.73: " + std::to_string(burnt) + " of 9 cells of the pocket burnt, and " +
                                                std::to_string(touched) + " others");
    CHECK_MSG(!g.w.Rho.fires.back().active, "4.73: the flame that met firedamp burns on after its blast");
    // Both flares burn in this layer. Firedamp in it that neither touches stays, though the mean of the layer explodes.
    g.fill(190, 120, [](int x, int y, int z) { return y == 2 && x >= 8 && z < 8; });
    g.fill(190, 120, [](int x, int y, int z) { return y == 2 && x < 8 && z >= 8; });
    for (int i = 0; i < 4; ++i)
        (void)simulation::step_fire_and_deflagration(g.w, 50);
    CHECK_MSG(g.permille(2, GasSpecies::CH4) >= 50 && g.blasts() == none + 1u,
              "4.73: a flare lit firedamp in its layer that it did not touch");
}

// The spark of a hammer on rock, the player's lamp with and without its gauze, and the open fire of a brazier
void sparks_and_braziers(std::uint64_t first_seed) {
    Play g(first_seed);
    const auto still = g.find([](const ChunkPlan& p) {
        return p.archetype == ChunkArchetype::NaturalCavern && !p.has_water &&
               std::ranges::none_of(p.lights, [](const auto& l) { return l.flame(); });
    });
    CHECK_MSG(still.has_value(), "4.73: no dry room without a fire");
    if (!still) return;
    g.enter(*still);
    const std::size_t none = g.blasts();
    const auto strike_the_floor = [&] {
        g.leave_alone();
        const auto hit = g.st->strike_survey_hammer(g.p.lx, g.p.ly, g.p.lz, 0.0f, -1.0f, 0.0f, false, g.p.fps_ctrl);
        CHECK(hit.hit_rock);
        g.creatures();
    };
    g.fill(209, 0, everywhere);
    strike_the_floor();
    CHECK_MSG(g.blasts() == none, "4.73: a hammer on rock lit good air");
    g.fill(190, 90, everywhere);
    const float hp = g.p.fps_ctrl.health_hp;
    strike_the_floor();
    const auto blast = g.last_blast();
    const auto& feet = g.st->authoritative_character_body().pos;
    CHECK_MSG(g.blasts() == none + 1u && g.seen.events.firedamp_deflagration && g.p.fps_ctrl.health_hp < hp - 10.0f &&
                  blast && apart_m(*blast, {feet.x_mm, feet.y_mm, feet.z_mm}) < 1.0,
              "4.73: the spark of a hammer in firedamp: " + std::to_string(g.blasts() - none) + " explosions, harm " +
                  std::to_string(hp - g.p.fps_ctrl.health_hp));
    g.fill(190, 90, everywhere);
    g.p.fps_ctrl.lantern_lit = true;
    g.creatures();
    CHECK_MSG(g.blasts() == none + 1u, "4.73: the safety lamp lit firedamp through its gauze");
    g.p.fps_ctrl.safety_lamp_intact = false;
    g.creatures();
    CHECK_MSG(g.blasts() == none + 2u, "4.73: a lamp without its gauze in firedamp lit nothing");

    std::size_t halls = 0u;
    for (std::uint64_t s = first_seed; s < first_seed + 6u; ++s) {
        Play h(s);
        const auto found = h.find([](const ChunkPlan& p) {
            return p.archetype == ChunkArchetype::AncientDungeon &&
                   std::ranges::any_of(p.lights, [](const auto& l) { return l.flame(); });
        });
        if (!found) continue;
        const ChunkCoord3D hall = *found;
        ++halls;
        if (halls == 1u) { // While the player has gone to the room next door
            Play beside(s);
            beside.enter(hall);
            beside.enter({hall.x + 1, hall.y, hall.z});
            beside.room = hall;
            const bool has_cells = beside.w.Hcal.gas_grids.contains(hall);
            CHECK_MSG(has_cells, "4.73: the air of the hall next door is not known cell by cell");
            const std::size_t none_yet = beside.blasts();
            if (has_cells) beside.fill(190, 90, everywhere);
            for (int i = 0; i < 25; ++i)
                beside.creatures();
            CHECK_MSG(beside.blasts() == none_yet + 1u, "4.73 seed " + std::to_string(s) +
                                                            ": a brazier in firedamp next door made " +
                                                            std::to_string(beside.blasts() - none_yet) + " explosions");
        }
        h.enter(hall);
        const std::size_t quiet = h.blasts();
        for (int i = 0; i < 25; ++i)
            h.creatures();
        CHECK_MSG(h.blasts() == quiet, "4.73: a brazier lit the air it always burns in");
        h.fill(190, 90, everywhere);
        for (int i = 0; i < 25; ++i)
            h.creatures();
        CHECK_MSG(h.blasts() == quiet + 1u, "4.73 seed " + std::to_string(s) + ": a brazier in firedamp made " +
                                                std::to_string(h.blasts() - quiet) + " explosions");
    }
    CHECK_MSG(halls > 0u, "4.73: no hall with a brazier");
}

} // namespace

// 4.73 One sampler says what the air is at a place, and the lamp, the voice, a flare, a brazier and the spark of a
// hammer all ask it: what `V` calls firedamp explodes when a flame reaches it, in the room of the player too, hurts
// who stands near, and is gone then (§9.1, §9.2).
void air_and_flame(std::uint64_t first_seed, std::uint64_t last_seed, bool whole) {
    words_tell_airs_apart();
    a_pocket_burns_alone();
    sparks_and_braziers(first_seed);
    Tally n;
    for (std::uint64_t s = first_seed; s <= last_seed; ++s)
        flare_at_the_roof(s, (whole && s < first_seed + 3u) ? 1'200 : 0, n);
    const std::string text = "4.73 " + std::to_string(n.rooms) + " rooms with firedamp (" + std::to_string(n.low) +
                             " more were too low, and " + std::to_string(n.without) +
                             " worlds have none near the start): a flare at the roof lit " + std::to_string(n.lit) +
                             " and caught " + std::to_string(n.caught) + " who threw it";
    std::cout << "[INFO] " << text << "\n";
    CHECK_MSG((whole || n.rooms > 0u) && n.lit == n.rooms && (n.rooms == 0u || n.caught > 0u), text);
}

} // namespace islwe::tests
