#include "islwe/media/materials.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace islwe::media::materials {

namespace {

constexpr float kTwoPi = 6.28318530717958647692f;

inline std::uint8_t to_u8(float v) noexcept {
    return static_cast<std::uint8_t>(std::clamp(std::llround(v * 255.0f), 0LL, 255LL));
}

inline std::int32_t to_q16(float v) noexcept {
    return static_cast<std::int32_t>(std::clamp(std::llround(v * 65536.0f), -65536LL, 65536LL));
}

inline std::uint32_t lattice_hash(const PhiloxKey& pk, std::uint32_t salt, int gx, int gy,
                                  std::uint32_t channel) noexcept {
    PhiloxCounter ctr{static_cast<std::uint32_t>(gx), static_cast<std::uint32_t>(gy), salt, channel};
    return philox4x32_10(ctr, pk)[0];
}

// Strictly periodic 2D gradient noise on an integer torus [0, period) x [0, period) (§13.2)
float periodic_grad_noise2(const PhiloxKey& pk, std::uint32_t salt, float u, float v, int period) noexcept {
    const float px = u * static_cast<float>(period);
    const float py = v * static_cast<float>(period);
    const int x0 = static_cast<int>(std::floor(px));
    const int y0 = static_cast<int>(std::floor(py));
    const float fx = px - static_cast<float>(x0);
    const float fy = py - static_cast<float>(y0);

    auto wrap = [&](int a) noexcept -> int {
        const int r = a % period;
        return (r < 0) ? (r + period) : r;
    };
    const int ix0 = wrap(x0);
    const int iy0 = wrap(y0);
    const int ix1 = wrap(x0 + 1);
    const int iy1 = wrap(y0 + 1);

    auto grad_dot = [&](int gx, int gy, float dx, float dy) noexcept -> float {
        const std::uint32_t h = lattice_hash(pk, salt, gx, gy, 0u);
        static constexpr std::array<float, 16> kGx = {
            1.0f,  0.9238795f,  0.7071068f,  0.3826834f,  0.0f, -0.3826834f, -0.7071068f, -0.9238795f,
            -1.0f, -0.9238795f, -0.7071068f, -0.3826834f, 0.0f, 0.3826834f,  0.7071068f,  0.9238795f};
        static constexpr std::array<float, 16> kGy = {
            0.0f, 0.3826834f,  0.7071068f,  0.9238795f,  1.0f,  0.9238795f,  0.7071068f,  0.3826834f,
            0.0f, -0.3826834f, -0.7071068f, -0.9238795f, -1.0f, -0.9238795f, -0.7071068f, -0.3826834f};
        const std::size_t idx = h & 15u;
        return kGx[idx] * dx + kGy[idx] * dy;
    };

    const float n00 = grad_dot(ix0, iy0, fx, fy);
    const float n10 = grad_dot(ix1, iy0, fx - 1.0f, fy);
    const float n01 = grad_dot(ix0, iy1, fx, fy - 1.0f);
    const float n11 = grad_dot(ix1, iy1, fx - 1.0f, fy - 1.0f);

    const float sx = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
    const float sy = fy * fy * fy * (fy * (fy * 6.0f - 15.0f) + 10.0f);
    const float nx0 = n00 + sx * (n10 - n00);
    const float nx1 = n01 + sx * (n11 - n01);
    return nx0 + sy * (nx1 - nx0);
}

// 4-octave strictly periodic FBM in [-1, 1]
float periodic_fbm2(const PhiloxKey& pk, std::uint32_t salt, float u, float v) noexcept {
    float sum = 0.0f;
    float amp = 0.5f;
    float norm = 0.0f;
    int period = 4;
    for (int oct = 0; oct < 4; ++oct) {
        sum += amp * periodic_grad_noise2(pk, salt + static_cast<std::uint32_t>(oct) * 53u, u, v, period);
        norm += amp;
        amp *= 0.5f;
        period *= 2;
    }
    return (norm > 0.0f) ? std::clamp((sum / norm) * 1.4f, -1.0f, 1.0f) : 0.0f;
}

// Strictly periodic 2D Worley F2 - F1 cellular distance on an integer torus [0, period)^2
float periodic_worley_f2_minus_f1(const PhiloxKey& pk, std::uint32_t salt, float u, float v, int period) noexcept {
    const float px = u * static_cast<float>(period);
    const float py = v * static_cast<float>(period);
    const int cx = static_cast<int>(std::floor(px));
    const int cy = static_cast<int>(std::floor(py));

    auto wrap = [&](int a) noexcept -> int {
        const int r = a % period;
        return (r < 0) ? (r + period) : r;
    };

    float d1 = 1e9f;
    float d2 = 1e9f;
    for (int oy = -1; oy <= 1; ++oy) {
        for (int ox = -1; ox <= 1; ++ox) {
            const int gx = wrap(cx + ox);
            const int gy = wrap(cy + oy);
            PhiloxCounter ctr{static_cast<std::uint32_t>(gx), static_cast<std::uint32_t>(gy), salt, 7u};
            const auto r = philox4x32_10(ctr, pk);
            const float jx = static_cast<float>(r[0] >> 8) / 16777216.0f;
            const float jy = static_cast<float>(r[1] >> 8) / 16777216.0f;
            const float dx = (static_cast<float>(cx + ox) + jx) - px;
            const float dy = (static_cast<float>(cy + oy) + jy) - py;
            const float dist = std::sqrt(dx * dx + dy * dy);
            if (dist < d1) {
                d2 = d1;
                d1 = dist;
            } else if (dist < d2) {
                d2 = dist;
            }
        }
    }
    return std::clamp(d2 - d1, 0.0f, 1.0f);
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
    const std::size_t texel_count = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);
    PbrMaps out{};
    out.material_class = mc;
    out.width = res;
    out.height = res;
    out.albedo_r_q16.resize(texel_count, 0);
    out.albedo_g_q16.resize(texel_count, 0);
    out.albedo_b_q16.resize(texel_count, 0);
    out.normal_x_q16.resize(texel_count, 0);
    out.normal_y_q16.resize(texel_count, 0);
    out.roughness_q16.resize(texel_count, 0);
    out.metallic_q16.resize(texel_count, 0);
    out.ao_q16.resize(texel_count, 0);
    out.height_q16.resize(texel_count, 0);
    out.albedo_ao_rgba8.resize(texel_count * 4u, 0u);
    out.normal_rough_metal_rgba8.resize(texel_count * 4u, 0u);

