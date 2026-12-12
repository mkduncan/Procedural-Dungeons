#include "islwe/core/crypto.hpp"
#include "islwe/media/geometry_assets.hpp"
#include "islwe/media/materials.hpp"
#include "islwe/tools/tools_common.hpp"

#include <array>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

bool write_rgba8_bmp(const std::filesystem::path& path, std::uint32_t w, std::uint32_t h, const std::uint8_t* rgba) {
    const std::uint32_t row_stride = ((w * 3u) + 3u) & ~3u;
    const std::uint32_t pbytes = row_stride * h;
    std::array<std::uint8_t, 54> hdr{};
    hdr[0] = 'B';
    hdr[1] = 'M';
    islwe::encode_u32_le(hdr.data() + 2, 54u + pbytes);
    islwe::encode_u32_le(hdr.data() + 10, 54u);
    islwe::encode_u32_le(hdr.data() + 14, 40u);
    islwe::encode_i32_le(hdr.data() + 18, static_cast<std::int32_t>(w));
    islwe::encode_i32_le(hdr.data() + 22, static_cast<std::int32_t>(h));
    islwe::encode_u16_le(hdr.data() + 26, 1u);
    islwe::encode_u16_le(hdr.data() + 28, 24u);
    islwe::encode_u32_le(hdr.data() + 34, pbytes);

    std::vector<std::uint8_t> buf(pbytes, 0u);
    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint32_t dy = h - 1u - y;
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::size_t si = (static_cast<std::size_t>(y) * w + x) * 4u;
            const std::size_t di = static_cast<std::size_t>(dy) * row_stride + x * 3u;
            buf[di + 0] = rgba[si + 2];
            buf[di + 1] = rgba[si + 1];
            buf[di + 2] = rgba[si + 0];
        }
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(hdr.data()), 54);
    ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    return static_cast<bool>(ofs);
}

} // namespace

// Procedural 3D Subject & Coupled PBR Material Compiler + .OBJ/.BMP Exporter (§2.2, §16.2.2)
int main(int argc, char** argv) try {
    using namespace islwe;
    ScopedDeterministicFp fp;
    const auto args = tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_mediagen " << kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout << "islwe_mediagen " << kEngineVersion << "\n"
                  << "Usage: islwe_mediagen [--seed <u64|hex128>] [--out <directory>] [--version]\n"
                  << "  Compiles all 27 procedural 3D subject meshes and 12 coupled PBR materials,\n"
                  << "  optionally exporting .obj meshes and albedo/normal .bmp maps to --out.\n";
        return 0;
    }
    const auto seed_r = args.try_get_seed128("seed", 0xAED1A001ull, 42ull);
    if (!seed_r) {
        JsonValue err = JsonValue::object();
        err["ok"] = false;
        err["error"] = seed_r.error().message;
        std::cout << err.to_canonical_json() << "\n";
        return 2;
    }
    const Seed128 seed = *seed_r;
    const WorldKey wk = derive_world_key(seed);
    const auto& recipes = media::geometry::canonical_subject_recipes();

    const std::string out_dir = args.get("out", "");
    if (!out_dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(out_dir, ec);
    }

    std::size_t compiled_meshes = 0;
    std::size_t total_verts = 0;
    bool all_bones_ok = true;

    for (std::size_t i = 0; i < recipes.size(); ++i) {
        auto m = media::geometry::compile_subject_mesh(wk, recipes[i].family, recipes[i].subject_id);
        if (!m) {
            all_bones_ok = false;
            continue;
        }
        ++compiled_meshes;
        total_verts += m->vertices.size();
        if (!m->verify_bone_weight_sums()) all_bones_ok = false;

        if (!out_dir.empty()) {
            const std::string fname = "subject_" + std::to_string(i) + ".obj";
            std::ofstream ofs(std::filesystem::path(out_dir) / fname, std::ios::binary | std::ios::trunc);
            const std::string obj = m->to_obj_string();
            ofs.write(obj.data(), static_cast<std::streamsize>(obj.size()));
        }
    }

    std::size_t compiled_mats = 0;
    for (int mc = 0; mc < 12; ++mc) {
        const auto pbr =
            media::materials::synthesize_pbr_material(wk, static_cast<media::materials::MaterialClass>(mc), 64u);
        ++compiled_mats;
        if (!out_dir.empty()) {
            const std::string base = media::materials::material_class_name(pbr.material_class);
            (void)write_rgba8_bmp(std::filesystem::path(out_dir) / (base + "_albedo.bmp"), pbr.width, pbr.height,
                                  pbr.albedo_ao_rgba8.data());
            (void)write_rgba8_bmp(std::filesystem::path(out_dir) / (base + "_nrm.bmp"), pbr.width, pbr.height,
                                  pbr.normal_rough_metal_rgba8.data());
        }
    }
    {
        const auto ice_pbr = media::materials::synthesize_glacial_ice_material(wk, 64u, 0u);
        ++compiled_mats;
        if (!out_dir.empty()) {
            (void)write_rgba8_bmp(std::filesystem::path(out_dir) / "glacial_ice_albedo.bmp", ice_pbr.width,
                                  ice_pbr.height, ice_pbr.albedo_ao_rgba8.data());
            (void)write_rgba8_bmp(std::filesystem::path(out_dir) / "glacial_ice_nrm.bmp", ice_pbr.width, ice_pbr.height,
                                  ice_pbr.normal_rough_metal_rgba8.data());
        }
    }

    JsonValue j = JsonValue::object();
    j["ok"] = (compiled_meshes == recipes.size() && compiled_mats == 13u && all_bones_ok);
    j["subjects_compiled"] = static_cast<std::int64_t>(compiled_meshes);
    j["materials_compiled"] = static_cast<std::int64_t>(compiled_mats);
    j["total_vertices"] = static_cast<std::int64_t>(total_verts);
    j["all_bone_weights_65535"] = all_bones_ok;
    std::cout << j.to_canonical_json() << "\n";
    return j["ok"].as_bool() ? 0 : 1;
} catch (const std::exception& e) {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
} catch (...) {
    std::fputs("fatal: unknown exception\n", stderr);
    return 1;
}
