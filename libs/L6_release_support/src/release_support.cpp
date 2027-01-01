#include "islwe/release_support/release_support.hpp"

#include <csignal>
#include <cstdio>
#include <fstream>

#ifdef _WIN32
#include <windows.h>

#include <psapi.h>
#elif defined(__linux__)
#include <unistd.h>
#endif
#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace islwe::release_support {

namespace {

std::filesystem::path g_crash_dir;

void signal_handler(int sig) {
    if (!g_crash_dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(g_crash_dir, ec);
        const auto p = g_crash_dir / "islwe_crash_signal.json";
        if (std::FILE* fp = std::fopen(p.string().c_str(), "wb")) {
            std::fprintf(fp, "{\"signal\":%d,\"status\":\"terminated\"}\n", sig);
            std::fclose(fp);
        }
    }
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

Result<Blake3Hash> hash_file_blake3(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) return std::unexpected(Error{FailureKind::InputValidation, "hash_file", "cannot open file"});
    const auto sz = static_cast<std::streamoff>(ifs.tellg());
    std::vector<std::uint8_t> data(static_cast<std::size_t>(sz > 0 ? sz : 0));
    ifs.seekg(0, std::ios::beg);
    if (!data.empty()) ifs.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return blake3_hash(data);
}

} // namespace

void install_crash_handlers(const std::filesystem::path& crash_dir) {
    g_crash_dir = crash_dir;
    std::signal(SIGSEGV, signal_handler);
    std::signal(SIGABRT, signal_handler);
    std::signal(SIGFPE, signal_handler);
    std::signal(SIGILL, signal_handler);
}

std::uint64_t process_working_set_bytes() noexcept {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return static_cast<std::uint64_t>(pmc.WorkingSetSize);
    }
#elif defined(__linux__)
    std::ifstream statm("/proc/self/statm");
    std::uint64_t total_pages = 0, rss_pages = 0;
    if (statm >> total_pages >> rss_pages) {
        const long page_sz = sysconf(_SC_PAGESIZE);
        if (page_sz > 0) {
            return rss_pages * static_cast<std::uint64_t>(page_sz);
        }
    }
#endif
    return 0ull;
}

void give_free_memory_back() noexcept {
#if defined(__GLIBC__)
    (void)malloc_trim(0);
#endif
}

Result<std::filesystem::path> write_support_bundle(const std::filesystem::path& out_dir,
                                                   const SupportBundleSpec& spec) {
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);

    JsonValue root = JsonValue::object();
    root["spec_id"] = "ISLWE-MONO-SPEC-3.0";
    root["spec_version"] = "3.0.21";
    root["engine_version"] = kEngineVersion;
    root["maturity_stage"] = maturity_stage_name(spec.maturity_stage);
    root["app_name"] = spec.app_name;
    root["build_config"] = spec.build_config;
    root["diagnostic_note"] = spec.diagnostic_note;
    root["working_set_bytes"] = static_cast<std::int64_t>(process_working_set_bytes());

    JsonValue files = JsonValue::array();
    for (const auto& f : spec.attached_files) {
        if (!std::filesystem::exists(f, ec)) continue;
        auto h = hash_file_blake3(f);
        if (!h) continue;
        JsonValue entry = JsonValue::object();
        entry["path"] = f.string();
        entry["size_bytes"] = static_cast<std::int64_t>(std::filesystem::file_size(f, ec));
        entry["blake3"] = hex_encode(*h);
        files.mutable_array().push_back(std::move(entry));
    }
    root["files"] = std::move(files);

    auto manifest_path = out_dir / "support_manifest.json";
    std::ofstream ofs(manifest_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        return std::unexpected(
            Error{FailureKind::InternalInvariant, "write_support_bundle", "cannot write support manifest"});
    }
    const std::string body = root.to_canonical_json();
    ofs.write(body.data(), static_cast<std::streamsize>(body.size()));
    ofs.close();
    return manifest_path;
}

ManifestAuditReport audit_manifest_integrity(const std::filesystem::path& manifest_json_path) {
    ManifestAuditReport rep{};
    std::ifstream ifs(manifest_json_path, std::ios::binary);
    if (!ifs) {
        rep.errors.emplace_back("manifest not found");
        return rep;
    }
    std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    auto parsed = parse_json(raw);
    if (!parsed || !parsed->is_object()) {
        rep.errors.emplace_back("invalid manifest json");
        return rep;
    }
    const auto& obj = parsed->as_object();
    auto it = obj.find("files");
    if (it == obj.end() || !it->second.is_array()) {
        rep.errors.emplace_back("missing files array");
        return rep;
    }
    for (const auto& item : it->second.as_array()) {
        if (!item.is_object()) continue;
        const auto& eo = item.as_object();
        auto pit = eo.find("path");
        auto hit = eo.find("blake3");
        if (pit == eo.end() || hit == eo.end()) continue;
        ++rep.files_checked;
        auto actual = hash_file_blake3(std::filesystem::path(pit->second.as_string()));
        if (!actual || hex_encode(*actual) != hit->second.as_string()) {
            ++rep.files_mismatched;
            rep.errors.push_back("hash mismatch: " + pit->second.as_string());
        }
    }
    rep.ok = (rep.files_mismatched == 0 && rep.errors.empty());
    return rep;
}

} // namespace islwe::release_support
