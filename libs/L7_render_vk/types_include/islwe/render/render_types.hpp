#pragma once

#include "islwe/core/types.hpp"

#include "islwe/render/light_slots.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::render {

// How near to the player's eyes something may be and still be drawn. The body keeps 16 cm to rock, and what lies in the
// corners of a picture begins 1.7 times as far away as in its middle, so that more would cut open the rock beside them.
inline constexpr float kPlayerNearPlaneM = 0.03f;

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

// 16-Byte Push Constants of the last pass: light -> exposure and tone curve -> picture (§14.5)
struct TonePushConstants {
    float fixed_exposure{0.0f};      // 0 = what the eye is used to
    std::uint32_t filter_mode{0};    // 0 = same size, 1 = sharpened bicubic, 2 = bilinear
    std::uint32_t as_it_is{0};       // 1 = a view of normals, colours or depth: no exposure and no curve
    std::uint32_t target_encodes{1}; // 1 = an sRGB target, which encodes what it is given
};
static_assert(sizeof(TonePushConstants) == 16, "TonePushConstants must be 16 bytes");

// What the eye is used to, kept on the device from picture to picture (eye.comp)
struct EyeState {
    float exposure{1.0f};  // What light is multiplied with before the tone curve
    float used_to{0.0f};   // log2 of the luminance that the eye is used to
    float sees{0.0f};      // log2 of the luminance that it looks at
    float lit_share{0.0f}; // How much of the picture has light in it
};
static_assert(sizeof(EyeState) == 16, "EyeState must be 16 bytes");

struct EyePushConstants {
    float elapsed_s{-1.0f};
    float brightness{1.0f};
};
static_assert(sizeof(EyePushConstants) == 8, "EyePushConstants must be 8 bytes");

// The setting "Brightness" moves the exposure by up to so many stops each way. It is a factor, so that it lights
// nothing that has no light.
inline constexpr float kBrightnessStops = 2.0f;

// The value from 0 to 1 that the last pass writes for a grey light after exposure: tone curve and sRGB, as in tone.frag
[[nodiscard]] inline float shown_value(float light) noexcept {
    const float x = std::max(light, 0.0f);
    const float curve = std::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f);
    return curve <= 0.0031308f ? 12.92f * curve : 1.055f * std::pow(curve, 1.0f / 2.4f) - 0.055f;
}

// A colour with the brightness taken out, so that candela say how strong a light is
[[nodiscard]] constexpr std::array<float, 3> of_luminance_one(std::array<float, 3> rgb) noexcept {
    const float y = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
    return {rgb[0] / y, rgb[1] / y, rgb[2] / y};
}

// The lamp that a player carries (§11.4)
inline constexpr float kLampCandela = 15.0f;
inline constexpr float kLampReachM = 24.0f;

// The lamp that a player carries, and the air that its light goes through. With 0 cd it is out, and there is none.
inline void carry_lamp(PushConstants& push, const std::array<float, 3>& at, float candela,
                       float shade_mode = 0.0f) noexcept {
    constexpr auto c = of_luminance_one({1.00f, 0.74f, 0.44f});
    push.light_pos_radius = {at[0], at[1], at[2], kLampReachM};
    push.fog_color_density = {0.0f, 0.0f, 0.0f, 0.010f}; // What a metre of air takes away
    push.key_color_shade = {c[0] * candela, c[1] * candela, c[2] * candela, shade_mode};
}

// The patterns on rock repeat after this many chunks (presentation.frag).
inline constexpr std::int64_t kPatternChunks = 8;

