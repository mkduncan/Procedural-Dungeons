#include "islwe/tools/tools_common.hpp"

#include <cstdio>
#include <exception>
#include <iostream>

// .islwepak Deterministic Content Packager & Sandbox Verifier (§2.2, §16.2.2, §16.2)
int main(int argc, char** argv) try {
    using namespace islwe;
    ScopedDeterministicFp fp;
    const auto args = tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_assetc " << kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout << "islwe_assetc " << kEngineVersion << "\n"
                  << "Usage: islwe_assetc pack --in <dir> --out <file.islwepak> [--id <pkg_id>] [--rank <n>]\n"
                  << "       islwe_assetc verify <file.islwepak> | --version\n";
        return 0;
    }
    const std::string cmd = args.command.empty() ? "help" : args.command;

    JsonValue j = JsonValue::object();
    if (cmd == "pack") {
        const std::string src = args.get("in", "");
        const std::string out = args.get("out", "");
        const std::string id = args.get("id", "islwe.content.pack");
        const auto rank_r = args.try_get_i64("rank", 100);
        if (!rank_r || *rank_r < 0 || *rank_r > 0xFFFFFFFFLL) {
            j["ok"] = false;
            j["error"] = rank_r ? "rank out of uint32 range" : rank_r.error().message;
            std::cout << j.to_canonical_json() << "\n";
            return 2;
        }
        const auto rank = static_cast<std::uint32_t>(*rank_r);
        const auto r = tools::build_islwepak(src, out, id, rank);
        j["ok"] = r.ok;
        j["entries"] = static_cast<std::int64_t>(r.entry_count);
        j["package_hash"] = hex_encode(r.package_hash);
        if (!r.ok) j["error"] = r.error;
    } else if (cmd == "verify") {
        const std::string pak = args.get("in", args.positional.empty() ? "" : args.positional[0]);
        auto res = tools::verify_islwepak(pak);
        j["ok"] = res.has_value();
        if (res) {
            j["package_id"] = res->package_id_utf8;
            j["load_rank"] = static_cast<std::int64_t>(res->explicit_load_rank);
            j["entries"] = static_cast<std::int64_t>(res->entry_paths.size());
            j["content_hash"] = hex_encode(res->content_hash);
        } else {
            j["error"] = res.error().message;
        }
    } else {
        j["ok"] = true;
        j["usage"] = "islwe_assetc pack --in <dir> --out <file.islwepak> [--id <pkg_id>] | verify <file.islwepak>";
    }

    std::cout << j.to_canonical_json() << "\n";
    return j["ok"].as_bool() ? 0 : 1;
} catch (const std::exception& e) {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
} catch (...) {
    std::fputs("fatal: unknown exception\n", stderr);
    return 1;
}
