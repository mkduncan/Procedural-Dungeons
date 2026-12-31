#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/world/bodies.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <vector>

// Who and what lives, stands and lies in the rooms (§4.2, §11.4 item 3)
namespace islwe::world {

// A measure in whole steps of 2^-40. Every float from 2^-17 to 2^22 is such a number of steps exactly, so what is saved
// goes on with the same bits.
struct Fine {
    std::int64_t steps{0};

    constexpr Fine() noexcept = default;
    Fine(float v) noexcept; // NOLINT(google-explicit-constructor): takes the place of a float
    operator float() const noexcept { return static_cast<float>(static_cast<double>(steps) * 0x1p-40); } // NOLINT

    Fine& operator+=(float v) noexcept { return *this = Fine(static_cast<float>(*this) + v); }
    Fine& operator-=(float v) noexcept { return *this = Fine(static_cast<float>(*this) - v); }
    Fine& operator*=(float v) noexcept { return *this = Fine(static_cast<float>(*this) * v); }
    // Only for two of these: what is compared with a float is compared as a float.
    template <std::same_as<Fine> F> friend constexpr bool operator==(const Fine& a, const F& b) noexcept {
        return a.steps == b.steps;
    }
};

// What can change about an explorer, an animal, or a thing that stands in a room to be used. The rest is as the plan of
// its room makes it.
struct InhabitantState {
    StableId id{};
    Vec3Mm pos_mm{};
    Vec3Mm base_mm{}; // Where it lives
    Fine vx{0.0f}, vy{0.0f}, vz{0.0f};
    Fine yaw{0.0f};
    Fine hp{80.0f};
    Fine windup_s{0.0f};
    Fine attack_cooldown_s{0.0f};
    Fine vocal_cooldown_s{2.5f};
    Fine walk_cycle_phase{0.0f};
    Fine alert_hold_s{0.0f};
    Fine idle_pause_s{0.0f};
    Fine nav_repath_timer_s{0.0f};
    Vec3Mm last_target_mm{};
    std::uint8_t patrol_idx{0};
    std::size_t nav_wp_idx{0};
    std::vector<Vec3Mm> nav_waypoints_mm;
    bool nav_on_tiles{false};   // The way leads over walkable tiles (§12.3.1); otherwise the local search found it.
    Fine nav_off_tiles_s{0.0f}; // So long it keeps to the local search, because it got no farther over the tiles
    std::uint8_t nav_stuck{0};  // Two more each time that it got no farther, one less each time that it did
    Fine nav_follow_s{0.0f};    // So long it has walked since it stood at nav_from_mm
    Vec3Mm nav_from_mm{};
    Vec3Mm nav_goal_mm{};       // Where the feet are to go
    Vec3Mm last_seen_feet_mm{}; // last_target_mm with the height at which the feet of the player were
    bool active{true};          // Not dead, and not taken
    bool toggled{false};        // Lever/gate open, sluice open, brazier lit
    bool alerted_sight{false};
    bool alerted_sound{false};
    Fine scent_hold_s{0.0f}; // An echo stalker follows a smell for so long,
    Vec3Mm scent_goal_mm{};  // to here
    physics::CombatSwingState combat_swing{physics::CombatPhase::Idle, WorldTime{0}, 66'000, 16'800, 103'200};
    bool hit_delivered_this_arc{false};
    bool changed{false}; // Since the plan of its room made it, as far as is known

    friend bool operator==(const InhabitantState&, const InhabitantState&) = default;
};

// What can change about a lantern, a crate or a boulder
struct LooseThingState {
    std::uint32_t id{0};
    Vec3Mm pos_mm{};
    Vec3Mm prev_pos_mm{};
    Vec3Mm vel_mm_s{};
    physics::QuatQ16 orient_q16{};
    Vec3Mm ang_vel_mrad_s{};
    Fine yaw{0.0f};
    Fine pitch_tilt{0.0f};
    Fine roll_tilt{0.0f};
    std::int64_t tension_mN{0};
    bool lit{true};
    bool active{true}; // Not broken
    bool grounded{false};
    bool sleeping{false};
    bool changed{false}; // Since the plan of its room made it, as far as is known

    friend bool operator==(const LooseThingState&, const LooseThingState&) = default;
};

// A heap of rock that came down
struct RubbleHeap {
    ChunkCoord3D chunk{};
    Vec3Mm pos_mm{};
    std::int64_t radius_mm{1'350};
    std::int64_t mass_mg{0};

    friend bool operator==(const RubbleHeap&, const RubbleHeap&) = default;
};

// What has changed in a room since its plan made it, each list in the order of the ids
struct RoomChanges {
    std::vector<InhabitantState> inhabitants;
    std::vector<LooseThingState> things;

    friend bool operator==(const RoomChanges&, const RoomChanges&) = default;
};

// The same as a save holds it. A room that the player has left stays as it is, so every copy of a world shares it, and
// neither the hash of the world nor a save has to go through it again.
struct StoredRoom {
    std::vector<std::uint8_t> bytes;
    Blake3Hash digest{};
};

[[nodiscard]] std::shared_ptr<const StoredRoom> store_room(ChunkCoord3D room, const RoomChanges& changes);
[[nodiscard]] Result<RoomChanges> read_room(ChunkCoord3D room, std::span<const std::uint8_t> bytes);

struct Population {
    std::map<ChunkCoord3D, std::shared_ptr<const StoredRoom>> away; // By the room that they come from
    std::vector<RubbleHeap> heaps;

    [[nodiscard]] bool empty() const noexcept { return away.empty() && heaps.empty(); }
    friend bool operator==(const Population& a, const Population& b);
};

// The segment "PPL1" of a save (§16.1.3)
[[nodiscard]] std::vector<std::uint8_t> serialize_population(const Population& p);
[[nodiscard]] Result<Population> deserialize_population(std::span<const std::uint8_t> bytes);
// What the hash of the world takes from it
[[nodiscard]] Blake3Hash hash_population(const Population& p);

} // namespace islwe::world