    std::vector<float> height_map(texel_count, 0.5f);
    std::vector<float> base_r(texel_count), base_g(texel_count), base_b(texel_count);
    std::vector<float> rough(texel_count, 0.7f), metal(texel_count, 0.0f), ao(texel_count, 1.0f);

    const std::uint32_t salt = 0x7700u + static_cast<std::uint32_t>(mc) * 131u + variant * 17u;
    std::uint8_t ctx[8];
    encode_u32_le(ctx, static_cast<std::uint32_t>(mc));
    encode_u32_le(ctx + 4, variant);
    const PhiloxKey pk = derive_philox_stream(key, "ISLWE/MEDIA/PBR", ctx, salt).key;

    for (std::uint32_t y = 0; y < res; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(res);
        for (std::uint32_t x = 0; x < res; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(res);
            const std::size_t i =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(res) + static_cast<std::size_t>(x);
            const float fbm = periodic_fbm2(pk, salt, u, v);
            const float cell = periodic_worley_f2_minus_f1(pk, salt + 3u, u, v, 6);
            const float n01 = std::clamp(fbm * 0.5f + 0.5f, 0.0f, 1.0f);

            float cr = 0.5f, cg = 0.5f, cb = 0.5f, rh = 0.75f, mt = 0.0f, h = n01, aov = 0.85f + 0.15f * n01;

            switch (mc) {
            case MaterialClass::Stone:
                cr = 0.44f + 0.18f * n01;
                cg = 0.42f + 0.16f * n01;
                cb = 0.39f + 0.14f * n01;
                rh = 0.72f + 0.18f * (1.0f - n01);
                mt = 0.0f;
                h = 0.6f * n01 + 0.4f * cell;
                break;
            case MaterialClass::Wood: {
                // Integer harmonic frequency in u so wood grain tiles seamlessly
                const float grain = 0.5f + 0.5f * std::sin(kTwoPi * (9.0f * u + fbm * 1.25f));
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
                // Crevice-coupled rust/verdigris: metallic drops to 0.08, roughness rises to 0.85 in crevices (§13.2)
                const float crevice = std::clamp(1.0f - cell * 3.0f, 0.0f, 1.0f);
                const float rust = std::clamp(crevice * 0.90f + (1.0f - n01) * 0.55f, 0.0f, 1.0f);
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
                const int row = static_cast<int>(std::floor(v * 6.0f));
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
                // Integer harmonic frequency in u for seamless flowstone draperies
                const float rib = 0.5f + 0.5f * std::sin(kTwoPi * (4.0f * u + fbm * 0.55f));
                cr = 0.66f + 0.16f * rib;
                cg = 0.58f + 0.14f * rib;
                cb = 0.46f + 0.12f * rib;
                rh = 0.16f; // Exact roughness = 0.16 -> byte 41 (§13.2)
                mt = 0.0f;
                h = rib;
                break;
            }
            case MaterialClass::EvaporiteSelenite:
                cr = 0.86f + 0.10f * n01;
                cg = 0.90f + 0.08f * n01;
                cb = 0.94f + 0.05f * n01;
                rh = 0.09f; // Exact roughness = 0.09 -> byte 23 (§13.2)
                mt = 0.0f;
                h = 0.5f + 0.35f * cell;
                break;
            case MaterialClass::AnthraciteCoal:
                cr = 0.08f + 0.05f * n01;
                cg = 0.08f + 0.05f * n01;
                cb = 0.10f + 0.06f * n01;
                rh = 0.24f; // Exact roughness = 0.24 -> byte 61 (§13.2)
                mt = 0.05f;
                h = 0.4f + 0.5f * cell;
                break;
            case MaterialClass::SulfurOchreCrust:
                // Acid-drainage yellowboy ochre + yellow sulfur crystal specks
                cr = 0.72f + 0.20f * n01;
                cg = 0.48f + 0.26f * cell;
                cb = 0.10f + 0.08f * n01;
                rh = 0.78f - 0.22f * cell;
                mt = 0.0f;
                h = 0.35f + 0.6f * cell;
                break;
            default:
                break;
            }

            height_map[i] = std::clamp(h, 0.0f, 1.0f);
            base_r[i] = std::clamp(cr, 0.0f, 1.0f);
            base_g[i] = std::clamp(cg, 0.0f, 1.0f);
            base_b[i] = std::clamp(cb, 0.0f, 1.0f);
            rough[i] = std::clamp(rh, 0.0f, 1.0f);
            metal[i] = std::clamp(mt, 0.0f, 1.0f);
            ao[i] = std::clamp(aov, 0.0f, 1.0f);
        }
    }

