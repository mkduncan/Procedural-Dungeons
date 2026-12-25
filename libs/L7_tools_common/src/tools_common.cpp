#include "islwe/tools/tools_common.hpp"
#include "islwe/config/config.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/geometry/mesh_verifier.hpp"
#include "islwe/geometry/sdf_graph.hpp"
#include "islwe/geometry/surface_nets.hpp"
#include "islwe/persistence/lz_block.hpp"
#include "islwe/release_support/release_support.hpp"
#include "islwe/simulation/living_world.hpp"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace islwe::tools {

CliArgs CliArgs::parse(int argc, char** argv) {
    CliArgs out{};
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg == "-h" || arg == "-?" || arg == "/?") {
            out.options["help"] = "true";
        } else if (arg == "-V" || arg == "-v") {
            out.options["version"] = "true";
        } else if (arg.starts_with("--")) {
            const std::size_t eq = arg.find('=');
            if (eq != std::string_view::npos) {
                out.options[std::string(arg.substr(2, eq - 2))] = std::string(arg.substr(eq + 1));
            } else {
                const std::string key(arg.substr(2));
                if (key == "chunk" && i + 2 < argc && !std::string_view(argv[i + 1]).starts_with("--") &&
                    !std::string_view(argv[i + 2]).starts_with("--")) {
                    out.options[key] = std::string(argv[i + 1]) + "," + std::string(argv[i + 2]);
                    i += 2;
                } else if (key == "chunk3" && i + 3 < argc && !std::string_view(argv[i + 1]).starts_with("--") &&
                           !std::string_view(argv[i + 2]).starts_with("--") &&
                           !std::string_view(argv[i + 3]).starts_with("--")) {
                    out.options[key] =
                        std::string(argv[i + 1]) + "," + std::string(argv[i + 2]) + "," + std::string(argv[i + 3]);
                    i += 3;
                } else if (i + 1 < argc && !std::string_view(argv[i + 1]).starts_with("--")) {
                    out.options[key] = argv[++i];
                } else {
                    out.options[key] = "true";
                }
            }
        } else if (out.command.empty()) {
            out.command = std::string(arg);
        } else {
            out.positional.emplace_back(arg);
        }
    }
    return out;
}

bool CliArgs::has(std::string_view key) const noexcept {
    return options.find(key) != options.end();
}

std::string CliArgs::get(std::string_view key, std::string_view def) const {
    auto it = options.find(key);
    return (it == options.end()) ? std::string(def) : it->second;
}

Result<std::int64_t> CliArgs::try_get_i64(std::string_view key, std::int64_t def) const {
    auto it = options.find(key);
    if (it == options.end()) return def;
    const std::string& raw = it->second;
    if (raw.empty()) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "CliArgs", "empty integer value for --" + std::string(key)});
    }
    std::int64_t v = 0;
    const auto res = std::from_chars(raw.data(), raw.data() + raw.size(), v);
    if (res.ec != std::errc{} || res.ptr != raw.data() + raw.size()) {
        return std::unexpected(Error{FailureKind::InputValidation, "CliArgs",
                                     "invalid integer for --" + std::string(key) + ": '" + raw + "'"});
    }
    return v;
}

Result<double> CliArgs::try_get_f64(std::string_view key, double def) const {
    auto it = options.find(key);
    if (it == options.end()) return def;
    const std::string& raw = it->second;
    if (raw.empty()) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "CliArgs", "empty numeric value for --" + std::string(key)});
    }
    errno = 0;
    char* end = nullptr;
    const double v = std::strtod(raw.c_str(), &end);
    if (end != raw.c_str() + raw.size() || errno == ERANGE || !std::isfinite(v)) {
        return std::unexpected(Error{FailureKind::InputValidation, "CliArgs",
                                     "invalid float for --" + std::string(key) + ": '" + raw + "'"});
    }
    return v;
}

