#pragma once

#include "islwe/core/job_system.hpp"
#include "islwe/core/types.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::simulation {

// 10.2 Sunlight-Free 12-Species Troglomorphic Biosphere Catalog
struct SpeciesDef {
    std::uint8_t id{};
    std::string_view logical_id;
    std::uint8_t trophic_level{}; // 0=primary/chemo, 1=grazer/detritivore, 2=predator
    std::int64_t adult_mass_mg{};
    std::uint8_t min_regime{};
    std::uint8_t max_regime{};
    bool blind_predator{false};
};

[[nodiscard]] const std::array<SpeciesDef, 12>& species_catalog() noexcept;

// 10.3 Strictly Gram-Conserved 18 Goods & 12 Recipes Catalog
struct GoodDef {
    std::uint8_t id{};
    std::string_view logical_id;
    std::int32_t base_credits{};
    std::int64_t unit_mass_g{};
};

struct Ingredient {
    std::uint8_t good_id{};
    std::int64_t count{};
};

struct RecipeDef {
    std::uint8_t id{};
    std::string_view recipe_id;
    std::array<Ingredient, 3> inputs{};
    std::uint8_t input_count{};
    std::array<Ingredient, 2> outputs{};
    std::uint8_t output_count{};
    std::int64_t hcal_h2o_sink_g{}; // Exact mL water vapor sink into Hcal
    std::int64_t hcal_co2_sink_g{}; // Exact g CO2 exhaust sink into Hcal
    std::int64_t duration_ticks{};
};

[[nodiscard]] const std::array<GoodDef, 18>& goods_catalog() noexcept;
[[nodiscard]] const std::array<RecipeDef, 12>& recipes_catalog() noexcept;

// Verifies exact integer gram equality (inputs_g == outputs_g + hcal_h2o_sink_g + hcal_co2_sink_g)
[[nodiscard]] bool verify_recipe_gram_balance(const RecipeDef& r, std::int64_t* inputs_g_out = nullptr,
                                              std::int64_t* outputs_plus_sinks_g_out = nullptr) noexcept;

// Executes a crafting recipe synchronously on a hold stockpile, conserving 100% mass across Xi goods + Hcal sinks
[[nodiscard]] bool execute_recipe(world::World& w, std::size_t hold_index, std::uint8_t recipe_id);

// Queues a crafting recipe honoring duration_ticks while conserving 100% mass in ActiveRecipeJob throughout (AP4-A8)
[[nodiscard]] bool queue_recipe_job(world::World& w, std::size_t hold_index, std::uint8_t recipe_id);

// Dispatches a physical trade caravan along a chunk route conserving cargo mass (AP4-C3)
[[nodiscard]] bool dispatch_trade_caravan(world::World& w, std::size_t from_hold_idx, std::size_t to_hold_idx,
                                          std::uint8_t good_id, std::int64_t units,
                                          std::vector<tx::FluxReceipt>* out_flux = nullptr);

// Total conserved mass (grams) across holds, caravans, active jobs, entity inventories & Hcal vapor/CO2 sinks
[[nodiscard]] std::int64_t total_economy_mass_g(const world::World& w) noexcept;

// Emits a finite-speed RumorPacket in Kappa propagating between factions/agents without touching Theta (AP1-A1)
void emit_rumor(world::World& w, StableId origin_agent, StableId origin_faction, StableId target_faction,
                ChunkCoord3D origin_chunk, ChunkCoord3D target_chunk, std::string claim);
void step_epistemic_rumors(world::World& w, std::int64_t dt_ticks);

// Schedules a hold survey expedition charter along a chunk route (AP4-C7)
[[nodiscard]] bool schedule_hold_expedition(world::World& w, std::size_t hold_index, std::vector<ChunkCoord3D> route,
                                            std::int64_t duration_ticks = 7'200'000);

// 10.1 Epochal Pre-Play World History Genesis (100..500 years across the 12-value WorldEventType enum; 0..9 in genesis)
void run_world_genesis(world::World& w, std::uint32_t history_years = 250);

