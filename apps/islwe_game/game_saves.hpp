#pragma once

#include "islwe/core/job_system.hpp"
#include "islwe/core/types.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::game {

inline constexpr std::uint32_t kAutosaveSlotCount = 3u;
inline constexpr std::int64_t kDefaultAutosaveIntervalSeconds = 30;
inline constexpr std::int64_t kMinAutosaveIntervalSeconds = 5;
inline constexpr std::int64_t kMaxAutosaveIntervalSeconds = 600;

[[nodiscard]] std::filesystem::path autosave_slot_path(const std::filesystem::path& saves_dir, std::uint32_t slot);
[[nodiscard]] std::filesystem::path quicksave_path(const std::filesystem::path& saves_dir);
[[nodiscard]] bool is_continue_save_candidate_filename(std::string_view filename) noexcept;
[[nodiscard]] std::uint32_t choose_next_autosave_slot(const std::filesystem::path& expedition_dir);

// Every expedition keeps its saves in a folder of its own below the saves folder ("expedition_0001", ...),
// so a new one never overwrites another's files. 3.3.1 and earlier wrote into the saves folder itself;
// what lies there counts as one more expedition.
struct ExpeditionEntry {
    std::filesystem::path dir;
    std::string label; // "Expedition 1", or "Earlier saves" for the saves folder itself
    std::filesystem::file_time_type last_saved{};
};

// Last played first. Folders without a save are left out.
[[nodiscard]] std::vector<ExpeditionEntry> list_expeditions(const std::filesystem::path& saves_dir);
// Creates the folder with the next free number.
[[nodiscard]] Result<std::filesystem::path> create_expedition_dir(const std::filesystem::path& saves_dir);
// Empty for a save of 3.3.1 or earlier: those of all expeditions lie in the saves folder itself, so an expedition that
// continues from one goes on in a new folder.
[[nodiscard]] std::filesystem::path expedition_dir_of_save(const std::filesystem::path& save_file);
[[nodiscard]] std::string expedition_label(const std::filesystem::path& expedition_dir);
[[nodiscard]] std::string format_save_age(std::int64_t seconds);

struct StartupContinuePromptInput {
    bool offscreen{false};
    bool no_gpu{false};
    bool has_world_arg{false};
    bool has_new_arg{false};
    bool has_continue_arg{false};
    bool has_seed_arg{false};
    bool has_frames_arg{false};
    bool has_screenshot_arg{false};
    bool has_record_replay_arg{false};
    bool has_save_candidate{false};
};

[[nodiscard]] bool should_open_startup_continue_menu(const StartupContinuePromptInput& in) noexcept;

struct QuitSavePolicyInput {
    bool offscreen{false};
    bool recording_replay{false};
    OperatingProfile operating_profile{OperatingProfile::ULive};
    double autosave_interval_s{static_cast<double>(kDefaultAutosaveIntervalSeconds)};
    bool has_frames_arg{false};
    bool has_screenshot_arg{false};
    bool startup_continue_prompt_active{false};
    std::uint64_t frames_rendered{0u};
};

[[nodiscard]] bool should_save_on_normal_exit(const QuitSavePolicyInput& in) noexcept;

// How saving went when the player quit. An error is empty if that save was written or not wanted.
struct QuitSaveOutcome {
    bool to_world_file{false}; // --world: the save goes there, and to the expedition only if there is one
    std::string world_file_error;
    std::string expedition_error;
    std::string expedition; // its label
};

// What the player is told then; empty if all went well.
[[nodiscard]] std::string quit_save_message(const QuitSaveOutcome& outcome);

// Deep-copies a World and clones every non-null SparseChunkVolume in V.chunks so background
// serialization shares zero mutable state with the simulation thread (TSan-clean).
[[nodiscard]] world::World clone_world_for_async_save(const world::World& src);

void update_player_entity_for_save(world::World& w, const persistence::PlayerStateSnapshot& ps);

[[nodiscard]] Result<persistence::SuperblockPayloadV2>
write_world_snapshot_atomic(const std::filesystem::path& target_path, const world::World& world_snap,
                            const persistence::PlayerStateSnapshot& player_state,
                            OperatingProfile profile = OperatingProfile::ULive);

struct SkippedCorruptSave {
    std::filesystem::path path;
    std::string filename;
    std::string reason;
    bool other_version{false}; // Not damaged: another version of the game made the world
};

struct ContinueSaveResolution {
    bool found_valid{false};
    std::filesystem::path chosen_path;
    world::World world{};
    bool has_player_state{false};
    persistence::PlayerStateSnapshot player_state{};
    std::vector<SkippedCorruptSave> skipped_corrupt;
    std::vector<std::filesystem::path> kept_copies; // Of saves from before 3.0 that were converted again
    std::string user_message;
};

// The newest save of one expedition that can be loaded.
[[nodiscard]] ContinueSaveResolution resolve_continue_save(const std::filesystem::path& expedition_dir);
// The same for the expedition played last; the others are tried only when none of its saves can be loaded.
[[nodiscard]] ContinueSaveResolution resolve_continue_latest(const std::filesystem::path& saves_dir);

struct AutosaveCompletion {
    bool ok{false};
    std::filesystem::path path;
    std::string error;
    std::uint64_t snap_us{0};
    std::uint64_t write_us{0};
    std::uint64_t completed_count{0};
};

class AsyncAutosaver {
public:
    explicit AsyncAutosaver(std::filesystem::path expedition_dir, std::uint32_t initial_slot = 0u);
    ~AsyncAutosaver();

    AsyncAutosaver(const AsyncAutosaver&) = delete;
    AsyncAutosaver& operator=(const AsyncAutosaver&) = delete;

    [[nodiscard]] bool busy() const;
    [[nodiscard]] std::uint64_t completed_count() const;
    void set_target(std::filesystem::path expedition_dir, std::uint32_t slot);
    void wait_idle();
    bool submit(world::World world_snap, persistence::PlayerStateSnapshot player_state, OperatingProfile profile,
                std::uint64_t snap_us = 0u);
    [[nodiscard]] AutosaveCompletion save_sync(world::World world_snap,
                                               const persistence::PlayerStateSnapshot& player_state,
                                               OperatingProfile profile, std::uint64_t snap_us = 0u);
    [[nodiscard]] bool take_completion(AutosaveCompletion& out);

private:
    JobSystem jobs_{2u, true}; // 1 low-priority background worker thread (same idiom as AsyncMusicComposer)
    mutable std::mutex mtx_;
    std::filesystem::path expedition_dir_;
    std::uint32_t next_slot_{0u};
    bool in_flight_{false};
    bool has_completion_{false};
    AutosaveCompletion last_completion_{};
    std::uint64_t completed_count_{0u};
};

} // namespace islwe::game