Result<Seed128> CliArgs::try_get_seed128(std::string_view key, std::uint64_t default_hi,
                                         std::uint64_t default_lo) const {
    auto it = options.find(key);
    if (it == options.end()) return seed128_from_u64(default_hi, default_lo);
    std::string_view raw = it->second;
    if (raw.empty()) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "CliArgs", "empty seed value for --" + std::string(key)});
    }
    const bool has_hex_prefix = (raw.size() >= 2u && raw[0] == '0' && (raw[1] == 'x' || raw[1] == 'X'));
    if (!has_hex_prefix && raw.size() == 32u) {
        // 1.20: Avoid silently interpreting an unprefixed 32-digit all-decimal string as 128-bit hex!
        bool has_hex_alpha = false;
        bool all_digits = true;
        for (char c : raw) {
            if ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) has_hex_alpha = true;
            if (c < '0' || c > '9') all_digits = false;
        }
        if (all_digits && !has_hex_alpha) {
            return std::unexpected(Error{FailureKind::InputValidation, "CliArgs",
                                         "ambiguous 32-digit all-decimal seed for --" + std::string(key) +
                                             ": prefix with 0x for 128-bit hex or pass a <=20-digit decimal uint64"});
        }
    }
    if (has_hex_prefix || raw.size() == 32u) {
        std::string_view hex = has_hex_prefix ? raw.substr(2u) : raw;
        if (hex.empty() || hex.size() > 32u) {
            return std::unexpected(
                Error{FailureKind::InputValidation, "CliArgs",
                      "invalid hex seed for --" + std::string(key) + ": '" + std::string(raw) + "'"});
        }
        if (hex.size() == 32u || (has_hex_prefix && hex.size() > 16u)) {
            std::string padded(32u - hex.size(), '0');
            padded.append(hex);
            auto bytes = hex_decode(padded);
            if (!bytes || bytes->size() != 16u) {
                return std::unexpected(
                    Error{FailureKind::InputValidation, "CliArgs",
                          "invalid 128-bit hex seed for --" + std::string(key) + ": '" + std::string(raw) + "'"});
            }
            Seed128 out{};
            std::copy(bytes->begin(), bytes->end(), out.begin());
            return out;
        }
        // Compact 0x... (1..16 hex digits) -> 64-bit lo word preserving default_hi domain prefix
        std::uint64_t lo = 0;
        const auto res = std::from_chars(hex.data(), hex.data() + hex.size(), lo, 16);
        if (res.ec != std::errc{} || res.ptr != hex.data() + hex.size()) {
            return std::unexpected(
                Error{FailureKind::InputValidation, "CliArgs",
                      "invalid hex seed for --" + std::string(key) + ": '" + std::string(raw) + "'"});
        }
        return seed128_from_u64(default_hi, lo);
    }

    // 64-bit unsigned decimal seed (backward-compatible with existing seeds 42, 108, 777, 2026, 99999)
    if (raw.front() == '-') {
        return std::unexpected(Error{FailureKind::InputValidation, "CliArgs",
                                     "seed must be non-negative decimal or 128-bit hex: '" + std::string(raw) + "'"});
    }
    std::uint64_t lo = 0;
    const auto res = std::from_chars(raw.data(), raw.data() + raw.size(), lo, 10);
    if (res.ec != std::errc{} || res.ptr != raw.data() + raw.size()) {
        return std::unexpected(Error{FailureKind::InputValidation, "CliArgs",
                                     "invalid seed for --" + std::string(key) + ": '" + std::string(raw) + "'"});
    }
    return seed128_from_u64(default_hi, lo);
}

Result<ChunkCoord3D> CliArgs::try_get_chunk(ChunkCoord3D def) const {
    ChunkCoord3D out = def;
    auto parse_part = [](std::string_view sv, std::int64_t& dst) -> bool {
        if (sv.empty()) return false;
        const auto r = std::from_chars(sv.data(), sv.data() + sv.size(), dst);
        return r.ec == std::errc{} && r.ptr == sv.data() + sv.size();
    };
    if (auto it = options.find("chunk"); it != options.end()) {
        const std::string_view v = it->second;
        const std::size_t comma = v.find(',');
        if (comma == std::string_view::npos || !parse_part(v.substr(0, comma), out.x) ||
            !parse_part(v.substr(comma + 1), out.z)) {
            return std::unexpected(Error{FailureKind::InputValidation, "CliArgs",
                                         "invalid --chunk X Z specification: '" + it->second + "'"});
        }
    }
    if (auto it = options.find("chunk3"); it != options.end()) {
        const std::string_view v = it->second;
        const std::size_t c1 = v.find(',');
        const std::size_t c2 = (c1 == std::string_view::npos) ? std::string_view::npos : v.find(',', c1 + 1u);
        if (c1 == std::string_view::npos || c2 == std::string_view::npos || !parse_part(v.substr(0, c1), out.x) ||
            !parse_part(v.substr(c1 + 1u, c2 - c1 - 1u), out.y) || !parse_part(v.substr(c2 + 1u), out.z)) {
            return std::unexpected(Error{FailureKind::InputValidation, "CliArgs",
                                         "invalid --chunk3 X Y Z specification: '" + it->second + "'"});
        }
    }
    if (has("cx")) {
        auto r = try_get_i64("cx", out.x);
        if (!r) return std::unexpected(r.error());
        out.x = *r;
    }
    if (has("cy")) {
        auto r = try_get_i64("cy", out.y);
        if (!r) return std::unexpected(r.error());
        out.y = *r;
    }
    if (has("cz")) {
        auto r = try_get_i64("cz", out.z);
        if (!r) return std::unexpected(r.error());
        out.z = *r;
    }
    return out;
}

