#include "islwe/media/materials.hpp"
#include "islwe/math/noise.hpp"

#include <algorithm>
#include <cmath>

namespace islwe::media::materials {

namespace {

inline std::uint8_t to_u8(float v) noexcept {
    return static_cast<std::uint8_t>(std::clamp(std::llround(v * 255.0f), 0LL, 255LL));
}

} // namespace

const char* material_class_name(MaterialClass mc) noexcept {
    switch (mc) {
    case MaterialClass::Stone:
        return "Stone";
    case MaterialClass::Wood:
        return "Wood";
    case MaterialClass::Metal:
        return "Metal";
    case MaterialClass::OxidizedMetal:
        return "OxidizedMetal";
    case MaterialClass::Fabric:
        return "Fabric";
    case MaterialClass::Leather:
        return "Leather";
    case MaterialClass::Masonry:
        return "Masonry";
    case MaterialClass::Biological:
        return "Biological";
    case MaterialClass::WetFlowstone:
        return "WetFlowstone";
    case MaterialClass::EvaporiteSelenite:
        return "EvaporiteSelenite";
    case MaterialClass::AnthraciteCoal:
        return "AnthraciteCoal";
    case MaterialClass::SulfurOchreCrust:
        return "SulfurOchreCrust";
    default:
        return "Unknown";
    }
}

PbrMaps synthesize_pbr_material(const WorldKey& key, MaterialClass mc, std::uint32_t resolution,
                                std::uint32_t variant) {
    const std::uint32_t res = (resolution >= 128u) ? 128u : 64u;
    PbrMaps out{};
    out.material_class = mc;
    out.width = res;
    out.height = res;
    out.albedo_ao_rgba8.resize(static_cast<std::size_t>(res) * res * 4u);
    out.normal_rough_metal_rgba8.resize(static_cast<std::size_t>(res) * res * 4u);

    std::vector<float> height_map(static_cast<std::size_t>(res) * res, 0.5f);
    std::vector<float> base_r(height_map.size()), base_g(height_map.size()), base_b(height_map.size());
    std::vector<float> rough(height_map.size(), 0.7f), metal(height_map.size(), 0.0f), ao(height_map.size(), 1.0f);

    const std::uint32_t salt = 0x7700u + static_cast<std::uint32_t>(mc) * 131u + variant * 17u;

    for (std::uint32_t y = 0; y < res; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(res);
        for (std::uint32_t x = 0; x < res; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(res);
            const std::size_t i =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(res) + static_cast<std::size_t>(x);
            const Vec3Mm p{static_cast<std::int64_t>(x * 256u), static_cast<std::int64_t>(y * 256u), 0};
            const float fbm = static_cast<float>(math::fbm_gradient_noise3(key, salt, p, 4096LL, 4)) / 65536.0f;
            const auto wor = math::worley3_q16(key, salt + 3u, p, 4096LL);
            const float cell = static_cast<float>(wor.f2_minus_f1_q16) / 65536.0f;
            const float n01 = std::clamp(fbm * 0.5f + 0.5f, 0.0f, 1.0f);

            float cr = 0.5f, cg = 0.5f, cb = 0.5f, rh = 0.75f, mt = 0.0f, h = n01, aov = 0.85f + 0.15f * n01;

            switch (mc) {
            case MaterialClass::Stone:
                cr = 0.44f + 0.18f * n01;
                cg = 0.42f + 0.16f * n01;
                cb = 0.39f + 0.14f * n01;
                rh = 0.72f + 0.18f * (1.0f - n01);
                mt = 0.0f;
                h = 0.6f * n01 + 0.4f * std::clamp(cell, 0.0f, 1.0f);
                break;
            case MaterialClass::Wood: {
                const float grain = 0.5f + 0.5f * std::sin((u * 18.0f + fbm * 2.5f) * 3.14159f);
                cr = 0.38f + 0.18f * grain;
                cg = 0.25f + 0.12f * grain;
                cb = 0.14f + 0.07f * grain;
                rh = 0.76f + 0.14f * (1.0f - grain);
                mt = 0.0f;
                h = grain;
                break;
            }
            case MaterialClass::Metal:
                cr = 0.56f + 0.12f * n01;
                cg = 0.58f + 0.12f * n01;
                cb = 0.62f + 0.12f * n01;
                rh = 0.22f + 0.14f * n01;
                mt = 0.90f;
                h = 0.45f + 0.15f * n01;
                break;
            case MaterialClass::OxidizedMetal: {
                // Crevice-coupled rust/verdigris: metallic drops to 0.08, roughness rises to 0.85 (§13.3)
                const float crevice = std::clamp(1.0f - cell * 2.4f, 0.0f, 1.0f);
                const float rust = std::clamp(crevice * 0.75f + (1.0f - n01) * 0.45f, 0.0f, 1.0f);
                cr = 0.54f * (1.0f - rust) + 0.48f * rust;
                cg = 0.55f * (1.0f - rust) + 0.22f * rust;
                cb = 0.58f * (1.0f - rust) + 0.11f * rust;
                mt = 0.88f * (1.0f - rust) + 0.08f * rust;
                rh = 0.28f * (1.0f - rust) + 0.85f * rust;
                h = 0.5f + 0.3f * (1.0f - crevice);
                aov = 0.60f + 0.40f * (1.0f - crevice);
                break;
            }
            case MaterialClass::Fabric: {
                const float weave = ((x % 4u < 2u) ^ (y % 4u < 2u)) ? 1.0f : 0.65f;
                cr = 0.58f * weave;
                cg = 0.19f * weave;
                cb = 0.16f * weave;
                rh = 0.88f;
                mt = 0.0f;
                h = weave * 0.7f + 0.3f * n01;
                break;
            }
            case MaterialClass::Leather:
                cr = 0.34f + 0.10f * n01;
                cg = 0.21f + 0.07f * n01;
                cb = 0.13f + 0.05f * n01;
                rh = 0.58f + 0.18f * cell;
                mt = 0.0f;
                h = 0.5f + 0.3f * cell;
                break;
            case MaterialClass::Masonry: {
                const int row = static_cast<int>(v * 6.0f);
                const float su = std::fmod(u * 3.0f + ((row & 1) ? 0.5f : 0.0f), 1.0f);
                const float sv = std::fmod(v * 6.0f, 1.0f);
                const float mortar = (su < 0.06f || su > 0.94f || sv < 0.08f || sv > 0.92f) ? 0.0f : 1.0f;
                cr = (0.50f + 0.14f * n01) * (0.28f + 0.72f * mortar);
                cg = (0.47f + 0.13f * n01) * (0.28f + 0.72f * mortar);
                cb = (0.42f + 0.11f * n01) * (0.28f + 0.72f * mortar);
                rh = 0.76f + 0.16f * (1.0f - mortar);
                mt = 0.0f;
                h = 0.2f + 0.7f * mortar + 0.1f * n01;
                aov = 0.45f + 0.55f * mortar;
                break;
            }
            case MaterialClass::Biological:
                cr = 0.22f + 0.20f * n01;
                cg = 0.64f + 0.22f * n01;
                cb = 0.54f + 0.22f * n01;
                rh = 0.50f + 0.15f * n01;
                mt = 0.0f;
                h = 0.4f + 0.5f * cell;
                break;
            case MaterialClass::WetFlowstone: {
                const float rib = 0.5f + 0.5f * std::sin(u * 24.0f + fbm * 3.2f);
                cr = 0.66f + 0.16f * rib;
                cg = 0.58f + 0.14f * rib;
                cb = 0.46f + 0.12f * rib;
                rh = 0.16f;
                mt = 0.0f;
                h = rib; // Exact roughness = 0.16 (§13.3)
                break;
            }
            case MaterialClass::EvaporiteSelenite:
                cr = 0.86f + 0.10f * n01;
                cg = 0.90f + 0.08f * n01;
                cb = 0.94f + 0.05f * n01;
                rh = 0.09f;
                mt = 0.0f;
                h = 0.5f + 0.35f * cell; // Exact roughness = 0.09 (§13.3)
                break;
            case MaterialClass::AnthraciteCoal:
                cr = 0.08f + 0.05f * n01;
                cg = 0.08f + 0.05f * n01;
                cb = 0.10f + 0.06f * n01;
                rh = 0.24f;
                mt = 0.05f;
                h = 0.4f + 0.5f * cell; // Exact roughness = 0.24 (§13.3)
                break;
            case MaterialClass::SulfurOchreCrust:
                // Acid-drainage yellowboy ochre + yellow sulfur crystal specks
                cr = 0.72f + 0.20f * n01;
                cg = 0.48f + 0.26f * cell;
                cb = 0.10f + 0.08f * n01;
                rh = 0.78f - 0.22f * std::clamp(cell, 0.0f, 1.0f);
                mt = 0.0f;
                h = 0.35f + 0.6f * cell;
                break;
            default:
                break;
            }

            height_map[i] = h;
            base_r[i] = cr;
            base_g[i] = cg;
            base_b[i] = cb;
            rough[i] = rh;
            metal[i] = mt;
            ao[i] = aov;
        }
    }

    // Derive tangent-space normals from height field via periodic Sobel/central difference
    double sum_r = 0.0, sum_m = 0.0;
    for (std::uint32_t y = 0; y < res; ++y) {
        const std::uint32_t ym = (y + res - 1u) % res;
        const std::uint32_t yp = (y + 1u) % res;
        for (std::uint32_t x = 0; x < res; ++x) {
            const std::uint32_t xm = (x + res - 1u) % res;
            const std::uint32_t xp = (x + 1u) % res;
            const std::size_t res_sz = static_cast<std::size_t>(res);
            const std::size_t i = static_cast<std::size_t>(y) * res_sz + static_cast<std::size_t>(x);
            const float dhdx = (height_map[static_cast<std::size_t>(y) * res_sz + static_cast<std::size_t>(xp)] -
                                height_map[static_cast<std::size_t>(y) * res_sz + static_cast<std::size_t>(xm)]) *
                               2.2f;
            const float dhdy = (height_map[static_cast<std::size_t>(yp) * res_sz + static_cast<std::size_t>(x)] -
                                height_map[static_cast<std::size_t>(ym) * res_sz + static_cast<std::size_t>(x)]) *
                               2.2f;
            float nx = -dhdx, ny = -dhdy, nz = 1.0f;
            const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            nx /= nl;
            ny /= nl;

            out.albedo_ao_rgba8[i * 4 + 0] = to_u8(base_r[i]);
            out.albedo_ao_rgba8[i * 4 + 1] = to_u8(base_g[i]);
            out.albedo_ao_rgba8[i * 4 + 2] = to_u8(base_b[i]);
            out.albedo_ao_rgba8[i * 4 + 3] = to_u8(ao[i]);

            out.normal_rough_metal_rgba8[i * 4 + 0] = to_u8(nx * 0.5f + 0.5f);
            out.normal_rough_metal_rgba8[i * 4 + 1] = to_u8(ny * 0.5f + 0.5f);
            out.normal_rough_metal_rgba8[i * 4 + 2] = to_u8(rough[i]);
            out.normal_rough_metal_rgba8[i * 4 + 3] = to_u8(metal[i]);

            sum_r += rough[i];
            sum_m += metal[i];
        }
    }
    const double n_tex = static_cast<double>(res) * static_cast<double>(res);
    out.mean_roughness = static_cast<float>(sum_r / n_tex);
    out.mean_metallic = static_cast<float>(sum_m / n_tex);
    return out;
}

} // namespace islwe::media::materials
