#include "islwe/tools/tools_common.hpp"
#include "islwe/config/config.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/persistence/lz_block.hpp"
#include "islwe/release_support/release_support.hpp"
#include "islwe/simulation/living_world.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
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
                if (i + 1 < argc && !std::string_view(argv[i + 1]).starts_with("--")) {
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

std::int64_t CliArgs::get_i64(std::string_view key, std::int64_t def) const {
    auto it = options.find(key);
    if (it == options.end()) return def;
    std::int64_t v = def;
    std::from_chars(it->second.data(), it->second.data() + it->second.size(), v);
    return v;
}

double CliArgs::get_f64(std::string_view key, double def) const {
    auto it = options.find(key);
    if (it == options.end() || it->second.empty()) return def;
    char* end = nullptr;
    const double v = std::strtod(it->second.c_str(), &end);
    return (end != it->second.c_str()) ? v : def;
}

PakBuildResult build_islwepak(const std::filesystem::path& source_dir, const std::filesystem::path& out_pak_path,
                              std::string_view package_id, std::uint32_t explicit_load_rank) {
    PakBuildResult res{};
    if (!std::filesystem::exists(source_dir) || !std::filesystem::is_directory(source_dir)) {
        res.error = "source directory not found";
        return res;
    }

    std::vector<std::pair<std::string, std::filesystem::path>> entries;
    for (const auto& de : std::filesystem::recursive_directory_iterator(source_dir)) {
        if (!de.is_regular_file()) continue;
        const std::string rel = std::filesystem::relative(de.path(), source_dir).generic_string();
        auto val = world::validate_sandboxed_pak_path(rel);
        if (!val) {
            res.error = "rejected unsafe path: " + rel;
            return res;
        }
        entries.emplace_back(*val, de.path());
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
        const auto sz = static_cast<std::streamoff>(ifs.tellg());
        std::vector<std::uint8_t> raw(static_cast<std::size_t>(sz > 0 ? sz : 0));
        ifs.seekg(0, std::ios::beg);
        if (!raw.empty()) ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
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
        std::error_code ec;
        std::filesystem::create_directories(out_pak_path.parent_path(), ec);
    }
    std::ofstream ofs(out_pak_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        res.error = "cannot write pak";
        return res;
    }
    ofs.write(reinterpret_cast<const char*>(pak.data()), static_cast<std::streamsize>(pak.size()));
    ofs.close();

    res.ok = true;
    res.entry_count = entries.size();
    res.package_hash = h;
    return res;
}

Result<world::ModPackageManifest> verify_islwepak(const std::filesystem::path& pak_path) {
    std::ifstream ifs(pak_path, std::ios::binary | std::ios::ate);
    if (!ifs) return std::unexpected(Error{FailureKind::InputValidationFailure, "cannot open pak", "verify_islwepak"});
    const auto sz = ifs.tellg();
    if (sz < 56) return std::unexpected(Error{FailureKind::ChecksumFailure, "pak too short", "verify_islwepak"});
    std::vector<std::uint8_t> data(static_cast<std::size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));

    if (std::memcmp(data.data(), "ISLWEPAK", 8) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "bad pak magic", "verify_islwepak"});
    }
    const Blake3Hash expected_h = blake3_hash(std::span<const std::uint8_t>(data.data(), data.size() - 32u));
    if (std::memcmp(expected_h.data(), data.data() + data.size() - 32u, 32u) != 0) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "pak hash mismatch", "verify_islwepak"});
    }

    std::size_t off = 12u; // skip magic + ver
    world::ModPackageManifest m{};
    m.explicit_load_rank = decode_u32_le(data.data() + off);
    off += 4u;
    const std::uint32_t id_len = decode_u32_le(data.data() + off);
    off += 4u;
    if (off + id_len + 4u > data.size() - 32u) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "truncated pak id", "verify_islwepak"});
    }
    m.package_id_utf8.assign(reinterpret_cast<const char*>(data.data() + off), id_len);
    off += id_len;
    const std::uint32_t count = decode_u32_le(data.data() + off);
    off += 4u;
    m.content_hash = expected_h;

    for (std::uint32_t i = 0; i < count; ++i) {
        if (off + 4u > data.size() - 32u)
            return std::unexpected(Error{FailureKind::ChecksumFailure, "truncated entry", "verify_islwepak"});
        const std::uint32_t plen = decode_u32_le(data.data() + off);
        off += 4u;
        if (off + plen + 16u > data.size() - 32u)
            return std::unexpected(Error{FailureKind::ChecksumFailure, "truncated path", "verify_islwepak"});
        const std::string p(reinterpret_cast<const char*>(data.data() + off), plen);
        off += plen;
        auto val = world::validate_sandboxed_pak_path(p);
        if (!val) return std::unexpected(val.error());
        const std::uint64_t raw_len = decode_u64_le(data.data() + off);
        off += 8u;
        const std::uint64_t comp_len = decode_u64_le(data.data() + off);
        off += 8u;
        if (off + comp_len > data.size() - 32u)
            return std::unexpected(Error{FailureKind::ChecksumFailure, "truncated payload", "verify_islwepak"});
        auto dec = persistence::framed_lz_block_decompress(
            std::span<const std::uint8_t>(data.data() + off, static_cast<std::size_t>(comp_len)),
            static_cast<std::size_t>(raw_len));
        if (!dec) return std::unexpected(dec.error());
        off += static_cast<std::size_t>(comp_len);
        m.entry_paths.push_back(*val);
    }
    return m;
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
    simulation::step_world_tick(w, 50);

    bool all_recipes_balanced = true;
    for (const auto& r : simulation::recipes_catalog()) {
        if (!simulation::verify_recipe_gram_balance(r)) all_recipes_balanced = false;
    }
    const bool single_custodian = simulation::verify_single_custodian_artifacts(w);

    JsonValue j = JsonValue::object();
    j["ok"] = all_recipes_balanced && single_custodian;
    j["recipes_gram_balanced"] = all_recipes_balanced;
    j["single_custodian_artifacts"] = single_custodian;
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
        simulation::step_world_tick(w, 50, &sim_jobs);
    const auto t1 = std::chrono::steady_clock::now();
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
    const std::int64_t avg_us = us / 20;
    const std::uint64_t rss_bytes = release_support::process_working_set_bytes();
    constexpr std::uint64_t kRamBudget = 640ull * 1024ull * 1024ull;

    JsonValue j = JsonValue::object();
    j["ok"] = (avg_us <= 4000 && rss_bytes <= kRamBudget); // <= 4.0 ms per 50 ms step & <= 640 MiB RAM (§19)
    j["avg_tick_us"] = avg_us;
    j["budget_us"] = 4000;
    j["working_set_bytes"] = static_cast<std::int64_t>(rss_bytes);
    j["ram_budget_bytes"] = static_cast<std::int64_t>(kRamBudget);
    return j;
}

} // namespace islwe::tools