std::int64_t CliArgs::get_i64(std::string_view key, std::int64_t def) const {
    auto r = try_get_i64(key, def);
    return r ? *r : def;
}

double CliArgs::get_f64(std::string_view key, double def) const {
    auto r = try_get_f64(key, def);
    return r ? *r : def;
}

PakBuildResult build_islwepak(const std::filesystem::path& source_dir, const std::filesystem::path& out_pak_path,
                              std::string_view package_id, std::uint32_t explicit_load_rank) {
    PakBuildResult res{};
    if (package_id.empty() || !utf8_is_well_formed(package_id) || package_id.size() > 1024u) {
        res.error = "invalid package_id";
        return res;
    }
    std::error_code ec;
    if (!std::filesystem::exists(source_dir, ec) || !std::filesystem::is_directory(source_dir, ec) ||
        std::filesystem::is_symlink(source_dir, ec)) {
        res.error = "source directory not found or is a symlink";
        return res;
    }
    const std::filesystem::path canon_root = std::filesystem::weakly_canonical(source_dir, ec);
    if (ec) {
        res.error = "cannot canonicalize source directory";
        return res;
    }

    const ParserLimits limits{};
    std::vector<std::pair<std::string, std::filesystem::path>> entries;
    std::filesystem::recursive_directory_iterator it(source_dir, std::filesystem::directory_options::none, ec);
    if (ec) {
        res.error = "cannot enumerate source directory";
        return res;
    }
    for (; it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) {
            res.error = "error walking source directory";
            return res;
        }
        const auto& de = *it;
        const auto sym_st = de.symlink_status(ec);
        if (ec || std::filesystem::is_symlink(sym_st)) {
            res.error = "rejected symlink in pak source: " + de.path().filename().string();
            return res;
        }
        if (std::filesystem::is_directory(sym_st)) continue;
        if (!std::filesystem::is_regular_file(sym_st)) {
            res.error = "rejected non-regular file in pak source: " + de.path().filename().string();
            return res;
        }
        const std::filesystem::path canon_entry = std::filesystem::weakly_canonical(de.path(), ec);
        if (ec) {
            res.error = "cannot canonicalize entry";
            return res;
        }
        const auto rel_canon = canon_entry.lexically_relative(canon_root);
        if (rel_canon.empty() || rel_canon.generic_string().starts_with("..")) {
            res.error = "rejected path escaping source root";
            return res;
        }
        const std::string rel = rel_canon.generic_string();
        auto val = world::validate_sandboxed_pak_path(rel);
        if (!val) {
            res.error = "rejected unsafe path: " + rel;
            return res;
        }
        entries.emplace_back(*val, de.path());
        if (entries.size() > limits.max_directory_entries) {
            res.error = "entry count exceeds parser limits";
            return res;
        }
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    // Format: "ISLWEPAK" (8B) | ver=1 (u32) | rank (u32) | pkg_id_len (u32) | pkg_id | count (u32) |
    // [path_len (u32) | path | raw_len (u64) | comp_len (u64) | framed_lz_payload]... | blake3_root (32B)
    std::vector<std::uint8_t> pak;
    const char magic[8] = {'I', 'S', 'L', 'W', 'E', 'P', 'A', 'K'};
    pak.insert(pak.end(), magic, magic + 8);
    append_u32_le(pak, 1u);
    append_u32_le(pak, explicit_load_rank);
    append_u32_le(pak, static_cast<std::uint32_t>(package_id.size()));
    pak.insert(pak.end(), package_id.begin(), package_id.end());
    append_u32_le(pak, static_cast<std::uint32_t>(entries.size()));

    for (const auto& [rel, full] : entries) {
        std::ifstream ifs(full, std::ios::binary | std::ios::ate);
        if (!ifs) {
            res.error = "cannot read " + rel;
            return res;
        }
        const auto sz = ifs.tellg();
        if (sz < 0 || static_cast<std::uint64_t>(sz) > limits.max_record_raw_bytes) {
            res.error = "entry exceeds max_record_raw_bytes: " + rel;
            return res;
        }
        std::vector<std::uint8_t> raw(static_cast<std::size_t>(sz));
        ifs.seekg(0, std::ios::beg);
        if (!raw.empty() && !ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()))) {
            res.error = "read failed: " + rel;
            return res;
        }
        const auto comp = persistence::framed_lz_block_compress(raw);

        append_u32_le(pak, static_cast<std::uint32_t>(rel.size()));
        pak.insert(pak.end(), rel.begin(), rel.end());
        append_u64_le(pak, static_cast<std::uint64_t>(raw.size()));
        append_u64_le(pak, static_cast<std::uint64_t>(comp.size()));
        pak.insert(pak.end(), comp.begin(), comp.end());
    }

    const Blake3Hash h = blake3_hash(pak);
    pak.insert(pak.end(), h.begin(), h.end());

    if (out_pak_path.has_parent_path()) {
        std::filesystem::create_directories(out_pak_path.parent_path(), ec);
    }
    std::ofstream ofs(out_pak_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        res.error = "cannot write pak";
        return res;
    }
    ofs.write(reinterpret_cast<const char*>(pak.data()), static_cast<std::streamsize>(pak.size()));
    ofs.close();
    if (!ofs) {
        res.error = "write failed for pak";
        return res;
    }

    res.ok = true;
    res.entry_count = entries.size();
    res.package_hash = h;
    return res;
}