    // Derive tangent-space normals from strictly periodic height field via wrapped central difference
    double sum_r = 0.0, sum_m = 0.0;
    const std::size_t res_sz = static_cast<std::size_t>(res);
    for (std::uint32_t y = 0; y < res; ++y) {
        const std::uint32_t ym = (y + res - 1u) % res;
        const std::uint32_t yp = (y + 1u) % res;
        for (std::uint32_t x = 0; x < res; ++x) {
            const std::uint32_t xm = (x + res - 1u) % res;
            const std::uint32_t xp = (x + 1u) % res;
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

            out.albedo_r_q16[i] = to_q16(base_r[i]);
            out.albedo_g_q16[i] = to_q16(base_g[i]);
            out.albedo_b_q16[i] = to_q16(base_b[i]);
            out.normal_x_q16[i] = to_q16(nx);
            out.normal_y_q16[i] = to_q16(ny);
            out.roughness_q16[i] = to_q16(rough[i]);
            out.metallic_q16[i] = to_q16(metal[i]);
            out.ao_q16[i] = to_q16(ao[i]);
            out.height_q16[i] = to_q16(height_map[i]);

            out.albedo_ao_rgba8[i * 4u + 0u] = to_u8(base_r[i]);
            out.albedo_ao_rgba8[i * 4u + 1u] = to_u8(base_g[i]);
            out.albedo_ao_rgba8[i * 4u + 2u] = to_u8(base_b[i]);
            out.albedo_ao_rgba8[i * 4u + 3u] = to_u8(ao[i]);

            out.normal_rough_metal_rgba8[i * 4u + 0u] = to_u8(nx * 0.5f + 0.5f);
            out.normal_rough_metal_rgba8[i * 4u + 1u] = to_u8(ny * 0.5f + 0.5f);
            out.normal_rough_metal_rgba8[i * 4u + 2u] = to_u8(rough[i]);
            out.normal_rough_metal_rgba8[i * 4u + 3u] = to_u8(metal[i]);

            sum_r += rough[i];
            sum_m += metal[i];
        }
    }
    const double n_tex = static_cast<double>(res) * static_cast<double>(res);
    out.mean_roughness = static_cast<float>(sum_r / n_tex);
    out.mean_metallic = static_cast<float>(sum_m / n_tex);
    return out;
}

