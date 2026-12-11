#pragma once

#include "islwe/core/types.hpp"

#include <array>
#include <compare>
#include <cstdint>
#include <vector>

namespace islwe::render {

// 48-Byte Smooth-Normal Vertex (§14.1)
struct GpuPresentationVertex {
    float x{}, y{}, z{};      // location 0: VK_FORMAT_R32G32B32_SFLOAT    (offset 0)
    float nx{}, ny{}, nz{};   // location 1: VK_FORMAT_R32G32B32_SFLOAT    (offset 12)
    float u{}, v{};           // location 2: VK_FORMAT_R32G32_SFLOAT       (offset 24)
    float r{}, g{}, b{}, a{}; // location 3: VK_FORMAT_R32G32B32A32_SFLOAT (offset 32)
};
static_assert(sizeof(GpuPresentationVertex) == 48, "GpuPresentationVertex must be 48 bytes");

// 32-Byte 2D HUD Vertex (§15.5)
struct HudVertex {
    float x{}, y{};           // NDC [-1, +1]^2
    float u{-1.0f}, v{-1.0f}; // (-1,-1) solid; >= 0 samples uGlyphAtlas
    float r{1.0f}, g{1.0f}, b{1.0f}, a{1.0f};
};
static_assert(sizeof(HudVertex) == 32, "HudVertex must be 32 bytes");

// 128-Byte Main Push Constants (§14.1)
struct PushConstants {
    std::array<float, 16> mvp{};
    std::array<float, 4> camera_pos_mode{};   // xyz eye, w=1.0 world tagged else 0.0 UV PBR
    std::array<float, 4> light_pos_radius{};  // xyz lantern pos, w=radius
    std::array<float, 4> fog_color_density{}; // rgb fog, w=base density
    std::array<float, 4> key_color_shade{};   // rgb lamp color, w=shade_mode (0=Lit,1=Normals,2=Albedo,3=Depth)
};
static_assert(sizeof(PushConstants) == 128, "PushConstants must be 128 bytes");

// 80-Byte Shadow Cubemap Push Constants (§14.4)
struct ShadowPushConstants {
    std::array<float, 16> face_vp{};
    std::array<float, 4> light_pos_maxr{};
};
static_assert(sizeof(ShadowPushConstants) == 80, "ShadowPushConstants must be 80 bytes");

// Exact 544-Byte std140 SceneLights Uniform Buffer (§14.1)
struct SceneLightsUbo {
    std::array<float, 4> meta{};       // x=count, y=time_s, z=water_y_m, w=flags (bit0=is_srgb, bit1=shadows_on)
    std::array<float, 4> env_params{}; // x=dust_scatter, y=piezo_flash, z=ch4_halo, w=silt_turbidity
    std::array<std::array<float, 4>, 16> pos_rad{};
    std::array<std::array<float, 4>, 16> col_int{};
};
static_assert(sizeof(SceneLightsUbo) == 544, "SceneLightsUbo must be exactly 544 bytes");

struct RenderChunkMeshKey {
    std::int64_t macro_x{};
    std::int64_t macro_y{};
    std::int64_t macro_z{};
    std::int64_t cx{};
    std::int64_t cy{};
    std::int64_t cz{};
    std::uint8_t lod{0};
    friend constexpr bool operator==(RenderChunkMeshKey, RenderChunkMeshKey) noexcept = default;
    friend constexpr auto operator<=>(RenderChunkMeshKey, RenderChunkMeshKey) noexcept = default;
};

struct StaticChunkDraw {
    RenderChunkMeshKey key{};
    std::array<float, 3> offset_m{}; // Origin-chunk-relative translation applied in vertex shader
};

// Pure-CPU testable Vulkan helper functions (memory type selection, resize & screenshot guards)
struct MemoryTypeProbe {
    std::uint32_t property_flags{0};
};
[[nodiscard]] inline std::uint32_t find_memory_type_host(const MemoryTypeProbe* types, std::uint32_t type_count,
                                                         std::uint32_t type_bits,
                                                         std::uint32_t required_flags) noexcept {
    if (!types) return 0xFFFFFFFFu;
    const std::uint32_t lim = (type_count < 32u) ? type_count : 32u;
    for (std::uint32_t i = 0; i < lim; ++i) {
        if (((type_bits >> i) & 1u) != 0u && (types[i].property_flags & required_flags) == required_flags) {
            return i;
        }
    }
    return 0xFFFFFFFFu;
}
[[nodiscard]] inline Status validate_resize_extent(std::uint32_t width, std::uint32_t height) noexcept {
    if (width == 0u || height == 0u) {
        return Status{StatusCode::Unavailable, "window minimized (zero extent)"};
    }
    return kStatusOk;
}
[[nodiscard]] inline Status validate_screenshot_readback(bool supports_transfer_src, std::uint32_t vk_format) noexcept {
    if (!supports_transfer_src) {
        return Status{StatusCode::Unsupported, "render target does not support VK_IMAGE_USAGE_TRANSFER_SRC_BIT"};
    }
    switch (vk_format) {
    case 37u: // VK_FORMAT_R8G8B8A8_UNORM
    case 43u: // VK_FORMAT_R8G8B8A8_SRGB
    case 44u: // VK_FORMAT_B8G8R8A8_UNORM
    case 50u: // VK_FORMAT_B8G8R8A8_SRGB
        return kStatusOk;
    default:
        return Status{StatusCode::Unsupported, "unsupported render target format for 24-bit BMP readback"};
    }
}

// Pure-CPU abstract sink for static per-chunk GPU meshes so headless tools & unit tests
// can link islwe_infinite_streamer with zero Vulkan, windowing, or platform dependencies.
class StaticGpuMeshSink {
public:
    virtual ~StaticGpuMeshSink() = default;
    [[nodiscard]] virtual bool initialized() const noexcept = 0;
    virtual Status upload_chunk_mesh(RenderChunkMeshKey key, std::uint64_t generation,
                                     const std::vector<GpuPresentationVertex>& vertices,
                                     const std::vector<std::uint32_t>& indices) = 0;
    virtual void evict_chunk_mesh(RenderChunkMeshKey key) = 0;
    virtual void clear_chunk_meshes() = 0;
};

} // namespace islwe::render