Result<world::ModPackageManifest> verify_islwepak_bytes(std::span<const std::uint8_t> data,
                                                        const ParserLimits& limits) {
    if (data.size() > limits.max_pak_file_bytes) {
        return std::unexpected(Error{FailureKind::ParserBound, "verify_islwepak", "pak exceeds max_pak_file_bytes"});
    }
    if (data.size() < 56u) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "verify_islwepak", "pak too short"});
    }
    if (std::memcmp(data.data(), "ISLWEPAK", 8) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "verify_islwepak", "bad pak magic"});
    }
    const std::size_t body_end = data.size() - 32u;
    const Blake3Hash expected_h = blake3_hash(data.subspan(0, body_end));
    if (std::memcmp(expected_h.data(), data.data() + body_end, 32u) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "verify_islwepak", "pak hash mismatch"});
    }

    const std::uint32_t ver = decode_u32_le(data.data() + 8u);
    if (ver != 1u) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "verify_islwepak",
                                     "unsupported pak version " + std::to_string(ver) + " (expected 1)"});
    }

    std::size_t off = 12u;
    if (body_end - off < 8u) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "verify_islwepak", "truncated pak header"});
    }
    world::ModPackageManifest m{};
    m.explicit_load_rank = decode_u32_le(data.data() + off);
    off += 4u;
    const std::uint32_t id_len = decode_u32_le(data.data() + off);
    off += 4u;
    if (id_len == 0u || id_len > 1024u || id_len > body_end - off || body_end - off - id_len < 4u) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "verify_islwepak", "truncated or invalid pak id"});
    }
    m.package_id_utf8.assign(reinterpret_cast<const char*>(data.data() + off), id_len);
    off += id_len;
    if (!utf8_is_well_formed(m.package_id_utf8)) {
        return std::unexpected(Error{FailureKind::Utf8Invalid, "verify_islwepak", "malformed utf-8 package id"});
    }
    const std::uint32_t count = decode_u32_le(data.data() + off);
    off += 4u;
    if (count > limits.max_directory_entries) {
        return std::unexpected(Error{FailureKind::ParserBound, "verify_islwepak", "pak entry count exceeds limit"});
    }
    m.content_hash = expected_h;

    for (std::uint32_t i = 0; i < count; ++i) {
        if (body_end - off < 4u) {
            return std::unexpected(Error{FailureKind::ChecksumMismatch, "verify_islwepak", "truncated entry"});
        }
        const std::uint32_t plen = decode_u32_le(data.data() + off);
        off += 4u;
        if (plen == 0u || plen > 4096u || plen > body_end - off || body_end - off - plen < 16u) {
            return std::unexpected(Error{FailureKind::ChecksumMismatch, "verify_islwepak", "truncated path"});
        }
        const std::string p(reinterpret_cast<const char*>(data.data() + off), plen);
        off += plen;
        auto val = world::validate_sandboxed_pak_path(p);
        if (!val) return std::unexpected(val.error());
        const std::uint64_t raw_len = decode_u64_le(data.data() + off);
        off += 8u;
        const std::uint64_t comp_len = decode_u64_le(data.data() + off);
        off += 8u;
        if (raw_len > limits.max_record_raw_bytes) {
            return std::unexpected(
                Error{FailureKind::ParserBound, "verify_islwepak", "pak entry raw_len exceeds limit"});
        }
        if (comp_len > limits.max_record_payload_bytes) {
            return std::unexpected(
                Error{FailureKind::ParserBound, "verify_islwepak", "pak entry comp_len exceeds limit"});
        }
        if (comp_len > static_cast<std::uint64_t>(body_end - off)) {
            return std::unexpected(Error{FailureKind::ChecksumMismatch, "verify_islwepak", "truncated payload"});
        }
        auto dec = persistence::framed_lz_block_decompress(data.subspan(off, static_cast<std::size_t>(comp_len)),
                                                           static_cast<std::size_t>(raw_len), limits);
        if (!dec) return std::unexpected(dec.error());
        off += static_cast<std::size_t>(comp_len);
        m.entry_paths.push_back(*val);
    }

    if (off != body_end) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "verify_islwepak", "trailing bytes in pak"});
    }
    const Status st = world::validate_mod_package(m, limits);
    if (!st.ok()) {
        return std::unexpected(Error{FailureKind::InputValidation, "verify_islwepak", st.message});
    }
    return m;
}

