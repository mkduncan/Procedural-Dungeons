#pragma once

#include "infinite_world.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <vector>

namespace islwe::runtime {

// What a step of the game needs besides the authoritative state of the world to go on as if the game had never been
// left (§16.1.3 item 7): the player down to the last bit, what is in the air or on its way, what creatures heard, the
// ground that they know, and what the world had worked out about the rooms around the player.
struct PlayMoment {
    WorldKey world_key{}; // Not saved: ids of rooms follow from it.

    FpsControllerState player{};
    float lx{0.0f}, ly{0.0f}, lz{0.0f}; // The eyes, in the room `origin`
    float yaw{0.0f}, pitch{0.0f};
    ChunkCoord3D origin{};
    std::array<bool, 4> held{}; // Crouching, crawling, running and climbing that stay on without a key
    physics::CharacterBody body{};
    Vec3Mm body_feet_mm{}; // Where the body was when it was last taken from the eyes
    bool body_taken{false};

    std::uint64_t step{0}; // Number of the step, by which creatures take turns to listen
    std::array<simulation::SoundBandsDb, 4> recent_sounds{};
    std::array<bool, 4> recent_web_steps{};

    // Where creatures and things are there (0), wait for their turn to come (1), or are asked for (n > 1) and come in
    // n - 1 steps
    std::map<ChunkCoord3D, std::uint8_t> rooms;

    std::vector<ThrownProjectile> thrown;
    std::uint32_t next_thing_id{1};
    static constexpr std::uint32_t kMostFallSteps = 2'400; // Two minutes. A fall lasts for seconds.
    struct Fall { // Rock that comes down. What it does follows from where it broke off, which the Checkpoint holds.
        StableId collapse_id{};
        std::uint32_t steps{0};           // Since it broke off
        std::uint32_t first_thing_id{0};  // Of its pieces
        std::vector<std::uint8_t> levels; // Of its pieces that are here
        bool hit_player{false};           // It does so once at most.
    };
    std::vector<Fall> falls;                                  // In the order in which they broke off
    std::map<ChunkCoord3D, std::int64_t> gates_moving;        // As in the streamer, like all that follow
    std::map<ChunkCoord3D, std::vector<std::uint8_t>> levels; // Of creatures, then things, where one is R3 or more
    std::map<ChunkCoord3D, std::uint8_t> gate_locks;
    std::map<ChunkCoord3D, std::uint32_t> excavations;
    std::map<ChunkCoord3D, float> water_m, water_goal_m, water_drawn_m; // By sluice wheels
    std::set<ChunkCoord3D> dripstones_joined;
    std::map<ChunkCoord3D, SoundRoom> sound_rooms; // An edit_epoch of 0: up to date, of 1: to be measured again

    struct Ground {
        std::shared_ptr<const navigation::WalkTile> tile;
        std::array<float, 27> water_rise_m{};
        std::vector<AabbMm> changed_mm;
        bool water_changed{false};
    };
    std::vector<Ground> ground; // In the order of their rooms
    std::set<ChunkCoord3D> ground_wanted;
    struct Drawing { // A tile that was being drawn
        ChunkCoord3D chunk{};
        std::uint8_t lane{0};
        std::uint32_t due_in{0}; // Steps
        std::array<float, 27> water_rise_m{};
        std::vector<AabbMm> changed_mm;
    };
    std::vector<Drawing> drawing;

    // Rooms that wait to join the world, and the room from which the player came to them
    struct Joining {
        ChunkCoord3D chunk{};
        std::uint32_t due_in{0};
    };
    std::vector<Joining> joining;
    std::vector<std::pair<ChunkCoord3D, std::uint8_t>> tiers;
    ChunkCoord3D joined_around{};

    world::TopologyChannel passages;
    world::ImplicitFieldsChannel fields;
    world::AcousticsChannel acoustics;
};

[[nodiscard]] std::vector<std::uint8_t> serialize_moment(const PlayMoment& m);
[[nodiscard]] Result<PlayMoment> deserialize_moment(const WorldKey& world_key, std::span<const std::uint8_t> bytes);

} // namespace islwe::runtime
