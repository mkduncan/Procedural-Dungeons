#pragma once

#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/world/mod_sandbox.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::tools {

// Unified CLI parser (§2.2, Part A §9)
struct CliArgs {
    std::string command;
    std::map<std::string, std::string, std::less<>> options;
    std::vector<std::string> positional;

    static CliArgs parse(int argc, char** argv);
    [[nodiscard]] bool has(std::string_view key) const noexcept;
    [[nodiscard]] std::string get(std::string_view key, std::string_view def = "") const;
    [[nodiscard]] std::int64_t get_i64(std::string_view key, std::int64_t def = 0) const;
    [[nodiscard]] double get_f64(std::string_view key, double def = 0.0) const;

    // Strict fail-closed parsers (reject malformed/overflowing numeric options)
    [[nodiscard]] Result<std::int64_t> try_get_i64(std::string_view key, std::int64_t def = 0) const;
    [[nodiscard]] Result<double> try_get_f64(std::string_view key, double def = 0.0) const;
    // Full 128-bit hex (32 hex digits, optional 0x prefix) OR 64-bit unsigned decimal seed
    [[nodiscard]] Result<Seed128> try_get_seed128(std::string_view key, std::uint64_t default_hi,
                                                  std::uint64_t default_lo = 42ull) const;
    // Supports --chunk X Z, --chunk3 X Y Z, and --cx/--cy/--cz aliases
    [[nodiscard]] Result<ChunkCoord3D> try_get_chunk(ChunkCoord3D def = {0, 0, 0}) const;
};

// .islwepak deterministic content packager (§2.2, §16.2)
struct PakBuildResult {
    bool ok{false};
    std::size_t entry_count{0};
    Blake3Hash package_hash{};
    std::string error;
};

[[nodiscard]] PakBuildResult build_islwepak(const std::filesystem::path& source_dir,
                                            const std::filesystem::path& out_pak_path, std::string_view package_id,
                                            std::uint32_t explicit_load_rank = 100u);

[[nodiscard]] Result<world::ModPackageManifest> verify_islwepak_bytes(std::span<const std::uint8_t> data,
                                                                      const ParserLimits& limits = {});
[[nodiscard]] Result<world::ModPackageManifest> verify_islwepak(const std::filesystem::path& pak_path,
                                                                const ParserLimits& limits = {});

// Deterministic .islwepak discovery, verification, validation & load-rank sorting (§16.2)
[[nodiscard]] Result<std::vector<world::ModPackageManifest>> mount_mod_packages(const std::filesystem::path& mods_dir,
                                                                                const ParserLimits& limits = {});

// Per-user writable data/save directory (never pollutes working directory; Part A §5)
[[nodiscard]] std::filesystem::path default_user_data_dir();

// World tool helpers: diff, repair, compact, drop-caches, seedscan, conformance, slo (§2.2, §16.2.2, AP5-D3)
[[nodiscard]] JsonValue diff_world_containers(const std::filesystem::path& a, const std::filesystem::path& b);
[[nodiscard]] JsonValue repair_world_container(const std::filesystem::path& path);
[[nodiscard]] JsonValue compact_world_container(const std::filesystem::path& path);
[[nodiscard]] JsonValue drop_world_derivable_caches(const std::filesystem::path& path);
[[nodiscard]] JsonValue migrate_world_container(const std::filesystem::path& source_v2_path,
                                                const std::filesystem::path& output_v3_path = {});
[[nodiscard]] JsonValue fork_world_container(const std::filesystem::path& source_v3_path,
                                             const std::filesystem::path& forked_v3_path);
[[nodiscard]] JsonValue scan_seeds(std::uint64_t seed_start, std::uint32_t count);
[[nodiscard]] JsonValue run_conformance_audit();
[[nodiscard]] JsonValue run_slo_check();

} // namespace islwe::tools