Result<world::ModPackageManifest> verify_islwepak(const std::filesystem::path& pak_path, const ParserLimits& limits) {
    std::ifstream ifs(pak_path, std::ios::binary | std::ios::ate);
    if (!ifs) return std::unexpected(Error{FailureKind::InputValidation, "verify_islwepak", "cannot open pak"});
    const auto sz = ifs.tellg();
    if (sz < 0) {
        return std::unexpected(Error{FailureKind::InternalInvariant, "verify_islwepak", "tellg failed"});
    }
    if (static_cast<std::uint64_t>(sz) > limits.max_pak_file_bytes) {
        return std::unexpected(Error{FailureKind::ParserBound, "verify_islwepak", "pak exceeds max_pak_file_bytes"});
    }
    if (sz < 56) return std::unexpected(Error{FailureKind::ChecksumMismatch, "verify_islwepak", "pak too short"});
    std::vector<std::uint8_t> data(static_cast<std::size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()))) {
        return std::unexpected(Error{FailureKind::InternalInvariant, "verify_islwepak", "pak read failed"});
    }
    return verify_islwepak_bytes(data, limits);
}

Result<std::vector<world::ModPackageManifest>> mount_mod_packages(const std::filesystem::path& mods_dir,
                                                                  const ParserLimits& limits) {
    std::vector<world::ModPackageManifest> mounted;
    std::error_code ec;
    if (!std::filesystem::exists(mods_dir, ec) || !std::filesystem::is_directory(mods_dir, ec)) {
        return mounted;
    }
    std::vector<std::filesystem::path> pak_files;
    for (const auto& de : std::filesystem::directory_iterator(mods_dir, ec)) {
        if (ec) break;
        const auto sst = de.symlink_status(ec);
        if (ec || std::filesystem::is_symlink(sst) || !std::filesystem::is_regular_file(sst)) continue;
        if (de.path().extension() == ".islwepak") {
            pak_files.push_back(de.path());
        }
    }
    std::sort(pak_files.begin(), pak_files.end());
    for (const auto& pf : pak_files) {
        auto man = verify_islwepak(pf, limits);
        if (!man) return std::unexpected(man.error());
        mounted.push_back(std::move(*man));
    }
    world::sort_mod_packages_deterministic(mounted);
    return mounted;
}

