#pragma once

#include "islwe/core/types.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/render/hud_canvas.hpp"
#include "islwe/render/render_types.hpp"
#include "islwe/text/text_shaper.hpp"

#include <algorithm>
#include <array>
#include <compare>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::render {

// Right-handed Vulkan [0, 1] Y-flipped Perspective Matrix & LookAt (§14.1)
[[nodiscard]] std::array<float, 16> make_vulkan_perspective(float fov_y_rad, float aspect, float zn = 0.10f,
                                                            float zf = 256.0f) noexcept;
[[nodiscard]] std::array<float, 16> mul_mat4(const std::array<float, 16>& a, const std::array<float, 16>& b) noexcept;
[[nodiscard]] std::array<float, 16> make_cubemap_face_vp(int face_index, float lx, float ly, float lz, float zn,
                                                         float zf) noexcept;

struct RenderFrameDesc {
    std::vector<GpuPresentationVertex> world_vertices;
    std::vector<std::uint32_t> world_indices;
    std::vector<StaticChunkDraw> static_chunk_draws;
    std::vector<StaticChunkDraw> static_shadow_chunk_draws; // All that stand in the way of light, in view or not
    RockInPicture rock_in_picture{};                        // Of world_indices, if any
    std::vector<HudVertex> hud_vertices;
    PushConstants push{};
    SceneLightsUbo lights{};
    std::array<std::uint64_t, kMaxSceneLights>
        light_ids{}; // The same for a light from picture to picture; 0 = its number
    // For so many lights in each picture the rock around them may be drawn again; 0 = for all that are in view. Until
    // it is drawn for the first time, a light is not in the picture.
    std::uint32_t lights_drawn_anew_each_picture{0};
    bool render_shadows{true};           // Of the lamp. No light of the world goes through rock.
    std::uint32_t shadow_index_count{0}; // 0 = draw all world_indices; >0 = draw only [0..shadow_index_count)
    float max_flicker_frac{-1.0f};       // <0 = shader default (5.5%); >=0 = explicit GPU flicker amplitude cap
    float eye_time_s{-1.0f};             // When the eye sees it; <0 = the eye is used to this picture at once
    float brightness_stops{0.0f};        // The setting, -kBrightnessStops to kBrightnessStops
    float fixed_exposure{0.0f};          // 0 = what the eye is used to
    std::filesystem::path capture_screenshot_bmp_path; // When non-empty, copies BEFORE vkQueuePresentKHR
};

struct ScaledExtent2D {
    std::uint32_t width{0};
    std::uint32_t height{0};
};

[[nodiscard]] inline ScaledExtent2D compute_scaled_scene_extent(std::uint32_t display_w, std::uint32_t display_h,
                                                                std::uint16_t render_scale_q8) noexcept {
    const std::uint32_t sq8 = std::clamp<std::uint32_t>(render_scale_q8, 128u, 256u);
    if (sq8 >= 256u) return {display_w, display_h};
    const std::uint32_t sw = std::clamp<std::uint32_t>((display_w * sq8 + 128u) / 256u, 64u, std::max(64u, display_w));
    const std::uint32_t sh = std::clamp<std::uint32_t>((display_h * sq8 + 128u) / 256u, 64u, std::max(64u, display_h));
    return {sw, sh};
}

enum class VulkanPresentMode : std::uint8_t {
    Offscreen = 0,
    Immediate = 1,
    Mailbox = 2,
    Fifo = 3,
    FifoRelaxed = 4,
    Unknown = 5,
};

[[nodiscard]] constexpr const char* vulkan_present_mode_name(VulkanPresentMode m) noexcept {
    switch (m) {
    case VulkanPresentMode::Offscreen:
        return "offscreen";
    case VulkanPresentMode::Immediate:
        return "immediate";
    case VulkanPresentMode::Mailbox:
        return "mailbox";
    case VulkanPresentMode::Fifo:
        return "fifo";
    case VulkanPresentMode::FifoRelaxed:
        return "fifo_relaxed";
    case VulkanPresentMode::Unknown:
        return "unknown";
    }
    return "unknown";
}

enum class RenderUpscaleFilter : std::uint8_t {
    SharpenedBicubic = 0,
    Bilinear = 1,
};

[[nodiscard]] constexpr const char* render_upscale_filter_name(RenderUpscaleFilter f) noexcept {
    switch (f) {
    case RenderUpscaleFilter::SharpenedBicubic:
        return "sharpened_bicubic";
    case RenderUpscaleFilter::Bilinear:
        return "bilinear";
    }
    return "sharpened_bicubic";
}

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
    std::uint16_t render_scale_q8{256u};
    RenderUpscaleFilter upscale_filter{RenderUpscaleFilter::SharpenedBicubic};
    std::uint32_t display_refresh_hz{0u};
    std::string preferred_gpu;
    bool preferred_gpu_allow_fallback{false};
    std::uint32_t failed_gpu_index{0xFFFFFFFFu}; // A device that did not start; taken only when there is no other
    bool fail_after_device{false};               // Tests: the chosen device does not start
    platform::NativeWindowHandle window{};
    void (*on_startup_phase)(void* user_data, const char* phase, bool ok, const char* detail){nullptr};
    void* on_startup_phase_user{nullptr};
};