PbrMaps synthesize_glacial_ice_material(const WorldKey& key, std::uint32_t resolution, std::uint32_t variant) {
    const std::uint32_t res = (resolution >= 256u) ? 256u : ((resolution >= 128u) ? 128u : 64u);
    const std::size_t texel_count = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);
    PbrMaps out{};
    out.material_class = MaterialClass::EvaporiteSelenite;
    out.width = res;
    out.height = res;
    out.ior_milli = 1'310;
    out.albedo_r_q16.resize(texel_count, 0);
    out.albedo_g_q16.resize(texel_count, 0);
    out.albedo_b_q16.resize(texel_count, 0);
    out.normal_x_q16.resize(texel_count, 0);
    out.normal_y_q16.resize(texel_count, 0);
    out.roughness_q16.resize(texel_count, 0);
    out.metallic_q16.resize(texel_count, 0);
    out.ao_q16.resize(texel_count, 0);
    out.height_q16.resize(texel_count, 0);
    out.albedo_ao_rgba8.resize(texel_count * 4u, 0u);
    out.normal_rough_metal_rgba8.resize(texel_count * 4u, 0u);

    std::vector<float> height_map(texel_count, 0.5f);
    std::vector<float> base_r(texel_count), base_g(texel_count), base_b(texel_count);

    const std::uint32_t salt = 0x7700u + static_cast<std::uint32_t>(kGlacialIceMatId) * 131u + variant * 17u;
    std::uint8_t ctx[8];
    encode_u32_le(ctx, static_cast<std::uint32_t>(kGlacialIceMatId));
    encode_u32_le(ctx + 4, variant);
    const PhiloxKey pk = derive_philox_stream(key, "ISLWE/MEDIA/PBR", ctx, salt).key;

    for (std::uint32_t y = 0; y < res; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(res);
        for (std::uint32_t x = 0; x < res; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(res);
            const std::size_t i =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(res) + static_cast<std::size_t>(x);
            const float fbm = periodic_fbm2(pk, salt, u, v);
            const float cell = periodic_worley_f2_minus_f1(pk, salt + 3u, u, v, 6);
            const float n01 = std::clamp(fbm * 0.5f + 0.5f, 0.0f, 1.0f);
            const float vein = std::clamp(1.0f - cell * 3.2f, 0.0f, 1.0f);

            height_map[i] = std::clamp(0.45f + 0.35f * cell + 0.20f * n01, 0.0f, 1.0f);
            base_r[i] = std::clamp(0.62f + 0.16f * n01 + 0.12f * vein, 0.0f, 1.0f);
            base_g[i] = std::clamp(0.84f + 0.10f * n01 + 0.06f * vein, 0.0f, 1.0f);
            base_b[i] = std::clamp(0.92f + 0.06f * cell + 0.02f * vein, 0.0f, 1.0f);
        }
    }

    constexpr float kIceRough = 0.065f; // Roughness = 0.065 -> byte 17 (§5.2, §13.2)
    constexpr float kIceMetal = 0.0f;
    const std::size_t res_sz = static_cast<std::size_t>(res);
    for (std::uint32_t y = 0; y < res; ++y) {
        const std::uint32_t ym = (y + res - 1u) % res;
        const std::uint32_t yp = (y + 1u) % res;
        for (std::uint32_t x = 0; x < res; ++x) {
            const std::uint32_t xm = (x + res - 1u) % res;
            const std::uint32_t xp = (x + 1u) % res;
            const std::size_t i = static_cast<std::size_t>(y) * res_sz + static_cast<std::size_t>(x);
            const float dhdx = (height_map[static_cast<std::size_t>(y) * res_sz + static_cast<std::size_t>(xp)] -
                                height_map[static_cast<std::size_t>(y) * res_sz + static_cast<std::size_t>(xm)]) *
                               1.6f;
            const float dhdy = (height_map[static_cast<std::size_t>(yp) * res_sz + static_cast<std::size_t>(x)] -
                                height_map[static_cast<std::size_t>(ym) * res_sz + static_cast<std::size_t>(x)]) *
                               1.6f;
            float nx = -dhdx, ny = -dhdy, nz = 1.0f;
            const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            nx /= nl;
            ny /= nl;
            const float aov = 0.88f + 0.12f * height_map[i];

            out.albedo_r_q16[i] = to_q16(base_r[i]);
            out.albedo_g_q16[i] = to_q16(base_g[i]);
            out.albedo_b_q16[i] = to_q16(base_b[i]);
            out.normal_x_q16[i] = to_q16(nx);
            out.normal_y_q16[i] = to_q16(ny);
            out.roughness_q16[i] = to_q16(kIceRough);
            out.metallic_q16[i] = 0;
            out.ao_q16[i] = to_q16(aov);
            out.height_q16[i] = to_q16(height_map[i]);

            out.albedo_ao_rgba8[i * 4u + 0u] = to_u8(base_r[i]);
            out.albedo_ao_rgba8[i * 4u + 1u] = to_u8(base_g[i]);
            out.albedo_ao_rgba8[i * 4u + 2u] = to_u8(base_b[i]);
            out.albedo_ao_rgba8[i * 4u + 3u] = to_u8(aov);

            out.normal_rough_metal_rgba8[i * 4u + 0u] = to_u8(nx * 0.5f + 0.5f);
            out.normal_rough_metal_rgba8[i * 4u + 1u] = to_u8(ny * 0.5f + 0.5f);
            out.normal_rough_metal_rgba8[i * 4u + 2u] = to_u8(kIceRough);
            out.normal_rough_metal_rgba8[i * 4u + 3u] = to_u8(kIceMetal);
        }
    }
    out.mean_roughness = kIceRough;
    out.mean_metallic = kIceMetal;
    return out;
}

} // namespace islwe::media::materials