// The uniform block SceneLights of presentation.frag (§14.1). The renderer fills `drawn_from`, and leaves out lights
// that fall on nothing in the picture.
struct SceneLightsUbo {
    std::array<float, 4> meta{};           // x=count, y=time_s, z=water_y_m around the eye, w=flags (bit1=shadows_on)
    std::array<float, 4> env_params{};     // x=dust_scatter, y=piezo_flash, z=ch4_halo, w=silt_turbidity
    std::array<float, 4> pattern_origin{}; // xyz=where the origin of the picture lies in kPatternChunks chunks (m)
    std::array<std::array<float, 4>, kMaxSceneLights> pos_rad{};    // xyz=where it is, w=how far it reaches (m)
    std::array<std::array<float, 4>, kMaxSceneLights> col_int{};    // rgb=colour, w=candela
    std::array<std::array<float, 4>, kMaxSceneLights> drawn_from{}; // xyz=where its shadows were drawn from, w=slot
    // Of the 27 chunks around the eye, x before y before z (m). Without water: -100
    std::array<std::array<float, 4>, 7> water_levels = [] {
        std::array<std::array<float, 4>, 7> none{};
        for (auto& four : none)
            four.fill(-100.0f);
        return none;
    }();
};
static_assert(sizeof(SceneLightsUbo) == 6304, "SceneLightsUbo must be exactly 6304 bytes");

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

enum class VulkanDeviceType : std::uint8_t {
    Other = 0,
    IntegratedGpu = 1,
    DiscreteGpu = 2,
    VirtualGpu = 3,
    Cpu = 4,
};

enum class VulkanInitFailureKind : std::uint8_t {
    None = 0,
    NoVulkanDriver = 1,
    VulkanVersionTooOld = 2,
    NoSuitableDevice = 3,
    Other = 4,
};

[[nodiscard]] inline const char* vulkan_device_type_name(VulkanDeviceType type) noexcept {
    switch (type) {
    case VulkanDeviceType::IntegratedGpu:
        return "integrated";
    case VulkanDeviceType::DiscreteGpu:
        return "discrete";
    case VulkanDeviceType::VirtualGpu:
        return "virtual";
    case VulkanDeviceType::Cpu:
        return "cpu";
    case VulkanDeviceType::Other:
        break;
    }
    return "other";
}

[[nodiscard]] constexpr std::uint32_t make_vulkan_api_version(std::uint32_t major, std::uint32_t minor,
                                                              std::uint32_t patch = 0u) noexcept {
    return (major << 22u) | (minor << 12u) | patch;
}

inline constexpr std::uint32_t kMinRequiredVulkanApiVersion = make_vulkan_api_version(1u, 2u, 0u);

struct VulkanPhysicalDeviceCandidate {
    std::uint32_t index{0};
    std::string name;
    std::uint32_t api_version{0};
    VulkanDeviceType device_type{VulkanDeviceType::Other};
    bool is_software_rasterizer{false};
    bool has_graphics_present_queue{false};
    std::uint32_t queue_family{0xFFFFFFFFu};
    std::uint32_t timestamp_valid_bits{0};
    bool has_swapchain_extension{false};
    bool supports_vk13_dynamic_and_sync2{false};
};

struct VulkanDeviceSelectionResult {
    bool ok{false};
    std::uint32_t chosen_index{0xFFFFFFFFu};
    VulkanInitFailureKind failure_kind{VulkanInitFailureKind::None};
    std::uint32_t highest_rejected_api_version{0};
    std::string reason;
    bool used_fallback{false};
};

[[nodiscard]] inline int vulkan_device_type_rank(VulkanDeviceType type, bool is_software_rasterizer) noexcept {
    if (is_software_rasterizer || type == VulkanDeviceType::Cpu) return 10;
    switch (type) {
    case VulkanDeviceType::DiscreteGpu:
        return 40;
    case VulkanDeviceType::IntegratedGpu:
        return 30;
    case VulkanDeviceType::VirtualGpu:
        return 20;
    case VulkanDeviceType::Other:
        return 15;
    case VulkanDeviceType::Cpu:
        return 10;
    }
    return 10;
}