struct RendererTelemetry {
    std::string gpu_name;
    std::uint32_t gpu_index{0};
    std::string gpu_selection_reason;
    bool gpu_fallback_used{false};
    std::vector<std::string> available_gpu_names;
    std::string driver_name;
    std::string driver_info;
    std::uint32_t driver_version{0};
    std::uint32_t api_version{0};
    std::uint32_t swapchain_image_count{0};
    std::string failed_phase;
    VulkanInitFailureKind failure_kind{VulkanInitFailureKind::None};
    std::uint32_t detected_api_version{0};
    bool is_srgb{true};
    bool offscreen{false};
    bool is_software_rasterizer{false};
    VulkanDeviceType device_type{VulkanDeviceType::Other};
    bool dynamic_rendering{false};
    bool synchronization2{false};
    bool queue_submit2{false};
    bool validation_active{false};
    std::uint32_t validation_errors{0};
    bool has_timestamp_queries{false};
    double last_gpu_frame_us{0.0};
    double last_gpu_shadow_us{0.0};
    double last_gpu_main_us{0.0};
    double last_gpu_upscale_us{0.0};
    double last_gpu_hud_us{0.0};
    double last_cpu_record_us{0.0};
    double last_cpu_submit_us{0.0};
    double last_cpu_wait_display_us{0.0};
    bool has_memory_budget_ext{false};
    std::uint64_t device_vram_used_bytes{0};
    std::uint64_t device_vram_budget_bytes{0};
    std::uint64_t allocated_vram_bytes{0};
    std::uint32_t uploaded_chunk_meshes{0};
    bool target_supports_transfer_src{true};
    bool vsync_active{true};
    VulkanPresentMode present_mode{VulkanPresentMode::Offscreen};
    std::uint32_t display_refresh_hz{0u};
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t scene_width{0};
    std::uint32_t scene_height{0};
    std::uint16_t render_scale_q8{256u};
    RenderUpscaleFilter upscale_filter{RenderUpscaleFilter::SharpenedBicubic};
    std::uint32_t shadow_cubemap_size{512};
    std::uint64_t frames_rendered{0};
    EyeState eye{}; // After the last picture whose drawing has ended
    std::uint32_t last_lights_in_picture{0};
    std::uint32_t last_lights_waiting{0};    // In reach, and the rock around them is not drawn yet or not as it is now
    std::uint32_t last_lights_drawn_anew{0}; // The rock around them, on six sides
    std::uint32_t last_shadow_meshes{0};     // Drawn for that and for the lamp
};

// What a frame holds before exposure and tone curve: linear light, three floats a pixel, rows from the top (§14.5)
struct LinearPicture {
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::vector<float> rgb;
};

// Production Vulkan 1.3 GGX PBR + 6-Face Omnidirectional Lantern Shadow Cubemap + 2D HUD Renderer (§14)
class VulkanRenderer : public StaticGpuMeshSink {
public:
    VulkanRenderer();
    ~VulkanRenderer() override;

    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    Status init(const RendererInitOptions& opts);
    Status resize(std::uint32_t width, std::uint32_t height);
    Status reconfigure_shadow_cubemap(std::uint32_t shadow_cubemap_size);
    Status set_render_scale(std::uint16_t render_scale_q8);
    Status set_upscale_filter(RenderUpscaleFilter filter);
    Status set_vsync(bool enabled);
    void shutdown();

    // Uploads or updates a static per-chunk GPU mesh keyed by (cx, cy, cz, lod) (§7.4, §14.1)
    Status upload_chunk_mesh(RenderChunkMeshKey key, std::uint64_t generation,
                             const std::vector<GpuPresentationVertex>& vertices,
                             const std::vector<std::uint32_t>& indices) override;
    void evict_chunk_mesh(RenderChunkMeshKey key) override;
    void clear_chunk_meshes() override;
    [[nodiscard]] bool has_chunk_mesh(RenderChunkMeshKey key, std::uint64_t generation = 0u) const noexcept override;
    [[nodiscard]] std::size_t uploaded_chunk_count() const noexcept;

    // Uploads coupled PBR textures (uAlbedoAo + uNormalRoughMetal) for UV-mode asset shading (§13.2, §14.1)
    Status upload_pbr_textures(std::uint32_t width, std::uint32_t height, const std::uint8_t* albedo_ao_rgba8,
                               const std::uint8_t* normal_rough_metal_rgba8);

    // Uploads 512x512 R8_UNORM glyph atlas into HUD descriptor binding 0
    Status upload_glyph_atlas(const text::GlyphAtlas512& atlas);

    // Renders shadow cubemap (6 faces) + main GGX 3D pass + 2D HUD overlay
    Status render_frame(const RenderFrameDesc& frame);

    // Captures last rendered swapchain or offscreen image to 24-bit bottom-up .bmp (§14.1)
    Status capture_screenshot_bmp(const std::filesystem::path& out_bmp_path);

    // Reads the light of the last frame, at the size of the scene and without the HUD, for measurements
    Status read_linear_light(LinearPicture& out);

    [[nodiscard]] bool initialized() const noexcept override;
    [[nodiscard]] RendererTelemetry telemetry() const;

private:
    struct Impl;
    Impl* impl_{nullptr};
};

} // namespace islwe::render
