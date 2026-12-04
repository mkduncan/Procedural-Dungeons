#pragma once

#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::world {

// Mod Sandboxing & .islwepak deterministic ordering (§19)
struct ModPackageManifest {
    std::string package_id_utf8;
    std::uint32_t explicit_load_rank{100};
    Blake3Hash content_hash{};
    std::vector<std::string> entry_paths;
};

// Rejects '..', leading '/' or '\', drive letters, NUL bytes, symlink-like markers, and executable extensions
[[nodiscard]] Result<std::string> validate_sandboxed_pak_path(std::string_view raw_path);

// Sorts packages deterministically by (explicit_load_rank ASC, package_id_utf8 ASC)
void sort_mod_packages_deterministic(std::vector<ModPackageManifest>& packages);

// Validates every entry path and manifest limits fail-closed
[[nodiscard]] Status validate_mod_package(const ModPackageManifest& manifest,
                                          const ParserLimits& limits = {});

} // namespace islwe::world
