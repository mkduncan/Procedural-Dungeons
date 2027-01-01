#pragma once

#include "infinite_world.hpp"

#include "islwe/persistence/container_v2.hpp"
#include "islwe/world/channels.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// The part of the game that goes on without a screen or sound: how the player moves, which rooms join the world and
// when, and what a save keeps of it
namespace islwe::game {

struct ChunkTierTask {
    ChunkCoord3D chunk{};
    world::RealizationTier tier{world::RealizationTier::R0};
};

struct ChunkSyncTask {
    ChunkCoord3D chunk{};
    std::uint64_t due_tick{0};
};

// Deterministic simulation-tick chunk-crossing queue so live 20 Hz ticks join neighbor chunks
// on fixed simulation ticks regardless of background worker completion timing.
class ChunkWorldSyncQueue {
public:
    static constexpr std::uint64_t kDefaultSyncLeadTicks = 20u;
    static constexpr std::uint64_t kDefaultSyncSpacingTicks = 2u;

    void clear() noexcept {
        tier_tasks_.clear();
        sync_chunks_.clear();
        sync_tasks_.clear();
    }

    // `rooms`: those of the world. Without them only what lay around the player is looked at.
    void enqueue_crossing(ChunkCoord3D prev_c, ChunkCoord3D cur_c, std::uint64_t current_tick = 0u,
                          const world::RealizationChannel* rooms = nullptr);

    [[nodiscard]] std::vector<ChunkTierTask> pop_tier_batch(std::size_t max_count);

    // What waits in it, for a save, and the same again after loading
    [[nodiscard]] const std::vector<ChunkTierTask>& pending_tiers() const noexcept { return tier_tasks_; }
    void restore(std::vector<ChunkTierTask> tiers, std::vector<ChunkSyncTask> rooms) {
        tier_tasks_ = std::move(tiers);
        sync_tasks_ = std::move(rooms);
        rebuild_sync_chunks();
    }

    // Pops only front entries whose due_tick <= current_tick (never skips an unready front entry).
    [[nodiscard]] std::vector<ChunkCoord3D> pop_due_sync_chunks(std::uint64_t current_tick, std::size_t max_count = 1u);

    // Pops all queued sync chunks in deterministic (due_tick ASC, chunk ASC) order.
    [[nodiscard]] std::vector<ChunkCoord3D> pop_all_sync_chunks();

    template <typename ReadyPred>
    [[nodiscard]] std::vector<ChunkCoord3D> pop_ready_sync_chunks(std::size_t max_count, ReadyPred&& is_ready) {
        std::vector<ChunkCoord3D> out;
        if (sync_tasks_.empty()) return out;
        const std::size_t limit = (max_count == 0u) ? sync_tasks_.size() : max_count;
        auto it = sync_tasks_.begin();
        while (it != sync_tasks_.end() && out.size() < limit) {
            if (is_ready(it->chunk)) {
                out.push_back(it->chunk);
                it = sync_tasks_.erase(it);
            } else {
                ++it;
            }
        }
        rebuild_sync_chunks();
        return out;
    }

    [[nodiscard]] const std::vector<ChunkCoord3D>& pending_sync_chunks() const noexcept { return sync_chunks_; }
    [[nodiscard]] const std::vector<ChunkSyncTask>& pending_sync_tasks() const noexcept { return sync_tasks_; }
    [[nodiscard]] std::size_t pending_tier_count() const noexcept { return tier_tasks_.size(); }
    [[nodiscard]] std::size_t pending_sync_count() const noexcept { return sync_tasks_.size(); }
    [[nodiscard]] bool empty() const noexcept { return tier_tasks_.empty() && sync_tasks_.empty(); }

private:
    void rebuild_sync_chunks() {
        sync_chunks_.clear();
        sync_chunks_.reserve(sync_tasks_.size());
        for (const auto& t : sync_tasks_) {
            sync_chunks_.push_back(t.chunk);
        }
    }

