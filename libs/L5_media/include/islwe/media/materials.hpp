#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace islwe::media::materials {

// All 12 Coupled Procedural PBR Material Classes (§13.2)
enum class MaterialClass : std::uint8_t {
    Stone = 0,
    Wood = 1,
    Metal = 2,
    OxidizedMetal = 3,
    Fabric = 4,
    Leather = 5,
    Masonry = 6,
    Biological = 7,
    WetFlowstone = 8,
    EvaporiteSelenite = 9,
    AnthraciteCoal = 10,
    SulfurOchreCrust = 11,
    Count = 12,
};

inline constexpr std::uint16_t kGlacialIceMatId = 12u;
inline constexpr std::string_view kGlacialIceLogicalId = "mat.glacial_ice";

struct GlacialIcePbrSpec {
    std::string_view logical_id{kGlacialIceLogicalId};
    std::uint16_t mat_id{kGlacialIceMatId};
    std::int32_t density_kg_m3{917};
    std::int32_t ior_milli{1'310};       // IOR 1.310 (§5.2)
    std::int32_t f0_q16{1'180};          // ((1.310-1)/(1.310+1))^2 = 0.018009 * 65536
    std::int32_t roughness_q16{4'260};   // 0.065 shared with EvaporiteSelenite (§13.2)
    std::int32_t sss_q16{42'598};        // 0.65 (§13.2)
    std::int32_t friction_mu_q16{5'243}; // 0.08 (§5.2)
};

[[nodiscard]] constexpr GlacialIcePbrSpec glacial_ice_pbr_spec() noexcept {
    return GlacialIcePbrSpec{};
}

struct PbrMaps {
    MaterialClass material_class{MaterialClass::Stone};
    std::uint32_t width{64};
    std::uint32_t height{64};
    std::int32_t ior_milli{1'500};
    // Authoritative Q16.16 procedural PBR channels (§13.2):
    // Albedo RGB in [0, 65536], tangent normal XY in [-65536, 65536],
    // roughness / metallic / ao / height in [0, 65536].
    std::vector<std::int32_t> albedo_r_q16;
    std::vector<std::int32_t> albedo_g_q16;
    std::vector<std::int32_t> albedo_b_q16;
    std::vector<std::int32_t> normal_x_q16;
    std::vector<std::int32_t> normal_y_q16;
    std::vector<std::int32_t> roughness_q16;
    std::vector<std::int32_t> metallic_q16;
    std::vector<std::int32_t> ao_q16;
    std::vector<std::int32_t> height_q16;
    // Packed RGBA8 GPU textures (§13.2, §14.1):
    // uAlbedoAo:         R,G,B = albedo [0.255], A = ao [0.255]
    // uNormalRoughMetal: R,G = tangent normal XY in [0.255], B = roughness [0.255], A = metallic [0.255]
    std::vector<std::uint8_t> albedo_ao_rgba8;
    std::vector<std::uint8_t> normal_rough_metal_rgba8;
    float mean_roughness{0.7f};
    float mean_metallic{0.0f};
};

[[nodiscard]] const char* material_class_name(MaterialClass mc) noexcept;

[[nodiscard]] PbrMaps synthesize_pbr_material(const WorldKey& key, MaterialClass mc, std::uint32_t resolution = 64u,
                                              std::uint32_t variant = 0u);

// Synthesizes phase-coupled mat.glacial_ice PBR maps (IOR 1.310, F0=0.018009, roughness 0.065) (§5.2, §13.2)
[[nodiscard]] PbrMaps synthesize_glacial_ice_material(const WorldKey& key, std::uint32_t resolution = 64u,
                                                      std::uint32_t variant = 0u);

} // namespace islwe::media::materials
