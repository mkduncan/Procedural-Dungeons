#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::release_support {

// Installs process crash signal handler writing structured crash telemetry (§2.2)
void install_crash_handlers(const std::filesystem::path& crash_dir);

struct SupportBundleSpec {
    std::string app_name;
    std::string build_config;
    std::string diagnostic_note;
    MaturityStage maturity_stage{kCurrentMaturityStage};
    std::vector<std::filesystem::path> attached_files;
};

struct ManifestAuditReport {
    bool ok{false};
    std::size_t files_checked{0};
    std::size_t files_mismatched{0};
    std::vector<std::string> errors;
};

// Writes structured canonical JSON support bundle + BLAKE3 file integrity manifest
[[nodiscard]] Result<std::filesystem::path> write_support_bundle(const std::filesystem::path& out_dir,
                                                                 const SupportBundleSpec& spec);

// Audits a written manifest JSON verifying BLAKE3 hashes of every referenced file
[[nodiscard]] ManifestAuditReport audit_manifest_integrity(const std::filesystem::path& manifest_json_path);

// Queries current process resident memory in bytes (PSAPI on Windows / /proc/self/statm on POSIX)
[[nodiscard]] std::uint64_t process_working_set_bytes() noexcept;

// Gives the system back what lies free between blocks of memory that stay. glibc keeps it and the process grows; other
// libraries do it by themselves, and this does nothing.
void give_free_memory_back() noexcept;

} // namespace islwe::release_support