std::filesystem::path default_user_data_dir() {
    std::filesystem::path base;
#ifdef _WIN32
    // Wide, because the narrow environment replaces every letter outside the system's code page with '?'.
    wchar_t* local_app = nullptr;
    std::size_t len = 0;
    if (_wdupenv_s(&local_app, &len, L"LOCALAPPDATA") == 0 && local_app != nullptr && local_app[0] != L'\0') {
        base = std::filesystem::path(local_app) / "ProceduralDungeons";
    }
    std::free(local_app);
    if (base.empty()) {
        wchar_t* user_prof = nullptr;
        if (_wdupenv_s(&user_prof, &len, L"USERPROFILE") == 0 && user_prof != nullptr && user_prof[0] != L'\0') {
            base = std::filesystem::path(user_prof) / "AppData" / "Local" / "ProceduralDungeons";
        }
        std::free(user_prof);
    }
#else
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && xdg[0] != '\0') {
        base = std::filesystem::path(xdg) / "procedural-dungeons";
    } else if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
        base = std::filesystem::path(home) / ".local" / "share" / "procedural-dungeons";
    }
#endif
    if (base.empty()) {
        base = std::filesystem::current_path() / "saves";
    }
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    return base;
}

JsonValue diff_world_containers(const std::filesystem::path& a, const std::filesystem::path& b) {
    JsonValue j = JsonValue::object();
    auto ca = persistence::SaveContainer::open_existing(a);
    auto cb = persistence::SaveContainer::open_existing(b);
    if (!ca || !cb) {
        j["ok"] = false;
        j["error"] = "failed to open one or both containers";
        return j;
    }
    const std::string ha = hex_encode(ca->world_checkpoint_hash());
    const std::string hb = hex_encode(cb->world_checkpoint_hash());
    j["ok"] = true;
    j["checkpoint_equal"] = (ha == hb);
    j["hash_a"] = ha;
    j["hash_b"] = hb;
    j["generation_a"] = static_cast<std::int64_t>(ca->active_superblock().generation);
    j["generation_b"] = static_cast<std::int64_t>(cb->active_superblock().generation);
    j["segments_a"] = static_cast<std::int64_t>(ca->directory().size());
    j["segments_b"] = static_cast<std::int64_t>(cb->directory().size());
    if (auto conflict = persistence::detect_branch_conflict(*ca, *cb)) {
        j["same_world"] = conflict->same_world;
        j["branch_divergent"] = conflict->divergent;
    } else {
        j["same_world"] = false;
        j["branch_divergent"] = false;
    }
    j["forked_branch_a"] = (ca->header().flags & persistence::kFileFlagForkedBranch) != 0u;
    j["forked_branch_b"] = (cb->header().flags & persistence::kFileFlagForkedBranch) != 0u;
    return j;
}

JsonValue repair_world_container(const std::filesystem::path& path) {
    JsonValue j = JsonValue::object();
    persistence::RecoveryReport rep{};
    auto sc = persistence::SaveContainer::open_existing(path, ParserLimits{}, &rep);
    if (!sc) {
        j["ok"] = false;
        j["error"] = sc.error().message;
        return j;
    }
    auto comp = sc->compact();
    j["ok"] = comp.has_value();
    j["recovered_via_reverse_scan"] = rep.recovered_via_reverse_scan;
    j["active_generation"] = static_cast<std::int64_t>(sc->active_superblock().generation);
    j["world_checkpoint_hash"] = hex_encode(sc->world_checkpoint_hash());
    return j;
}

JsonValue compact_world_container(const std::filesystem::path& path) {
    JsonValue j = JsonValue::object();
    auto sc = persistence::SaveContainer::open_existing(path);
    if (!sc) {
        j["ok"] = false;
        j["error"] = sc.error().message;
        return j;
    }
    const std::string before = hex_encode(sc->world_checkpoint_hash());
    auto comp = sc->compact();
    const std::string after = hex_encode(sc->world_checkpoint_hash());
    j["ok"] = comp.has_value() && (before == after);
    j["hash_preserved"] = (before == after);
    j["world_checkpoint_hash"] = after;
    return j;
}

