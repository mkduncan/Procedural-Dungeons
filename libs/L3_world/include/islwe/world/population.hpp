#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/world/bodies.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <vector>

// Who and what lives, stands and lies in the rooms (§4.2, §11.4 item 3)
namespace islwe::world {

enum class RealizationTier : std::uint8_t {
    R0 = 0, // Latent seed + Theta/Dcal
    R1 = 1, // Statistical basin/hold aggregates
    R2 = 2, // Abstract graph cohorts/caravans
    R3 = 3, // 3D millimetre kinematics
    R4 = 4, // Full physical + GPU + 48 kHz FDN audio
};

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
    template <std::same_as<Fine> A, std::same_as<Fine> B>
    friend constexpr bool operator==(const A& a, const B& b) noexcept {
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

    friend bool operator==(const LooseThingState&, const LooseThingState&) = default;
};

enum class InteractiveKind : std::uint8_t {
    NpcExplorer = 0,
    FaunaCreature = 1,
    PortcullisLever = 2,
    SluiceWheel = 3,
    Minecart = 4,
    CollectibleArtifact = 5,
    CollectibleMap = 6,
    CollectibleOre = 7,
    CollectibleOil = 8,
    Brazier = 9,
    HostilePredator = 10,
    HarvestableFlora = 11,
    HoistLift = 12,
    PressureTrap = 13,
};

// One of them in a room around the player
struct Inhabitant : InhabitantState {
    ChunkCoord3D home_chunk{};
    InteractiveKind kind{InteractiveKind::NpcExplorer};
    std::uint8_t subtype{
        0}; // NPC: 0=Delver,1=Deepfolk,2=Warden | Fauna: 0=Fish,1=Salamander,2=Isopod,3=Cricket,4=Bat,5=Glowworm |
            // Predator: 0=EchoStalker,1=AbyssalLurker
    std::string name;
    std::string speech_or_lore;
    std::int64_t radius_mm{420};
    std::int64_t half_h_mm{850};
    std::int64_t rail_min_mm{0}, rail_max_mm{0};
    Fine max_hp{80.0f};
    std::uint64_t planned{0};                   // Mark of its state as the plan of its room makes it
    std::uint32_t twin{0};                      // Of several in a room with the same id: which one it is, from 1 on
    RealizationTier level{RealizationTier::R0}; // Follows from where the player is (§11.4 item 3)

    [[nodiscard]] InhabitantState& state() noexcept { return *this; }
    [[nodiscard]] const InhabitantState& state() const noexcept { return *this; }
};

enum class PhysicsPropKind : std::uint8_t {
    HangingLantern = 0,
    SupplyCrate = 1,
    SpallBoulder = 2,
};

struct LooseThing {
    ChunkCoord3D home_chunk{};
    PhysicsPropKind kind{PhysicsPropKind::SupplyCrate};
    physics::RigidBodyMm body{};
    bool has_tether{false};
    physics::XpbdDistanceConstraintMm tether{};
    Fine yaw{0.0f};
    Fine pitch_tilt{0.0f};
    Fine roll_tilt{0.0f};
    bool lit{true};
    bool active{true};
    bool jolt_driven{false}; // A piece of rock in a fall. It becomes part of a heap, and is not saved.
    std::uint32_t fracture_cluster_id{0};
    std::uint32_t fracture_shard_index{0};
    std::uint64_t planned{0};
    std::uint32_t twin{0};
    RealizationTier level{RealizationTier::R0};

    [[nodiscard]] LooseThingState state() const noexcept;
    void set_state(const LooseThingState& s) noexcept;
};

// A heap of rock that came down
struct RubbleHeap {
    ChunkCoord3D chunk{};
    Vec3Mm pos_mm{};
    std::int64_t radius_mm{1'350};
    std::int64_t mass_mg{0};

    friend bool operator==(const RubbleHeap&, const RubbleHeap&) = default;
};

// What has changed in a room since its plan made it, each list in the order of the ids. Of several with the same id all
// are here when one has changed, in the order of the plan, so that each finds its own state again.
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
    std::vector<ChunkCoord3D> strayed; // From this room to those in which some of it are. Follows from the bytes.
};

[[nodiscard]] std::shared_ptr<const StoredRoom> store_room(ChunkCoord3D room, const RoomChanges& changes);
[[nodiscard]] Result<RoomChanges> read_room(ChunkCoord3D room, std::span<const std::uint8_t> bytes);

// Every creature and thing has its one place here: in the rooms around the player in full, elsewhere as what differs
// from the plan of its room.
struct Population {
    std::vector<Inhabitant> inhabitants;
    std::vector<LooseThing> things;
    std::map<ChunkCoord3D, std::shared_ptr<const StoredRoom>> away; // By the room that they come from
    std::vector<RubbleHeap> heaps;

    [[nodiscard]] bool nobody_present() const noexcept { return inhabitants.empty() && things.empty(); }
    [[nodiscard]] bool empty() const noexcept { return nobody_present() && away.empty() && heaps.empty(); }
    // The same with everyone away
    [[nodiscard]] Population stored() const;

    // For those of a room that its plan has just made, which stand from these places to the end: how they are now is
    // how the plan makes them,
    void remember_plan(std::size_t first_inhabitant, std::size_t first_thing);
    // and this is what has happened to them since
    void come_back(ChunkCoord3D room, std::size_t first_inhabitant, std::size_t first_thing);
    void send_away(const std::function<bool(ChunkCoord3D)>& leaves);
    // The rooms that are not near, but from which somebody or something came that is
    [[nodiscard]] std::set<ChunkCoord3D> rooms_of_strays(const std::function<bool(ChunkCoord3D)>& near) const;

    // What is saved of both is the same.
    friend bool operator==(const Population& a, const Population& b);
};

// The segment "PPL1" of a save (§16.1.3)
[[nodiscard]] std::vector<std::uint8_t> serialize_population(const Population& p);
[[nodiscard]] Result<Population> deserialize_population(std::span<const std::uint8_t> bytes);
// What the hash of the world takes from it
[[nodiscard]] Blake3Hash hash_population(const Population& p);

} // namespace islwe::world
