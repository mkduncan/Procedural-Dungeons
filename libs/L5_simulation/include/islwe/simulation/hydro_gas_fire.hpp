#pragma once

#include "islwe/core/job_system.hpp"
#include "islwe/core/types.hpp"
#include "islwe/physics/jolt_adapter.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace islwe::simulation {

enum class SafetyLampFlameState : std::uint8_t {
    Normal = 0,
    DimRed = 1,
    CyanHalo = 2,
    GauzeBlueFlameHiss = 3,
    Extinguished = 4,
};

struct SafetyLampReading {
    std::int32_t o2_permille{209}; // e.g., 209 == 20.9%
    std::int32_t ch4_permille{0};  // e.g., 25 == 2.5%
    std::int32_t co2_permille{8};
    std::int32_t methane_halo_q16{0}; // Pale-blue aureole cap when CH4 in [1.0%, 4.9%]; 65536 when >= 5.0%
    bool flame_dim_red{false};        // True when O2 < 16.5%
    bool flame_extinguished{false};   // True when O2 < 12.5%
    bool explosive_envelope{false};   // True when CH4 in [5.0%, 15.0%] and O2 >= 12.0%
    bool gauze_blue_flame{false};     // True when O2 >= 12.5% and CH4 >= 5.0% (§9.2)
    bool audible_hiss{false};         // True when O2 >= 12.5% and CH4 >= 5.0% (§9.2)
    SafetyLampFlameState flame_state{SafetyLampFlameState::Normal};
};

