#include "islwe/world/mod_sandbox.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace islwe::world {

namespace {

std::string to_lower_ascii(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool has_forbidden_extension(std::string_view path) {
    static constexpr std::array<std::string_view, 12> kBadExts = {".dll", ".exe", ".so",  ".dylib", ".bat", ".cmd",
                                                                  ".ps1", ".sh",  ".com", ".msi",   ".vbs", ".scr"};
    std::string lower = to_lower_ascii(path);
    // Strip trailing dots and ASCII spaces/tabs (Windows strips these when resolving executable extensions)
    while (!lower.empty() && (lower.back() == '.' || lower.back() == ' ' || lower.back() == '\t')) {
        lower.pop_back();
    }
    for (std::string_view ext : kBadExts) {
        if (lower.size() >= ext.size() && lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

Result<std::string> validate_sandboxed_pak_path(std::string_view raw_path) {
    if (raw_path.empty()) {
        return std::unexpected(Error{FailureKind::InputValidationFailure, "empty pak path", "mod_sandbox"});
    }
    if (!utf8_is_well_formed(raw_path)) {
        return std::unexpected(Error{FailureKind::Utf8Failure, "malformed utf-8 path", "mod_sandbox"});
    }
    for (char c : raw_path) {
        if (c == '\0') {
            return std::unexpected(Error{FailureKind::InputValidationFailure, "nul byte in path", "mod_sandbox"});
        }
    }
    if (raw_path.front() == '/' || raw_path.front() == '\\') {
        return std::unexpected(Error{FailureKind::InputValidationFailure, "leading slash rejected", "mod_sandbox"});
    }
    if (raw_path.size() >= 2 && raw_path[1] == ':') {
        return std::unexpected(Error{FailureKind::InputValidationFailure, "drive letter rejected", "mod_sandbox"});
    }
    if (has_forbidden_extension(raw_path)) {
        return std::unexpected(
            Error{FailureKind::InputValidationFailure, "executable extension rejected", "mod_sandbox"});
    }

    // Split on '/' or '\\' and reject '.' or '.' traversal segments
    std::string normalized;
    normalized.reserve(raw_path.size());
    std::size_t pos = 0;
    while (pos < raw_path.size()) {
        std::size_t sep = raw_path.find_first_of("/\\", pos);
        if (sep == std::string_view::npos) sep = raw_path.size();
        const std::string_view seg = raw_path.substr(pos, sep - pos);
        if (seg.empty() || seg == "." || seg == "..") {
            return std::unexpected(
                Error{FailureKind::InputValidationFailure, "path traversal segment rejected", "mod_sandbox"});
        }
        if (seg.find(':') != std::string_view::npos) {
            return std::unexpected(Error{FailureKind::InputValidationFailure, "colon/stream rejected", "mod_sandbox"});
        }
        if (!normalized.empty()) normalized.push_back('/');
        normalized.append(seg);
        pos = (sep < raw_path.size()) ? (sep + 1) : raw_path.size();
    }
    return normalized;
}

void sort_mod_packages_deterministic(std::vector<ModPackageManifest>& packages) {
    std::sort(packages.begin(), packages.end(), [](const ModPackageManifest& a, const ModPackageManifest& b) {
        if (a.explicit_load_rank != b.explicit_load_rank) return a.explicit_load_rank < b.explicit_load_rank;
        return a.package_id_utf8 < b.package_id_utf8;
    });
}

Status validate_mod_package(const ModPackageManifest& manifest, const ParserLimits& limits) {
    if (manifest.package_id_utf8.empty() || !utf8_is_well_formed(manifest.package_id_utf8)) {
        return Status{StatusCode::InvalidArgument, "invalid package_id_utf8"};
    }
    if (manifest.entry_paths.size() > limits.max_directory_entries) {
        return Status{StatusCode::OutOfRange, "entry count exceeds parser limits"};
    }
    for (const auto& p : manifest.entry_paths) {
        auto res = validate_sandboxed_pak_path(p);
        if (!res) return Status{StatusCode::InvalidArgument, "unsafe entry path"};
    }
    return kStatusOk;
}

} // namespace islwe::world
