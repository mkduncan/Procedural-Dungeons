#include "test_harness.hpp"

#include "islwe/core/types.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <set>
#include <string_view>

namespace islwe::tests {
int g_assertions = 0;
int g_failures = 0;
std::set<std::pair<std::string_view, int>> g_check_sites;
std::set<std::pair<std::string_view, int>> g_gate_check_sites;
} // namespace islwe::tests

int main(int argc, char** argv) try {
    using namespace islwe;
    using namespace islwe::tests;

    ScopedDeterministicFp fp_guard;
    std::filesystem::path capture_dir = std::filesystem::temp_directory_path() / "islwe_vk_screenshots";
    bool keep_captures = false;
    bool skip_gpu = false;
    int stress_async_loops = 0;
    int stress_stop_after_failures = 0;
    std::uint64_t gates_first_seed = 0u, gates_last_seed = 0u;
    std::uint64_t walkers_first_seed = 0u, walkers_last_seed = 0u;
    std::uint64_t fights_first_seed = 0u, fights_last_seed = 0u;
    std::uint64_t places_first_seed = 0u, places_last_seed = 0u;
    std::uint64_t roofs_first_seed = 0u, roofs_last_seed = 0u;
    std::uint64_t flames_first_seed = 0u, flames_last_seed = 0u;
    bool walkers_in_time = false;
    bool long_tests = true, long_views = true, light_tests = true, other_tests = true;
    std::set<int> selected_gates;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            std::cout
                << "islwe_tests " << kEngineVersion << "\n"
                << "Usage: islwe_tests [--gate <1..8>] [--capture-dir <dir>] [--keep-captures] [--skip-gpu] "
                   "[--stress-async-streaming <N>] [--stop-after-failures <K>] [--gates <first seed> <last seed>] "
                   "[--walkers <first seed> <last seed>] [--walkers-in-time] [--fights <first seed> <last seed>] "
                   "[--places <first seed> <last seed>] [--roofs <first seed> <last seed>] "
                   "[--flames <first seed> <last seed>] [--without-long | --only-long | --only-views | "
                   "--only-lights]\n";
            return 0;
        }
        if (arg == "--version" || arg == "-V") {
            std::cout << "islwe_tests " << kEngineVersion << "\n";
            return 0;
        }
        if (arg == "--skip-gpu") {
            skip_gpu = true;
        } else if (arg == "--keep-captures") {
            keep_captures = true;
        } else if (arg == "--capture-dir" && i + 1 < argc) {
            capture_dir = argv[++i];
            keep_captures = true;
        } else if (arg == "--stress-async-streaming" && i + 1 < argc) {
            char* end = nullptr;
            const long n_long = std::strtol(argv[++i], &end, 10);
            if (end == nullptr || *end != '\0' || n_long < 1 || n_long > 10000) {
                std::cerr << "Invalid --stress-async-streaming value (expected 1..10000): " << argv[i] << "\n";
                return 2;
            }
            stress_async_loops = static_cast<int>(n_long);
        } else if (arg == "--stop-after-failures" && i + 1 < argc) {
            char* end = nullptr;
            const long k_long = std::strtol(argv[++i], &end, 10);
            if (end == nullptr || *end != '\0' || k_long < 0 || k_long > 10000) {
                std::cerr << "Invalid --stop-after-failures value (expected 0..10000): " << argv[i] << "\n";
                return 2;
            }
            stress_stop_after_failures = static_cast<int>(k_long);
        } else if ((arg == "--gates" || arg == "--walkers" || arg == "--fights" || arg == "--places" ||
                    arg == "--roofs" || arg == "--flames") &&
                   i + 2 < argc) {
            auto& first = (arg == "--gates")    ? gates_first_seed
                          : (arg == "--fights") ? fights_first_seed
                          : (arg == "--places") ? places_first_seed
                          : (arg == "--roofs")  ? roofs_first_seed
                          : (arg == "--flames") ? flames_first_seed
                                                : walkers_first_seed;
            auto& last = (arg == "--gates")    ? gates_last_seed
                         : (arg == "--fights") ? fights_last_seed
                         : (arg == "--places") ? places_last_seed
                         : (arg == "--roofs")  ? roofs_last_seed
                         : (arg == "--flames") ? flames_last_seed
                                               : walkers_last_seed;
            first = std::strtoull(argv[++i], nullptr, 10);
            last = std::strtoull(argv[++i], nullptr, 10);
            if (first == 0u || last < first || last > 10'000u) {
                std::cerr << "Invalid " << arg << " seeds (expected 1 <= first <= last <= 10000)\n";
                return 2;
            }
        } else if (arg == "--walkers-in-time") {
            walkers_in_time = true;
        } else if (arg == "--without-long") {
            long_tests = long_views = light_tests = false;
        } else if (arg == "--only-long") {
            other_tests = long_views = light_tests = false;
        } else if (arg == "--only-views") {
            other_tests = long_tests = light_tests = false;
        } else if (arg == "--only-lights") {
            other_tests = long_tests = long_views = false;
        } else if (arg == "--gate" && i + 1 < argc) {
            char* end = nullptr;
            const long g_long = std::strtol(argv[++i], &end, 10);
            const int g = (end != nullptr && *end == '\0') ? static_cast<int>(g_long) : 0;
            if (g < 1 || g > 8) {
                std::cerr << "Invalid --gate value (expected 1..8): " << g << "\n";
                return 2;
            }
            selected_gates.insert(g);
        }
    }

    if (stress_async_loops > 0) {
        return run_async_streaming_stress_loops(stress_async_loops, stress_stop_after_failures) ? 0 : 1;
    }

    if (gates_first_seed != 0u) {
        (void)gates_and_levers(gates_first_seed, gates_last_seed, true);
        return g_failures == 0 ? 0 : 1;
    }

    if (walkers_first_seed != 0u) {
        walkers(walkers_first_seed, walkers_last_seed);
        return g_failures == 0 ? 0 : 1;
    }

    if (fights_first_seed != 0u) {
        fights_go_on(fights_first_seed, fights_last_seed, std::filesystem::temp_directory_path());
        return g_failures == 0 ? 0 : 1;
    }

    if (places_first_seed != 0u) {
        drawn_is_solid(places_first_seed, places_last_seed, true);
        return g_failures == 0 ? 0 : 1;
    }

    if (roofs_first_seed != 0u) {
        roofs_hold(roofs_first_seed, roofs_last_seed, true);
        return g_failures == 0 ? 0 : 1;
    }

    if (flames_first_seed != 0u) {
        air_and_flame(flames_first_seed, flames_last_seed, true);
        return g_failures == 0 ? 0 : 1;
    }

    if (walkers_in_time) {
        walk_tiles_come_in_time();
        return g_failures == 0 ? 0 : 1;
    }

    auto should_run = [&](int gate_num) -> bool { return selected_gates.empty() || selected_gates.contains(gate_num); };

    bool zero_assertion_gate = false;
    auto run_gate = [&](int gate_num, const char* gate_name, auto&& fn) {
        if (!should_run(gate_num)) return;
        const int a0 = g_assertions;
        const int f0 = g_failures;
        g_gate_check_sites.clear();
        fn();
        const int a_run = g_assertions - a0;
        const int f_run = g_failures - f0;
        const std::size_t sites_run = g_gate_check_sites.size();
        if (a_run == 0) {
            zero_assertion_gate = true;
            std::cerr << "[FAIL] Gate " << gate_num << " (" << gate_name << ") executed 0 assertions!\n";
        }
        std::cout << "  -> Gate " << gate_num << " (" << gate_name << "): " << (a_run - f_run) << "/" << a_run
                  << " assertions passed across " << sites_run << " distinct check sites (" << f_run << " failures)\n";
    };

    run_gate(1, "crypto_math_config", gate_1_crypto_math_config);
    run_gate(2, "spatial_and_predicates", gate_2_spatial_and_predicates);
    run_gate(3, "sdf_surfacenets_portal_lattice", gate_3_sdf_surfacenets_portal_lattice);
    // CTest runs the long tests of the next three gates in groups of their own, with their own time limits.
    run_gate(4, "geology_hydro_gas_structure_dungeons", [&] {
        if (other_tests) gate_4_geology_hydro_gas_structure_dungeons();
        if (!long_tests) return;
        smell_on_the_wind();
        walks_between_layers();
        drawn_is_solid(1u, 1u, false);
        roofs_hold(1u, 2u, false);
        near_bodies();
        air_and_flame(9u, 9u, false); // Few worlds have firedamp near the start.
    });
    run_gate(5, "ecology_economy_epistemic_realization", [&] {
        if (other_tests) gate_5_ecology_economy_epistemic_realization();
        if (other_tests) receipts_come_once();
        if (other_tests) large_worlds();
        if (other_tests) rooms_left_behind();
        if (light_tests) lights_have_a_thing();
        if (light_tests) seen_beside_a_brazier();
        if (long_views) rock_without_holes();
        if (!long_tests) return;
        levels_by_distance();
        rock_far_away();
        bodies_face_their_way();
    });
    run_gate(6, "persistence_crash_recovery_sandbox", [&] {
        if (other_tests) gate_6_persistence_crash_recovery_sandbox();
        if (long_tests) games_go_on();
    });
    run_gate(7, "media_audio_klatt_bidi", [] {
        gate_7_media_audio_klatt_bidi();
#ifndef ISLWE_HEADLESS_ONLY
        play_in_the_dark();
#endif
    });
    bool skipped_explicit_gate8 = false;