JsonValue drop_world_derivable_caches(const std::filesystem::path& path) {
    JsonValue j = JsonValue::object();
    auto sc = persistence::SaveContainer::open_existing(path);
    if (!sc) {
        j["ok"] = false;
        j["error"] = sc.error().message;
        return j;
    }
    const std::string before = hex_encode(sc->world_checkpoint_hash());
    const std::size_t segs_before = sc->directory().size();
    auto dr = sc->drop_derivable_caches();
    const std::string after = hex_encode(sc->world_checkpoint_hash());
    j["ok"] = dr.has_value() && (before == after);
    if (!dr) j["error"] = dr.error().message;
    j["hash_preserved"] = (before == after);
    j["segments_before"] = static_cast<std::int64_t>(segs_before);
    j["segments_after"] = static_cast<std::int64_t>(sc->directory().size());
    j["world_checkpoint_hash"] = after;
    return j;
}

JsonValue migrate_world_container(const std::filesystem::path& source_v2_path,
                                  const std::filesystem::path& output_v3_path) {
    JsonValue j = JsonValue::object();
    auto res = persistence::migrate_v2_to_v3(source_v2_path, output_v3_path);
    if (!res) {
        j["ok"] = false;
        j["error"] = res.error().message;
        return j;
    }
    j["ok"] = true;
    j["source_v2_path"] = res->source_v2_path.generic_string();
    j["output_v3_path"] = res->output_v3_path.generic_string();
    j["world_id_hi"] = static_cast<std::int64_t>(res->world_id.hi);
    j["world_id_lo"] = static_cast<std::int64_t>(res->world_id.lo);
    j["source_container_version"] = static_cast<std::int64_t>(res->source_container_version);
    j["output_container_version"] = static_cast<std::int64_t>(res->output_container_version);
    j["output_flags"] = static_cast<std::int64_t>(res->output_flags);
    j["migrated_player_state"] = res->migrated_player_state;
    j["pinned_generator_bundle_hash"] = hex_encode(res->pinned_generator_bundle_hash);
    j["pre_migration_checkpoint_hash"] = hex_encode(res->pre_migration_checkpoint_hash);
    j["post_migration_checkpoint_hash"] = hex_encode(res->post_migration_checkpoint_hash);
    j["post_migration_authoritative_hash"] = hex_encode(res->post_migration_authoritative_hash);
    return j;
}

JsonValue fork_world_container(const std::filesystem::path& source_v3_path,
                               const std::filesystem::path& forked_v3_path) {
    JsonValue j = JsonValue::object();
    auto res = persistence::fork_local_branch(source_v3_path, forked_v3_path);
    if (!res) {
        j["ok"] = false;
        j["error"] = res.error().message;
        return j;
    }
    const auto wid = decode_stable_id_le(res->header().world_id);
    StableId branch_id{};
    if (auto lw = res->load_world_snapshot(true)) {
        branch_id = lw->Omega.branch_id;
    }
    j["ok"] = true;
    j["source_v3_path"] = source_v3_path.generic_string();
    j["forked_v3_path"] = forked_v3_path.generic_string();
    j["world_id_hi"] = static_cast<std::int64_t>(wid.hi);
    j["world_id_lo"] = static_cast<std::int64_t>(wid.lo);
    j["branch_id_hi"] = static_cast<std::int64_t>(branch_id.hi);
    j["branch_id_lo"] = static_cast<std::int64_t>(branch_id.lo);
    j["flags"] = static_cast<std::int64_t>(res->header().flags);
    j["world_checkpoint_hash"] = hex_encode(res->world_checkpoint_hash());
    return j;
}

