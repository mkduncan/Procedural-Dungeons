#include "game_saves.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <limits>
#include <optional>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace islwe::game {

namespace {

#ifndef _WIN32
bool sync_parent_directory(const std::filesystem::path& path) noexcept {
    try {
        const std::filesystem::path dir = path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
        const int fd = open(dir.c_str(), O_RDONLY);
        if (fd < 0) return false;
        const bool ok = (fsync(fd) == 0);
        close(fd);
        return ok;
    } catch (...) {
        return false;
    }
}
#endif

bool atomic_replace_file(const std::filesystem::path& tmp_path, const std::filesystem::path& dst_path) noexcept {
#ifdef _WIN32
    return MoveFileExW(tmp_path.c_str(), dst_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    if (std::rename(tmp_path.c_str(), dst_path.c_str()) != 0) return false;
    (void)sync_parent_directory(dst_path);
    return true;
#endif
}

std::optional<std::uint32_t> parse_autosave_slot_index(std::string_view filename) noexcept {
    if (filename == "autosave_0.islwe") return 0u;
    if (filename == "autosave_1.islwe") return 1u;
    if (filename == "autosave_2.islwe") return 2u;
    return std::nullopt;
}

std::string join_skipped_filenames(const std::vector<SkippedCorruptSave>& skipped, bool other_version = false) {
    std::string out;
    for (const auto& save : skipped) {
        if (save.other_version != other_version) continue;
        if (!out.empty()) out += ", ";
        out += save.filename;
    }
    return out;
}

// path::string() throws on Windows when a name does not fit the system's code page.
std::string utf8_filename(const std::filesystem::path& path) {
    const auto name = path.filename().u8string();
    return {name.begin(), name.end()};
}

constexpr std::string_view kExpeditionPrefix = "expedition_";

std::optional<std::uint32_t> parse_expedition_number(std::string_view dirname) noexcept {
    if (!dirname.starts_with(kExpeditionPrefix)) return std::nullopt;
    std::string_view digits = dirname;
    digits.remove_prefix(kExpeditionPrefix.size());
    std::uint32_t number = 0u;
    const auto [end, err] = std::from_chars(digits.data(), digits.data() + digits.size(), number);
    if (err != std::errc{} || end != digits.data() + digits.size() || number == 0u) return std::nullopt;
    return number;
}

struct CandidateEntry {
    std::filesystem::path path;
    std::string filename;
    std::filesystem::file_time_type mtime;
};

std::vector<CandidateEntry> scan_candidate_entries(const std::filesystem::path& expedition_dir) {
    std::vector<CandidateEntry> entries;
    std::error_code ec;
    if (expedition_dir.empty() || !std::filesystem::is_directory(expedition_dir, ec) || ec) return entries;

    for (const auto& de : std::filesystem::directory_iterator(expedition_dir, ec)) {
        if (ec) break;
        std::error_code entry_ec;
        const auto st = de.symlink_status(entry_ec);
        if (entry_ec || std::filesystem::is_symlink(st) || !std::filesystem::is_regular_file(st)) continue;
        const std::string fname = utf8_filename(de.path());
        if (!is_continue_save_candidate_filename(fname)) continue;
        const auto mtime = std::filesystem::last_write_time(de.path(), entry_ec);
        if (entry_ec) continue;
        entries.push_back(CandidateEntry{de.path(), fname, mtime});
    }

    std::sort(entries.begin(), entries.end(), [](const CandidateEntry& a, const CandidateEntry& b) {
        if (a.mtime != b.mtime) return a.mtime > b.mtime;
        return a.filename > b.filename;
    });
    return entries;
}

void ensure_strictly_newer_mtime(const std::filesystem::path& dst_path) noexcept {
    try {
        const auto dst_name = dst_path.filename();
        bool found_other = false;
        std::filesystem::file_time_type max_other{};
        for (const auto& entry : scan_candidate_entries(dst_path.parent_path())) {
            if (entry.path.filename() == dst_name) continue;
            if (!found_other || entry.mtime > max_other) {
                found_other = true;
                max_other = entry.mtime;
            }
        }
        if (!found_other) return;
        std::error_code ec;
        auto dst_mtime = std::filesystem::last_write_time(dst_path, ec);
        if (ec || dst_mtime > max_other) return;
        std::filesystem::last_write_time(dst_path, max_other + std::chrono::milliseconds(50), ec);
        if (ec) return;
        dst_mtime = std::filesystem::last_write_time(dst_path, ec);
        if (!ec && dst_mtime <= max_other) {
            std::filesystem::last_write_time(dst_path, max_other + std::chrono::seconds(1), ec);
        }
    } catch (...) {
        // The save itself is complete; only its place in the order may be wrong.
        std::fprintf(stderr, "[SAVE] could not compare the time of the new save with the others\n");
    }
}

} // namespace

std::filesystem::path autosave_slot_path(const std::filesystem::path& saves_dir, std::uint32_t slot) {
    return saves_dir / ("autosave_" + std::to_string(slot % kAutosaveSlotCount) + ".islwe");
}

std::filesystem::path quicksave_path(const std::filesystem::path& saves_dir) {
    return saves_dir / "quicksave.islwe";
}

bool is_continue_save_candidate_filename(std::string_view filename) noexcept {
    return filename == "quicksave.islwe" || parse_autosave_slot_index(filename).has_value();
}

std::uint32_t choose_next_autosave_slot(const std::filesystem::path& expedition_dir) {
    const auto entries = scan_candidate_entries(expedition_dir);
    for (const auto& e : entries) {
        if (const auto slot = parse_autosave_slot_index(e.filename)) {
            return (*slot + 1u) % kAutosaveSlotCount;
        }
    }
    return 0u;
}

std::filesystem::path expedition_dir_of_save(const std::filesystem::path& save_file) {
    auto dir = save_file.parent_path();
    return parse_expedition_number(utf8_filename(dir)) ? dir : std::filesystem::path{};
}

std::string expedition_label(const std::filesystem::path& expedition_dir) {
    const auto number = parse_expedition_number(utf8_filename(expedition_dir));
    return number ? "Expedition " + std::to_string(*number) : "Earlier saves";
}

std::string format_save_age(std::int64_t seconds) {
    const auto ago = [](std::int64_t count, const char* unit) {
        return std::to_string(count) + " " + unit + (count == 1 ? "" : "s") + " ago";
    };
    if (seconds < 60) return "just now";
    if (seconds < 3600) return ago(seconds / 60, "minute");
    if (seconds < 86400) return ago(seconds / 3600, "hour");
    return ago(seconds / 86400, "day");
}

std::vector<ExpeditionEntry> list_expeditions(const std::filesystem::path& saves_dir) {
    std::vector<ExpeditionEntry> out;
    const auto add_if_saved = [&out](const std::filesystem::path& dir) {
        const auto saves = scan_candidate_entries(dir);
        if (!saves.empty()) out.push_back(ExpeditionEntry{dir, expedition_label(dir), saves.front().mtime});
    };
    std::error_code ec;
    if (saves_dir.empty() || !std::filesystem::is_directory(saves_dir, ec) || ec) return out;
    add_if_saved(saves_dir);
    for (const auto& de : std::filesystem::directory_iterator(saves_dir, ec)) {
        std::error_code entry_ec;
        const auto st = de.symlink_status(entry_ec);
        if (entry_ec || !std::filesystem::is_directory(st)) continue;
        if (parse_expedition_number(utf8_filename(de.path()))) add_if_saved(de.path());
    }
    std::sort(out.begin(), out.end(), [](const ExpeditionEntry& a, const ExpeditionEntry& b) {
        if (a.last_saved != b.last_saved) return a.last_saved > b.last_saved;
        return a.dir > b.dir;
    });
    return out;
}

Result<std::filesystem::path> create_expedition_dir(const std::filesystem::path& saves_dir) {
    std::error_code ec;
    std::filesystem::create_directories(saves_dir, ec);
    std::uint32_t last = 0u;
    if (!ec) {
        for (const auto& de : std::filesystem::directory_iterator(saves_dir, ec)) {
            last = std::max(last, parse_expedition_number(utf8_filename(de.path())).value_or(0u));
        }
    }
    // create_directory() reports false when the folder exists: another running game was faster.
    while (!ec && last < std::numeric_limits<std::uint32_t>::max()) {
        const std::string digits = std::to_string(++last);
        auto dir = saves_dir / (std::string(kExpeditionPrefix) +
                                std::string(digits.size() < 4u ? 4u - digits.size() : 0u, '0') + digits);
        if (std::filesystem::create_directory(dir, ec)) return dir;
    }
    return std::unexpected(Error{FailureKind::InternalInvariant, "game_saves",
                                 "failed to create a folder for the expedition: " + ec.message()});
}

bool should_open_startup_continue_menu(const StartupContinuePromptInput& in) noexcept {
    return !in.offscreen && !in.no_gpu && !in.has_world_arg && !in.has_new_arg && !in.has_continue_arg &&
           !in.has_seed_arg && !in.has_frames_arg && !in.has_screenshot_arg && !in.has_record_replay_arg &&
           in.has_save_candidate;
}

bool should_save_on_normal_exit(const QuitSavePolicyInput& in) noexcept {
    return !in.offscreen && !in.recording_replay && in.operating_profile != OperatingProfile::ULab &&
           in.autosave_interval_s > 0.0 && !in.has_frames_arg && !in.has_screenshot_arg &&
           !in.startup_continue_prompt_active && in.frames_rendered > 0u;
}

std::string quit_save_message(const QuitSaveOutcome& outcome) {
    if (!outcome.world_file_error.empty()) {
        return "The world file could not be written when you quit.\n\n" + outcome.world_file_error + "\n\n" +
               (outcome.expedition_error.empty() ? "The game was saved as \"" + outcome.expedition +
                                                       "\" instead: start without --world and choose Continue."
                                                 : outcome.expedition_error);
    }
    if (outcome.expedition_error.empty()) return {};
    if (outcome.to_world_file) {
        return "The game was saved in the world file: start with --world to go on where you stopped.\n\n\"" +
               outcome.expedition + "\" could not be updated, so Continue goes back to its last autosave.\n\n" +
               outcome.expedition_error;
    }
    return "The expedition could not be saved when you quit, so it continues from the save before that.\n\n" +
           outcome.expedition_error;
}

world::World clone_world_for_async_save(const world::World& src) {
    // Copy only channels read by SaveContainer::save_world_snapshot(w, true, &ps, profile);
    // intentionally omit unbounded unserialized flux_gate.ledger_, Phi/Gamma/L/N/Psi/id_registry,
    // and uncompacted V.chunks (compaction_count() == 0u).
    world::World snap{};
    snap.Omega = src.Omega;
    snap.Gcal = src.Gcal;
    snap.H = src.H;
    snap.Hcal = src.Hcal;
    for (const auto& [cc, vol] : src.V.chunks) {
        if (vol && vol->compaction_count() > 0u) {
            snap.V.chunks.emplace(cc, vol->clone());
        }
    }
    snap.Dcal = src.Dcal;
    snap.A = src.A;
    snap.E = src.E;
    snap.Theta = src.Theta;
    snap.Kappa = src.Kappa;
    snap.Lambda = src.Lambda;
    snap.Xi = src.Xi;
    snap.Sigma = src.Sigma;
    snap.Rho = src.Rho;
    snap.M = src.M;
    snap.S = src.S;
    snap.Rcal = src.Rcal;
    snap.T = src.T;
    snap.last_upgx_batch = src.last_upgx_batch;
    snap.next_flux_tx_ordinal = src.next_flux_tx_ordinal;
    return snap;
}

void update_player_entity_for_save(world::World& w, const persistence::PlayerStateSnapshot& ps) {
    world::EntityRecord* p_ent = nullptr;
    for (auto& ent : w.E.entities) {
        if (ent.kind == world::EntityKind::Player) {
            p_ent = &ent;
            break;
        }
    }
    if (!p_ent) {
        world::EntityRecord p_rec{StableId{1, 1}, world::EntityKind::Player, "player"};
        if (w.E.spawn(std::move(p_rec)).has_value()) {
            p_ent = w.E.find_mut(StableId{1, 1});
        }
    }
    if (p_ent) {
        p_ent->pos = ps.pos;
        p_ent->health_hp = ps.health_hp;
        p_ent->lantern_lit = ps.lantern_lit;
        p_ent->safety_lamp_intact = ps.safety_lamp_intact;
        p_ent->stamina_ticks = ps.stamina_ticks;
        p_ent->pulmonary_o2_ticks = ps.pulmonary_o2_ticks;
        p_ent->yaw_mdeg = ps.yaw_mdeg;
        p_ent->pitch_mdeg = ps.pitch_mdeg;
        p_ent->posture = ps.posture;
        p_ent->inventory_units = ps.inventory_units;
    }
    w.E.sync_from_entities();
}

Result<persistence::SuperblockPayloadV2>
write_world_snapshot_atomic(const std::filesystem::path& target_path, const world::World& world_snap,
                            const persistence::PlayerStateSnapshot& player_state, OperatingProfile profile) {
    if (profile == OperatingProfile::ULab) {
        return std::unexpected(Error{FailureKind::InputValidation, "PolicyDenied",
                                     "U-LAB operating profile cannot write U-LIVE saves (§1.3)"});
    }
    if (const auto parent = target_path.parent_path(); !parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return std::unexpected(Error{FailureKind::InternalInvariant, "game_saves",
                                         "failed to create saves directory: " + ec.message()});
        }
    }