// Synchronizes ConservationGate balances & refreshes Stage-1/Stage-9 Theta stubs and L fidelity channel (§4.1, §4.2)
void sync_world_flux_gate(world::World& w);
void compact_closed_history_stubs(world::World& w, std::size_t keep_recent_events = 6u);
void refresh_fidelity_channel(world::World& w);

// 10.2 Sunlight-Free Ecology Step (eta <= 0.15, zero solar input, integer mg >= 0)
void step_ecology(world::World& w, std::int32_t dt_ticks, JobSystem* jobs = nullptr,
                  std::vector<tx::FluxReceipt>* out_flux = nullptr);

// 10.3 Economy & Physical Caravan Transit Step
void step_economy(world::World& w, std::int32_t dt_ticks, std::vector<tx::FluxReceipt>* out_flux = nullptr);

// 10.4 Tri-Modal Subterranean Sensory AI (Zero Omniscience)
struct SensoryQuery {
    bool observer_is_blind_troglomorph{false};
    std::int32_t target_illuminance_millilux{0}; // 0 when lantern doused in pitch blackness.
    std::int32_t distance_mm{5000};
    std::int32_t emitted_sound_db{40};
    std::int32_t portal_bends{0};
    std::int32_t closed_doors{0};
    bool downwind_from_target{false};
    std::int32_t wind_flux_mL{0};
};

struct SensoryResult {
    bool detected_by_sight{false};
    bool detected_by_hearing{false};
    bool detected_by_scent{false};
    std::int32_t max_sight_range_mm{0};
    std::int32_t received_sound_db{0};
};

[[nodiscard]] SensoryResult evaluate_sensory_detection(const SensoryQuery& q) noexcept;

// 10.4 Overdue Expedition Rescue Dispatch & Epistemic Parchment Map Authoring (Kappa != Theta)
std::uint32_t step_expeditions_and_rescues(world::World& w);
world::ParchmentMapItem author_npc_parchment_map(world::World& w, ObjectId npc_id);

// 10.5 Five Realization Tiers (R0 <-> R4) conserving exact integer stocks & single-custodian artifacts
void transition_region_tier(world::World& w, ChunkCoord3D region, world::RealizationTier target_tier);
[[nodiscard]] bool verify_single_custodian_artifacts(const world::World& w) noexcept;

// Optional non-authoritative per-stage wall-clock timing probe for step_world_tick.
// When now_us is non-null, accumulates elapsed microseconds for each of the 9 §4.2 stages plus the
// periodic ISLWE_BUILD_DETERMINISM double-hash check without altering authoritative simulation state.
struct TickStageTimings {
    std::uint64_t (*now_us)() noexcept {nullptr};
    std::array<std::uint64_t, 9> stage_us{};
    std::uint64_t determinism_hash_us{0};
    std::uint64_t determinism_hash_calls{0};
};

// Master fixed-step authoritative simulation tick (20 Hz = 6,000 ticks at 120 kHz, §3.1)
// When jobs != nullptr and jobs->worker_count() > 1, executes data-parallel simulation phases
// deterministically (bit-identical to jobs == nullptr single-threaded execution).
void step_world_tick(world::World& w, std::int64_t dt_ticks = kEnvStepTicks20Hz, JobSystem* jobs = nullptr,
                     TickStageTimings* stage_timings = nullptr);

// Clock Drivers (§11.4.1, 120 kHz)
enum class ClockDriverKind : std::uint8_t {
    RealTime = 0,  // 20 Hz / 6,000 ticks fixed authoritative step
    TurnBased = 1, // Explicit turn advance
    Replay = 2,    // Deterministic recorded input playback
};

struct RecordedCommand {
    WorldTime at_tick{};
    std::string command_type{};
    std::int64_t arg0{0};
    std::int64_t arg1{0};
    std::int64_t arg2{0};
    std::int64_t arg3{0};
    ChunkCoord3D chunk{};
    std::string tag{};
};

// Deterministically applies a single authoritative command to World state (§11.4)
void apply_recorded_command(world::World& w, const RecordedCommand& cmd);

