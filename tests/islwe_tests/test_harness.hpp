#pragma once

#include <filesystem>
#include <iostream>
#include <string>

namespace islwe::tests {

extern int g_assertions;
extern int g_failures;

inline void check_impl(bool cond, const char* expr, const char* file, int line, const std::string& detail = {}) {
    ++g_assertions;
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
void gate_8_vulkan_shadowed_ggx_screenshots(const std::filesystem::path& capture_dir, bool keep_captures);
#endif

} // namespace islwe::tests

#define CHECK(expr) ::islwe::tests::check_impl(static_cast<bool>(expr), #expr, __FILE__, __LINE__)
#define CHECK_MSG(expr, msg) ::islwe::tests::check_impl(static_cast<bool>(expr), #expr, __FILE__, __LINE__, (msg))
