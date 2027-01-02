#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace islwe::runtime {
struct FpsControllerState;
}

namespace islwe::tests {

extern int g_assertions;
extern int g_failures;
extern std::set<std::pair<std::string_view, int>> g_check_sites;
extern std::set<std::pair<std::string_view, int>> g_gate_check_sites;

inline void check_impl(bool cond, const char* expr, const char* file, int line, const std::string& detail = {}) {
    ++g_assertions;
    const std::pair<std::string_view, int> site{std::string_view(file), line};
    g_check_sites.insert(site);
    g_gate_check_sites.insert(site);
    if (!cond) {
        ++g_failures;
        std::cerr << "[FAIL] " << file << ":" << line << ": " << expr;
        if (!detail.empty()) std::cerr << " (" << detail << ")";
        std::cerr << "\n";
    }
}

void gate_1_crypto_math_config();
void gate_2_spatial_and_predicates();
void gate_3_sdf_surfacenets_portal_lattice();
void gate_4_geology_hydro_gas_structure_dungeons();
void gate_5_ecology_economy_epistemic_realization();
void gate_6_persistence_crash_recovery_sandbox();
void gate_7_media_audio_klatt_bidi();
#ifndef ISLWE_HEADLESS_ONLY
void hits_show_where_they_came_from();
void light_and_dark();
void play_in_the_dark();
bool rock_is_marked_overhead(const runtime::FpsControllerState& ctrl);
void gate_8_vulkan_shadowed_ggx_screenshots(const std::filesystem::path& capture_dir, bool keep_captures);
#endif
std::size_t gates_and_levers(std::uint64_t first_seed, std::uint64_t last_seed, bool whole);
void gates_of_older_saves();
void population_in_saves(const std::filesystem::path& dir);
void population_in_play(const std::filesystem::path& dir);
void levels_by_distance();
void rock_without_holes();
void bodies_face_their_way();
void receipts_come_once();
void large_worlds();
void rock_far_away();
void rooms_left_behind();
void lights_have_a_thing();
void seen_beside_a_brazier();
void save_of_3_5_0(const std::filesystem::path& dir);
void fights_go_on(std::uint64_t first_seed, std::uint64_t last_seed, const std::filesystem::path& dir);
void games_go_on();
void worlds_keep_their_generator(const std::filesystem::path& dir);
void old_worlds_keep_what_they_have(const std::filesystem::path& dir);
void moment_in_saves(const std::filesystem::path& dir);
void smell_on_the_wind();
void walk_tiles();
void walks_between_layers();
void drawn_is_solid(std::uint64_t first_seed, std::uint64_t last_seed, bool every_part);
void roofs_hold(std::uint64_t first_seed, std::uint64_t last_seed, bool whole);
void near_bodies();
void air_and_flame(std::uint64_t first_seed, std::uint64_t last_seed, bool whole);
void walk_tile_of_the_world();
void walkers(std::uint64_t first_seed, std::uint64_t last_seed);
void walk_tiles_come_in_time();
void moving_gate_is_the_same_everywhere();
bool run_async_streaming_stress_loops(int loops, int stop_after_failures);

} // namespace islwe::tests

#define CHECK(expr) ::islwe::tests::check_impl(static_cast<bool>(expr), #expr, __FILE__, __LINE__)
#define CHECK_MSG(expr, msg) ::islwe::tests::check_impl(static_cast<bool>(expr), #expr, __FILE__, __LINE__, (msg))