#ifndef ISLWE_HEADLESS_ONLY
    if (should_run(8)) {
        if (!skip_gpu) {
            run_gate(8, "vulkan_shadowed_ggx_screenshots", [&]() {
                gate_8_vulkan_shadowed_ggx_screenshots(capture_dir, keep_captures);
                light_and_dark();
            });
        } else {
            std::cout << "[Gate 8] SKIPPED (--skip-gpu)\n";
            if (selected_gates.contains(8)) {
                skipped_explicit_gate8 = true;
            }
        }
    }
#else
    (void)capture_dir;
    (void)keep_captures;
    (void)skip_gpu;
    if (should_run(8)) {
        if (!selected_gates.empty()) {
            std::cerr << "[Gate 8] Unavailable in ISLWE_HEADLESS_ONLY build.\n";
            return 2;
        }
        std::cout << "[Gate 8] SKIPPED (ISLWE_HEADLESS_ONLY build)\n";
    }
#endif

    std::cout << "\n========================================\n"
              << "ISLWE Verification Suite: " << (g_assertions - g_failures) << "/" << g_assertions
              << " assertions passed across " << g_check_sites.size() << " distinct check sites (" << g_failures
              << " failures)\n"
              << "========================================\n";
    if (g_failures != 0 || zero_assertion_gate) return 1;
    if (skipped_explicit_gate8) return 77;
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
} catch (...) {
    std::fputs("fatal: unknown exception\n", stderr);
    return 1;
}