class ClockSession {
public:
    explicit ClockSession(ClockDriverKind kind = ClockDriverKind::RealTime,
                          std::int32_t fixed_step_ticks = static_cast<std::int32_t>(kEnvStepTicks20Hz))
        : kind_(kind), fixed_step_ticks_(std::clamp(fixed_step_ticks, 120, 1'200'000)) {}

    void set_replay_log(std::vector<RecordedCommand> log);
    void record_and_apply(world::World& w, RecordedCommand cmd);
    std::uint32_t advance_real_time(world::World& w, std::int64_t elapsed_ticks, JobSystem* jobs = nullptr,
                                    std::uint32_t max_steps_per_call = 5u);
    std::uint32_t advance_real_time_with_callback(world::World& w, std::int64_t elapsed_ticks,
                                                  const std::function<void(std::int32_t)>& pre_step_cb,
                                                  JobSystem* jobs = nullptr, std::uint32_t max_steps_per_call = 5u);
    void advance_turn(world::World& w, std::int64_t turn_ticks = kWorldTicksPerSecond, JobSystem* jobs = nullptr);
    std::uint32_t advance_replay_to(world::World& w, WorldTime target_tick, JobSystem* jobs = nullptr);

    [[nodiscard]] ClockDriverKind kind() const noexcept { return kind_; }
    [[nodiscard]] std::int32_t fixed_step_ticks() const noexcept { return fixed_step_ticks_; }
    [[nodiscard]] std::int64_t accumulator_ticks() const noexcept { return accumulator_ticks_; }
    [[nodiscard]] float interpolation_alpha() const noexcept {
        return (fixed_step_ticks_ > 0)
                   ? (static_cast<float>(accumulator_ticks_) / static_cast<float>(fixed_step_ticks_))
                   : 0.0f;
    }
    [[nodiscard]] std::uint64_t total_steps() const noexcept { return total_steps_; }
    [[nodiscard]] std::size_t commands_applied() const noexcept { return replay_cursor_; }
    [[nodiscard]] const std::vector<RecordedCommand>& recorded_log() const noexcept { return replay_log_; }

private:
    ClockDriverKind kind_{ClockDriverKind::RealTime};
    std::int32_t fixed_step_ticks_{static_cast<std::int32_t>(kEnvStepTicks20Hz)};
    std::int64_t accumulator_ticks_{0};
    std::uint64_t total_steps_{0};
    std::vector<RecordedCommand> replay_log_;
    std::size_t replay_cursor_{0};
};

// BLAKE3-Checksummed Deterministic Session Replay Container ("ISLWE-REPLAY-V3", with V2 import, §11.4, §16.1.5)
// Records authoritative commands and intermediate state checkpoints (not raw per-frame input).
struct ReplayCheckpoint {
    WorldTime at_tick{};
    Blake3Hash state_hash{};
};

struct ReplaySession {
    Seed128 master_seed{};
    std::string preset_id{"default"};
    std::uint32_t history_years{200};
    std::int32_t fixed_step_ticks{static_cast<std::int32_t>(kEnvStepTicks20Hz)};
    WorldTime end_tick{0};
    Blake3Hash identity_hash{};
    Blake3Hash gameplay_hash{};
    Blake3Hash expected_final_hash{};
    std::vector<RecordedCommand> commands;
    std::vector<ReplayCheckpoint> checkpoints;

    [[nodiscard]] std::string to_canonical_json_checksummed(Blake3Hash* out_session_hash = nullptr) const;
    [[nodiscard]] static Result<ReplaySession> from_json_verified(std::string_view json_text,
                                                                  const ParserLimits& limits = {});
    [[nodiscard]] bool save_to_file(const std::filesystem::path& path, Blake3Hash* out_session_hash = nullptr) const;
    [[nodiscard]] static Result<ReplaySession> load_from_file(const std::filesystem::path& path);
};

struct ReplayVerificationResult {
    bool ok{false};
    std::string error;
    std::uint64_t steps_executed{0};
    std::size_t commands_applied{0};
    std::size_t checkpoints_verified{0};
    Blake3Hash actual_final_hash{};
    Blake3Hash expected_final_hash{};
    world::World final_world{};
};

[[nodiscard]] ReplayVerificationResult run_verified_replay(const ReplaySession& session);

} // namespace islwe::simulation