    std::filesystem::path tmp_path = target_path;
    tmp_path += ".tmp";
    std::error_code rm_ec;
    std::filesystem::remove(tmp_path, rm_ec);

    auto sc = persistence::SaveContainer::create_new(tmp_path, world_snap);
    if (!sc) {
        std::filesystem::remove(tmp_path, rm_ec);
        return std::unexpected(sc.error());
    }
    auto sb = sc->save_world_snapshot(world_snap, true, &player_state, profile);
    if (!sb) {
        std::filesystem::remove(tmp_path, rm_ec);
        return std::unexpected(sb.error());
    }
    if (!atomic_replace_file(tmp_path, target_path)) {
        std::filesystem::remove(tmp_path, rm_ec);
        return std::unexpected(Error{FailureKind::InternalInvariant, "game_saves",
                                     "failed to atomically replace " + target_path.string()});
    }
    return sb;
}

namespace {

// Loads the newest intact save of the folder into res. Damaged ones are added to res.skipped_corrupt.
void load_newest_intact_save(const std::filesystem::path& expedition_dir, ContinueSaveResolution& res) {
    for (const auto& entry : scan_candidate_entries(expedition_dir)) {
        std::filesystem::path migrated_path, kept_copy;
        auto sc = persistence::open_or_migrate_world_container(entry.path, ParserLimits{}, nullptr, &migrated_path,
                                                               &kept_copy);
        if (!kept_copy.empty()) res.kept_copies.push_back(kept_copy);
        if (!sc) {
            res.skipped_corrupt.push_back(SkippedCorruptSave{entry.path, entry.filename, sc.error().message});
            continue;
        }
        auto loaded = sc->load_world_snapshot();
        if (!loaded) {
            res.skipped_corrupt.push_back(SkippedCorruptSave{entry.path, entry.filename, loaded.error().message,
                                                             loaded.error().code == persistence::kUnknownGenerator});
            continue;
        }
        bool has_ps_segment = false;
        for (const auto& dir_entry : sc->directory()) {
            if (dir_entry.segment_type == static_cast<std::uint32_t>(persistence::SegmentTypeV2::PlayerState)) {
                has_ps_segment = true;
                break;
            }
        }
        auto ps = sc->load_player_state();
        if (has_ps_segment && !ps) {
            res.skipped_corrupt.push_back(
                SkippedCorruptSave{entry.path, entry.filename, "corrupt PlayerState segment: " + ps.error().message});
            continue;
        }
        res.found_valid = true;
        res.chosen_path = migrated_path.empty() ? entry.path : migrated_path;
        res.world = std::move(*loaded);
        if (ps) {
            res.has_player_state = true;
            res.player_state = std::move(*ps);
        }
        break;
    }
}

void describe_continue_result(ContinueSaveResolution& res) {
    const std::string source = res.found_valid ? res.chosen_path.filename().string() + " (" +
                                                     expedition_label(res.chosen_path.parent_path()) + ")"
                                               : std::string{};
    const std::string of_other_versions = join_skipped_filenames(res.skipped_corrupt, true);
    if (!of_other_versions.empty()) {
        res.user_message = "[CONTINUE] Another version of the game made the world of " + of_other_versions +
                           ", and this one cannot open it; the save was left as it is; " +
                           (res.found_valid ? "continued from " + source : "starting new expedition");
    } else if (!res.skipped_corrupt.empty() && res.found_valid) {
        res.user_message = "[CONTINUE] Skipped corrupt save " + join_skipped_filenames(res.skipped_corrupt) +
                           "; continued from " + source;
    } else if (res.found_valid) {
        res.user_message = "[CONTINUE] Continued from " + source;
    } else if (!res.skipped_corrupt.empty()) {
        res.user_message = "[CONTINUE] Skipped corrupt save(s) " + join_skipped_filenames(res.skipped_corrupt) +
                           "; no valid save found, starting new expedition";
    } else {
        res.user_message = "[CONTINUE] No saved expedition found.";
    }
}

} // namespace

