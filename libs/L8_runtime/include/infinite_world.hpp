#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/job_system.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/generation/constraint_coordinator.hpp"
#include "islwe/generation/constructed_spaces.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/hydrology.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/geometry/sdf_graph.hpp"
#include "islwe/geometry/sparse_volume.hpp"
#include "islwe/geometry/surface_nets.hpp"
#include "islwe/media/geometry_assets.hpp"
#include "islwe/navigation/navigation.hpp"
#include "islwe/navigation/walk_mesh.hpp"
#include "islwe/physics/physics.hpp"
#include "islwe/render/render_types.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/simulation/perception.hpp"
#include "islwe/simulation/realization.hpp"
#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/world/population.hpp"
#include "islwe/world/stream_director.hpp"
#include "light_sources.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace islwe::runtime {

namespace detail {
struct ChunkEvalAccelerator;
} // namespace detail

enum class ChunkArchetype : std::uint8_t {
    NaturalCavern = 0,
    AncientDungeon = 1,
    DelverMine = 2,
    CrystalRift = 3,
    SeleniteGeode = 4,
    FloodedGrotto = 5,
    LavaTubeGallery = 6,
    AbyssalVentChamber = 7,
    SubterraneanSettlement = 8,
};

[[nodiscard]] const char* chunk_archetype_name(ChunkArchetype a) noexcept;
[[nodiscard]] std::string_view chunk_archetype_l10n_key(ChunkArchetype a) noexcept;
[[nodiscard]] std::string_view chunk_archetype_display_name(ChunkArchetype a, std::string_view locale = "en") noexcept;

struct Aabb3f {
    float min_x{}, min_y{}, min_z{};
    float max_x{}, max_y{}, max_z{};
    [[nodiscard]] bool contains(float x, float y, float z) const noexcept {
        return x >= min_x && x <= max_x && y >= min_y && y <= max_y && z >= min_z && z <= max_z;
    }
    [[nodiscard]] bool intersects(const Aabb3f& o) const noexcept {
        return min_x <= o.max_x && max_x >= o.min_x && min_y <= o.max_y && max_y >= o.min_y && min_z <= o.max_z &&
               max_z >= o.min_z;
    }
};

struct SdfCapsule3f {
    float ax{}, ay{}, az{};
    float bx{}, by{}, bz{};
    float ra{3.0f}, rb{3.0f};
    float floor_a{0.0f}, floor_b{0.0f};
    bool has_floor{true};
    bool is_arch_vault{false};
    std::uint16_t mat_id{7u};
    Aabb3f bounds{};
};

struct SdfLobe3f {
    float cx{}, cy{}, cz{};
    float rx{6.0f}, ry{4.5f}, rz{6.0f};
    Aabb3f bounds{};
};

// What burns or glows at a built place. Each of them is drawn where its light is.
enum class PlaceLight : std::uint8_t { Fire, Forge, Window, Mushrooms, Lantern };

struct WorldLightPoint {
    float lx{}, ly{}, lz{}; // Chunk-local meters relative to owning ChunkPlan::coord
    PlaceLight of{PlaceLight::Fire};
    float hangs_from_ly{}; // The roof over a lantern

    [[nodiscard]] constexpr bool flame() const noexcept { // In the open, where firedamp finds it
        return of == PlaceLight::Fire || of == PlaceLight::Forge;
    }
};

[[nodiscard]] constexpr Shine shine_of_place(const WorldLightPoint& l) noexcept {
    switch (l.of) {
    case PlaceLight::Fire:
        return {ShineOf::Place, 0.0f, 30.0f, render::of_luminance_one({1.00f, 0.56f, 0.22f}), 80.0f, true};
    case PlaceLight::Forge:
        return {ShineOf::Place, 0.0f, 30.0f, render::of_luminance_one({1.00f, 0.46f, 0.16f}), 80.0f, true};
    case PlaceLight::Window:
        return {ShineOf::Place, 0.0f, 16.0f, kFlameRgb, 3.0f, false};
    case PlaceLight::Mushrooms:
        return {ShineOf::Place, 0.0f, 6.0f, kGlowRgb, 0.3f, false};
    case PlaceLight::Lantern:
        break;
    }
    return kShineOfLantern;
}

// Solid 3D physical collider for props, columns, timbers, gates, minecarts, boulders & ladders
enum class ColliderShape : std::uint8_t {
    CylinderY = 0,
    Box = 1,
    Sphere = 2,
};

struct SolidColliderMm {
    ColliderShape shape{ColliderShape::CylinderY};
    Vec3Mm local_mm{};                      // Chunk-local integer millimetres relative to owning ChunkPlan::coord
    Vec3Mm half_extents_mm{500, 1000, 500}; // Cylinder: x=radius, y=half_height; Box: half-extents; Sphere: x=radius
    std::uint16_t mat_id{1};
    bool climbable{false}; // True for shaft ladders & anchored climbing ropes.
    bool is_gate{false};   // The shut portcullis; raised_gate() has it while it moves, and it is gone when it is open.

    [[nodiscard]] static SolidColliderMm from_local_meters(ColliderShape shape_in, double lx_m, double ly_m,
                                                           double lz_m, double hx_m, double hy_m, double hz_m,
                                                           std::uint16_t mat_id_in = 1u, bool climbable_in = false,
                                                           bool is_gate_in = false) noexcept {
        return SolidColliderMm{
            shape_in,
            Vec3Mm{static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
                   static_cast<std::int64_t>(std::llround(ly_m * 1000.0)),
                   static_cast<std::int64_t>(std::llround(lz_m * 1000.0))},
            Vec3Mm{static_cast<std::int64_t>(std::llround(hx_m * 1000.0)),
                   static_cast<std::int64_t>(std::llround(hy_m * 1000.0)),
                   static_cast<std::int64_t>(std::llround(hz_m * 1000.0))},
            mat_id_in,
            climbable_in,
            is_gate_in,
        };
    }
};

using world::InteractiveKind;
using WorldInteractiveEntity = world::Inhabitant;

struct GuidelineAnchor {
    Vec3Mm pos_mm{};
};

struct LocalEnvironmentSample {
    int gas_zone{1}; // 0=Floor Sump (CO2/H2S), 1=Mid Breathable, 2=Ceiling Dome (CH4)
    float o2_pct{20.9f};
    float ch4_pct{0.0f};
    float co2_pct{0.04f};
    float ch4_halo{0.0f};                // [0.1] Davy safety lamp pale-blue aureole cap
    float safety_factor{2.4f};           // Hoek-Brown roof arch SF
    bool lamp_choked{false};             // True when O2 < 12.5% extinguishes flame
    simulation::SafetyLampReading air{}; // The same air, as a flame behind gauze shows it
    bool near_waterfall{false};
    float waterfall_az_rad{0.0f};
    float wind_speed_mps{0.35f};
    float wind_az_rad{0.0f};
    float compass_dev_deg{0.0f};
    float nearest_danger_q16{0.0f};
    float ambient_temp_c{13.5f}; // Physical subterranean air/geothermal temperature (°C)
    float water_temp_c{9.5f};    // Karst groundwater vs hydrothermal water temperature (°C)
    float radiant_heat_kw{0.0f}; // Inverse-square radiant flux from braziers, forges, flares & vents
};

using world::PhysicsPropKind;
using LivePhysicsProp = world::LooseThing;

struct TimberShoringPost {
    ChunkCoord3D chunk{};
    Vec3Mm base_mm{};
    std::int64_t ceil_y_mm{};
};

struct SparkBurstParticle {
    Vec3Mm pos_mm{};
    float vx{}, vy{}, vz{};
    float life_s{0.45f};
    float max_life_s{0.45f};
    float r{1.8f}, g{1.2f}, b{0.45f};
    [[nodiscard]] float glow() const noexcept { return std::clamp(life_s / std::max(0.05f, max_life_s), 0.0f, 1.0f); }
};
// The light of all sparks together comes from the one that glows most, and goes out with it.
[[nodiscard]] std::optional<LightSource> light_of_sparks(const std::vector<SparkBurstParticle>& sparks);

struct PortalAcousticPath {
    float path_distance_m{1.0f};
    int portal_bends{0};
    int closed_doors{0};
    float azimuth_rad{0.0f};
};

struct ChunkPlan;
struct LocalEnvironmentSample;

// Returns a 7-bit mask of active media::audio::AmbienceFamily values (0..6) for this chunk & environment (§15.1,
// AP6-D31)
[[nodiscard]] std::uint8_t select_active_ambience_mask(const ChunkPlan& plan,
                                                       const LocalEnvironmentSample& env) noexcept;

struct StalactiteDripAudioSpec {
    bool active{false};
    bool has_tip_pos{false};
    float rate_hz{0.0f};
    float next_interval_s{3.2f};
    float gain{0.0f};
    std::size_t bubble_clip_index{0u};
    Vec3Mm tip_pos_mm{};
};

// Maps World::Psi last_drip_rate_hz / LOD0 stalactite_drip_tips and ChunkPlan tip anchors into Minnaert drip audio
// (§6.3, §15.1, 6.3-R3).
[[nodiscard]] StalactiteDripAudioSpec compute_stalactite_drip_audio(const world::World& w, ChunkCoord3D chunk,
                                                                    const ChunkPlan* plan, std::uint32_t ordinal,
                                                                    float u01_jitter,
                                                                    std::int32_t fallback_drip_tips = 0) noexcept;

// A body in a picture: its vertices are `verts_out[first .. last)` of `build_render_scene`.
struct DrawnBody {
    StableId id{};
    InteractiveKind kind{InteractiveKind::NpcExplorer};
    std::uint8_t subtype{0};
    std::uint32_t twin{0};
    Vec3Mm pos_mm{}; // Where it is in the world at this step
    std::uint32_t first{0}, last{0};
};

struct ScenePresentationOptions {
    std::uint32_t max_point_lights{static_cast<std::uint32_t>(render::kMaxSceneLights)};
    bool volumetric_dust_enabled{true};
    bool enable_object_frustum_culling{true};
    float flicker_cap_frac{0.08f};
    std::uint32_t max_static_gpu_uploads_per_frame{0u}; // 0 = unlimited (tests/offscreen)
    bool all_in_view_at_once{false}; // Whatever the limit, and each light at once as strong as it is to be
    render::StaticGpuMeshSink* static_gpu_renderer{nullptr};
    std::vector<render::StaticChunkDraw>* static_chunk_draws_out{nullptr};
    std::vector<render::StaticChunkDraw>* static_shadow_chunk_draws_out{nullptr}; // All that are there, in view or not
    std::array<std::uint64_t, render::kMaxSceneLights>* light_ids_out{nullptr};
    render::RockInPicture* rock_in_picture_out{nullptr};
    std::vector<DrawnBody>* drawn_bodies_out{nullptr}; // For measurements
    float between_steps{1.0f}; // 1 shows bodies where the last step left them, 0 where the step before it did
};

// The meshes of a chunk, by level: bit 0 = the nearest
struct MeshPresence {
    std::uint8_t resident{0};
    std::uint8_t in_work{0}; // A worker builds it, or it waits for its turn
};

// The rock of a chunk as the game evaluates it, without edits and without what is built of planks and bars: a cell is
// 1.024 m by 1.024 m, and 0.512 m high, and its value belongs to its middle.
struct RockCells {
    static constexpr int kAcross = 32, kUp = 64;
    std::vector<float> open_m; // Negative in rock
    std::optional<float> water_ly_m;

    [[nodiscard]] float at(int x, int y, int z) const {
        return open_m[static_cast<std::size_t>((y * kAcross + z) * kAcross + x)];
    }
};

// Where a picture shows a body, and which way it looks there, as a yaw. No part of the world.
struct BodyInPicture {
    Vec3Mm at_mm{};
    float front{0.0f};
    float walk_phase{0.0f};
};

