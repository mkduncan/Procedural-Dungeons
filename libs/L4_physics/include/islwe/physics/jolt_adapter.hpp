#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/geometry/manifold_adapter.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace islwe::physics {

// Verbatim §9.3.2 Physics-to-Semantic Commit Boundary
enum class SemanticEventKind : std::uint16_t {
    ImpactDamage = 1,
    EntityDeath = 2,
    ItemTransfer = 3,
    TriggerActivated = 4,
    StructuralFailure = 5,
    RouteClosure = 6,
    FluidZoneCrossing = 7,
    DebrisTalusBake = 8,
};

struct PhysicsSemanticCommit {
    WorldTime tick{};      // Authoritative 120 kHz WorldTime at barrier commit
    std::uint8_t phase{0}; // Part 4 SimulationPhase ordinal
    std::uint8_t reserved{0};
    SemanticEventKind kind{SemanticEventKind::ImpactDamage};
    std::uint32_t reserved2{0};
    ObjectId a{};                   // Primary participating object/body StableId
    ObjectId b{};                   // Secondary object or terrain/zone StableId
    WorldPosition contact{};        // Quantized integer-mm contact locus (MacroCoord + cell + local_mm)
    std::int64_t impulse_mNs{0};    // Quantized normal impulse in millinewton-seconds (mN*s)
    std::int32_t magnitude_q16{0};  // Kind-specific quantized scalar (damage hp_q16, volume_mL, etc.)
    std::uint64_t local_ordinal{0}; // Monotonic per-substep disambiguator assigned pre-sort
};

// §9.3.2 quantization & hysteresis thresholds
inline constexpr std::int64_t kImpactDamageImpulseMinMNs = 18'000;
inline constexpr std::int64_t kImpactDamageHysteresisMNs = 2'000;
inline constexpr std::int64_t kTalusSettleEnergyMaxMJ = 50;
inline constexpr std::int64_t kTalusSettleTicksMin = 60'000; // 0.5 s at 120 kHz

// §9.3.2 canonical lexicographic sort key:
// (tick ASC, phase ASC, kind ASC, min(a, b) ASC, max(a, b) ASC,
//  contact.macro_xyz ASC, contact.local_mm_xyz ASC, local_ordinal ASC)
void sort_physics_semantic_commits(std::vector<PhysicsSemanticCommit>& commits);

// Returns vendored Ring-1 JoltPhysics version {major, minor, patch} (5.7.0; §1.4 #4).
[[nodiscard]] std::array<int, 3> jolt_library_version() noexcept;

struct JoltShardDesc {
    ObjectId object_id{};
    geometry::ManifoldMesh mesh;       // Watertight shard mesh in world-local integer mm
    std::int32_t density_kg_m3{2'500}; // Rock density for mass computation (min 100 kg/m^3)
    Vec3Mm initial_vel_mm_s{};
    float friction{0.65f};
    float restitution{0.10f};
};

struct JoltShardState {
    ObjectId object_id{};
    Vec3Mm pos_mm{};
    Vec3Mm vel_mm_s{};
    std::int64_t mass_g{0};
    std::int64_t volume_mm3{0};
    std::int64_t kinetic_energy_mJ{0};
    bool sleeping{false};
};

// Isolated Ring-1 JoltPhysics deterministic debris & fracture-shard simulation world (§1.4 #4, §9.3).
// All coordinates cross the public API in exact integer millimetres and quantized PhysicsSemanticCommit records.
class JoltDebrisWorld {
public:
    JoltDebrisWorld();
    ~JoltDebrisWorld();
    JoltDebrisWorld(const JoltDebrisWorld&) = delete;
    JoltDebrisWorld& operator=(const JoltDebrisWorld&) = delete;
    JoltDebrisWorld(JoltDebrisWorld&&) noexcept;
    JoltDebrisWorld& operator=(JoltDebrisWorld&&) noexcept;

    // Adds an immovable static axis-aligned collider box [aabb_mm.min, aabb_mm.max] in world-local mm.
    void add_static_box_mm(ObjectId terrain_id, AabbMm aabb_mm);

    // Adds a dynamic convex-hull (falling back to oriented box) shard from a watertight ManifoldMesh.
    // Returns shard handle index (>= 0) or -1 if geometry is degenerate.
    [[nodiscard]] std::int32_t add_dynamic_shard(const JoltShardDesc& desc);

    // Applies an impulsive blast vector (mN*s) radially from origin_mm within radius_mm.
    void apply_blast_impulse_mm(Vec3Mm origin_mm, std::int64_t radius_mm, std::int64_t peak_impulse_mNs);

    // Applies an exact linear impulse (mN*s) to the dynamic shard matching object_id.
    // Returns true if the matching dynamic shard was found.
    bool apply_linear_impulse_mNs(ObjectId object_id, Vec3Mm impulse_mNs);

    // Advances deterministic fixed-step Jolt simulation by dt_ticks (120 kHz), collecting quantized
    // PhysicsSemanticCommit records (sorted per §9.3.2) and tracking < 50 mJ settle hysteresis (60,000 ticks).
    void step(WorldTime now_tick, std::uint8_t sim_phase, std::int32_t dt_ticks,
              std::vector<PhysicsSemanticCommit>& out_commits);

    [[nodiscard]] std::vector<JoltShardState> snapshot_shards() const;
    [[nodiscard]] std::int64_t peak_kinetic_energy_mJ() const noexcept;
    [[nodiscard]] std::int64_t settled_ticks() const noexcept;
    [[nodiscard]] bool ready_for_talus_bake() const noexcept;
    [[nodiscard]] std::size_t dynamic_shard_count() const noexcept;

    // Deterministic BLAKE3-256 digest of all dynamic shard quantized poses, velocities, and energies.
    [[nodiscard]] Blake3Hash compute_state_hash() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace islwe::physics
