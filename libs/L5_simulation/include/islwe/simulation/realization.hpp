#pragma once

#include "islwe/core/types.hpp"
#include "islwe/world/channels.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// ALG-REALIZATION-ASSIGN-v3 (§11.4 item 3): how much of each creature and thing the game keeps at work
namespace islwe::simulation {

inline constexpr std::int64_t kOneQ16 = 65'536;
inline constexpr std::int64_t kLevelBonusQ16 = 8'192; // For the level that it has, and for those below

// A priority falls by 1 in 65.536 m, so a unit of Q16.16 is a millimetre, and the bonus is 8.192 m.
inline constexpr std::int64_t kPriorityAtPlayerQ16 = 2 * kOneQ16;
inline constexpr std::int64_t kR4FromQ16 = kPriorityAtPlayerQ16 - 49'152;
inline constexpr std::int64_t kR3FromQ16 = kPriorityAtPlayerQ16 - 57'344;
inline constexpr std::int64_t kR2FromQ16 = kPriorityAtPlayerQ16 - 98'304;
inline constexpr std::int64_t kR1FromQ16 = 0;

struct RealizationBudgets {
    std::uint32_t r4{1'500};  // Stepped, drawn and heard
    std::uint32_t r3{4'096};  // Drawn, and kept one by one
    std::uint32_t r2{16'384}; // Counted in the herd of their room
};

struct RealizationCandidate {
    ObjectId id{};
    std::int64_t priority_q16{0}; // Without the bonus
    world::RealizationTier now{world::RealizationTier::R0};
    bool forced{false};       // By someone who debugs
    bool may_be_active{true}; // Otherwise R3 at most, unless it is active already
};

// `at_work`: it hunts, or follows a trace
[[nodiscard]] constexpr std::int64_t realization_priority_q16(std::int64_t distance_mm, bool at_work) noexcept {
    return kPriorityAtPlayerQ16 - distance_mm + (at_work ? kOneQ16 : 0);
}

// The new level of each candidate, in their order. Each level takes those that ask for it with enough priority, by
// (forced, priority, id), until its budget is full. The rest ask for the next.
[[nodiscard]] std::vector<world::RealizationTier>
assign_realization_levels(std::span<const RealizationCandidate> candidates, const RealizationBudgets& budgets = {});

// Animals of one species in the rooms around the player: those that are only counted, and those that are one by one
struct AnimalCount {
    std::int64_t in_herd{0};
    std::int64_t one_by_one{0};

    friend bool operator==(const AnimalCount&, const AnimalCount&) = default;
};
struct RealizationMove {
    ChunkCoord3D room{}; // That they come from
    std::uint8_t species{0};
    AnimalCount before{}, after{};
    std::int64_t died{0}; // Of those that were one by one
};

// Books the mass of the moves: from the herd to its animals and back, from the plan of a room to its herd (or back,
// when the room is forgotten), and from the dead to what they leave behind. False: the books do not agree with it.
bool book_realization(world::World& w, std::span<const RealizationMove> moves);

// What the books of the world say, if they know the animals of this room
[[nodiscard]] std::optional<AnimalCount> booked_animals(const world::World& w, ChunkCoord3D room, std::uint8_t species);

} // namespace islwe::simulation