struct LivingWorldAudioEvents {
    bool player_attacked{false};
    float attack_damage{0.0f};
    bool predator_shriek{false};
    float predator_az_rad{0.0f};
    Vec3Mm predator_pos_mm{};
    std::string predator_mimic_speech;
    bool stepped_mycelium{false};
    bool firedamp_deflagration{false};
    Vec3Mm firedamp_mm{};
    bool trap_triggered{false};
    Vec3Mm trap_pos_mm{};
    bool hoist_moving{false};
    Vec3Mm hoist_pos_mm{};
    bool gate_moving{false};
    bool gate_came_to_rest{false};
    Vec3Mm gate_pos_mm{}; // The lower edge of that portcullis
    bool water_surge_active{false};
    bool fauna_call{false};
    std::uint8_t fauna_species_idx{5};
    float fauna_az_rad{0.0f};
    Vec3Mm fauna_pos_mm{};
    float prop_impact_mps{0.0f};
    std::uint16_t prop_impact_mat{1};
    Vec3Mm prop_pos_mm{};
    bool talus_baked_this_frame{false};
    std::int64_t talus_baked_volume_mL{0};
    std::int32_t talus_baked_radius_mm{0};
    bool roof_fell{false};
    Vec3Mm roof_fell_mm{};
    bool hit_by_rock{false};
};

// Hashes of the state that live play keeps outside the World, to compare two runs step by step
struct LiveStateHashes {
    std::uint32_t creatures{0};
    std::uint32_t props{0};
    std::uint32_t edits{0}; // Rock edits of the World that the terrain already shows
};

// Work of the creatures' senses in the last step (§11.4), and the light that fell on the player if any of them looked
struct PerceptionStats {
    simulation::PerceptionWork work{};
    std::int64_t player_mlx{-1};
    std::size_t awake_creatures{0};
    std::size_t alerted_creatures{0};
};

// A room as sound sees it: places from which its parts are heard, and which of them have a clear line to each other
struct SoundRoom {
    static constexpr std::size_t kMaxPoints = 12;
    std::uint64_t edit_epoch{0};
    std::vector<Vec3Mm> points_mm;                    // In the chunk
    std::array<int, 6> mouth{-1, -1, -1, -1, -1, -1}; // Point on the border: west, east, down, up, north, south
    struct Leg {
        std::uint8_t a{0}, b{0};
        bool through_gate{false}; // Its portcullis stands between them
    };
    std::vector<Leg> legs;
};

// The rooms around the player as one net for ALG-PERCEPTION-HEARING-v3, and the points of each room in it
struct SoundNet {
    simulation::SoundField field;
    std::map<ChunkCoord3D, std::vector<int>> points;
};

inline constexpr float kFlareLifeS = 28.0f;

struct ThrownProjectile {
    Vec3Mm pos_mm{};
    float vx{}, vy{}, vz{};
    float life_s{22.0f};
    bool is_flare{true};
    bool in_water{false};
    bool settled{false};
};

struct ChalkBlazeMark {
    ChunkCoord3D chunk{};
    float lx{}, ly{}, lz{};
    float nx{}, ny{}, nz{};
    std::uint8_t symbol{0}; // 0=ARROW_N, 1=GAS, 2=SUMP, 3=UNSTABLE, 4=CLAN_DELVER, 5=CLAN_DEEPFOLK, 6=CLAN_WARDEN
    std::string symbol_tag{"ARROW_N"};
    bool player_placed{false};
    std::uint64_t placement_seq{0};
};