ContinueSaveResolution resolve_continue_save(const std::filesystem::path& expedition_dir) {
    ContinueSaveResolution res{};
    load_newest_intact_save(expedition_dir, res);
    describe_continue_result(res);
    return res;
}

ContinueSaveResolution resolve_continue_latest(const std::filesystem::path& saves_dir) {
    ContinueSaveResolution res{};
    for (const auto& expedition : list_expeditions(saves_dir)) {
        load_newest_intact_save(expedition.dir, res);
        if (res.found_valid) break;
    }
    describe_continue_result(res);
    return res;
}

AsyncAutosaver::AsyncAutosaver(std::filesystem::path expedition_dir, std::uint32_t initial_slot)
    : expedition_dir_(std::move(expedition_dir)), next_slot_(initial_slot % kAutosaveSlotCount) {}

AsyncAutosaver::~AsyncAutosaver() {
    jobs_.wait_idle();
}

bool AsyncAutosaver::busy() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return in_flight_;
}

std::uint64_t AsyncAutosaver::completed_count() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return completed_count_;
}

void AsyncAutosaver::set_target(std::filesystem::path expedition_dir, std::uint32_t slot) {
    std::lock_guard<std::mutex> lk(mtx_);
    expedition_dir_ = std::move(expedition_dir);
    next_slot_ = slot % kAutosaveSlotCount;
}

