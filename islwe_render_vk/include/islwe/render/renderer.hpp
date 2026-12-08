#pragma once

#include "islwe/core/types.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/render/render_types.hpp"
#include "islwe/text/text_shaper.hpp"

#include <array>
#include <compare>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::render {

// Right-handed Vulkan [0, 1] Y-flipped Perspective Matrix & LookAt (§16.2)
[[nodiscard]] std::array<float, 16> make_vulkan_perspective(float fov_y_rad, float aspect, float zn = 0.10f,
                                                            float zf = 256.0f) noexcept;
[[nodiscard]] std::array<float, 16> make_look_at(float ex, float ey, float ez, float cx, float cy, float cz, float ux,
                                                 float uy, float uz) noexcept;
[[nodiscard]] std::array<float, 16> mul_mat4(const std::array<float, 16>& a, const std::array<float, 16>& b) noexcept;
[[nodiscard]] std::array<float, 16> make_cubemap_face_vp(int face_index, float lx, float ly, float lz, float zn,
                                                         float zf) noexcept;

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

// Shipping 2D HUD Canvas builder (used by both islwe_game and showcase/editor)
class HudCanvas {
public:
    HudCanvas(std::uint32_t width, std::uint32_t height, text::GlyphAtlas512* atlas)
        : w_(static_cast<float>(width > 0 ? width : 1u)), h_(static_cast<float>(height > 0 ? height : 1u)),
          atlas_(atlas) {}

    void clear() { vertices_.clear(); }
    void add_rect(float x, float y, float w, float h, float r, float g, float b, float a);
    void add_rect_outline(float x, float y, float w, float h, float thick, float r, float g, float b, float a);
    void add_line(float x0, float y0, float x1, float y1, float thick, float r, float g, float b, float a);
    // Draws UTF-8 text (Latin, en-XA accented, and shaped RTL Arabic) via uGlyphAtlas
    void add_text(float x, float y, float scale, std::string_view utf8_text, float r, float g, float b, float a = 1.0f);

    [[nodiscard]] const std::vector<HudVertex>& vertices() const noexcept { return vertices_; }
    [[nodiscard]] float width() const noexcept { return w_; }
    [[nodiscard]] float height() const noexcept { return h_; }

private:
    [[nodiscard]] float to_ndc_x(float px) const noexcept { return (px / w_) * 2.0f - 1.0f; }
    [[nodiscard]] float to_ndc_y(float py) const noexcept { return (py / h_) * 2.0f - 1.0f; }

    float w_{1440.0f};
    float h_{900.0f};
    text::GlyphAtlas512* atlas_{nullptr};
    std::vector<HudVertex> vertices_;
};

struct RenderFrameDesc {
    std::vector<GpuPresentationVertex> world_vertices;
    std::vector<std::uint32_t> world_indices;
    std::vector<StaticChunkDraw> static_chunk_draws;
    std::vector<StaticChunkDraw> static_shadow_chunk_draws;
    std::vector<HudVertex> hud_vertices;
    PushConstants push{};
    SceneLightsUbo lights{};
    bool render_shadows{true};
    std::uint32_t shadow_index_count{0}; // 0 = draw all world_indices; >0 = draw only [0..shadow_index_count)
    float max_flicker_frac{-1.0f};       // <0 = shader default (5.5%); >=0 = explicit GPU flicker amplitude cap
};

struct RendererInitOptions {
    std::uint32_t width{1440};
    std::uint32_t height{900};
    bool offscreen{false};                // True = headless Vulkan offscreen image (zero window needed)
    bool enable_validation{false};        // Also enabled via ISLWE_VK_VALIDATION=1 environment variable
    bool vsync{true};                     // Windowed swapchain present mode: true=FIFO, false=Mailbox/Immediate
    bool force_legacy_render_pass{false}; // Forces VkRenderPass path even when Vulkan 1.3 dynamic rendering exists
    bool offscreen_non_srgb{false};       // Uses UNORM offscreen format (tests software sRGB gamma encoding)
    bool offscreen_rgba{false};           // Uses R8G8B8A8 offscreen format (tests RGBA->BMP channel swizzle)
    std::uint32_t shadow_cubemap_size{512};
    platform::NativeWindowHandle window{};
};

struct RendererTelemetry {
    std::string gpu_name;
    std::uint32_t api_version{0};
    bool is_srgb{true};
    bool offscreen{false};
    bool is_software_rasterizer{false};
    bool dynamic_rendering{false};
    bool synchronization2{false};
    bool queue_submit2{false};
    bool validation_active{false};
    std::uint32_t validation_errors{0};
    bool has_timestamp_queries{false};
    double last_gpu_frame_us{0.0};
    double last_gpu_shadow_us{0.0};
    double last_gpu_main_us{0.0};
    double last_gpu_hud_us{0.0};
    bool has_memory_budget_ext{false};
    std::uint64_t device_vram_used_bytes{0};
    std::uint64_t device_vram_budget_bytes{0};
    std::uint64_t allocated_vram_bytes{0};
    std::uint32_t uploaded_chunk_meshes{0};
    bool target_supports_transfer_src{true};
    bool vsync_active{true};
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t shadow_cubemap_size{512};
    std::uint64_t frames_rendered{0};
};

// Production Vulkan 1.3 GGX PBR + 6-Face Omnidirectional Lantern Shadow Cubemap + 2D HUD Renderer (§16)
class VulkanRenderer : public StaticGpuMeshSink {
public:
    VulkanRenderer();
    ~VulkanRenderer() override;

    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    Status init(const RendererInitOptions& opts);
    Status resize(std::uint32_t width, std::uint32_t height);
    Status reconfigure_shadow_cubemap(std::uint32_t shadow_cubemap_size);
    Status set_vsync(bool enabled);
    void shutdown();

    // Uploads or updates a static per-chunk GPU mesh keyed by (cx, cy, cz, lod) (§15.1, §16.1)
    Status upload_chunk_mesh(RenderChunkMeshKey key, std::uint64_t generation,
                             const std::vector<GpuPresentationVertex>& vertices,
                             const std::vector<std::uint32_t>& indices) override;
    void evict_chunk_mesh(RenderChunkMeshKey key) override;
    void clear_chunk_meshes() override;
    [[nodiscard]] bool has_chunk_mesh(RenderChunkMeshKey key, std::uint64_t generation = 0u) const noexcept;
    [[nodiscard]] std::size_t uploaded_chunk_count() const noexcept;

    // Uploads coupled PBR textures (uAlbedoAo + uNormalRoughMetal) for UV-mode asset shading (§13.3, §16.2)
    Status upload_pbr_textures(std::uint32_t width, std::uint32_t height, const std::uint8_t* albedo_ao_rgba8,
                               const std::uint8_t* normal_rough_metal_rgba8);

    // Uploads 512x512 R8_UNORM glyph atlas into HUD descriptor binding 0
    Status upload_glyph_atlas(const text::GlyphAtlas512& atlas);

    // Renders shadow cubemap (6 faces) + main GGX 3D pass + 2D HUD overlay
    Status render_frame(const RenderFrameDesc& frame);

    // Captures last rendered swapchain or offscreen image to 24-bit bottom-up .bmp (§16.4)
    Status capture_screenshot_bmp(const std::filesystem::path& out_bmp_path);

    [[nodiscard]] bool initialized() const noexcept override;
    [[nodiscard]] RendererTelemetry telemetry() const;

private:
    struct Impl;
    Impl* impl_{nullptr};
};

} // namespace islwe::render