struct MegaCavernVaultSpec {
    bool active{false};
    Vec3Mm center_mm{};
    std::int64_t rx_mm{0};
    std::int64_t ry_mm{0};
    std::int64_t rz_mm{0};
    std::int64_t floor_y_mm{0};
    std::int64_t ceiling_y_mm{0};
    std::int64_t lake_level_mm{0};
    std::int32_t waterfall_drop_mm{0};
    std::int32_t arch_safety_factor_q16{98'304};
    bool has_internal_watershed{false};
    std::int32_t arch_support_envelope_mm{4'500};
    Vec3Mm waterfall_origin_mm{};
    std::int32_t watershed_discharge_mL_s{25'000};
    std::int64_t mist_layer_top_y_mm{0};
    std::uint16_t mist_density_u16{18'000};
};

// A timber frame of a mine, or its brattice, in metres in its chunk: on the lower floor of its two ends, under the roof
struct MineFrame {
    float floor_ly{0.0f};
    float height_m{0.0f};
};

// Rails or a gutter along z, as far as the floor below them is level, or rails on a bank this thick
struct MineLane {
    float floor_ly{0.0f};
    float z0{0.0f}, z1{0.0f};
    float bank_m{0.0f};
};

// A ready-made thing (kTpl...) that lies in a room, in metres in its chunk
struct LaidThing {
    std::size_t tpl{0};
    float lx{}, ly{}, lz{}, yaw{}, scale{1.0f};
    float tint_r{1.0f}, tint_g{1.0f}, tint_b{1.0f};
    bool of_the_rock{false}; // Looks like the rock of its room
};

// What has held up a roof that is too weak for its room since long before anybody came
enum class RoofCare : std::uint8_t {
    None,
    Pillar,  // Rock that nature left standing between floor and roof
    OldFall, // A heap under the open dome that it fell out of
};

struct ChunkPlan {
    ChunkCoord3D coord{};
    MacroCoord macro_shift{};
    ChunkArchetype archetype{ChunkArchetype::NaturalCavern};
    generation::geology::GeologySample geo{};
    generation::geology::DepthRegime province_dominant_regime{generation::geology::DepthRegime::EpiphreaticKarstCoal};
    std::uint8_t province_neighbor_count{0};
    std::int64_t nearest_province_boundary_mm{0};
    std::int32_t stratum_thickness_mm{24'000};
    std::uint16_t stratum_layer_rank{0};
    generation::speleogenesis::CaveSample cave{};
    generation::hydrology::HydrologySample hydro{};

    // 6-face boundary portal flags (±X, ±Y, ±Z)
    bool portal_w{false}, portal_e{false};
    bool portal_down{false}, portal_up{false};
    bool portal_n{false}, portal_s{false};
    float portal_w_u{}, portal_w_v{}, portal_w_r{};
    float portal_e_u{}, portal_e_v{}, portal_e_r{};
    float portal_n_u{}, portal_n_v{}, portal_n_r{};
    float portal_s_u{}, portal_s_v{}, portal_s_r{};

    // Vertical shaft horizontal center in chunk-local meters [0, 32.768]
    float down_shaft_lx{0.0f}, down_shaft_lz{0.0f}, down_shaft_r{0.0f};
    float up_shaft_lx{0.0f}, up_shaft_lz{0.0f}, up_shaft_r{0.0f};

    // Central chamber hub in chunk-local meters [0, 32.768] relative to coord (0-ULP invariant at any cx)
    float hub_lx{}, hub_ly{}, hub_lz{};
    float hub_rx{11.0f}, hub_ry{6.8f}, hub_rz{11.0f};
    float floor_ly{0.0f};
    float water_ly{-100.0f};
    bool has_water{false};
    bool gas_hazard{false};
    bool has_portcullis_gate{false};
    std::array<Vec3Mm, 2> gate_levers_mm{}; // South and north of the portcullis, chunk-local, on the evaluated floor
    // The things of the lock plan, chunk-local, each on a free place of the evaluated floor
    std::vector<Vec3Mm> lock_things_mm{}; // In the order of lock_plan.placements
    Vec3Mm sluice_wheel_mm{};
    std::vector<Vec3Mm> room_traps_mm{}; // In the order of the rooms with a trap
    bool has_secret_vault{false};
    float secret_vault_lx{0.0f}, secret_vault_ly{0.0f}, secret_vault_lz{0.0f}, secret_vault_r{2.85f};
    bool has_settlement{false};
    std::uint8_t settlement_district_role{
        0}; // 0=primary hold (bridge/waterwheel), 1=east annex (market/terraces/bastion)
    generation::constructed::CityPlanV3 city_plan_v3{};
    // Worlds of 3.7.0 and later: which pieces of a settlement or a mine stand (infinite_world_places.hpp), and how far
    // a building of the first settlement, or the bridge of any, is moved, because its place is in a stair or a shaft
    std::uint16_t place_pieces{0};
    std::array<std::array<float, 2>, 7> hold_shift_m{};
    std::array<MineFrame, 4> mine_frames{};
    std::array<MineLane, 2> mine_lanes{};
    std::array<float, 2> brazier_ly{}; // The floor under the two braziers of a dungeon
    std::vector<LaidThing> laid_things;
    // Worlds of 3.7.0 and later: what nature gave a roof that needs more than its timber, in metres in the chunk
    RoofCare roof_care{RoofCare::None};
    float roof_care_lx{0.0f}, roof_care_lz{0.0f}, roof_care_r{0.0f}, roof_care_roof_ly{0.0f};
    bool has_dungeon_plan{false};
    generation::constructed::DungeonPlan dungeon_plan{};
    bool has_mine_plan{false};
    generation::constructed::MinePlanV3 mine_plan_v3{};
    bool has_grammar_expansion{false};
    generation::constructed::GrammarExpansionResult grammar_plan{};
    generation::constructed::HistoricalMotifEvent grammar_historical_event{
        generation::constructed::HistoricalMotifEvent::Abandonment};
    std::uint64_t grammar_historical_epoch{0u};
    generation::constructed::SolveOutcome constraint_outcome{generation::constructed::SolveOutcome::Converged};
    bool has_cave_skeleton{false};
    generation::speleogenesis::CaveSkeleton cave_skeleton{};
    bool has_boundary_contract{false};
    generation::speleogenesis::BoundaryContract boundary_contract{};
    std::vector<generation::speleogenesis::EncounterResolution> encounter_resolutions;
    std::vector<Vec3Mm> encounter_junction_lobes_mm;
    std::vector<Vec3Mm> reserved_breach_loci_mm;
    bool encounters_converged{true};
    std::size_t gamma_s_edges{0};
    std::size_t gamma_g_edges{0};
    std::size_t gamma_n_walk_edges{0};
    bool in_mega_cavern{false};
    bool is_quiet_transit{false};
    std::uint32_t region_profile_id{2u};
    MegaCavernVaultSpec mega_vault{};
    std::shared_ptr<geometry::SdfGraph> csg_graph;
    std::uint32_t csg_root{geometry::SdfGraph::kInvalidNode};
    AabbMm csg_bounds_mm{};
    std::vector<std::array<float, 3>> mycelial_webs;

    // Sabine cavern acoustic metrics & 3D barometric/chimney cave wind (§9.1, §15.2)
    float chamber_volume_m3{1800.0f};
    float chamber_surface_m2{820.0f};
    float rock_absorption{0.06f};
    float wind_vx{0.25f}, wind_vy{0.0f}, wind_vz{-0.18f};
    float compass_deviation_deg{0.0f};

    // Base rock color (vertex tint) and primary surface material tag
    float rock_r{0.56f}, rock_g{0.53f}, rock_b{0.48f}, rock_wet{0.22f};
    std::uint16_t primary_mat_id{0};

    Aabb3f expanded_bounds_3d{};
    AabbMm expanded_bounds_mm{};
    std::vector<SdfLobe3f> secondary_lobes;
    std::vector<SdfCapsule3f> horiz_capsules;
    std::vector<SdfCapsule3f> spiral_ramps;
    std::vector<SdfCapsule3f> vertical_shafts;
    std::vector<SdfCapsule3f> solid_speleothems;
    AabbMm speleothem_bounds_mm{Vec3Mm{1, 1, 1}, Vec3Mm{0, 0, 0}};
    bool speleothems_ready{true};
    std::uint32_t geological_talus_count{0};
    std::vector<generation::speleogenesis::SpeleothemInstance> speleothems;
    std::vector<SolidColliderMm> prop_colliders;
    std::vector<WorldLightPoint> lights;
};

// What can stop a body near the first place that a movement asks for
struct WhatIsNear {
    struct Solids {
        const ChunkPlan* plan{nullptr};
        std::vector<const SolidColliderMm*> solids;
    };
    Vec3Mm middle_mm{};
    std::vector<Solids> rooms;
    std::vector<const world::Inhabitant*> inhabitants;
    std::vector<const world::RubbleHeap*> heaps;
    std::vector<const world::LooseThing*> things;
};

// How wide the roof over the middle of a room spans (§9.3)
[[nodiscard]] std::int32_t room_span_mm(const ChunkPlan& plan) noexcept;

// The changed rock of a chunk, packed without loss
struct PackedEdits {
    std::vector<std::uint8_t> bytes;
    std::size_t raw_size{0};
};

// The changed rock of a chunk and of the 26 around it, for a worker. What lies packed stays so for all others: the
// worker unpacks it for itself, and nobody waits for that.
struct EditsAround {
    std::array<std::shared_ptr<const geometry::SparseChunkVolume>, 27> whole{};
    std::array<std::shared_ptr<const PackedEdits>, 27> packed{};
};

// What can change about the ground of a chunk and around it, at one moment, to build its walkable tile on any thread
// (§12.3.1)
struct WalkGroundSnapshot {
    ChunkCoord3D chunk{};
    MacroCoord macro_shift{};
    EditsAround edits;
    std::array<float, 27> water_rise_m{}; // From the sluice wheels
};

// Kept with a walkable tile, to build it again when a part of its ground has changed
struct WalkTileBase {
    navigation::WalkRock rock;
    std::vector<navigation::WalkSolid> solids;
};

struct WalkTileBuild {
    std::shared_ptr<const WalkTileBase> before; // With it, only the ground in `changed_mm` is looked at.
    std::vector<AabbMm> changed_mm;
    std::shared_ptr<const WalkTileBase>* base_out{nullptr};
    navigation::WalkFloors* floors_out{nullptr};
    std::function<bool()> stop;
};

// How the walkable tiles of a world came in, for tests and --verify-budgets
struct WalkTileNumbers {
    std::size_t joined{0};
    std::size_t joined_again{0}; // After a change of the ground
    double longest_wait_ms{0.0}; // Of a step, for a tile that was not ready when it was due
    double longest_build_ms{0.0};
};

// Sealed rock bulkhead cap closing an outer-frontier portal when its neighbor mesh isn't resident
struct PortalBulkheadCap {
    std::vector<render::GpuPresentationVertex> vertices;
    std::vector<std::uint32_t> indices;
};

struct ChunkMeshEntry {
    ChunkCoord3D coord{};
    std::uint8_t lod{0};
    std::uint64_t edit_epoch{0};
    std::vector<render::GpuPresentationVertex> vertices; // Solid terrain + closed props (0.32.768 m)
    std::vector<std::uint32_t> indices;
    std::vector<render::GpuPresentationVertex> water_vertices; // Double-sided shoreline-welded water
    std::vector<std::uint32_t> water_indices;
    // [0]=-X(W), [1]=+X(E), [2]=-Y(Down), [3]=+Y(Up), [4]=-Z(N), [5]=+Z(S)
    std::array<PortalBulkheadCap, 6> frontier_caps{};
    std::int32_t stalactite_drip_tips{0};
    std::int32_t calcite_column_support_mm{0};
    std::uint32_t template_mask{0}; // Bitmask of canonical recipe indices 0..26 baked into this chunk mesh (AP6-D29)
    std::uint64_t last_used_frame{0};
};

struct ChunkMapEntry {
    std::int64_t cx{}, cy{}, cz{};
    ChunkArchetype archetype{ChunkArchetype::NaturalCavern};
    bool portal_n{}, portal_s{}, portal_e{}, portal_w{}, portal_up{}, portal_down{};
    bool resident{false};
    std::uint8_t resident_lod{255};
    bool has_water{false};
    bool has_ore{false};
    bool gas_hazard{false};
    const char* rock_name{"rock.limestone"};
};

struct LodRenderStats {
    std::uint32_t lod0_chunks{0};
    std::uint32_t lod1_chunks{0};
    std::uint32_t lod2_chunks{0};
    std::uint32_t culled_chunks{0};
    std::uint32_t pending_jobs{0};
    std::uint32_t total_triangles{0};
    std::uint32_t shadow_triangles{0};
    std::uint32_t active_entities{0};
    std::uint32_t hero_lod_verts{0};
    float last_lod0_mesh_ms{0.0f};
};

// Hyper-Realistic 6-Mode Physical First-Person Controller State
// (Walk, Crouch, Crawl, Climb/Mantle, Swim, SubmergedDive + Fall Trauma & Hydrodynamic Plunge)
// What hit the player, and where it came from. Harm without a place (cold, drowning, a fall) has none.
enum class HitKind : std::uint8_t { Bite, Blast, Dart, FallingRock };

struct HitSource {
    HitKind kind{HitKind::Bite};
    Vec3Mm from_mm{};
};

// A hit whose mark is still on the screen
struct HitMark {
    static constexpr float kShownS = 1.0f;
    HitSource source{};
    float left_s{0.0f};
};

// The oil of the lamp, 100 when it is full: how long it lasts, and how strong the flame is that it feeds. From a
// quarter of an hour on the flame is smaller, and in the last three minutes it is small and unsteady.
inline constexpr float kLampFullMinutes = 50.0f;
inline constexpr float kLampLowMinutes = 15.0f;
inline constexpr float kLampLastMinutes = 3.0f;
inline constexpr float kLampOilPerSecond = 100.0f / (kLampFullMinutes * 60.0f);
[[nodiscard]] constexpr float lamp_minutes_left(float oil) noexcept {
    return oil * 0.01f * kLampFullMinutes;
}
[[nodiscard]] constexpr float lamp_flame(float oil) noexcept {
    const float left = lamp_minutes_left(oil);
    const auto falls = [left](float at) { // Within six seconds
        const float k = (at - left) * 10.0f;
        return k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k);
    };
    return 1.0f - 0.3f * falls(kLampLowMinutes) - 0.3f * falls(kLampLastMinutes);
}

struct FpsControllerState {
    float vx{0.0f}, vy{0.0f}, vz{0.0f};
    float eye_height_m{1.68f};
    float radius_m{0.36f};
    bool grounded{false};
    bool free_fly{false};
    bool crouching{false};
    bool crawling{false};
    bool climbing{false};
    bool swimming{false};
    bool diving{false};
    bool in_water{false};
    float submergence{0.0f}; // [0.1] fraction of body submerged in water

    // Hard-surface & hydrodynamic water-entry impact telemetry
    bool landed_this_frame{false};
    float impact_speed_mps{0.0f};
    float impact_energy_joules{0.0f};
    std::uint16_t impact_mat_id{0};
    bool entered_water_this_frame{false};
    float water_entry_speed_mps{0.0f};
    bool exited_water_this_frame{false};

    // Material-aware footstep & climb cadence
    bool footstep_this_frame{false};
    std::uint16_t footstep_mat_id{0};
    bool footstep_wading{false};
    std::int32_t footstep_db{
        44}; // Directly driven by PhysicsWorld::move_character (Stand 44 dB, Crouch 32 dB = -12 dB)
    float stride_accum_m{0.0f};

    // Damped spring-mass camera compression, head-bob & landing stagger
    float camera_dip_m{0.0f};
    float camera_dip_vel{0.0f};
    float camera_roll_rad{0.0f};
    float walk_bob_phase{0.0f};
    float stagger_timer_s{0.0f};

    // Survival physiology, lethal hazards, death & checkpoint respawn, and diegetic tools
    float health_hp{100.0f};
    float max_health_hp{100.0f};
    float regen_delay_s{0.0f};
    float damage_flash_s{0.0f};
    std::array<HitMark, 4> hit_marks{};
    bool is_dead{false};
    bool just_died_this_frame{false};
    bool just_respawned_this_frame{false};
    float death_timer_s{0.0f};
    std::uint32_t death_count{0};
    std::string last_death_cause;
    float stamina{100.0f};
    float breath_o2_s{45.0f};
    float lamp_oil{100.0f};
    // Authoritative core body temperature in integer mK + sub-mK uK remainder (§1.2, §12.1)
    // 310,150 mK (37.0 C) nominal, <308,150 mK (35.0 C) chill, <306,150 mK (33.0 C) hypothermia
    std::int32_t body_temp_mK{310'150};
    std::int32_t body_temp_rem_uK{0}; // Sub-milliKelvin remainder [0, 999] uK
    float body_temp_c{37.0f};         // Presentation mirror derived from body_temp_mK
    float wetness{0.0f};              // [0.100%] clothing water saturation
    float lantern_sway_x{0.0f};       // 2nd-order handheld lantern pendulum state
    float lantern_sway_vx{0.0f};
    float lantern_sway_y{0.0f};
    float lantern_sway_vy{0.0f};
    float dynamic_silt_turbidity{0.0f};
    bool lantern_lit{true};
    bool safety_lamp_intact{
        true}; // Intact Davy gauze never ignites CH4; shattered lantern triggers deflagration (AP4-A2)
    float hammer_swing_phase{0.0f}; // 0 = idle, (0.1] = Windup -> Strike -> Recovery
    physics::CombatSwingState hammer_combat_state{};
    std::int64_t combat_clock_ms{0};
    bool pending_melee_strike{false};
    bool pending_strike_hit_delivered{false};
    bool pending_strike_had_target{false};
    bool queued_melee_swing{false};
    float pending_strike_dx{0.0f}, pending_strike_dy{0.0f}, pending_strike_dz{-1.0f};
    bool has_completed_melee_result{false};
    bool completed_melee_hit_enemy{false};
    bool completed_melee_defeated_enemy{false};
    std::string completed_melee_report;

    std::uint32_t collected_artifacts{0};
    std::uint32_t collected_maps{0};
    std::uint32_t collected_ore{0};
    std::uint32_t collected_flora{0};
    std::uint32_t melee_hits_total{0};
    std::uint32_t defeated_predators{0};
    std::uint32_t piton_count{6};
    std::uint32_t flare_count{5};
    std::uint32_t chalk_charges{24};
    std::uint32_t shoring_timbers{4};
    std::int32_t rope_remaining_mm{100'000}; // 100 m per good.rope_coil (§12.3, AP3-A8)
    std::uint8_t selected_blaze_symbol{0};
    float view_sway_x{0.0f};
    float view_sway_y{0.0f};
    bool stepped_mycelium_this_frame{false};
};

struct BreadcrumbStatus {
    bool placed{false};
    ChunkCoord3D chunk{};
    Vec3Mm global_mm{};
    std::string message;
};

struct BeaconStatus {
    bool active{false};
    bool path_found{false};
    std::size_t waypoint_count{0};
    float path_length_m{0.0f};
    std::string message;
};

struct InteractionResult {
    bool triggered{false};
    InteractiveKind kind{InteractiveKind::NpcExplorer};
    std::string prompt_or_status;
    std::string klatt_speech_text;
    std::int32_t voice_pitch_hz{125};
    bool gate_toggled{false};
    bool water_changed{false};
    bool item_collected{false};
    bool minecart_pushed{false};
    bool has_source_pos{false};
    Vec3Mm source_pos_mm{};
};

struct HammerStrikeResult {
    bool hit_rock{false};
    bool hit_prop{false};
    bool hit_enemy{false};
    bool defeated_enemy{false};
    bool hit_crystal{false};
    bool pending_windup{false};
    float distance_m{0.0f};
    bool hollow_behind{false};
    float wall_thickness_m{4.0f};
    bool carved_voxel{false};
    bool yielded_ore{false};
    bool triggered_collapse{false};
    float post_strike_sf{2.4f};
    float echo_distance_m{12.0f};
    ChunkCoord3D applied_chunk{};
    Vec3Mm applied_center_mm{};
    std::int32_t applied_radius_mm{0};
    std::uint32_t fracture_shard_count{0};
    std::int64_t fracture_source_volume_mm3{0};
    std::int64_t fracture_shard_volume_mm3{0};
    bool fracture_all_watertight{false};
    std::string report;
};

struct PlayMoment;

// The world that a streamer makes: its seed, and the generators that it was made with (§7.4, §16.1.3). A seed alone is
// a new world.
struct WorldSource {
    Seed128 seed{};
    config::WorldGenerator generator{config::kNewestGenerator};

    WorldSource(const Seed128& new_world) : seed(new_world) {}
    WorldSource(const world::World& w) : seed(w.Omega.master_seed), generator(w.generator()) {}
    bool operator==(const WorldSource&) const noexcept = default;
};

// Real-Time Asynchronous Infinite 3D Volumetric Chunk Streamer with 3-Tier LOD, Physics & Living Entities (§7.4)
class InfiniteWorldStreamer {
public:
    static constexpr std::size_t kDefaultInteractiveMeshCache = 448u;
    static constexpr std::size_t kDefaultInteractivePlanCache = 1024u;

    explicit InfiniteWorldStreamer(const WorldSource& source, std::uint32_t worker_threads = 0u,
                                   std::size_t max_cached_meshes = kDefaultInteractiveMeshCache,
                                   std::size_t max_cached_plans = kDefaultInteractivePlanCache);
    ~InfiniteWorldStreamer();

    // Exact integer WorldPosition of chunk center (zero <cmath>) (§7.4)
    [[nodiscard]] WorldPosition chunk_world_position(std::int64_t cx, std::int64_t cy, std::int64_t cz) const;

    // Ensures causal ChunkPlan (and deterministic chunk NPCs/fauna/mechanisms) exists in cache
    std::shared_ptr<const ChunkPlan> ensure_plan(std::int64_t cx, std::int64_t cy, std::int64_t cz);
    [[nodiscard]] bool has_cached_plan(ChunkCoord3D c, bool require_speleothems = true) const;
    void warm_plan_async(ChunkCoord3D c);
    // Pure performance hint: warms ChunkEvalAccelerator on a background worker (zero sim side effects).
    void warm_terrain_accel_async(ChunkCoord3D c);
    // Injects deterministic per-chunk worker delay (us) for live-play determinism testing (0 = disabled).
    void set_async_worker_delay_us(std::uint32_t delay_us) noexcept {
        async_worker_delay_us_.store(delay_us, std::memory_order_relaxed);
    }

    // Exact binary64 millimeter volumetric terrain SDF across 3x3x3 neighbor ChunkPlans (§2.1, §7.4, AP1-B6)
    [[nodiscard]] double eval_world_sdf_mm_exact(Vec3Mm global_mm,
                                                 const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                                 std::uint16_t* mat_id_out = nullptr) const noexcept;

    // Convenience meter wrapper delegating directly to eval_world_sdf_mm_exact (§7.4, AP2-B5/B8)
    [[nodiscard]] float eval_world_sdf_mm(Vec3Mm global_mm,
                                          const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                          std::uint16_t* mat_id_out = nullptr) const noexcept;

    // Convenience meter wrapper delegating directly to eval_world_sdf_mm
    [[nodiscard]] float eval_world_sdf_3d(double gx_m, double gy_m, double gz_m,
                                          const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                          std::uint16_t* mat_id_out = nullptr) const noexcept;

    // Populates and consumes World channels Gcal, Phi, Gamma, Hcal, V, N, M, Psi, S, Rho, and SpatialAnchorChannel A
    void sync_chunk_to_world(world::World& w, ChunkCoord3D c);
    static constexpr std::uint64_t kDcalSyncLeadTicks = 12u;
    // Applies persistent Dcal SDF edits, blazes, guidelines, sluices & doors to streamer (force_reset clears stale
    // edits on load). When deterministic_defer is true during live async play, neighbor (cheb_dist == 1) edits are
    // pre-baked on a background worker and committed strictly at sim_tick + kDcalSyncLeadTicks.
    void sync_world_edits_from_dcal(const world::World& w, bool force_reset = false, std::uint64_t sim_tick = 0u,
                                    bool deterministic_defer = false, bool far_too = false);
    // How many creatures and things have each level since the last step (§11.4 item 3), how often the books changed in
    // all, and how often they would not agree
    struct LevelCounts {
        std::array<std::uint32_t, 5> objects{};
        std::uint64_t moves{0};
        std::uint64_t not_booked{0};
    };
    [[nodiscard]] LevelCounts level_counts() const;
    // What a save holds of the streamer besides the world (§16.1.3 item 7), so that the next step after loading is the
    // one that would have come. `resume_moment` comes after `sync_world_edits_from_dcal` with `force_reset`.
    void keep_moment(PlayMoment& m);
    void resume_moment(const PlayMoment& m);
    // Creatures, things and heaps live in the world that is attached. They go with the streamer into one that has none,
    // and stay with it as they were when it is taken away: call that with null before the world itself ends.
    void set_attached_world(world::World* w);
    [[nodiscard]] bool should_trigger_piezo_flash(const world::World& w, ChunkCoord3D c);
    [[nodiscard]] static const char* chalk_blaze_symbol_name(std::uint8_t sym) noexcept;
    [[nodiscard]] static std::uint8_t chalk_blaze_symbol_from_name(std::string_view tag) noexcept;
    [[nodiscard]] std::int32_t total_guideline_paid_mm() const noexcept;
    void set_world_command_sink(std::function<void(const simulation::RecordedCommand&)> sink) {
        world_command_sink_ = std::move(sink);
    }
    void dispatch_world_command(world::World& w, simulation::RecordedCommand cmd) const {
        cmd.at_tick = w.Omega.now;
        simulation::apply_recorded_command(w, cmd);
        if (world_command_sink_) world_command_sink_(cmd);
    }
    void set_macro_shift_for_load(MacroCoord ms);
    void restore_breadcrumb(bool has_bc, ChunkCoord3D bc_chunk, Vec3Mm bc_mm);
    void restore_visited_chunks(const std::vector<ChunkCoord3D>& visited_chunks);
    void restore_authoritative_character_body(const QuantizedWorldPoint& pos, const Vec3Mm& vel_mm_s,
                                              std::uint8_t posture, std::int32_t stamina_ticks,
                                              std::int32_t pulmonary_o2_ticks, std::int32_t eye_offset_mm,
                                              bool grounded);
    [[nodiscard]] bool get_breadcrumb(ChunkCoord3D& chunk_out, Vec3Mm& mm_out) const noexcept;
    [[nodiscard]] std::vector<ChunkCoord3D> snapshot_visited_chunks() const;
    [[nodiscard]] const physics::CharacterBody& authoritative_character_body() const noexcept {
        return auth_char_body_;
    }

    // Evaluates global rock SDF at arbitrary global integer millimetre coordinate
    [[nodiscard]] float eval_world_sdf_global_mm(Vec3Mm global_mm, std::uint16_t* mat_id_out = nullptr,
                                                 bool include_speleothems = true);

    // Evaluates rock SDF at origin-chunk-local coordinates (lx, ly, lz)
    [[nodiscard]] float eval_local_sdf(float lx_m, float ly_m, float lz_m);
    // Where the picture of the player is taken from: from their eyes, but 30 cm away from rock where there is room. The
    // body keeps 16 cm only, and a sharp edge of rock is drawn up to 15 cm from where it is.
    [[nodiscard]] std::array<float, 3> view_from(float lx_m, float ly_m, float lz_m);
    [[nodiscard]] std::array<float, 3> eval_local_sdf_grad(float lx_m, float ly_m, float lz_m);

    // What the rock distance needs to know around one chunk. Queries that follow each other while nothing changes in
    // the world, like those of one movement step, share it instead of looking up 27 chunks each.
    struct CollisionSurroundings {
        ChunkCoord3D chunk{};
        std::array<std::shared_ptr<const ChunkPlan>, 27> plans{};
        std::shared_ptr<const geometry::SparseChunkVolume> edit;
        std::shared_ptr<const detail::ChunkEvalAccelerator> prepared; // Same distances as the plans, but faster
        bool serves_whole_chunk{false}; // Otherwise a plan still lacks speleothems that another point may need
        bool may_use_prepared{false};   // Only on the thread that moves the creatures: it fills itself on use
        bool has_box_domain{false};     // Optional caller-supplied box within chunk: gather once and reuse inside box
        AabbMm box_domain_mm{};
        bool for_one_movement{false}; // Until the last question nothing moves, comes or goes: `near` may be used.
        std::optional<WhatIsNear> near;
    };

    // Evaluates authoritative unified collision SDF in exact integer millimetres + binary64 math (§1.2, 1.6)
    [[nodiscard]] std::int64_t eval_collision_sdf_mm(Vec3Mm g_mm, CollisionSurroundings& around,
                                                     std::uint16_t* hit_mat_out = nullptr,
                                                     bool* near_climbable_out = nullptr, StableId ignore_entity = {});
    [[nodiscard]] std::int64_t eval_collision_sdf_mm(Vec3Mm g_mm, std::uint16_t* hit_mat_out = nullptr,
                                                     bool* near_climbable_out = nullptr, StableId ignore_entity = {});
    // What `around` knows to be near this place, or null when all has to be asked
    [[nodiscard]] const WhatIsNear* near_locked(CollisionSurroundings& around, Vec3Mm g_mm) const;
    // The distance for a route search that takes the figure of one place for a whole block (§12.3). `collision_mm` is
    // what eval_collision_sdf_mm() says there. It knows a dripstone only from 200 mm on; this one knows from afar all
    // that dripstones_around() has found once for the room in which the search goes on.
    [[nodiscard]] static std::int64_t route_distance_mm(const std::vector<AabbMm>& dripstones, Vec3Mm g_mm,
                                                        std::int64_t collision_mm);
    [[nodiscard]] std::vector<AabbMm> dripstones_around(ChunkCoord3D room);
    // Evaluates unified collision SDF (3D rock + solid 3D props, columns, timbers, closed gates, minecarts & ladders)
    [[nodiscard]] float eval_local_collision_sdf(float lx_m, float ly_m, float lz_m,
                                                 std::uint16_t* hit_mat_out = nullptr,
                                                 bool* near_climbable_out = nullptr, StableId ignore_entity = {});
    [[nodiscard]] std::array<float, 3> eval_local_collision_grad(float lx_m, float ly_m, float lz_m,
                                                                 StableId ignore_entity = {});

    // Explicitly repositions authoritative integer-mm CharacterBody from local eye coords (e.g. CLI offset / QA
    // move, 1.5)
    void sync_authoritative_body_from_local(float lx_m, float ly_m, float lz_m, const FpsControllerState& ctrl);

    // Effective water surface height in chunk-local meters (relative to plan.coord.y) & exact global mm
    [[nodiscard]] float effective_chunk_water_ly(const ChunkPlan& plan) const;
    [[nodiscard]] std::int64_t effective_chunk_water_mm(const ChunkPlan& plan) const;
    [[nodiscard]] float effective_chunk_water_y(const ChunkPlan& plan) const {
        return static_cast<float>(effective_chunk_water_mm(plan)) * 0.001f;
    }

    [[nodiscard]] WalkGroundSnapshot walk_ground_of(ChunkCoord3D chunk) const;
    [[nodiscard]] std::shared_ptr<const navigation::WalkTile> build_walk_tile(const WalkGroundSnapshot& ground,
                                                                              const WalkTileBuild& how = {});
    [[nodiscard]] const navigation::WalkMesh& walk_mesh() const noexcept { return walk_mesh_; }
    [[nodiscard]] const WalkTileNumbers& walk_tile_numbers() const noexcept { return walk_numbers_; }
    // Without tiles, creatures only have the local search. They are off until a program turns them on.
    void set_walk_tiles(bool on);
    // As a creature does that is to go there. It joins later, if the player is near enough.
    void want_walk_tile(ChunkCoord3D chunk) {
        if (!walk_residents_.contains(chunk)) walk_wanted_.insert(chunk);
    }

    // Steps 6-mode grounded/climbing/swimming/diving physics, prop collisions, fall trauma, water plunge & surge drag.
    void step_fps_controller(float& lx_m, float& ly_m, float& lz_m, FpsControllerState& ctrl, float wish_x,
                             float wish_z, float fly_y, bool sprint, bool jump, bool crouch, bool crawl, float dt_s,
                             float look_pitch_rad = 0.0f, float look_yaw_rad = 0.0f, Vec3Mm surge_drag_mN = {});

    [[nodiscard]] std::uint8_t last_breathing_gas_zone() const noexcept { return auth_char_body_.breathing_gas_zone; }
    [[nodiscard]] float last_silt_turbidity() const noexcept {
        return static_cast<float>(auth_char_body_.silt_turbidity_q16) / 65536.0f;
    }
    [[nodiscard]] std::size_t estimated_vram_bytes() const;
    [[nodiscard]] std::uint32_t main_thread_mesh_stalls() const noexcept {
        return main_thread_mesh_stalls_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint32_t main_thread_plan_stalls() const noexcept {
        return main_thread_plan_stalls_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint64_t last_commit_barrier_us() const noexcept {
        return last_commit_barrier_us_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint64_t max_commit_barrier_us() const noexcept {
        return max_commit_barrier_us_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::int32_t chunk_stalactite_drip_tips(ChunkCoord3D c) const;

    // Applies uncapped survival/combat/hazard damage and triggers death when health_hp <= 0.
    void apply_player_damage(FpsControllerState& ctrl, float dmg_hp, std::string_view cause,
                             std::optional<HitSource> source = std::nullopt);

    // Respawns fallen player at placed Checkpoint Breadcrumb (or initial Sanctum (0,0,0) if none placed).
    void respawn_player(float& lx_m, float& ly_m, float& lz_m, FpsControllerState& ctrl, bool synchronous_fill = true);

    // Records player's traversed & visually-observed walkable space into the epistemic navigation graph.
    void record_player_exploration(float lx_m, float ly_m, float lz_m, const FpsControllerState& ctrl,
                                   float cam_yaw = 0.0f, bool include_sight_fan = true);

    // Places a persistent Checkpoint Breadcrumb at the player's current location (also acts as respawn anchor).
    BreadcrumbStatus place_checkpoint_breadcrumb(float lx_m, float ly_m, float lz_m, const FpsControllerState& ctrl,
                                                 float cam_yaw = 0.0f);

    // Toggles or sets the Return Path Beacon, computing a realistic return route strictly through explored/observed
    // space.
    BeaconStatus toggle_breadcrumb_beacon(float lx_m, float ly_m, float lz_m, const FpsControllerState& ctrl,
                                          float cam_yaw = 0.0f);
    BeaconStatus set_breadcrumb_beacon_active(bool active, float lx_m, float ly_m, float lz_m,
                                              const FpsControllerState& ctrl, float cam_yaw = 0.0f);

    // Steps living 3D NPCs, troglomorphic fauna, hostile predators, rolling minecarts, and thrown flares/stones.
    void step_living_entities(float cam_lx, float cam_ly, float cam_lz, FpsControllerState& ctrl, float dt_s,
                              float* out_proj_impact_mps = nullptr, bool* out_proj_water_splash = nullptr,
                              LivingWorldAudioEvents* out_events = nullptr, float cam_yaw = 0.0f);

    // Samples live 3-zone buoyancy gas stratification (Zone 0 CO2, Zone 1 O2, Zone 2 CH4) & Hoek-Brown arch SF.
    // The air at a place in a room, for everything that burns, breathes or measures there. The room joins the world
    // when it has not yet; nothing without a world.
    [[nodiscard]] std::optional<simulation::SafetyLampReading> air_at(ChunkCoord3D c, float lx, float ly, float lz,
                                                                      bool lying = false);
    [[nodiscard]] LocalEnvironmentSample sample_local_environment(float cam_lx, float cam_ly, float cam_lz,
                                                                  const FpsControllerState& ctrl, float cam_yaw = 0.0f);

    // Anchors a forged steel piton and pays out a physical 3D taut guideline cord up to 100 m per coil (§12.3).
    bool anchor_guideline_piton(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_y, float dir_z,
                                std::int32_t* rope_remaining_mm = nullptr, std::string* out_status = nullptr);

    // Optical/gyroscopic survey transit readout immune to magnetite skarn compass deviation (§12.3).
    [[nodiscard]] std::string inspect_survey_transit(float cam_lx, float cam_ly, float cam_lz, float yaw, float pitch);

    // Context-sensitive interaction (speech, portcullis lever, sluice wheel, minecart, artifacts/maps/ore)
    [[nodiscard]] std::string peek_interaction_prompt(float cam_lx, float cam_ly, float cam_lz, float dir_x,
                                                      float dir_y, float dir_z);
    InteractionResult try_interact(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_y, float dir_z,
                                   FpsControllerState* ctrl = nullptr);
    // Distinct sluice-gate water-control toggle for QA automation and direct sluice actuation (§16.2.1, AP7-C15)
    bool toggle_nearest_sluice(float cam_lx, float cam_ly, float cam_lz, std::string* out_status = nullptr);

    // Survey hammer acoustic hollow-wall probe (< 1.8m) & live 128mm SparseChunkVolume rock/ore excavation.
    HammerStrikeResult strike_survey_hammer(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_y,
                                            float dir_z, bool excavate_rock, FpsControllerState& ctrl,
                                            bool active_arc_sweep = false);

    // Launches a physical rigid-body stone or glowing magnesium flare into the cavern.
    void throw_flare_or_stone(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_y, float dir_z,
                              bool is_flare = true);

    // Places a persistent glowing mineral/chalk survey blaze onto the facing rock wall.
    bool place_chalk_blaze(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_y, float dir_z,
                           std::uint8_t symbol = 0u);

    // Erects a floor-to-ceiling mortised timber shoring post that increases Hoek-Brown roof arch Safety Factor (+0.60
    // SF).
    bool erect_timber_shoring(float cam_lx, float cam_ly, float cam_lz, float dir_x, float dir_z,
                              std::string* out_status = nullptr);

    [[nodiscard]] std::vector<LivePhysicsProp> snapshot_physics_props() const;
    [[nodiscard]] std::size_t shoring_post_count(ChunkCoord3D c) const;
    [[nodiscard]] std::size_t active_fracture_cluster_count() const;
    [[nodiscard]] std::size_t active_fracture_shard_count() const;
    [[nodiscard]] std::uint64_t baked_talus_count() const;
    [[nodiscard]] std::int64_t last_baked_talus_volume_mm3() const;
    [[nodiscard]] std::int32_t last_baked_talus_radius_mm() const;
    [[nodiscard]] std::uint8_t dungeon_unlocked_gate_mask(ChunkCoord3D c) const;
    [[nodiscard]] std::vector<TimberShoringPost> snapshot_shoring_posts() const;

    // Extracts watertight 6-face LOD0/LOD1/LOD2 chunk mesh + closed 2-manifold props + shoreline-welded water
    [[nodiscard]] ChunkMeshEntry build_chunk_mesh(std::int64_t cx, std::int64_t cy, std::int64_t cz,
                                                  std::uint8_t lod = 0);

    // Extracts raw terrain SurfaceNetMesh (at LOD0/1/2 or HeroLOD 256 mm) with certified brick skipping (§7.2 #1)
    [[nodiscard]] geometry::SurfaceNetMesh
    extract_chunk_raw_surface(ChunkCoord3D chunk, std::uint8_t lod = 0,
                              geometry::SurfaceExtractionStats* stats_out = nullptr);
    [[nodiscard]] geometry::SurfaceNetMesh
    extract_hero_lod_region(ChunkCoord3D chunk, Vec3Mm local_origin_mm, int cells_per_axis = 16,
                            geometry::SurfaceExtractionStats* stats_out = nullptr);

    // Near-field 256 mm HeroLOD extracted presentation mesh for active origin chunk (§7.2 #1)
    struct HeroLodMeshEntry {
        ChunkCoord3D coord{};
        Vec3Mm local_origin_mm{};
        std::uint64_t edit_epoch{0};
        std::optional<Vec3Mm> changed_around_mm; // In changed rock the patch lies around the player, and here is where
        std::vector<render::GpuPresentationVertex> vertices;
        std::vector<std::uint32_t> indices;
    };

    // Compacts a chunk's Dcal edit chain into authoritative SparseChunkVolume bricks when chain length > 64 (§7.1 #2)
    bool compact_chunk_deltas(world::World& w, ChunkCoord3D c);
    bool compact_overflowing_dcal_chunks(world::World& w);
    [[nodiscard]] HeroLodMeshEntry build_hero_lod_mesh_entry(ChunkCoord3D c, std::optional<Vec3Mm> changed_around_mm);
    [[nodiscard]] std::size_t resident_hero_lod_vertex_count() const;

    // In frames, workers prepare what later steps need; otherwise each step has all of it done before it goes on.
    // `update_player` sets this for the steps after it.
    void run_in_frames(bool on) noexcept { in_async_frame_loop_.store(on, std::memory_order_relaxed); }

    // Updates player position with seamless 3D (X, Y, Z) floating-origin rebasing & 3-tier async LOD streaming (§3.5.1)
    bool update_player(float& lx_m, float& ly_m, float& lz_m, float vx_mps = 0.0f, float vy_mps = 0.0f,
                       float vz_mps = 0.0f, bool synchronous_fill = false, bool immediate_neighbors_only = false);

    // Where the player looks, as a direction of length 1: what lies there is loaded first (§7.4 #1).
    void look_along(float x, float y, float z) noexcept { look_ = {x, y, z}; }

    // Waits for any in-flight async chunk jobs and commits them to the mesh cache
    void flush_streaming();

    // Teleport to exact chunk (cx, cy, cz) and ground player safely on dry floor / shore
    void teleport_to_chunk(std::int64_t cx, std::int64_t cy, std::int64_t cz, float& lx_m, float& ly_m, float& lz_m,
                           bool synchronous_fill = true, bool immediate_neighbors_only = false);

    // Shifts unbounded 1,073.74 km MacroCoord tectonic province (§7.4); preserves active state when
    // preserve_state=true
    void shift_macro(std::int64_t dmx, std::int64_t dmy, std::int64_t dmz, bool preserve_state = false);

    // Enqueues a non-blocking background mesh rebuild for a modified chunk (AP2-C19)
    void enqueue_chunk_mesh_rebuild(ChunkCoord3D c, std::uint8_t lod = 0u);

    // Appends persistent SDF edit delta into Dcal sparse bricks for a chunk and invalidates its meshes
    void apply_chunk_edit(ChunkCoord3D c, const geometry::SdfEditDelta& delta);
    struct EditMemory {
        std::size_t chunks{0}, bytes{0};               // With all their voxels
        std::size_t packed_chunks{0}, packed_bytes{0}; // Far from the player
    };
    [[nodiscard]] EditMemory edit_memory() const;
    void reset_chunk_edits(ChunkCoord3D c, const std::vector<geometry::SdfEditDelta>& edits);

    // Gathers frustum-culled 3x3x3 LOD0 + 5x5x5 LOD1 + 7x7x7 LOD2 meshes, frontier caps, live 3D NPCs/fauna,
    // operable mechanisms, water, flares, and optional 1st-person held Davy lamp & survey hammer.
    void build_render_scene(float time_s, float cam_lx, float cam_ly, float cam_lz, float ch4_halo, float piezo_flash,
                            float silt_turbidity, float shade_mode,
                            std::vector<render::GpuPresentationVertex>& verts_out,
                            std::vector<std::uint32_t>& indices_out, render::SceneLightsUbo& lights_out,
                            std::uint32_t* shadow_index_count_out = nullptr,
                            const std::array<float, 16>* view_proj_cull = nullptr,
                            const FpsControllerState* viewmodel_ctrl = nullptr, float cam_yaw = 0.0f,
                            float cam_pitch = 0.0f, const ScenePresentationOptions* pres_opts = nullptr);

    void set_max_cached_meshes(std::size_t max_meshes);
    void set_cache_budgets(std::size_t max_meshes, std::size_t max_plans);

    // Multi-slice 2D/3D underground radar (§15.5)
    [[nodiscard]] std::vector<ChunkMapEntry> map_snapshot(int radius = 3, std::int64_t slice_dy = 0);
    // The creatures and props of the 5x5 chunks around the player join in the next world steps, the nearest first
    void register_spawn_window();

    [[nodiscard]] ChunkCoord3D origin_chunk() const noexcept {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        return origin_chunk_;
    }
    [[nodiscard]] MacroCoord macro_shift() const noexcept { return macro_shift_; }
    [[nodiscard]] std::uint64_t rebase_events() const noexcept {
        return rebase_events_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint64_t total_chunks_generated() const noexcept {
        return total_chunks_generated_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint64_t evicted_meshes() const noexcept {
        return evicted_meshes_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint64_t prefetch_gamma_g_hits() const noexcept {
        return prefetch_gamma_g_hits_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] LodRenderStats last_lod_stats() const noexcept { return last_lod_stats_; }
    [[nodiscard]] std::size_t cached_mesh_count() const;
    // For measurements: what there is to draw of a chunk, and a body at rest at the origin that looks to -Z
    [[nodiscard]] MeshPresence mesh_presence(ChunkCoord3D c) const;
    [[nodiscard]] std::shared_ptr<const ChunkMeshEntry> resident_mesh(ChunkCoord3D c, std::uint8_t lod) const;
    // Draws this instead of what there is to draw of its chunk: for a fault that is put in on purpose
    void put_mesh(std::shared_ptr<ChunkMeshEntry> mesh);
    [[nodiscard]] std::vector<render::GpuPresentationVertex> body_at_rest(InteractiveKind kind, std::uint8_t subtype);
    [[nodiscard]] std::vector<world::RubbleHeap> snapshot_rubble_heaps() const;
    [[nodiscard]] RockCells rock_cells(ChunkCoord3D c);
    // Who and what a chunk begins with. Only for a streamer in which nobody plays: it goes there for it.
    [[nodiscard]] std::vector<WorldInteractiveEntity> planned_inhabitants(ChunkCoord3D c);
    [[nodiscard]] std::vector<LightSource> planned_lights(ChunkCoord3D c);
    // What shines now where the player is, from the chunks whose lights a picture can have
    [[nodiscard]] std::vector<LightSource> light_sources() const;
    [[nodiscard]] std::size_t cached_plan_count() const;
    [[nodiscard]] std::size_t active_entity_count() const;
    [[nodiscard]] std::size_t talus_mound_count() const {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        return population().heaps.size();
    }
    [[nodiscard]] std::size_t prebaked_dcal_count() const {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        return prebaked_dcal_.size();
    }
    [[nodiscard]] std::vector<WorldInteractiveEntity> snapshot_entities() const;
    // As ScenePresentationOptions::between_steps. None: nothing moved this body since it appeared.
    [[nodiscard]] std::optional<BodyInPicture> body_in_picture(StableId id, float between_steps) const;
    [[nodiscard]] const PerceptionStats& last_perception() const noexcept { return last_perception_; }
    [[nodiscard]] LiveStateHashes live_state_hashes() const;
    [[nodiscard]] bool has_checkpoint_breadcrumb() const noexcept;
    [[nodiscard]] bool is_breadcrumb_beacon_active() const noexcept;
    [[nodiscard]] std::size_t active_beacon_waypoint_count() const;
    [[nodiscard]] float active_beacon_distance_m() const;
    [[nodiscard]] std::size_t explored_node_count() const;
    [[nodiscard]] std::vector<Vec3Mm> snapshot_explored_node_positions() const;
    // Computes portal-graph acoustic propagation (path distance, bends, closed doors & listener-relative azimuth)
    // (§15.2, AP6-D26/D27)
    [[nodiscard]] PortalAcousticPath estimate_portal_acoustic_path(float listener_lx, float listener_ly,
                                                                   float listener_lz, float listener_yaw,
                                                                   Vec3Mm source_global_mm);
    void set_portcullis_open_state(ChunkCoord3D c, bool open); // At once, without the way there

    // Bitmask and counts of all 27 canonical 3D recipes instanced across built meshes & scenes (§13.1, AP6-D29)
    [[nodiscard]] std::array<std::uint32_t, 27> snapshot_template_instance_counts() const noexcept;
    [[nodiscard]] std::uint32_t last_scene_template_mask() const noexcept { return last_scene_template_mask_; }
    void reset_template_instance_counts() noexcept;

    [[nodiscard]] const Seed128& master_seed() const noexcept { return source_.seed; }
    // Everything that is different in new worlds asks here which generators made this one.
    [[nodiscard]] config::WorldGenerator generator() const noexcept { return source_.generator; }
    [[nodiscard]] bool makes(const world::World& w) const noexcept { return source_ == WorldSource(w); }
    [[nodiscard]] const WorldKey& world_key() const noexcept { return world_key_; }
    [[nodiscard]] std::shared_ptr<const generation::speleogenesis::RegionCaveNetwork>
    ensure_region_network(generation::speleogenesis::RegionCoord region, std::uint32_t vertical_profile_id = 2u);
    [[nodiscard]] std::shared_ptr<const generation::speleogenesis::RegionCaveNetwork>
    ensure_region_network_with_counts(generation::speleogenesis::RegionCoord region, std::uint32_t vertical_profile_id,
                                      std::size_t& gamma_s_edges_out, std::size_t& gamma_g_edges_out,
                                      std::size_t& gamma_n_walk_edges_out);
    [[nodiscard]] std::shared_ptr<const generation::speleogenesis::DistrictCaveNetwork>
    ensure_district_network(DistrictCoord3D district, const generation::speleogenesis::RegionCaveNetwork& region_net);
    [[nodiscard]] generation::speleogenesis::RegionCoord region_of(ChunkCoord3D c) const noexcept;
    [[nodiscard]] std::uint32_t profile_of_region(generation::speleogenesis::RegionCoord region);
    // The one whose box comes within 16 m of the chunk
    [[nodiscard]] MegaCavernVaultSpec great_cavern_at(const generation::speleogenesis::RegionCaveNetwork& net,
                                                      ChunkCoord3D c) const noexcept;

private:
    struct ExploredNavNode {
        Vec3Mm pos_mm{};
        bool climb_or_swim{false};
        std::vector<std::uint32_t> neighbors;
    };
    struct MeshKey {
        ChunkCoord3D c{};
        std::uint8_t lod{0};
        friend constexpr bool operator==(MeshKey, MeshKey) noexcept = default;
        friend constexpr auto operator<=>(MeshKey, MeshKey) noexcept = default;
    };

    // Canonical recipe indices matching media::geometry::canonical_subject_recipes() rows 0..26 (§13.1)
    static constexpr std::size_t kTplLantern = 0u;
    static constexpr std::size_t kTplSafetyLamp = 1u;
    static constexpr std::size_t kTplCeramicMug = 2u;
    static constexpr std::size_t kTplSurveyHammer = 3u;
    static constexpr std::size_t kTplSurveyTransit = 4u;
    static constexpr std::size_t kTplVotiveAmulet = 5u;
    static constexpr std::size_t kTplLampOil = 6u;
    static constexpr std::size_t kTplClimbPiton = 7u;
    static constexpr std::size_t kTplParchmentMap = 8u;
    static constexpr std::size_t kTplSluiceWheel = 9u;
    static constexpr std::size_t kTplMinecart = 10u;
    static constexpr std::size_t kTplCrystal = 11u;
    static constexpr std::size_t kTplSeleniteBeam = 12u;
    static constexpr std::size_t kTplBasalt = 13u;
    static constexpr std::size_t kTplSandstone = 14u;
    static constexpr std::size_t kTplOreLump = 15u;
    static constexpr std::size_t kTplGlowFlora = 16u;
    static constexpr std::size_t kTplMycelialCord = 17u;
    static constexpr std::size_t kTplCaveBat = 18u;
    static constexpr std::size_t kTplCaveSalamander = 19u;
    static constexpr std::size_t kTplCaveCricket = 20u;
    static constexpr std::size_t kTplCaveIsopod = 21u;
    static constexpr std::size_t kTplBlindCavefish = 22u;
    static constexpr std::size_t kTplSnareGlowworm = 23u;
    static constexpr std::size_t kTplXpbdBanner = 24u;
    static constexpr std::size_t kTplDamagedLimestone = 25u;
    static constexpr std::size_t kTplDamagedMetal = 26u;

    struct SubjectGpuTemplate {
        std::vector<render::GpuPresentationVertex> verts;
        std::vector<std::uint32_t> indices;
        std::vector<std::array<std::uint8_t, 4>> bone_idx;
        std::vector<std::array<float, 4>> bone_w;
        std::array<std::array<float, 3>, 4> bone_pivots_m{};
        std::map<std::string, std::array<float, 3>> anchors_m;
        std::uint8_t material_class{0};

        [[nodiscard]] std::array<float, 3> anchor_or(std::string_view name, std::array<float, 3> fallback = {
                                                                                0.0f, 0.0f, 0.0f}) const noexcept {
            if (auto it = anchors_m.find(std::string(name)); it != anchors_m.end()) return it->second;
            return fallback;
        }
    };

    void record_template_instance(std::size_t tpl_idx, std::uint32_t* mask_out = nullptr) const noexcept {
        if (tpl_idx < 27u) {
            template_inst_counts_[tpl_idx].fetch_add(1u, std::memory_order_relaxed);
            if (mask_out) *mask_out |= (1u << tpl_idx);
        }
    }

    void init_subject_templates();
    void spawn_chunk_entities_locked(std::shared_ptr<const ChunkPlan>& planned);
    // A portcullis has one state, whichever lever or emblem moved it, and one entry in the save (§10.2)
    [[nodiscard]] std::uint64_t entity_id_base(ChunkCoord3D c) const noexcept;
    [[nodiscard]] StableId gate_entry_id(ChunkCoord3D c) const noexcept;
    [[nodiscard]] bool gate_open_locked(ChunkCoord3D c) const; // Where it stands or is going
    void set_gate_open_locked(ChunkCoord3D c, bool open);
    void start_gate_locked(ChunkCoord3D c, bool open);
    // It moves for 1.5 s and counts as shut for creatures, sound and routes until it is fully open
    [[nodiscard]] std::int64_t gate_way_us_locked(ChunkCoord3D c) const;
    [[nodiscard]] std::map<ChunkCoord3D, bool> fully_open_gates_locked() const;
    void step_gates(Vec3Mm player_mm, const FpsControllerState& ctrl, float dt, LivingWorldAudioEvents* events);
    friend struct GateTestAccess;
    [[nodiscard]] bool creature_in_gate_locked(const SolidColliderMm& shut, ChunkCoord3D c) const;
    void hold_gates_over_bodies();
    [[nodiscard]] static StableId id_before_3_5(StableId id) noexcept;
    [[nodiscard]] static bool is_gate_emblem(const WorldInteractiveEntity& e) noexcept;
    static void restore_saved_state(const world::World& w, WorldInteractiveEntity& e);
    [[nodiscard]] std::optional<bool> saved_gate_open_locked(const world::World& w, ChunkCoord3D c) const;
    void evict_distant_entities_locked();
    // Rooms whose creatures and things are here: those around the player, and those from which one strayed to there
    static constexpr std::int64_t kRoomsAround = 2;
    [[nodiscard]] bool belongs_here_locked(ChunkCoord3D room) const;
    void find_strays_locked();
    void assign_levels_locked(Vec3Mm player_mm);
    void take_saved_levels_locked();
    [[nodiscard]] std::map<ChunkCoord3D, std::vector<std::uint8_t>> saved_levels_locked() const;
    struct RoomHerds {
        ChunkCoord3D room{}; // Counted from the middle of the world, whatever the province
        std::array<simulation::AnimalCount, 12> animals{}; // By species

        friend bool operator==(const RoomHerds&, const RoomHerds&) = default;
    };
    [[nodiscard]] std::vector<RoomHerds> count_herds_locked() const;
    void book_levels_locked();
    void take_up_rooms(const PlayMoment& m);
    void take_up_falls(const PlayMoment& m);
    void sort_canonical_entities_and_props_locked();
    void pend_spawn_window_locked();
    void pend_room_looked_at_locked(ChunkCoord3D room);
    void ask_for_rooms_locked(std::vector<ChunkCoord3D>& now, std::vector<ChunkCoord3D>& later);
    void reconcile_spawn_window_locked();
    void flush_pending_spawns_locked(bool drain_all = false);
    void release_in_flight_mesh_locked(const MeshKey& mk);
    void outdate_meshes_locked(ChunkCoord3D c);
    bool make_room_for_locked(world::streaming::StreamableKind kind);
    void drop_outdated_meshes_locked();
    void evict_mesh_locked(const MeshKey& mk, std::vector<std::shared_ptr<ChunkMeshEntry>>* deferred);
    [[nodiscard]] bool in_use_locked(const MeshKey& mk) const;
    [[nodiscard]] std::shared_ptr<ChunkMeshEntry> mesh_to_draw_locked(ChunkCoord3D c, int shell) const;
    [[nodiscard]] std::shared_ptr<const geometry::SparseChunkVolume> edits_of_locked(ChunkCoord3D c) const;
    void put_edits_locked(ChunkCoord3D c, std::shared_ptr<const geometry::SparseChunkVolume> edits);
    void unpacked_locked(ChunkCoord3D c, std::shared_ptr<const geometry::SparseChunkVolume> edits) const;
    [[nodiscard]] static std::shared_ptr<const geometry::SparseChunkVolume> unpack_edits(const PackedEdits& packed);
    [[nodiscard]] EditsAround edits_around_locked(ChunkCoord3D c) const;
    [[nodiscard]] static bool unpack_around(EditsAround& around); // Says if there is any
    void pack_far_edits();

    // Where the player is, when the rock there or less than a metre beside them was changed. In cells of a metre a hole
    // is not as wide as it is, so that they would look through the rock from inside it. The fine patch lies there
    // instead.
    [[nodiscard]] std::optional<Vec3Mm> changed_rock_around_locked(float lx_m, float ly_m, float lz_m) const;
    [[nodiscard]] bool has_fine_patch_locked() const; // The one that belongs to where the player is
    void evict_lru_locked(std::vector<std::shared_ptr<ChunkMeshEntry>>* deferred_meshes = nullptr,
                          std::vector<std::shared_ptr<const ChunkPlan>>* deferred_plans = nullptr);
    std::shared_ptr<const ChunkPlan> build_plan_core(std::int64_t cx, std::int64_t cy, std::int64_t cz,
                                                     const AabbMm* speleo_domain_mm, bool size_gate);
    std::shared_ptr<const ChunkPlan> ensure_plan_impl(std::int64_t cx, std::int64_t cy, std::int64_t cz,
                                                      const AabbMm* speleo_domain_mm,
                                                      bool register_pending_spawn = true);
    void maybe_delay_async_worker(ChunkCoord3D c) const noexcept;
    void populate_plan_speleothems(ChunkPlan& plan) const;
    // `vault` is the great cavern that cuts through the room, also where the plan does not hold it.
    void plan_roof_care(ChunkPlan& plan, const MegaCavernVaultSpec& vault) const;
    std::array<std::shared_ptr<const ChunkPlan>, 27> gather_neighbors_3x3x3(std::int64_t cx, std::int64_t cy,
                                                                            std::int64_t cz);
    std::array<std::shared_ptr<const ChunkPlan>, 27> gather_neighbors_3x3x3_for_domain(std::int64_t cx, std::int64_t cy,
                                                                                       std::int64_t cz,
                                                                                       const AabbMm* speleo_domain_mm,
                                                                                       bool require_self_speleothems);
    // To the rock, with what was dug in `room`. `plans` are those of the room and of its neighbours.
    [[nodiscard]] double rock_distance_mm(Vec3Mm global_mm, ChunkCoord3D room,
                                          const std::array<std::shared_ptr<const ChunkPlan>, 27>& plans,
                                          const geometry::SparseChunkVolume* dug, std::uint16_t* mat_id_out = nullptr,
                                          bool include_speleothems = true) const noexcept;

    struct PrebakedDcalBatch {
        MacroCoord macro_shift{};
        std::size_t base_count{0};
        std::size_t target_count{0};
        std::vector<std::pair<ChunkCoord3D, std::shared_ptr<const geometry::SparseChunkVolume>>> base_vols;
        std::vector<std::pair<ChunkCoord3D, std::shared_ptr<geometry::SparseChunkVolume>>> staged_vols;
        std::vector<ChunkCoord3D> halo_chunks;
    };
    PrebakedDcalBatch compute_dcal_batch_pure(
        ChunkCoord3D cc, MacroCoord macro_snap, std::size_t base_count,
        const std::vector<geometry::SdfEditDelta>& pending_edits,
        const std::vector<std::pair<ChunkCoord3D, std::shared_ptr<const geometry::SparseChunkVolume>>>& base_vols);
    std::shared_ptr<const detail::ChunkEvalAccelerator>
    find_terrain_accel(ChunkCoord3D cc, MacroCoord macro_snap,
                       const std::array<std::shared_ptr<const ChunkPlan>, 27>& nb);
    std::shared_ptr<const detail::ChunkEvalAccelerator> get_or_build_terrain_accel(ChunkCoord3D cc,
                                                                                   MacroCoord macro_snap);
    std::uint32_t insert_explored_node(Vec3Mm pos_mm, bool climb_or_swim);
    void visit_room_at(Vec3Mm place_mm);
    BeaconStatus recompute_beacon_path(Vec3Mm player_mm);
    // Brings the portcullis states into Gamma and the route graph up to date with it (§12.3).
    void refresh_route_graph(world::World& w);
    // The passage as planned, with its portcullis: for chunks that have not joined Gamma yet.
    [[nodiscard]] std::uint16_t planned_portal_mask(ChunkCoord3D from, int axis, int dir);
    void spawn_fracture_shard_props_locked(ChunkCoord3D hc, std::uint32_t cluster_id,
                                           std::span<const physics::JoltShardState> shards,
                                           std::size_t most_things = 512u);
    void apply_edits_from(ChunkCoord3D c, const std::vector<geometry::SdfEditDelta>& edits, std::size_t first);
    void catch_up_with_edits(ChunkCoord3D c);
    // A slab that has come loose in a room
    struct LooseRock {
        StableId id{};
        ChunkCoord3D chunk{};
        Vec3Mm middle_mm{}; // In the chunk
        Vec3Mm half_mm{};
        Vec3Mm target_mm{}; // In the world, on the floor
        std::int32_t density_kg_m3{2600};
        bool is_rockburst{false};
        bool undermined{false}; // By the hammer, in this step
    };
    struct FallingPieces {
        std::uint32_t cluster_id{0}, count{0};
        std::int64_t source_volume_mm3{0}, volume_mm3{0};
        bool all_watertight{false};
    };
    struct FallPlace {
        Vec3Mm roof_mm{};
        std::int64_t floor_mm{0};
    };
    [[nodiscard]] std::optional<std::int64_t> rock_along_y(Vec3Mm from_mm, std::int64_t to, std::int64_t reach_mm,
                                                           CollisionSurroundings& around);
    [[nodiscard]] std::optional<FallPlace> fall_place(const ChunkPlan& plan, Vec3Mm air_mm,
                                                      std::int64_t least_height_mm, CollisionSurroundings& around);
    void set_roof_slab(LooseRock& rock, const FallPlace& place) const noexcept;
    [[nodiscard]] static Vec3Mm burst_velocity_mm_s(const AabbMm& slab_mm, Vec3Mm target_mm) noexcept;
    FallingPieces let_fall(const LooseRock& rock, WorldTime now);
    void lay_down(const LooseRock& rock, WorldTime now);
    void bring_down_roofs();
    // History knows the rooms that a roof fell in or that were stormed, but not their floors. From edit `first` on its
    // heaps come to lie in them, beside the ways (§6.3, §10.1.1).
    void lay_heaps_down(world::World& w, ChunkCoord3D c, std::size_t first);
    // A piece that is still falling hurts whoever is under it, and the cloud of a fall settles.
    void fall_on_player(Vec3Mm player_mm, FpsControllerState& ctrl, float dt, LivingWorldAudioEvents* out_events);
    void add_heap_locked(ChunkCoord3D chunk, Vec3Mm at_mm, std::int64_t radius_mm);
    bool set_off_firedamp(Vec3Mm at_mm);
    void feel_blasts(Vec3Mm body_mm, FpsControllerState& ctrl, LivingWorldAudioEvents* out_events);
    void commit_baked_talus_to_world(ChunkCoord3D chunk, StableId collapse_id, const geometry::SdfEditDelta& talus_edit,
                                     Vec3Mm talus_world_mm, std::uint32_t cluster_id, bool enqueue_rebuilds = true);

    WorldSource source_;
    bool history_lies_{true}; // False from when a world is attached until its first room joins
    WorldKey world_key_{};
    generation::geology::GeologyContext geo_ctx_{};
    JobSystem jobs_;
    world::streaming::StreamDirector director_;
    std::map<ChunkCoord3D, world::streaming::PortalConnectivityMask> openings_; // By the place in the whole world
    ChunkCoord3D openings_around_{};

    MacroCoord macro_shift_{};
    ChunkCoord3D origin_chunk_{0, 0, 0};
    std::size_t max_cached_meshes_{kDefaultInteractiveMeshCache};
    std::size_t max_cached_plans_{kDefaultInteractivePlanCache};

    // All 27 pre-compiled canonical procedural 3D meshes (§13.1) with 12-class PBR atlas UVs, skinning & anchors
    struct SharedSubjectTemplates {
        std::shared_ptr<const std::array<SubjectGpuTemplate, 27>> ptr;
        [[nodiscard]] const SubjectGpuTemplate& operator[](std::size_t idx) const noexcept {
            static const SubjectGpuTemplate kEmpty{};
            return ptr ? (*ptr)[idx] : kEmpty;
        }
    };
    mutable std::once_flag subject_tpl_once_{};
    SharedSubjectTemplates subject_templates_{};
    mutable std::array<std::atomic<std::uint32_t>, 27> template_inst_counts_{};
    std::uint32_t last_scene_template_mask_{0};

    world::World* attached_world_{nullptr};
    // Of creatures, things and heaps, while there is no world
    world::Population own_population_;
    [[nodiscard]] world::Population& population() noexcept {
        return attached_world_ != nullptr ? attached_world_->E.population : own_population_;
    }
    [[nodiscard]] const world::Population& population() const noexcept {
        return attached_world_ != nullptr ? attached_world_->E.population : own_population_;
    }
    std::function<void(const simulation::RecordedCommand&)> world_command_sink_{};

    mutable std::mutex region_net_mtx_;
    struct CachedRegionEntry {
        std::shared_ptr<const generation::speleogenesis::RegionCaveNetwork> net;
        std::shared_ptr<const generation::speleogenesis::ConnectivityGraphView> gamma_g;
        std::size_t gamma_s_edges{0};
        std::size_t gamma_g_edges{0};
        std::size_t gamma_n_walk_edges{0};
        bool main_thread_visible{false};
    };
    struct RegionProfileEntry {
        std::uint32_t profile{0};
        bool main_thread_visible{false};
    };
    std::map<std::pair<generation::speleogenesis::RegionCoord, std::uint32_t>, CachedRegionEntry> region_net_cache_;
    std::vector<std::pair<generation::speleogenesis::RegionCoord, std::uint32_t>> region_net_lru_;
    std::map<generation::speleogenesis::RegionCoord, RegionProfileEntry> region_profile_cache_;

    mutable std::mutex district_net_mtx_;
    std::map<std::pair<DistrictCoord3D, std::uint32_t>,
             std::shared_ptr<const generation::speleogenesis::DistrictCaveNetwork>>
        district_net_cache_;
    std::vector<std::pair<DistrictCoord3D, std::uint32_t>> district_net_lru_;

    static constexpr std::size_t kMaxTerrainAccelCache = 64u;
    struct CachedTerrainAccelEntry {
        MacroCoord macro_shift{};
        std::array<const ChunkPlan*, 27> nb_ptrs{};
        std::array<std::size_t, 27> nb_speleo_counts{};
        std::shared_ptr<const detail::ChunkEvalAccelerator> accel;
        std::uint64_t access_seq{0};
        std::uint64_t verified_plan_epoch{0};
    };
    mutable std::mutex terrain_accel_mtx_;
    std::map<ChunkCoord3D, CachedTerrainAccelEntry> terrain_accel_cache_;
    std::uint64_t terrain_accel_seq_{0};
    std::atomic<std::uint64_t> plan_state_epoch_{1u};

    mutable std::mutex fracture_mtx_;
    mutable std::mutex edit_apply_mtx_;
    mutable std::mutex cache_mtx_;
    struct PlanCacheSlot {
        std::shared_ptr<const ChunkPlan> plan;
        std::uint64_t last_used_frame{0};
        std::uint64_t last_access_seq{0};
    };
    std::map<ChunkCoord3D, PlanCacheSlot> plans_;
    std::uint64_t plan_access_seq_{0};
    std::map<ChunkCoord3D, bool> spawned_entity_chunks_;
    std::set<ChunkCoord3D> rooms_of_strays_;
    std::map<ChunkCoord3D, std::vector<std::uint8_t>> levels_to_come_; // From a save, until its rooms are here
    std::vector<simulation::RealizationCandidate> level_candidates_;
    simulation::RealizationBudgets level_budgets_{};
    std::vector<RoomHerds> herds_; // As they are booked
    LevelCounts level_counts_{};
    std::map<ChunkCoord3D, bool> gate_open_states_;
    std::map<ChunkCoord3D, std::int64_t> gates_moving_; // How much of its way up each has behind it, in microseconds
    std::map<ChunkCoord3D, bool> gates_in_gamma_;
    navigation::HierNavGraph route_graph_;
    PerceptionStats last_perception_{};
    std::map<ChunkCoord3D, SoundRoom> sound_rooms_;
    struct CachedSoundNetKeyEntry {
        ChunkCoord3D chunk{};
        std::uint64_t edit_epoch{0};
        bool gate_shut{false};
        bool operator==(const CachedSoundNetKeyEntry&) const noexcept = default;
    };
    std::vector<CachedSoundNetKeyEntry> cached_sound_net_key_;
    MacroCoord cached_sound_net_macro_{};
    SoundNet cached_sound_net_{};
    bool has_cached_sound_net_{false};
    std::array<simulation::SoundBandsDb, 4> recent_sounds_{}; // Of the player, in the last four steps,
    std::array<bool, 4> recent_web_steps_{};                  // and whether it stepped on a web of cords
    std::uint64_t senses_step_{0};

    // Walkable tiles of the chunks where creatures go (§12.3.1). A lane builds one tile at a time. A tile joins in the
    // step that was fixed when its build began, so all machines have the same tiles in the same step.
    struct WalkTask {
        WalkGroundSnapshot ground;
        WalkTileBuild how;
        std::uint64_t due_step{0};
        std::vector<AabbMm> changed_mm; // Since the build began
        std::atomic<bool> unwanted{false};
        // With walk_mtx_
        bool done{false};
        double build_ms{0.0};
        std::shared_ptr<const navigation::WalkTile> tile;
        std::shared_ptr<const WalkTileBase> base;
    };
    struct WalkLane {
        std::shared_ptr<WalkTask> task;
        bool taken{false}; // By its thread
        std::thread worker;
    };
    struct WalkResident {
        std::shared_ptr<const WalkTileBase> base;
        std::array<float, 27> water_rise_m{};
        std::vector<AabbMm> changed_mm; // Not in the tile yet
        bool water_changed{false};
    };
    void notice_changed_ground();
    void step_walk_tiles(ChunkCoord3D here); // With the chunk of the player
    void forget_walk_tiles();
    // With `water_rise_m`: the water as it was when the build of the tile once began
    void begin_walk_task(WalkLane& lane, ChunkCoord3D chunk, std::uint64_t lead_steps,
                         const std::array<float, 27>* water_rise_m = nullptr);
    void drop_walk_task(WalkLane& lane);
    void find_bases_of_walk_tiles(ChunkCoord3D here);
    void work_in_walk_lane(WalkLane& lane);
    [[nodiscard]] bool walk_water_changed(ChunkCoord3D chunk, const std::array<float, 27>& rise_m) const;
    bool walk_tiles_on_{false};
    navigation::WalkMesh walk_mesh_;
    std::map<ChunkCoord3D, WalkResident> walk_residents_;
    std::set<ChunkCoord3D> walk_wanted_;
    mutable std::map<ChunkCoord3D, std::shared_ptr<const geometry::SparseChunkVolume>> walk_edits_seen_;
    WalkTileNumbers walk_numbers_;
    std::mutex walk_mtx_;
    std::condition_variable walk_cv_;
    bool walk_stop_{false};
    // For new tiles, for tiles whose ground has changed, and for the bases of tiles that came from a save
    std::array<WalkLane, 3> walk_lanes_;
    std::uint64_t gates_seen_version_{0};
    std::map<ChunkCoord3D, std::uint8_t> dungeon_unlocked_gate_mask_;
    std::map<ChunkCoord3D, float> sluice_water_deltas_;
    std::map<ChunkCoord3D, float> sluice_target_deltas_;
    std::map<ChunkCoord3D, float> sluice_built_deltas_;
    std::map<ChunkCoord3D, std::uint32_t> chunk_excavations_;
    std::map<ChunkCoord3D, std::uint32_t> chunk_shoring_count_;
    std::map<ChunkCoord3D, bool> chunk_collapsed_;
    struct LiveClusterEntry {
        std::uint32_t cluster_id{0};
        StableId collapse_id{};
        ChunkCoord3D chunk{};
        Vec3Mm breakout_local_mm{};
        std::int32_t breakout_radius_mm{0};
        std::unique_ptr<simulation::structure::LiveFractureDebris> debris;
        std::uint32_t steps{0}; // That it has been falling for
        bool hit_player{false}; // Once at most
    };
    // The cloud under a fall, in worlds of 3.7.0 and later. It is only a picture, and no save has it.
    struct FallDust {
        Vec3Mm roof_mm{};
        std::int64_t floor_mm{0};
        float age_s{0.0f};
        bool heard{false};
    };
    static constexpr float kFallDustSeconds = 6.0f;
    std::vector<FallDust> fall_dust_;
    std::vector<LiveClusterEntry> active_fracture_debris_;
    std::uint32_t next_fracture_cluster_id_{1};
    std::uint64_t baked_talus_count_{0};
    std::int64_t last_baked_talus_volume_mm3_{0};
    std::int32_t last_baked_talus_radius_mm_{0};
    std::vector<TimberShoringPost> shoring_posts_;
    std::vector<SparkBurstParticle> spark_particles_;
    std::uint32_t next_phys_prop_id_{1};
    std::vector<ThrownProjectile> projectiles_;
    std::uint64_t blasts_felt_up_to_{0}; // The first event of the world that no step has looked at
    struct FollowedBody {
        StableId id{};
        BodyInPicture from{}, to{};
        float mps{0.0f}; // Over the ground
    };
    std::vector<FollowedBody> followed_; // Of the last step, for the pictures until the next; by id
    void follow_bodies_locked(float dt);
    [[nodiscard]] const FollowedBody* followed_body_locked(StableId id) const;
    [[nodiscard]] std::optional<BodyInPicture> body_in_picture_locked(StableId id, float between_steps) const;
    std::vector<ChalkBlazeMark> chalk_blazes_;
    std::uint64_t next_chalk_blaze_seq_{1};
    std::vector<GuidelineAnchor> guideline_anchors_;

    // Epistemic Explored-Space Graph + Checkpoint Breadcrumb & Return Beacon
    std::vector<ExploredNavNode> explored_nodes_;
    float explore_sight_timer_s_{0.0f};
    float beacon_refresh_timer_s_{0.0f};
    bool has_breadcrumb_{false};
    bool beacon_active_{false};
    ChunkCoord3D breadcrumb_chunk_{0, 0, 0};
    Vec3Mm breadcrumb_mm_{};
    std::vector<Vec3Mm> beacon_path_mm_;
    float beacon_path_length_m_{0.0f};

    std::map<MeshKey, std::shared_ptr<ChunkMeshEntry>> meshes_;
    // Meshes of chunks whose rock has changed since: drawn until the new one is there (§7.4 #1)
    std::map<MeshKey, std::shared_ptr<ChunkMeshEntry>> outdated_meshes_;
    std::vector<render::RenderChunkMeshKey> pending_gpu_evictions_;
    bool pending_gpu_clear_all_{false};
    std::array<float, 3> look_{}; // Of the thread that plays
    struct InFlightMeshState {
        std::uint64_t latest_epoch{0};
        std::uint32_t active_jobs{0};
    };
    std::map<MeshKey, InFlightMeshState> in_flight_;
    std::map<MeshKey, std::uint64_t> mesh_last_request_frame_;
    std::set<ChunkCoord3D> in_flight_plans_;
    std::set<ChunkCoord3D> in_flight_terrain_accels_;
    std::set<ChunkCoord3D> in_flight_dcal_prebakes_;
    std::map<ChunkCoord3D, std::uint64_t> dcal_due_tick_;
    std::map<ChunkCoord3D, PrebakedDcalBatch> prebaked_dcal_;
    // Where the rock has changed. Unpacked that takes 16 KB for each 2 m, so far from the player it lies packed. Who
    // reads one goes through edits_of_locked() or edits_around_locked().
    mutable std::map<ChunkCoord3D, std::shared_ptr<const geometry::SparseChunkVolume>> sparse_edits_;
    mutable std::map<ChunkCoord3D, std::shared_ptr<const PackedEdits>> packed_edits_;
    bool packs_edits_{false}; // A worker does, for one chunk
    std::map<ChunkCoord3D, std::shared_ptr<const geometry::SparseChunkVolume>> certified_volumes_;
    std::map<ChunkCoord3D, std::uint64_t> chunk_edit_epoch_;
    std::map<ChunkCoord3D, std::size_t> applied_dcal_counts_;
    std::set<ChunkCoord3D> synced_speleothem_chunks_;
    std::set<ChunkCoord3D> pending_spawn_chunks_;
    // In the game a room comes when a step asks for it, never because a worker happens to have its plan ready.
    bool rooms_come_when_asked_{false};
    std::map<ChunkCoord3D, std::uint8_t> rooms_due_; // Asked for, and in how many steps they come
    std::vector<std::shared_ptr<ChunkMeshEntry>> ready_queue_;
    std::vector<ChunkCoord3D> ready_plan_queue_;
    std::shared_ptr<HeroLodMeshEntry> hero_lod_mesh_;
    std::shared_ptr<HeroLodMeshEntry> ready_hero_lod_mesh_;
    bool hero_lod_in_flight_{false};
    bool hero_lod_desired_{false};
    ChunkCoord3D hero_lod_requested_chunk_{};
    std::uint64_t hero_lod_requested_epoch_{0};
    std::optional<Vec3Mm> changed_around_mm_; // Where the player is, to half a metre, while the rock there was changed
    std::shared_ptr<CancellationToken> cancel_token_{std::make_shared<CancellationToken>()};

    std::atomic<std::uint64_t> frame_counter_{1};
    std::atomic<std::uint64_t> rebase_events_{0};
    std::atomic<std::uint64_t> total_chunks_generated_{0};
    std::atomic<std::uint64_t> evicted_meshes_{0};
    std::atomic<std::uint64_t> prefetch_gamma_g_hits_{0};
    std::atomic<float> last_lod0_mesh_ms_{0.0f};
    std::atomic<std::uint32_t> main_thread_mesh_stalls_{0};
    std::atomic<std::uint32_t> main_thread_plan_stalls_{0};
    std::atomic<std::uint64_t> last_commit_barrier_us_{0};
    std::atomic<std::uint64_t> max_commit_barrier_us_{0};
    std::atomic<std::uint32_t> async_worker_delay_us_{0};
    std::thread::id owner_thread_id_{std::this_thread::get_id()};
    std::atomic<bool> in_async_frame_loop_{false};
    physics::CharacterBody auth_char_body_{};
    bool auth_body_synced_{false};
    Vec3Mm last_synced_auth_feet_mm_{};
    LodRenderStats last_lod_stats_{};
    std::unordered_map<std::uint64_t, float> light_shares_; // How much of each light in view the last picture had
};

// Single unified world-geometry determinism hash report shared by both
// `islwe_game --hash-geometry` and `islwe_headless hash-geometry` (AP8-D4).
struct WorldGeometryHashReport {
    std::int64_t chunks{4};
    Blake3Hash sdf_hash{};
    std::array<Blake3Hash, 3> lod_mesh_hashes{};
    std::array<std::int64_t, 3> lod_verts{0, 0, 0};
    std::array<std::int64_t, 3> lod_tris{0, 0, 0};
    Blake3Hash walk_tile_hash{};
    std::int64_t walk_polygons{0};
};

[[nodiscard]] Blake3Hash hash_chunk_mesh_entry(const ChunkMeshEntry& mesh);
[[nodiscard]] WorldGeometryHashReport hash_canonical_world_geometry(const Seed128& seed);

struct FastStartPolicyInput {
    bool offscreen{false};
    bool recording_replay{false};
    bool has_screenshot_arg{false};
    bool is_software_gpu{false};
    bool force_fast_start{false};
};

[[nodiscard]] constexpr bool should_use_fast_live_startup(const FastStartPolicyInput& in) noexcept {
    return !in.offscreen && !in.recording_replay && !in.has_screenshot_arg &&
           (!in.is_software_gpu || in.force_fast_start);
}

[[nodiscard]] constexpr std::uint32_t choose_streamer_worker_threads(std::uint32_t sim_threads, bool is_software_gpu,
                                                                     bool explicit_threads_arg) noexcept {
    if (is_software_gpu && !explicit_threads_arg) {
        return (sim_threads == 1u) ? 1u : 2u;
    }
    return sim_threads;
}

} // namespace islwe::runtime