[[nodiscard]] inline VulkanDeviceSelectionResult
select_vulkan_physical_device(const std::vector<VulkanPhysicalDeviceCandidate>& candidates, bool offscreen,
                              std::string_view gpu_override = {}, bool allow_fallback = false,
                              std::uint32_t failed_index = 0xFFFFFFFFu) {
    auto ascii_lower = [](std::string_view sv) {
        std::string out;
        out.reserve(sv.size());
        for (char ch : sv) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
            out.push_back(ch);
        }
        return out;
    };
    auto trim_ws = [](std::string_view sv) noexcept {
        while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
            sv.remove_prefix(1u);
        }
        while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
            sv.remove_suffix(1u);
        }
        return sv;
    };
    auto is_better_rank = [failed_index](const VulkanPhysicalDeviceCandidate& cand,
                                         const VulkanPhysicalDeviceCandidate& best) {
        // A device that did not start is tried again only when there is no other.
        if ((cand.index == failed_index) != (best.index == failed_index)) return best.index == failed_index;
        const int cr = vulkan_device_type_rank(cand.device_type, cand.is_software_rasterizer);
        const int br = vulkan_device_type_rank(best.device_type, best.is_software_rasterizer);
        if (cr != br) return cr > br;
        const int cv13 = cand.supports_vk13_dynamic_and_sync2 ? 1 : 0;
        const int bv13 = best.supports_vk13_dynamic_and_sync2 ? 1 : 0;
        if (cv13 != bv13) return cv13 > bv13;
        if (cand.api_version != best.api_version) return cand.api_version > best.api_version;
        return cand.index < best.index;
    };
    auto is_eligible = [&](const VulkanPhysicalDeviceCandidate& c) noexcept {
        return c.has_graphics_present_queue && (offscreen || c.has_swapchain_extension) &&
               c.api_version >= kMinRequiredVulkanApiVersion;
    };

    if (candidates.empty()) {
        return {false, 0xFFFFFFFFu, VulkanInitFailureKind::NoSuitableDevice, 0u, "no Vulkan GPU available", false};
    }

    const std::string_view ov = trim_ws(gpu_override);
    bool fallback_from_override = false;
    if (!ov.empty()) {
        bool is_numeric = true;
        std::uint64_t parsed = 0u;
        for (char ch : ov) {
            if (ch < '0' || ch > '9') {
                is_numeric = false;
                break;
            }
            if (parsed < 0xFFFFFFFFull) {
                parsed = parsed * 10ull + static_cast<std::uint64_t>(ch - '0');
                if (parsed > 0xFFFFFFFFull) parsed = 0xFFFFFFFFull;
            }
        }
        const VulkanPhysicalDeviceCandidate* matched = nullptr;
        if (is_numeric) {
            const auto target_idx = static_cast<std::uint32_t>(parsed);
            for (const auto& c : candidates) {
                if (c.index == target_idx) {
                    matched = &c;
                    break;
                }
            }
            if (!matched && parsed < candidates.size()) {
                matched = &candidates[static_cast<std::size_t>(parsed)];
            }
            if (!matched) {
                if (!allow_fallback) {
                    return {false,
                            0xFFFFFFFFu,
                            VulkanInitFailureKind::NoSuitableDevice,
                            0u,
                            "requested --gpu index out of range",
                            false};
                }
                fallback_from_override = true;
            }
        } else {
            const std::string ov_low = ascii_lower(ov);
            for (const auto& c : candidates) {
                if (ascii_lower(c.name) == ov_low) {
                    matched = &c;
                    break;
                }
            }
            if (!matched) {
                const VulkanPhysicalDeviceCandidate* first_sub = nullptr;
                const VulkanPhysicalDeviceCandidate* best_elig_sub = nullptr;
                for (const auto& c : candidates) {
                    if (ascii_lower(c.name).find(ov_low) == std::string::npos) continue;
                    if (!first_sub) first_sub = &c;
                    if (is_eligible(c) && (!best_elig_sub || is_better_rank(c, *best_elig_sub))) {
                        best_elig_sub = &c;
                    }
                }
                matched = best_elig_sub ? best_elig_sub : first_sub;
            }
            if (!matched) {
                if (!allow_fallback) {
                    return {false,
                            0xFFFFFFFFu,
                            VulkanInitFailureKind::NoSuitableDevice,
                            0u,
                            "requested --gpu name matched no Vulkan device",
                            false};
                }
                fallback_from_override = true;
            }
        }
        if (matched && !fallback_from_override) {
            if (!matched->has_graphics_present_queue) {
                if (!allow_fallback) {
                    return {false,
                            0xFFFFFFFFu,
                            VulkanInitFailureKind::NoSuitableDevice,
                            0u,
                            "selected --gpu device has no graphics/present queue",
                            false};
                }
                fallback_from_override = true;
            } else if (!offscreen && !matched->has_swapchain_extension) {
                if (!allow_fallback) {
                    return {false,
                            0xFFFFFFFFu,
                            VulkanInitFailureKind::NoSuitableDevice,
                            0u,
                            "selected --gpu device lacks VK_KHR_swapchain",
                            false};
                }
                fallback_from_override = true;
            } else if (matched->api_version < kMinRequiredVulkanApiVersion) {
                if (!allow_fallback) {
                    return {false,
                            0xFFFFFFFFu,
                            VulkanInitFailureKind::VulkanVersionTooOld,
                            matched->api_version,
                            "Vulkan device version is older than 1.2",
                            false};
                }
                fallback_from_override = true;
            } else {
                const char* ok_reason = allow_fallback ? (is_numeric ? "saved_index" : "saved_name")
                                                       : (is_numeric ? "override_index" : "override_name");
                return {true, matched->index, VulkanInitFailureKind::None, 0u, ok_reason, false};
            }
        }
    }

    const VulkanPhysicalDeviceCandidate* best = nullptr;
    std::uint32_t highest_old_api = 0u;
    for (const auto& c : candidates) {
        if (!c.has_graphics_present_queue) continue;
        if (!offscreen && !c.has_swapchain_extension) continue;
        if (c.api_version < kMinRequiredVulkanApiVersion) {
            if (c.api_version > highest_old_api) highest_old_api = c.api_version;
            continue;
        }
        if (!best || is_better_rank(c, *best)) {
            best = &c;
        }
    }
    if (best) {
        return {true,
                best->index,
                VulkanInitFailureKind::None,
                0u,
                fallback_from_override ? "fallback_best_available" : "auto_ranked",
                fallback_from_override};
    }
    if (highest_old_api > 0u) {
        return {false,
                0xFFFFFFFFu,
                VulkanInitFailureKind::VulkanVersionTooOld,
                highest_old_api,
                "all compatible Vulkan devices are older than 1.2",
                fallback_from_override};
    }
    return {false,
            0xFFFFFFFFu,
            VulkanInitFailureKind::NoSuitableDevice,
            0u,
            "no suitable Vulkan graphics/present device found",
            fallback_from_override};
}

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
    [[nodiscard]] virtual bool has_chunk_mesh(RenderChunkMeshKey /*key*/,
                                              std::uint64_t /*generation*/ = 0u) const noexcept {
        return false;
    }
};