JsonValue scan_seeds(std::uint64_t seed_start, std::uint32_t count) {
    JsonValue j = JsonValue::object();
    JsonValue arr = JsonValue::array();
    const std::uint32_t n = std::clamp(count, 1u, 64u);
    for (std::uint32_t i = 0; i < n; ++i) {
        const Seed128 seed = seed128_from_u64(0x1517E001ull, seed_start + i);
        generation::geology::GeologyContext gctx{};
        gctx.world_key = derive_world_key(seed);
        auto wp = chunk_to_world_center(MacroCoord{}, ChunkCoord3D{0, 0, 0});
        const auto geo = generation::geology::sample_geology(gctx, wp ? *wp : WorldPosition{});
        const auto cave = generation::speleogenesis::sample_cave(gctx, wp ? *wp : WorldPosition{}, geo);
        JsonValue item = JsonValue::object();
        item["seed_lo"] = static_cast<std::int64_t>(seed_start + i);
        item["rock_id"] = static_cast<std::int64_t>(geo.rock_id);
        item["ore_present"] = geo.ore.present;
        item["cave_process"] = cave.component_id;
        arr.mutable_array().push_back(std::move(item));
    }
    j["ok"] = true;
    j["scanned"] = static_cast<std::int64_t>(n);
    j["results"] = std::move(arr);
    return j;
}

JsonValue run_conformance_audit() {
    const Seed128 seed = seed128_from_u64(0x1517E2026ull, 42ull);
    auto rules = config::resolve_rule_stack("determinism_reference", seed);
    world::World w = world::World::create(seed, *rules);
    simulation::run_world_genesis(w, 200u);
    simulation::step_world_tick(w, kEnvStepTicks20Hz);

    bool all_recipes_balanced = true;
    for (const auto& r : simulation::recipes_catalog()) {
        if (!simulation::verify_recipe_gram_balance(r)) all_recipes_balanced = false;
    }
    const bool single_custodian = simulation::verify_single_custodian_artifacts(w);

    // UNI-MESH-001..004 HeroLOD (256 mm) closed SdfGraph enclosure audit (§7.2 #4)
    geometry::SdfGraph hero_g;
    const auto hero_root = hero_g.add_hex_prism(Vec3Mm{4096, 4096, 4096}, 2000, 1800);
    auto hero_field = [&](Vec3Mm p) -> float { return static_cast<float>(hero_g.evaluate_mm(hero_root, p)) * 0.001f; };
    const AabbMm hero_dom{Vec3Mm{0, 0, 0}, Vec3Mm{8192, 8192, 8192}};
    const auto hero_mesh = geometry::extract_hero_lod_surface(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 32, hero_field);
    auto hero_rep = geometry::verify_mesh_manifold_and_enclosure(hero_mesh, hero_dom, {}, false);
    geometry::verify_conservative_voxel_enclosure(hero_dom, 256LL, hero_field, Vec3Mm{4096, 4096, 4096}, {}, false,
                                                  hero_rep);
    const bool hero_lod_audit_ok = !hero_mesh.vertices.empty() && hero_rep.ok() && hero_rep.open_boundary_edges == 0u;

    JsonValue j = JsonValue::object();
    j["ok"] = all_recipes_balanced && single_custodian && hero_lod_audit_ok;
    j["recipes_gram_balanced"] = all_recipes_balanced;
    j["single_custodian_artifacts"] = single_custodian;
    j["hero_lod_audit_ok"] = hero_lod_audit_ok;
    j["hero_lod_verts"] = static_cast<std::int64_t>(hero_mesh.vertices.size());
    j["authoritative_hash"] = hex_encode(w.compute_authoritative_hash());
    return j;
}

JsonValue run_slo_check() {
    const Seed128 seed = seed128_from_u64(0x1517E2026ull, 99ull);
    auto rules = config::resolve_rule_stack("default", seed);
    world::World w = world::World::create(seed, *rules);
    simulation::run_world_genesis(w, 150u);

    JobSystem sim_jobs(2u);
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i)
        simulation::step_world_tick(w, kEnvStepTicks20Hz, &sim_jobs);
    const auto t1 = std::chrono::steady_clock::now();
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
    const std::int64_t avg_us = us / 20;
    const std::uint64_t rss_bytes = release_support::process_working_set_bytes();
    constexpr std::uint64_t kRamBudget = 640ull * 1024ull * 1024ull;

    JsonValue j = JsonValue::object();
    j["ok"] = (avg_us <= 4000 && rss_bytes <= kRamBudget); // <= 4.0 ms per 50 ms step & <= 640 MiB RAM (§16.3.1)
    j["avg_tick_us"] = avg_us;
    j["budget_us"] = 4000;
    j["working_set_bytes"] = static_cast<std::int64_t>(rss_bytes);
    j["ram_budget_bytes"] = static_cast<std::int64_t>(kRamBudget);
    return j;
}

} // namespace islwe::tools