    std::vector<ChunkTierTask> tier_tasks_;
    std::vector<ChunkCoord3D> sync_chunks_;
    std::vector<ChunkSyncTask> sync_tasks_;
};

struct PlayCore {
    float lx{16.384f}, ly{12.32f}, lz{16.384f};
    float prev_lx{16.384f}, prev_ly{12.32f}, prev_lz{16.384f};
    float yaw{0.0f}, pitch{-0.05f};
    runtime::FpsControllerState fps_ctrl{};
    bool crouch_latched{false};
    bool crawl_latched{false};
    bool sprint_latched{false};
    bool climb_latched{false};
    ChunkCoord3D prev_acoustics_chunk{999999, 999999, 999999};
    ChunkWorldSyncQueue chunk_sync_queue{};
    std::uint64_t next_step{0}; // The number that the next step of this session has
};

struct MovementWish {
    float wish_x{0.0f};
    float wish_z{0.0f};
    float fly_y{0.0f};
    bool sprint{false};
    bool jump{false};
    bool crouch{false};
    bool crawl{false};
};

struct StepWorldTiming {
    std::uint64_t creatures_us{0};
    std::uint64_t audio_us{0};
    std::uint64_t dcal_us{0};
    std::uint64_t env_us{0};
    std::uint64_t ps_cmd_us{0};
    std::uint64_t update_player_us{0};
    std::uint64_t cur_sync_us{0};
    std::uint64_t drain_tiers_us{0};
    std::uint64_t drain_warm_us{0};
    std::uint64_t drain_sync_us{0};
};

void step_play_fixed_movement(const MovementWish& mv, const world::World& w, runtime::InfiniteWorldStreamer& streamer,
                              PlayCore& st, float fixed_dt_s);

// What a step of the creatures and of what lies about leaves to be heard and seen
struct PlayStep {
    runtime::LocalEnvironmentSample env{};
    runtime::LivingWorldAudioEvents events{};
    float thrown_impact_mps{0.0f};
    bool thrown_splashed{false};
    bool lamp_went_out{false};
    bool quartz_glows{false};
};

// A step of the game: three of `step_play_fixed_movement`, then these two, then `simulation::step_world_tick`
[[nodiscard]] PlayStep step_play_creatures(world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayCore& st,
                                           bool offscreen, std::uint64_t sim_step_index, float fixed_dt_s,
                                           StepWorldTiming* timing_out = nullptr);
void step_play_rooms(world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayCore& st, bool offscreen,
                     bool recording_replay, bool allow_async_chunk_sync, std::uint64_t sim_step_index,
                     StepWorldTiming* timing_out = nullptr);

void drain_play_chunk_sync_queue(world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayCore& st,
                                 bool drain_all, std::uint64_t sim_step_index, StepWorldTiming* timing_out = nullptr);
void sync_play_tiers_and_grids(world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayCore& st,
                               ChunkCoord3D prev_c, ChunkCoord3D cur_c, bool drain_all, std::uint64_t sim_step_index,
                               StepWorldTiming* timing_out = nullptr);

[[nodiscard]] persistence::PlayerStateSnapshot
build_player_state_snapshot(const world::World& w, runtime::InfiniteWorldStreamer& streamer, const PlayCore& st);

// What an automatic save and the save on leaving hold, as copies that nobody else changes. A roof that has just given
// way comes down first, so that its rock is in the copy of the world too.
struct MomentToSave {
    persistence::PlayerStateSnapshot player;
    world::World world;
};
[[nodiscard]] MomentToSave moment_to_save(const world::World& w, runtime::InfiniteWorldStreamer& streamer,
                                          const PlayCore& st);
// Whether the save held the moment of play, so that the next step is the one that would have come
bool restore_player_state_snapshot(const persistence::PlayerStateSnapshot& ps, const world::World& w,
                                   runtime::InfiniteWorldStreamer& streamer, PlayCore& st,
                                   bool immediate_neighbors_only = false);

} // namespace islwe::game