// Right-handed look-at view matrix (§1.2, §14.1): forward along (c - e), right = normalize(f x u).
// Pure CPU so headless unit tests and Vulkan renderers share the exact same implementation.
[[nodiscard]] inline std::array<float, 16> make_look_at(float ex, float ey, float ez, float cx, float cy, float cz,
                                                        float ux, float uy, float uz) noexcept {
    float fx = cx - ex, fy = cy - ey, fz = cz - ez;
    const float fl = std::max(std::sqrt(fx * fx + fy * fy + fz * fz), 1e-6f);
    fx /= fl;
    fy /= fl;
    fz /= fl;

    float sx = fy * uz - fz * uy;
    float sy = fz * ux - fx * uz;
    float sz = fx * uy - fy * ux;
    const float sl = std::max(std::sqrt(sx * sx + sy * sy + sz * sz), 1e-6f);
    sx /= sl;
    sy /= sl;
    sz /= sl;

    const float vx = sy * fz - sz * fy;
    const float vy = sz * fx - sx * fz;
    const float vz = sx * fy - sy * fx;

    std::array<float, 16> m{};
    m[0] = sx;
    m[4] = sy;
    m[8] = sz;
    m[12] = -(sx * ex + sy * ey + sz * ez);
    m[1] = vx;
    m[5] = vy;
    m[9] = vz;
    m[13] = -(vx * ex + vy * ey + vz * ez);
    m[2] = -fx;
    m[6] = -fy;
    m[10] = -fz;
    m[14] = (fx * ex + fy * ey + fz * ez);
    m[3] = 0.0f;
    m[7] = 0.0f;
    m[11] = 0.0f;
    m[15] = 1.0f;
    return m;
}

} // namespace islwe::render