struct BlastImpulseEvent {
    Vec3Mm origin_mm{};
    std::int64_t radius_mm{16'000};
    std::int64_t peak_impulse_mNs{250'000};
    ChunkCoord3D chunk{};
};

struct FireStepReport {
    std::uint32_t fires_burned{0};
    std::uint32_t fires_extinguished_low_o2{0};
    std::uint32_t firedamp_deflagrations{0};
    std::vector<BlastImpulseEvent> blast_impulses;
};

// FluxReceipt subtype identifiers for §8.2 AMD, glacial freeze-thaw, & §9.2 thermal energy coupling
inline constexpr std::uint32_t kMassSubtypeDissolvedAmd = 1u;
inline constexpr std::uint32_t kMassSubtypeGlacialIce = 2u;
inline constexpr std::uint32_t kEnergySubtypeAmdExotherm = 1u;
inline constexpr std::uint32_t kEnergySubtypeLatentFusion = 2u;
inline constexpr std::uint32_t kEnergySubtypeThermal = 3u;

// Total conserved liquid water across all HydroGraph chambers + active FlashFloodGrids (exact mL)
[[nodiscard]] std::int64_t total_hydro_water_mL(const world::World& w) noexcept;
// Total conserved dissolved/suspended AMD contaminant mass across all HydroGraph chambers (exact mg)
[[nodiscard]] std::int64_t total_hydro_dissolved_mass_mg(const world::World& w) noexcept;
// Total conserved water + glacial/cave ice mass across all HydroGraph chambers + FlashFloodGrids (exact mg; 1 mL =
// 1,000 mg)
[[nodiscard]] std::int64_t total_hydro_water_and_ice_mass_mg(const world::World& w) noexcept;
[[nodiscard]] StableId hydro_chamber_flux_owner(const world::World& w, std::uint32_t ci) noexcept;
// The account of one chunk in the ConservationGate. The products are added: joined with XOR, chunks that mirror each
// other, such as (-1, 0, 1) and (1, 0, -1), would share one account, because -x and x differ in nearly every bit.
[[nodiscard]] constexpr StableId chunk_flux_owner(std::uint64_t kind, ChunkCoord3D cc) noexcept {
    return StableId{kind, static_cast<std::uint64_t>(cc.x) * 0x9E3779B97F4A7C15ull +
                              static_cast<std::uint64_t>(cc.y) * 0xBF58476D1CE4E5B9ull +
                              static_cast<std::uint64_t>(cc.z) * 0x94D049BB133111EBull};
}
[[nodiscard]] StableId surge_grid_flux_owner(ChunkCoord3D cc) noexcept;
[[nodiscard]] StableId gas_grid_flux_owner(ChunkCoord3D cc) noexcept;
[[nodiscard]] StableId chamber_wall_flux_owner(const world::World& w, std::uint32_t ci) noexcept;
[[nodiscard]] std::int64_t chamber_gas_heat_capacity_mJ_per_mK(const world::HydroChamberNode& c) noexcept;
[[nodiscard]] std::int64_t chamber_wall_heat_capacity_mJ_per_mK(const world::HydroChamberNode& c) noexcept;
[[nodiscard]] std::int64_t total_hydro_thermal_energy_mJ(const world::World& w) noexcept;

// Each step of this file writes its receipts into `book`, whose accounts are those of the world. The other form writes
// them to `out_flux`, or commits them when nobody asks for them.

// Conserved HydroGraph transfer step + Boyle's-law sealed air-bell pressure (§8.1, 120 kHz ticks)
void step_hydrology(world::World& w, std::int32_t dt_ticks, std::vector<tx::FluxReceipt>* out_flux = nullptr);
void step_hydrology(world::World& w, std::int32_t dt_ticks, tx::FluxBook& book);

// Injects conserved water volume from chamber into chunk-local 32x32 FlashFloodGrid (§8.1)
bool inject_flash_flood_surge(world::World& w, std::uint32_t donor_chamber_idx, ChunkCoord3D chunk, int cell_x,
                              int cell_z, std::int64_t volume_mL, std::uint32_t target_sump_idx,
                              tx::FluxBook* out_flux = nullptr);

// Appends an AquiferFlood event to Theta and injects a conserved FlashFloodGrid surge when chunk is R4 (§8.1, AP4-A1)
bool trigger_aquifer_flood(world::World& w, std::uint32_t donor_chamber_idx, ChunkCoord3D target_chunk,
                           std::int64_t volume_mL, std::uint32_t target_sump_idx);

// Registers an adjacent chunk's 32x32 FlashFloodGrid for seamless conserved cross-chunk spillover (§8.1)
world::FlashFloodGrid& enable_coupled_surge_grid(world::World& w, ChunkCoord3D chunk, std::uint32_t target_sump_idx);

// Computes deterministic hydrodynamic surge drag force in milliNewtons (§8.1):
// F_drag = 0.5 * rho_w * C_d * A_perp * ||v_w - v_e|| * (v_w - v_e)
[[nodiscard]] Vec3Mm compute_surge_drag_force_mN(const world::FlashFloodGrid& grid, int cell_x, int cell_z,
                                                 Vec3Mm entity_vel_mm_s,
                                                 std::int32_t cross_section_cm2 = 5000) noexcept;

// Exact FlashFloodGrid cell geometry helpers (1.024 m x 1.024 m = 1,048,576 mm^2, §8.1).
// surge_volume_mL_to_h_um(surge_depth_mm_to_mL(d)) == d * 1,000 identically for all d >= 0.
inline constexpr std::int64_t kSurgeCellAreaMm2 = 1'048'576LL;

[[nodiscard]] constexpr std::int64_t surge_depth_mm_to_mL(std::int64_t depth_mm) noexcept {
    if (depth_mm <= 0) return 0LL;
    const WideInt128 num =
        wide_add(wide_mul_u64(static_cast<std::uint64_t>(depth_mm), static_cast<std::uint64_t>(kSurgeCellAreaMm2)),
                 wide_from_u64(500ull));
    const WideInt128 q = wide_div_u(num, wide_from_u64(1'000ull));
    return (q.hi != 0ull || q.lo > static_cast<std::uint64_t>(0x7FFFFFFFFFFFFFFFLL)) ? 0x7FFFFFFFFFFFFFFFLL
                                                                                     : static_cast<std::int64_t>(q.lo);
}

[[nodiscard]] constexpr std::int64_t surge_volume_mL_to_h_um(std::int64_t water_mL) noexcept {
    if (water_mL <= 0) return 0LL;
    const WideInt128 num =
        wide_add(wide_mul_u64(static_cast<std::uint64_t>(water_mL), 15'625ull), wide_from_u64(8'192ull));
    const WideInt128 q = wide_shr_u(num, 14u);
    return (q.hi != 0ull || q.lo > static_cast<std::uint64_t>(0x7FFFFFFFFFFFFFFFLL)) ? 0x7FFFFFFFFFFFFFFFLL
                                                                                     : static_cast<std::int64_t>(q.lo);
}

// Steps coupled multi-chunk 2.5D well-balanced Audusse/HLL shallow-water surge grids conservatively into sump nodes
void step_flash_flood_grids(world::World& w, std::int32_t dt_ticks, JobSystem* jobs = nullptr,
                            std::vector<tx::FluxReceipt>* out_flux = nullptr);
void step_flash_flood_grids(world::World& w, std::int32_t dt_ticks, JobSystem* jobs, tx::FluxBook& book);

// Applies quadratic hydrodynamic drag from active FlashFloodGrids to submerged Jolt debris shards (§8.1).
// Returns the number of shards that received a non-zero drag impulse.
std::uint32_t apply_surge_drag_to_jolt_bodies(const world::World& w, physics::JoltDebrisWorld& debris,
                                              std::int32_t dt_ticks);

// Registers and initializes a 16x3x16 chunk-local spatial 3D gas advection-diffusion grid (§9.1)
world::SpatialGasGrid& enable_spatial_gas_grid(world::World& w, ChunkCoord3D chunk,
                                               std::uint32_t parent_chamber_idx = 0u, std::int32_t draft_vx_mm_s = 0,
                                               std::int32_t draft_vz_mm_s = 0);

// Exact conserved total micromoles of a gas species across all active SpatialGasGrids
[[nodiscard]] std::int64_t total_spatial_gas_umol(const world::World& w, world::GasSpecies sp) noexcept;

// Exact conserved total micromoles of a gas species across all HydroGraph chambers + active SpatialGasGrids
[[nodiscard]] std::int64_t total_world_gas_umol(const world::World& w, world::GasSpecies sp) noexcept;

// Steps all active 16x3x16 spatial 3D gas advection-diffusion grids with exact 1 umol & 1 mJ conservation (§9.1)
void step_spatial_gas_grids(world::World& w, std::int32_t dt_ticks, JobSystem* jobs = nullptr,
                            std::vector<tx::FluxReceipt>* out_flux = nullptr);
void step_spatial_gas_grids(world::World& w, std::int32_t dt_ticks, JobSystem* jobs, tx::FluxBook& book);

// Samples safety-lamp diagnostics at local chunk coordinates (x_m, z_m in [0, 32.768), zone in {0,1,2})
[[nodiscard]] SafetyLampReading sample_spatial_gas_lamp(const world::SpatialGasGrid& grid, float local_x_m,
                                                        std::uint8_t gas_zone, float local_z_m) noexcept;

// Exothermic pyrite Acid Mine Drainage: O2 consumption, pH -> 563, dissolved mg, yellowboy, 6x corrosion (§8.2)
void step_acid_mine_drainage(world::World& w, std::int32_t dt_ticks, JobSystem* jobs = nullptr,
                             std::vector<tx::FluxReceipt>* out_flux = nullptr);
void step_acid_mine_drainage(world::World& w, std::int32_t dt_ticks, JobSystem* jobs, tx::FluxBook& book);

// Ice-cave freeze-thaw phase coupling: 334 kJ/kg (334,000 mJ/mL) across 273,150 mK + cyclic GSI damage (§8.2)
void step_freeze_thaw_phase_coupling(world::World& w, std::int32_t dt_ticks, JobSystem* jobs = nullptr,
                                     std::vector<tx::FluxReceipt>* out_flux = nullptr);
void step_freeze_thaw_phase_coupling(world::World& w, std::int32_t dt_ticks, JobSystem* jobs, tx::FluxBook& book);

// 3-Zone vertical buoyancy stratification + barometric/chimney wind + Reynolds/Richardson mixing & scent advection
// (§9.1)
void step_three_zone_gases_and_wind(world::World& w, std::int32_t dt_ticks, JobSystem* jobs = nullptr,
                                    std::vector<tx::FluxReceipt>* out_flux = nullptr);
void step_three_zone_gases_and_wind(world::World& w, std::int32_t dt_ticks, JobSystem* jobs, tx::FluxBook& book);

// Conservative Fourier heat conduction between chamber gas, rock/ice walls & cross-chunk conduits (§9.2, §9.2.1)
void step_thermal_conduction(world::World& w, std::int32_t dt_ticks, JobSystem* jobs = nullptr,
                             std::vector<tx::FluxReceipt>* out_flux = nullptr);
void step_thermal_conduction(world::World& w, std::int32_t dt_ticks, JobSystem* jobs, tx::FluxBook& book);

// Injects an olfaction scent plume into a chamber for downwind conduit advection (§11.4, AP4-C6)
void inject_chamber_scent(world::World& w, ChunkCoord3D chunk, std::int32_t intensity_q16);

// Queries whether an observer chamber detects advected scent originating from target_chunk via Hcal air flux (AP4-C6)
[[nodiscard]] std::int32_t sample_advected_scent_q16(const world::World& w, ChunkCoord3D observer_chunk,
                                                     ChunkCoord3D* source_chunk_out = nullptr) noexcept;

// Shielded Davy/Geordie Miner's Safety Lamp diegetic gas diagnostics (§9.1)
[[nodiscard]] SafetyLampReading evaluate_safety_lamp(const world::HydroChamberNode& chamber,
                                                     std::uint8_t gas_zone) noexcept;

// The air at a place, for everything that burns, breathes or measures there: that of the cell where the room has a
// grid, otherwise that of the layer. Nothing when the room has not joined the world (§9.1, §9.2).
[[nodiscard]] std::optional<SafetyLampReading> air_at(const world::World& w, ChunkCoord3D chunk, float local_x_m,
                                                      std::uint8_t gas_zone, float local_z_m) noexcept;

// Stoichiometric fire + 5%-15% LEL-UEL firedamp deflagration (§9.1, §9.2.1, 120 kHz ticks)
FireStepReport step_fire_and_deflagration(world::World& w, std::int32_t dt_ticks,
                                          std::vector<tx::FluxReceipt>* out_flux = nullptr,
                                          physics::JoltDebrisWorld* debris = nullptr);
FireStepReport step_fire_and_deflagration(world::World& w, std::int32_t dt_ticks, tx::FluxBook& book,
                                          physics::JoltDebrisWorld* debris = nullptr);

// Applies firedamp deflagration blast impulses from FireStepReport to a JoltDebrisWorld (§9.2)
std::uint32_t apply_firedamp_blasts_to_jolt_bodies(const FireStepReport& rep, physics::JoltDebrisWorld& debris);

} // namespace islwe::simulation