void AsyncAutosaver::wait_idle() {
    jobs_.wait_idle();
}

bool AsyncAutosaver::submit(world::World world_snap, persistence::PlayerStateSnapshot player_state,
                            OperatingProfile profile, std::uint64_t snap_us) {
    if (profile == OperatingProfile::ULab) return false;
    std::filesystem::path dst_path;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (in_flight_) return false;
        dst_path = autosave_slot_path(expedition_dir_, next_slot_);
        next_slot_ = (next_slot_ + 1u) % kAutosaveSlotCount;
        in_flight_ = true;
    }

    jobs_.enqueue([this, dst_path = std::move(dst_path), snap = std::move(world_snap), ps = std::move(player_state),
                   profile, snap_us]() mutable {
        const auto t0 = std::chrono::steady_clock::now();
        update_player_entity_for_save(snap, ps);
        const auto wr = write_world_snapshot_atomic(dst_path, snap, ps, profile);
        if (wr.has_value()) {
            ensure_strictly_newer_mtime(dst_path);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const auto us = static_cast<std::uint64_t>(
            std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count()));

        std::lock_guard<std::mutex> lk(mtx_);
        if (wr.has_value()) {
            ++completed_count_;
            last_completion_ = AutosaveCompletion{true, std::move(dst_path), {}, snap_us, us, completed_count_};
        } else {
            last_completion_ =
                AutosaveCompletion{false, std::move(dst_path), wr.error().message, snap_us, us, completed_count_};
        }
        has_completion_ = true;
        in_flight_ = false;
    });
    return true;
}

AutosaveCompletion AsyncAutosaver::save_sync(world::World world_snap,
                                             const persistence::PlayerStateSnapshot& player_state,
                                             OperatingProfile profile, std::uint64_t snap_us) {
    jobs_.wait_idle();
    if (profile == OperatingProfile::ULab) {
        return AutosaveCompletion{false,   {}, "U-LAB operating profile cannot write U-LIVE saves (§1.3)",
                                  snap_us, 0u, completed_count()};
    }

    std::filesystem::path dst_path;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        dst_path = autosave_slot_path(expedition_dir_, next_slot_);
        next_slot_ = (next_slot_ + 1u) % kAutosaveSlotCount;
    }

    const auto t0 = std::chrono::steady_clock::now();
    update_player_entity_for_save(world_snap, player_state);
    const auto wr = write_world_snapshot_atomic(dst_path, world_snap, player_state, profile);
    if (wr.has_value()) {
        ensure_strictly_newer_mtime(dst_path);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const auto us = static_cast<std::uint64_t>(
        std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count()));

    std::lock_guard<std::mutex> lk(mtx_);
    if (wr.has_value()) {
        ++completed_count_;
        return AutosaveCompletion{true, std::move(dst_path), {}, snap_us, us, completed_count_};
    }
    return AutosaveCompletion{false, std::move(dst_path), wr.error().message, snap_us, us, completed_count_};
}

bool AsyncAutosaver::take_completion(AutosaveCompletion& out) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (!has_completion_) return false;
    out = std::move(last_completion_);
    last_completion_ = AutosaveCompletion{};
    has_completion_ = false;
    return true;
}

} // namespace islwe::game
