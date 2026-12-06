#ifndef ISLWE_HEADLESS_ONLY
#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/audio/audio_engine.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/media/audio_synth.hpp"
#include "islwe/media/geometry_assets.hpp"
#include "islwe/media/materials.hpp"
#include "islwe/render/renderer.hpp"
#include "islwe/text/text_shaper.hpp"
#include "islwe/ui/immediate_deck.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::tests {

// =============================================================================
// GATE 8: Live Vulkan 1.3 GGX PBR + 6-Face Cubemap Shadow Screenshot Gate (>= 8 .bmp)
// =============================================================================
struct BmpStats {
    bool valid_header{false};
    double mean_luma{0.0};
    double stddev_luma{0.0};
    std::vector<std::uint8_t> rgb;
};

BmpStats inspect_bmp_file(const std::filesystem::path& path, std::uint32_t expected_w, std::uint32_t expected_h) {
    BmpStats st{};
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return st;
    std::array<std::uint8_t, 54> hdr{};
    ifs.read(reinterpret_cast<char*>(hdr.data()), 54);
    if (!ifs) return st;
    const std::uint32_t w = decode_u32_le(hdr.data() + 18);
    const std::uint32_t h = decode_u32_le(hdr.data() + 22);
    const std::uint16_t bpp = decode_u16_le(hdr.data() + 28);
    if (hdr[0] != 'B' || hdr[1] != 'M' || w != expected_w || h != expected_h || bpp != 24u) return st;

    const std::uint32_t stride = ((w * 3u) + 3u) & ~3u;
    std::vector<std::uint8_t> raw(static_cast<std::size_t>(stride) * h);
    ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    if (!ifs) return st;

    st.valid_header = true;
    st.rgb.resize(static_cast<std::size_t>(w) * h * 3u);
    double sum = 0.0, sum2 = 0.0;
    const std::size_t npix = static_cast<std::size_t>(w) * h;
    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint8_t* row = raw.data() + static_cast<std::size_t>(y) * stride;
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint8_t b = row[x * 3u + 0u];
            const std::uint8_t g = row[x * 3u + 1u];
            const std::uint8_t r = row[x * 3u + 2u];
            const std::size_t idx = (static_cast<std::size_t>(y) * w + x) * 3u;
            st.rgb[idx + 0] = r; st.rgb[idx + 1] = g; st.rgb[idx + 2] = b;
            const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            sum += lum;
            sum2 += lum * lum;
        }
    }
    st.mean_luma = sum / static_cast<double>(npix);
    const double var = std::max(0.0, (sum2 / static_cast<double>(npix)) - st.mean_luma * st.mean_luma);
    st.stddev_luma = std::sqrt(var);
    return st;
}

constexpr std::array<std::uint8_t, 16u * 9u * 3u> kRefThumb01Dungeon = {{
    181, 148, 97, 175, 143, 92, 200, 170, 112, 199, 173, 113, 212, 180, 114, 199, 165, 104, 206, 172, 107, 195, 159, 95,
    200, 164, 97, 197, 161, 95, 202, 167, 99, 203, 168, 100, 200, 165, 99, 199, 165, 99, 200, 166, 98, 203, 169, 101,
    160, 119, 62, 158, 117, 61, 147, 106, 54, 144, 104, 56, 175, 149, 98, 198, 175, 117, 203, 170, 109, 203, 167, 100,
    199, 162, 95, 196, 158, 92, 198, 161, 94, 197, 160, 93, 193, 157, 91, 197, 161, 94, 195, 159, 91, 190, 154, 88,
    188, 155, 100, 176, 140, 82, 181, 143, 80, 182, 143, 80, 180, 135, 79, 194, 164, 106, 199, 168, 109, 190, 154, 91,
    185, 146, 82, 182, 143, 80, 176, 136, 75, 179, 140, 77, 184, 145, 80, 185, 146, 82, 192, 155, 88, 197, 160, 93,
    136, 133, 99, 85, 64, 40, 177, 156, 111, 161, 136, 91, 139, 108, 67, 134, 104, 64, 162, 128, 76, 166, 130, 75,
    131, 106, 62, 126, 91, 50, 142, 105, 57, 159, 120, 66, 158, 120, 66, 173, 133, 73, 193, 156, 90, 201, 165, 99,
    139, 153, 117, 172, 147, 89, 169, 150, 106, 57, 40, 24, 24, 19, 17, 43, 27, 21, 37, 27, 23, 166, 132, 77,
    127, 119, 75, 135, 101, 57, 154, 115, 63, 108, 74, 38, 88, 59, 31, 85, 58, 31, 170, 132, 75, 192, 157, 94,
    148, 100, 72, 179, 147, 97, 165, 141, 95, 52, 34, 20, 24, 18, 15, 11, 12, 14, 18, 18, 18, 168, 134, 79,
    145, 107, 57, 139, 104, 60, 149, 111, 59, 114, 78, 40, 123, 86, 44, 91, 60, 31, 98, 71, 39, 193, 157, 92,
    143, 86, 62, 164, 131, 84, 172, 148, 100, 96, 70, 39, 48, 35, 22, 40, 32, 23, 100, 81, 52, 169, 132, 76,
    138, 101, 53, 138, 102, 56, 144, 105, 56, 111, 75, 37, 126, 87, 43, 105, 71, 35, 60, 38, 21, 177, 141, 82,
    160, 136, 92, 165, 132, 80, 191, 165, 111, 167, 136, 84, 130, 104, 63, 138, 111, 69, 161, 128, 77, 165, 128, 73,
    172, 135, 78, 169, 130, 73, 152, 112, 58, 116, 79, 39, 109, 74, 36, 96, 63, 31, 68, 43, 23, 158, 124, 70,
    146, 127, 96, 142, 124, 96, 148, 133, 105, 145, 128, 100, 136, 119, 93, 142, 123, 94, 139, 120, 92, 136, 115, 88,
    140, 119, 88, 177, 139, 79, 165, 125, 67, 122, 85, 42, 105, 69, 32, 128, 86, 40, 112, 75, 36, 183, 144, 81,
}};

constexpr std::array<std::uint8_t, 16u * 9u * 3u> kRefThumb05DelverMine = {{
    135, 215, 185, 193, 177, 123, 208, 176, 117, 212, 183, 126, 218, 193, 140, 217, 191, 138, 213, 184, 123, 170, 132, 80,
    128, 96, 62, 140, 99, 59, 149, 111, 66, 148, 118, 78, 146, 123, 92, 198, 166, 118, 208, 183, 135, 206, 182, 136,
    116, 227, 204, 166, 216, 184, 204, 184, 127, 211, 187, 129, 218, 194, 142, 218, 192, 137, 211, 180, 117, 170, 126, 74,
    153, 117, 81, 142, 91, 49, 136, 99, 65, 167, 140, 99, 211, 182, 129, 203, 175, 123, 200, 175, 125, 195, 173, 125,
    138, 227, 205, 191, 167, 109, 198, 171, 108, 175, 122, 70, 198, 173, 121, 219, 193, 135, 211, 180, 116, 150, 109, 66,
    148, 98, 58, 116, 80, 48, 161, 131, 88, 190, 160, 105, 186, 149, 95, 186, 168, 118, 175, 153, 105, 165, 140, 94,
    101, 126, 100, 110, 84, 48, 128, 138, 100, 160, 104, 53, 170, 134, 79, 160, 127, 79, 192, 156, 93, 109, 70, 39,
    107, 75, 44, 146, 110, 65, 104, 82, 52, 104, 81, 51, 155, 107, 56, 139, 163, 125, 113, 158, 129, 113, 86, 53,
    145, 111, 63, 131, 95, 54, 125, 141, 103, 168, 116, 63, 156, 115, 61, 164, 123, 69, 118, 88, 51, 39, 32, 27,
    37, 32, 28, 100, 73, 43, 124, 93, 58, 99, 74, 44, 150, 104, 56, 132, 159, 124, 148, 138, 98, 90, 72, 51,
    100, 68, 37, 125, 89, 51, 131, 95, 55, 172, 111, 56, 166, 125, 69, 168, 124, 71, 89, 66, 41, 8, 10, 15,
    15, 14, 16, 85, 60, 36, 122, 92, 58, 101, 78, 47, 157, 110, 61, 148, 119, 78, 108, 84, 56, 33, 30, 28,
    93, 63, 35, 103, 70, 40, 108, 75, 43, 168, 106, 51, 149, 103, 54, 161, 117, 65, 126, 93, 53, 92, 66, 38,
    86, 60, 35, 125, 84, 45, 133, 93, 54, 96, 67, 39, 155, 105, 56, 150, 120, 78, 128, 104, 71, 25, 23, 23,
    83, 54, 29, 130, 91, 49, 150, 110, 61, 174, 109, 52, 166, 121, 65, 153, 100, 52, 167, 117, 64, 164, 110, 58,
    162, 110, 59, 168, 118, 67, 178, 141, 87, 178, 141, 83, 152, 99, 52, 140, 107, 66, 123, 94, 60, 63, 52, 38,
    103, 82, 62, 131, 107, 82, 133, 110, 86, 133, 96, 73, 127, 99, 78, 133, 107, 83, 134, 106, 80, 134, 106, 80,
    128, 99, 76, 150, 99, 53, 150, 99, 54, 144, 91, 48, 115, 72, 41, 172, 137, 87, 167, 135, 88, 119, 95, 64,
}};

constexpr std::array<std::uint8_t, 16u * 9u * 3u> kRefThumb06CrystalRift = {{
    192, 145, 237, 177, 169, 232, 155, 187, 224, 158, 190, 223, 184, 201, 224, 224, 227, 233, 164, 193, 221, 142, 181, 216,
    151, 192, 221, 168, 208, 228, 212, 237, 244, 166, 209, 228, 148, 199, 223, 100, 208, 235, 114, 204, 229, 111, 220, 242,
    199, 154, 240, 202, 168, 242, 147, 187, 220, 142, 179, 215, 147, 179, 213, 188, 200, 217, 148, 177, 207, 140, 182, 215,
    143, 189, 219, 155, 202, 225, 170, 214, 231, 146, 200, 224, 120, 200, 226, 115, 213, 235, 135, 198, 223, 136, 230, 246,
    160, 148, 216, 214, 178, 245, 162, 172, 220, 129, 168, 203, 131, 171, 202, 131, 169, 199, 125, 168, 201, 117, 168, 203,
    113, 171, 206, 118, 180, 213, 116, 182, 214, 121, 186, 216, 133, 212, 234, 117, 190, 219, 116, 187, 217, 120, 221, 241,
    56, 83, 132, 165, 156, 205, 143, 147, 196, 142, 181, 224, 114, 191, 214, 82, 125, 138, 101, 146, 183, 105, 158, 196,
    106, 167, 204, 110, 185, 220, 108, 199, 235, 97, 167, 201, 76, 144, 185, 66, 130, 173, 54, 110, 153, 101, 192, 217,
    81, 114, 160, 86, 124, 169, 67, 108, 151, 91, 117, 144, 52, 70, 79, 39, 57, 68, 34, 56, 81, 71, 120, 162,
    67, 121, 166, 96, 162, 199, 125, 198, 227, 88, 151, 189, 51, 103, 146, 46, 92, 133, 34, 67, 100, 109, 176, 196,
    64, 97, 142, 70, 108, 153, 49, 87, 130, 36, 56, 77, 18, 25, 32, 11, 13, 16, 29, 43, 60, 90, 135, 173,
    90, 138, 176, 85, 139, 177, 114, 181, 212, 81, 135, 172, 57, 108, 150, 55, 103, 142, 40, 75, 108, 95, 150, 165,
    83, 118, 157, 84, 118, 154, 55, 92, 133, 37, 67, 99, 25, 44, 65, 22, 34, 50, 70, 104, 138, 95, 143, 178,
    101, 150, 185, 116, 166, 194, 69, 122, 163, 58, 108, 151, 63, 106, 145, 76, 117, 151, 45, 84, 119, 44, 78, 102,
    85, 121, 164, 98, 134, 177, 99, 143, 181, 68, 112, 152, 47, 85, 127, 59, 97, 137, 88, 126, 161, 92, 142, 177,
    95, 144, 179, 78, 137, 174, 55, 109, 152, 54, 104, 146, 61, 104, 139, 79, 121, 153, 71, 111, 142, 39, 69, 96,
    114, 136, 159, 99, 123, 143, 93, 121, 144, 86, 113, 141, 75, 102, 132, 74, 102, 131, 77, 109, 139, 85, 122, 151,
    81, 119, 147, 70, 134, 177, 70, 132, 175, 66, 126, 170, 70, 126, 166, 66, 123, 166, 58, 111, 153, 47, 92, 131,
}};

constexpr std::array<std::uint8_t, 16u * 9u * 3u> kRefThumb19Settlement = {{
    168, 136, 81, 174, 144, 90, 174, 147, 95, 157, 129, 80, 159, 131, 81, 180, 154, 99, 187, 163, 108, 207, 184, 125,
    199, 177, 125, 199, 179, 131, 211, 190, 135, 128, 146, 108, 80, 155, 142, 73, 149, 137, 77, 163, 153, 114, 200, 190,
    124, 103, 65, 105, 84, 51, 175, 145, 89, 161, 133, 83, 197, 175, 119, 195, 171, 113, 195, 170, 113, 203, 181, 127,
    207, 187, 136, 216, 199, 153, 200, 180, 130, 164, 158, 110, 59, 132, 123, 58, 133, 125, 65, 147, 140, 93, 182, 173,
    100, 86, 58, 129, 110, 75, 141, 119, 76, 94, 115, 92, 134, 142, 106, 203, 183, 128, 201, 179, 122, 208, 187, 134,
    208, 189, 140, 213, 196, 148, 218, 201, 151, 192, 173, 119, 80, 128, 110, 84, 133, 116, 102, 130, 104, 128, 144, 108,
    91, 69, 42, 75, 71, 53, 45, 85, 83, 45, 76, 73, 77, 86, 68, 127, 114, 77, 187, 167, 116, 204, 187, 135,
    205, 190, 142, 196, 179, 127, 180, 160, 109, 179, 160, 109, 137, 132, 87, 126, 121, 80, 119, 122, 82, 140, 136, 89,
    154, 123, 76, 162, 132, 84, 158, 129, 82, 123, 117, 91, 133, 101, 61, 147, 115, 71, 155, 126, 81, 142, 149, 109,
    176, 163, 113, 131, 111, 71, 113, 90, 54, 102, 85, 52, 95, 84, 53, 105, 98, 64, 111, 110, 76, 126, 147, 109,
    163, 130, 79, 163, 131, 80, 170, 136, 84, 165, 151, 121, 161, 128, 79, 146, 109, 63, 139, 104, 61, 137, 110, 72,
    151, 122, 77, 147, 119, 73, 52, 50, 35, 22, 23, 22, 17, 21, 23, 62, 52, 37, 142, 133, 91, 143, 147, 106,
    181, 162, 129, 183, 164, 134, 177, 157, 124, 166, 148, 115, 164, 129, 77, 159, 125, 75, 132, 100, 59, 104, 75, 45,
    141, 106, 62, 144, 116, 71, 48, 47, 34, 21, 22, 22, 12, 15, 20, 26, 24, 23, 130, 115, 74, 135, 129, 89,
    151, 117, 70, 153, 119, 70, 159, 124, 74, 157, 123, 73, 157, 123, 74, 148, 113, 67, 121, 88, 51, 104, 74, 43,
    128, 95, 55, 143, 113, 69, 105, 88, 56, 41, 37, 27, 56, 44, 21, 87, 70, 43, 137, 122, 80, 132, 122, 82,
    138, 115, 83, 129, 110, 85, 132, 112, 86, 132, 112, 86, 130, 109, 84, 130, 109, 84, 129, 109, 84, 132, 112, 86,
    130, 111, 86, 126, 108, 84, 118, 103, 81, 126, 105, 69, 121, 101, 63, 139, 121, 78, 135, 122, 81, 136, 125, 84,
}};

void check_reference_thumbnail(const BmpStats& st,
                               std::uint32_t w,
                               std::uint32_t h,
                               const std::array<std::uint8_t, 16u * 9u * 3u>& ref,
                               const char* label) {
    if (!st.valid_header || st.rgb.size() != static_cast<std::size_t>(w) * h * 3u) {
        CHECK_MSG(false, std::string(label) + " missing RGB buffer for thumbnail check");
        return;
    }
    std::array<double, 16u * 9u * 3u> cur{};
    std::size_t out_idx = 0;
    for (std::uint32_t ty = 0; ty < 9u; ++ty) {
        const std::uint32_t y0 = (ty * h) / 9u;
        const std::uint32_t y1 = ((ty + 1u) * h) / 9u;
        for (std::uint32_t tx = 0; tx < 16u; ++tx) {
            const std::uint32_t x0 = (tx * w) / 16u;
            const std::uint32_t x1 = ((tx + 1u) * w) / 16u;
            std::uint64_t sr = 0, sg = 0, sb = 0, cnt = 0;
            for (std::uint32_t y = y0; y < y1; ++y) {
                for (std::uint32_t x = x0; x < x1; ++x) {
                    const std::size_t idx = (static_cast<std::size_t>(y) * w + x) * 3u;
                    sr += st.rgb[idx + 0u];
                    sg += st.rgb[idx + 1u];
                    sb += st.rgb[idx + 2u];
                    ++cnt;
                }
            }
            cur[out_idx + 0u] = static_cast<double>(sr / cnt);
            cur[out_idx + 1u] = static_cast<double>(sg / cnt);
            cur[out_idx + 2u] = static_cast<double>(sb / cnt);
            out_idx += 3u;
        }
    }
    double abs_err = 0.0, mean_c = 0.0, mean_r = 0.0;
    for (std::size_t i = 0; i < cur.size(); ++i) {
        const double rv = static_cast<double>(ref[i]);
        abs_err += std::fabs(cur[i] - rv);
        mean_c += cur[i];
        mean_r += rv;
    }
    const double n = static_cast<double>(cur.size());
    const double mae = abs_err / n;
    mean_c /= n;
    mean_r /= n;
    double cov = 0.0, vc = 0.0, vr = 0.0;
    for (std::size_t i = 0; i < cur.size(); ++i) {
        const double dc = cur[i] - mean_c;
        const double dr = static_cast<double>(ref[i]) - mean_r;
        cov += dc * dr;
        vc += dc * dc;
        vr += dr * dr;
    }
    const double ncc = cov / std::sqrt(std::max(vc * vr, 1e-12));
    CHECK_MSG(mae <= 12.0 && ncc >= 0.92,
              std::string(label) + " reference thumbnail drift: MAE=" + std::to_string(mae) +
                  " NCC=" + std::to_string(ncc));
}

void gate_8_vulkan_shadowed_ggx_screenshots(const std::filesystem::path& capture_dir, bool keep_captures) {
    std::cout << "[Gate 8] Live Vulkan 1.3 GGX PBR + 6-Face Cubemap Shadow Screenshot Verification...\n";

    constexpr std::uint32_t kW = 1280u, kH = 720u;
    render::VulkanRenderer vk;
    render::RendererInitOptions opts{};
    opts.width = kW;
    opts.height = kH;
    opts.offscreen = true;
    opts.shadow_cubemap_size = 512u;
    const Status init_st = vk.init(opts);
    CHECK_MSG(init_st.ok(), init_st.message);
    if (!init_st.ok()) return;

    std::cout << "  GPU: " << vk.telemetry().gpu_name
              << " (dynamicRendering=" << (vk.telemetry().dynamic_rendering ? "true" : "false")
              << ", sync2=" << (vk.telemetry().synchronization2 ? "true" : "false")
              << ", queueSubmit2=" << (vk.telemetry().queue_submit2 ? "true" : "false")
              << ", validation=" << (vk.telemetry().validation_active ? "true" : "false") << ")\n";
    constexpr std::uint32_t kVulkan13Version = (1u << 22) | (3u << 12);
    if (vk.telemetry().api_version >= kVulkan13Version) {
        CHECK(vk.telemetry().dynamic_rendering);
        CHECK(vk.telemetry().synchronization2);
        CHECK(vk.telemetry().queue_submit2);
    }
    const char* req_val = std::getenv("ISLWE_REQUIRE_VK_VALIDATION");
    const bool require_val = (req_val != nullptr && req_val[0] == '1');
    CHECK_MSG(!require_val || vk.telemetry().validation_active,
              "ISLWE_REQUIRE_VK_VALIDATION=1 but VK_LAYER_KHRONOS_validation was not enabled");
    CHECK_MSG(vk.telemetry().validation_errors == 0u,
              "Vulkan validation errors during init: " + std::to_string(vk.telemetry().validation_errors));

    text::GlyphAtlas512 atlas;
    // Pre-warm Latin, en-XA, and Arabic glyphs before uploading atlas
    (void)atlas.shape_and_layout_utf8("ISLWE CHUNK (0,0,0) DEPTH -12m LANTERN SHADOWS + &");
    (void)atlas.shape_and_layout_utf8(text::localize_string("ar", "ui.new_world"));
    (void)atlas.shape_and_layout_utf8(text::localize_string("en-XA", "ui.new_world"));
    CHECK(vk.upload_glyph_atlas(atlas).ok());

    const Seed128 seed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
    runtime::InfiniteWorldStreamer streamer(seed, 0u);

    std::error_code ec;
    std::filesystem::create_directories(capture_dir, ec);

    auto render_chunk_shot = [&](const char* filename,
                                 ChunkCoord3D c,
                                 float shade_mode,
                                 bool shadows,
                                 float ch4_halo,
                                 const std::string& hud_title) -> BmpStats {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, true);
        // Back camera slightly off-center while guaranteeing camera stays strictly inside open void!
        float cam_x = lx - 1.2f;
        float cam_y = ly + 0.55f;
        float cam_z = lz + 5.6f;
        for (int pull = 0; pull < 8; ++pull) {
            if (streamer.eval_local_sdf(cam_x, cam_y, cam_z) < -0.55f) break;
            cam_x = lx + (cam_x - lx) * 0.72f;
            cam_y = ly + (cam_y - ly) * 0.72f;
            cam_z = lz + (cam_z - lz) * 0.72f;
        }
        const float tgt_x = lx + 0.4f;
        const float tgt_y = ly + 0.15f;
        const float tgt_z = lz - 4.2f;

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, ch4_halo, 0.0f, 0.0f, shade_mode,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count);
        CHECK(!fr.world_vertices.empty() && !fr.world_indices.empty());

        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        // Offset lantern slightly to the side of camera so shadows cast visibly behind pillars!
        fr.push.light_pos_radius = {cam_x + 2.2f, cam_y + 0.4f, cam_z - 1.6f, 18.0f};
        fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.022f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.46f, shade_mode};
        fr.render_shadows = shadows;

        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 700.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 700.0f, 44.0f, 2.0f, 0.85f, 0.65f, 0.28f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.4f, hud_title, 0.96f, 0.92f, 0.82f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();

        CHECK(vk.render_frame(fr).ok());
        const auto out_path = capture_dir / filename;
        CHECK(vk.capture_screenshot_bmp(out_path).ok());
        const auto st = inspect_bmp_file(out_path, kW, kH);
        CHECK_MSG(st.valid_header, std::string(filename) + " invalid BMP header");
        CHECK_MSG(st.mean_luma > 4.0, std::string(filename) + " too dark mean_luma=" + std::to_string(st.mean_luma));
        CHECK_MSG(st.stddev_luma > 6.0, std::string(filename) + " flat image stddev=" + std::to_string(st.stddev_luma));
        return st;
    };

    // 1..8: Multi-chunk, multi-depth, multi-mode subterranean captures + Shadow ON vs OFF proof!
    const auto shot_lit    = render_chunk_shot("01_chunk_0_0_0_ancient_dungeon_lit.bmp",  {0, 0, 0},  0.0f, true,  0.0f,  "CHUNK (0,0,0) | ANCIENT DUNGEON | GGX + 6-FACE SHADOWS");
    check_reference_thumbnail(shot_lit, kW, kH, kRefThumb01Dungeon, "01_chunk_0_0_0_ancient_dungeon_lit");
    const auto shot_noshad = render_chunk_shot("01b_chunk_0_0_0_no_shadows.bmp",          {0, 0, 0},  0.0f, false, 0.0f,  "CHUNK (0,0,0) | SHADOWS OFF COMPARE");
    // Prove 6-face cubemap shadows actively occlude light (pixel delta between shadows ON vs OFF!)
    std::uint64_t diff_pixels = 0;
    for (std::size_t i = 0; i + 2 < shot_lit.rgb.size() && i + 2 < shot_noshad.rgb.size(); i += 3) {
        const int dr = std::abs(static_cast<int>(shot_lit.rgb[i]) - static_cast<int>(shot_noshad.rgb[i]));
        const int dg = std::abs(static_cast<int>(shot_lit.rgb[i + 1]) - static_cast<int>(shot_noshad.rgb[i + 1]));
        const int db = std::abs(static_cast<int>(shot_lit.rgb[i + 2]) - static_cast<int>(shot_noshad.rgb[i + 2]));
        if (dr + dg + db > 12) ++diff_pixels;
    }
    CHECK_MSG(diff_pixels > 5000u, "Shadow cubemap diff_pixels=" + std::to_string(diff_pixels));
    std::filesystem::remove(capture_dir / "01b_chunk_0_0_0_no_shadows.bmp", ec);

    (void)render_chunk_shot("02_chunk_0_0_0_normals.bmp",           {0, 0, 0},  1.0f, true, 0.0f,  "CHUNK (0,0,0) | SMOOTH ANALYTICAL NORMALS");
    (void)render_chunk_shot("03_chunk_0_0_0_albedo.bmp",            {0, 0, 0},  2.0f, true, 0.0f,  "CHUNK (0,0,0) | LINEAR ALBEDO");
    (void)render_chunk_shot("04_chunk_0_0_0_depth.bmp",             {0, 0, 0},  3.0f, true, 0.0f,  "CHUNK (0,0,0) | EXPONENTIAL DEPTH");
    const auto shot_mine = render_chunk_shot("05_chunk_1_0_0_delver_mine.bmp",       {1, 0, 0},  0.0f, true, 0.35f, "CHUNK (1,0,0) | DELVER MINE | CH4 HALO 2.5%");
    check_reference_thumbnail(shot_mine, kW, kH, kRefThumb05DelverMine, "05_chunk_1_0_0_delver_mine");
    const auto shot_rift = render_chunk_shot("06_chunk_neg1_0_0_crystal_rift.bmp",   {-1, 0, 0}, 0.0f, true, 0.0f,  "CHUNK (-1,0,0) | CRYSTAL RIFT");
    check_reference_thumbnail(shot_rift, kW, kH, kRefThumb06CrystalRift, "06_chunk_neg1_0_0_crystal_rift");
    (void)render_chunk_shot("07_chunk_0_neg1_0_flooded_grotto.bmp", {0, -1, 0}, 0.0f, true, 0.0f,  "CHUNK (0,-1,0) | DEPTH -33m | FLOODED GROTTO");
    (void)render_chunk_shot("08_chunk_0_neg3_0_deep_cavern.bmp",    {0, -3, 0}, 0.0f, true, 0.0f,  "CHUNK (0,-3,0) | DEPTH -98m | DEEP CAVERN");

    // 10: Hierarchical 3-Tier LOD Visualization (LOD0 Emerald / LOD1 Amber / LOD2 Azure) down multi-chunk corridor
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        const auto pn = generation::speleogenesis::compute_shared_portal_3d(streamer.world_key(), 0, 0, 0, 2);
        const float cam_x = static_cast<float>(pn.offset_u_mm) * 0.001f;
        const float cam_y = 13.0f;
        const float cam_z = 22.0f;
        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 4.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights);
        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, cam_x, cam_y - 0.3f, cam_z - 28.0f, 0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 1.4f, cam_y + 0.4f, cam_z - 2.0f, 24.0f};
        fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.014f};
        fr.push.key_color_shade = {1.00f, 0.82f, 0.56f, 4.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 780.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 780.0f, 44.0f, 2.0f, 0.30f, 0.88f, 0.55f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.35f, "HIERARCHICAL LOD TIERS | EMERALD=LOD0  AMBER=LOD1  AZURE=LOD2", 0.94f, 0.96f, 0.92f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p10 = capture_dir / "10_lod_tiers_visualization.bmp";
        CHECK(vk.capture_screenshot_bmp(p10).ok());
        const auto st10 = inspect_bmp_file(p10, kW, kH);
        CHECK(st10.valid_header && st10.mean_luma > 4.0 && st10.stddev_luma > 6.0);
    }

    // 11: Open Vertical Drop Shaft & Walkable Helical Spiral Ramp Descent into (0,-1,0)
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        const auto p0 = streamer.ensure_plan(0, 0, 0);
        // Position camera on the chamber side of the drop shaft rim, looking down into the open drop pit!
        const float dx_to_hub = p0->hub_cx - p0->down_shaft_x;
        const float dz_to_hub = p0->hub_cz - p0->down_shaft_z;
        const float dl = std::max(std::sqrt(dx_to_hub * dx_to_hub + dz_to_hub * dz_to_hub), 0.1f);
        float cam_x = p0->down_shaft_x + (dx_to_hub / dl) * (p0->down_shaft_r + 2.6f);
        float cam_z = p0->down_shaft_z + (dz_to_hub / dl) * (p0->down_shaft_r + 2.6f);
        float cam_y = p0->floor_y + 2.65f;
        if (streamer.eval_local_sdf(cam_x, cam_y, cam_z) >= -0.35f) {
            cam_x = lx; cam_y = ly + 0.5f; cam_z = lz;
        }
        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights);
        const auto proj = render::make_vulkan_perspective(1.12f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z,
                                               p0->down_shaft_x, p0->floor_y - 7.5f, p0->down_shaft_z,
                                               0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {p0->down_shaft_x, p0->floor_y + 1.8f, p0->down_shaft_z, 24.0f};
        fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.018f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.46f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 760.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 760.0f, 44.0f, 2.0f, 0.85f, 0.65f, 0.28f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.35f, "OPEN DROP SHAFT + WALKABLE SPIRAL RAMP | (0,0,0) TO (0,-1,0)", 0.96f, 0.92f, 0.82f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p11 = capture_dir / "11_vertical_shaft_and_spiral_ramp.bmp";
        CHECK(vk.capture_screenshot_bmp(p11).ok());
        const auto st11 = inspect_bmp_file(p11, kW, kH);
        CHECK(st11.valid_header && st11.mean_luma > 4.0 && st11.stddev_luma > 6.0);
    }

    // 12: Live 3D NPC Warden-Surveyor + Sanctum Map Dais + 1st-Person Davy Safety Lamp & Survey Hammer
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        const auto p0 = streamer.ensure_plan(0, 0, 0);
        const float cam_x = p0->hub_cx + 1.2f;
        const float cam_y = p0->floor_y + 1.68f;
        const float cam_z = p0->hub_cz + 0.6f;
        const float tgt_x = p0->hub_cx + 2.9f;
        const float tgt_y = p0->floor_y + 1.05f;
        const float tgt_z = p0->hub_cz - 2.6f;
        const float yaw_12 = std::atan2(tgt_x - cam_x, -(tgt_z - cam_z));
        const float pitch_12 = -0.14f;
        runtime::FpsControllerState vm_ctrl{};
        vm_ctrl.lantern_lit = true;

        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count, &mvp, &vm_ctrl, yaw_12, pitch_12);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 0.3f, cam_y - 0.15f, cam_z - 0.3f, 20.0f};
        fr.push.fog_color_density = {0.008f, 0.012f, 0.018f, 0.020f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.48f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 830.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 830.0f, 44.0f, 2.0f, 0.90f, 0.70f, 0.32f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.32f, "LIVE 3D WARDEN NPC + MAP DAIS + 1ST-PERSON DAVY LAMP + HAMMER", 0.96f, 0.92f, 0.82f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p12 = capture_dir / "12_npc_and_first_person_tools.bmp";
        CHECK(vk.capture_screenshot_bmp(p12).ok());
        const auto st12 = inspect_bmp_file(p12, kW, kH);
        CHECK(st12.valid_header && st12.mean_luma > 4.0 && st12.stddev_luma > 6.0);
    }

    // 13: Delver Mine (1,0,0) — Riveted Iron Minecart on Steel Haulage Rails + Master Delver NPC
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(1, 0, 0, lx, ly, lz, true);
        const auto pm = streamer.ensure_plan(1, 0, 0);
        const float cam_x = (pm->hub_cx - 32.768f) + 1.6f;
        const float cam_y = pm->floor_y + 1.68f;
        const float cam_z = pm->hub_cz + 2.4f;
        const float tgt_x = (pm->hub_cx - 32.768f) - 1.2f;
        const float tgt_y = pm->floor_y + 0.85f;
        const float tgt_z = pm->hub_cz - 2.2f;
        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.18f, 0.0f, 0.0f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x, cam_y + 0.2f, cam_z, 20.0f};
        fr.push.fog_color_density = {0.008f, 0.011f, 0.018f, 0.022f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.48f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 800.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 800.0f, 44.0f, 2.0f, 0.90f, 0.70f, 0.32f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.32f, "DELVER MINE (1,0,0) | OPERABLE MINECART + MASTER DELVER NPC", 0.96f, 0.92f, 0.82f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p13 = capture_dir / "13_delver_mine_cart_and_npc.bmp";
        CHECK(vk.capture_screenshot_bmp(p13).ok());
        const auto st13 = inspect_bmp_file(p13, kW, kH);
        CHECK(st13.valid_header && st13.mean_luma > 4.0 && st13.stddev_luma > 6.0);
    }

    // 14: Underwater Beer-Lambert Siphon Dive Optics + Caustics + Blind Cavefish in FloodedGrotto (0,-1,0)
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, -1, 0, lx, ly, lz, true);
        const auto pf = streamer.ensure_plan(0, -1, 0);
        const float local_wy = pf->water_y - (-32.768f);
        const float cam_x = pf->hub_cx - 2.2f;
        const float cam_y = local_wy - 0.62f; // Submerged below water_y!
        const float cam_z = pf->hub_cz + 3.2f;
        const float tgt_x = pf->hub_cx + 1.6f;
        const float tgt_y = local_wy - 0.30f;
        const float tgt_z = pf->hub_cz - 1.5f;
        const auto proj = render::make_vulkan_perspective(1.12f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 128.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.12f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 0.4f, cam_y + 0.3f, cam_z - 0.4f, 16.0f};
        fr.push.fog_color_density = {0.015f, 0.085f, 0.095f, 0.095f};
        fr.push.key_color_shade = {0.58f, 0.92f, 0.88f, 0.0f};
        fr.render_shadows = false;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.03f, 0.10f, 0.12f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.25f, 0.88f, 0.85f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.30f, "SUBMERGED SIPHON DIVE | BEER-LAMBERT OPTICS + CAUSTICS + CAVEFISH", 0.82f, 0.98f, 0.96f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p14 = capture_dir / "14_underwater_siphon_dive_optics.bmp";
        CHECK(vk.capture_screenshot_bmp(p14).ok());
        const auto st14 = inspect_bmp_file(p14, kW, kH);
        CHECK(st14.valid_header && st14.mean_luma > 3.0 && st14.stddev_luma > 4.0);
    }

    // 15: Hostile Blind Chitinous Echo Stalker + Bioluminescent Glow-Fungus Grove + Mycelial Webs in (0, 0, -1)
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, -1, lx, ly, lz, true);
        const auto pnc = streamer.ensure_plan(0, 0, -1);
        const float st_x = pnc->hub_cx - 1.6f;
        const float st_z = (pnc->hub_cz - (-32.768f)) - 1.4f;
        const float cam_x = st_x + 2.15f;
        const float cam_y = pnc->floor_y + 1.48f;
        const float cam_z = st_z + 2.05f;
        const float tgt_x = st_x - 0.55f;
        const float tgt_y = pnc->floor_y + 0.55f;
        const float tgt_z = st_z - 0.50f;
        const auto proj = render::make_vulkan_perspective(1.08f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x - 0.3f, cam_y + 0.25f, cam_z - 0.3f, 20.0f};
        fr.push.fog_color_density = {0.008f, 0.012f, 0.018f, 0.020f};
        fr.push.key_color_shade = {1.00f, 0.80f, 0.52f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.22f, 0.92f, 0.72f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.30f, "HOSTILE ECHO STALKER + BIOLUMINESCENT FLORA + VAULT BATS (0,0,-1)", 0.92f, 0.98f, 0.94f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p15 = capture_dir / "15_echo_stalker_and_biolum_flora.bmp";
        CHECK(vk.capture_screenshot_bmp(p15).ok());
        const auto st15 = inspect_bmp_file(p15, kW, kH);
        CHECK(st15.valid_header && st15.mean_luma > 4.0 && st15.stddev_luma > 6.0);
    }

    // 16: Flooded Hole Seamless Rimstone Collar + Plunging 3D Waterfall Curtain (Zero Water Gaps!)
    {
        std::int64_t fcx = 0, fcy = -1, fcz = 0;
        for (std::int64_t wy_c = -1; wy_c >= -3; --wy_c) {
            bool done = false;
            for (std::int64_t wz_c = -3; wz_c <= 3 && !done; ++wz_c) {
                for (std::int64_t wx_c = -3; wx_c <= 3 && !done; ++wx_c) {
                    const auto wp = streamer.ensure_plan(wx_c, wy_c, wz_c);
                    if (wp->has_water && wp->portal_down) {
                        fcx = wx_c; fcy = wy_c; fcz = wz_c;
                        done = true;
                    }
                }
            }
            if (done) break;
        }
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(fcx, fcy, fcz, lx, ly, lz, true);
        const auto pfh = streamer.ensure_plan(fcx, fcy, fcz);
        const float ox = static_cast<float>(fcx) * 32.768f;
        const float oy = static_cast<float>(fcy) * 32.768f;
        const float oz = static_cast<float>(fcz) * 32.768f;
        const float sx_l = pfh->down_shaft_x - ox;
        const float sz_l = pfh->down_shaft_z - oz;
        const float wy_l = pfh->water_y - oy;
        const float dx_h = (pfh->hub_cx - ox) - sx_l;
        const float dz_h = (pfh->hub_cz - oz) - sz_l;
        const float dl = std::max(std::hypot(dx_h, dz_h), 0.1f);
        float cam_x = sx_l + (dx_h / dl) * (pfh->down_shaft_r + 2.55f);
        float cam_z = sz_l + (dz_h / dl) * (pfh->down_shaft_r + 2.55f);
        float cam_y = wy_l + 2.35f;
        if (streamer.eval_local_sdf(cam_x, cam_y, cam_z) >= -0.35f) {
            cam_x = lx; cam_y = ly + 0.6f; cam_z = lz;
        }
        const auto proj = render::make_vulkan_perspective(1.12f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, sx_l, wy_l - 3.6f, sz_l, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                    fr.world_vertices, fr.world_indices, fr.lights,
                                    &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {sx_l + (dx_h / dl) * 0.8f, wy_l + 1.8f, sz_l + (dz_h / dl) * 0.8f, 22.0f};
        fr.push.fog_color_density = {0.006f, 0.012f, 0.016f, 0.018f};
        fr.push.key_color_shade = {0.96f, 0.84f, 0.62f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.04f, 0.08f, 0.12f, 0.82f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.30f, 0.88f, 0.92f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.30f, "FLOODED DROP SHAFT | RADIAL WATER COLLAR + 3D PLUNGING WATERFALL", 0.92f, 0.98f, 1.0f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p16 = capture_dir / "16_flooded_hole_3d_waterfall.bmp";
        CHECK(vk.capture_screenshot_bmp(p16).ok());
        const auto st16 = inspect_bmp_file(p16, kW, kH);
        CHECK(st16.valid_header && st16.mean_luma > 4.0 && st16.stddev_luma > 6.0);
    }

    // 17: Epistemic Checkpoint Breadcrumb Waystone + Glowing Directional Chevron Return Path Trail!
    {
        runtime::InfiniteWorldStreamer bc_vis(seed, 0u);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        bc_vis.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        const auto p0v = bc_vis.ensure_plan(0, 0, 0);
        const float bc_x = p0v->portal_n_u - 0.25f;
        const float bc_z = 11.8f;
        lx = bc_x;
        lz = bc_z;
        ly = p0v->floor_y + 1.68f;
        runtime::FpsControllerState vctrl{};
        (void)bc_vis.place_checkpoint_breadcrumb(lx, ly, lz, vctrl, 0.0f);
        for (int s = 0; s < 75; ++s) {
            const float wx = (s < 38) ? 0.28f : -0.22f;
            const float wz = -1.0f;
            bc_vis.step_fps_controller(lx, ly, lz, vctrl, wx, wz, 0.0f, false, false, false, false, 0.025f, 0.0f, 0.0f);
        }
        (void)bc_vis.set_breadcrumb_beacon_active(true, lx, ly, lz, vctrl, 3.14f);

        const float cam_x = lx + 0.30f;
        const float cam_y = p0v->floor_y + 1.62f;
        const float cam_z = lz - 0.65f;
        const float tgt_x = bc_x;
        const float tgt_y = p0v->floor_y + 0.52f;
        const float tgt_z = bc_z;
        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        bc_vis.build_render_scene(2.4f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                  fr.world_vertices, fr.world_indices, fr.lights,
                                  &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x, cam_y + 0.2f, cam_z, 18.5f};
        fr.push.fog_color_density = {0.007f, 0.011f, 0.017f, 0.020f};
        fr.push.key_color_shade = {0.95f, 0.78f, 0.50f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 860.0f, 44.0f, 0.04f, 0.08f, 0.11f, 0.84f);
        hud.add_rect_outline(18.0f, 16.0f, 860.0f, 44.0f, 2.0f, 0.30f, 0.94f, 0.80f, 0.92f);
        hud.add_text(30.0f, 28.0f, 1.28f, "CHECKPOINT BREADCRUMB WAYSTONE + EXPLORED-ONLY GLOWING BEACON PATH", 0.90f, 1.0f, 0.96f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p17 = capture_dir / "17_breadcrumb_beacon_glowing_path.bmp";
        CHECK(vk.capture_screenshot_bmp(p17).ok());
        const auto st17 = inspect_bmp_file(p17, kW, kH);
        CHECK(st17.valid_header && st17.mean_luma > 4.0 && st17.stddev_luma > 6.0);
    }

    // 18: DelverMine Vertical Hoist Cage Lift + Graded Forged-Steel Haulage Rails & Timber Shoring in (2, 0, 3)!
    {
        runtime::InfiniteWorldStreamer hoist_vis(seed, 0u);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        hoist_vis.teleport_to_chunk(2, 0, 3, lx, ly, lz, true);
        const auto p4 = hoist_vis.ensure_plan(2, 0, 3);
        const float hsx = p4->down_shaft_x - 2.0f * 32.768f;
        const float hsz = p4->down_shaft_z - 3.0f * 32.768f;
        const float cam_x = hsx - 3.8f;
        const float cam_y = p4->floor_y + 1.85f;
        const float cam_z = hsz - 3.6f;
        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, hsx, p4->floor_y + 0.95f, hsz, 0.0f, 1.0f, 0.0f);
        const auto vp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        hoist_vis.build_render_scene(2.8f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                     fr.world_vertices, fr.world_indices, fr.lights,
                                     &fr.shadow_index_count, &vp);
        fr.push.mvp = vp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x, cam_y + 0.25f, cam_z, 19.0f};
        fr.push.fog_color_density = {0.010f, 0.013f, 0.019f, 0.022f};
        fr.push.key_color_shade = {1.00f, 0.80f, 0.50f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.05f, 0.06f, 0.09f, 0.84f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.92f, 0.68f, 0.32f, 0.92f);
        hud.add_text(30.0f, 28.0f, 1.25f, "DELVER MINE (2,0,3) | COUNTERWEIGHT HOIST CAGE LIFT & TIMBER SHORING", 0.98f, 0.90f, 0.72f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p18 = capture_dir / "18_mine_hoist_cage_and_rails.bmp";
        CHECK(vk.capture_screenshot_bmp(p18).ok());
        const auto st18 = inspect_bmp_file(p18, kW, kH);
        CHECK(st18.valid_header && st18.mean_luma > 3.5 && st18.stddev_luma > 5.0);
    }

    // 19: Subterranean Settlement (0, 0, 1) — Parabolic Arched Stone Bridge, Flowing River, Rotating Undershot Waterwheel & Forge (§9.3) + Live Offscreen Resize!
    {
        runtime::InfiniteWorldStreamer set_vis(seed, 0u);
        float sx = 16.384f, sy = 12.4f, sz = 16.384f;
        set_vis.teleport_to_chunk(0, 0, 1, sx, sy, sz, true);
        const auto ps = set_vis.ensure_plan(0, 0, 1);
        const float cam_x = ps->hub_cx - 2.1f;
        const float cam_y = ps->floor_y + 2.55f;
        const float cam_z = (ps->hub_cz - 32.768f) - 5.2f;
        const float tgt_x = ps->hub_cx + 3.0f;
        const float tgt_y = ps->floor_y + 1.15f;
        const float tgt_z = (ps->hub_cz - 32.768f) + 2.2f;

        // Verify live VulkanRenderer::resize(960, 540) -> render -> resize(1280, 720) cleanly recreates attachments!
        CHECK(vk.resize(960u, 540u).ok());
        CHECK(vk.telemetry().width == 960u && vk.telemetry().height == 540u);
        {
            const auto proj_sm = render::make_vulkan_perspective(1.10f, 960.0f / 540.0f, 0.08f, 256.0f);
            const auto view_sm = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
            const auto vp_sm = render::mul_mat4(proj_sm, view_sm);
            render::RenderFrameDesc fr_sm{};
            set_vis.build_render_scene(3.1f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                       fr_sm.world_vertices, fr_sm.world_indices, fr_sm.lights,
                                       &fr_sm.shadow_index_count, &vp_sm);
            fr_sm.push.mvp = vp_sm;
            fr_sm.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
            fr_sm.push.light_pos_radius = {cam_x + 0.5f, cam_y + 0.3f, cam_z + 0.5f, 20.0f};
            fr_sm.push.fog_color_density = {0.010f, 0.014f, 0.020f, 0.018f};
            fr_sm.push.key_color_shade = {1.00f, 0.82f, 0.54f, 0.0f};
            fr_sm.render_shadows = true;
            CHECK(vk.render_frame(fr_sm).ok());
        }
        CHECK(vk.resize(kW, kH).ok());
        CHECK(vk.telemetry().width == kW && vk.telemetry().height == kH);

        const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto vp = render::mul_mat4(proj, view);
        render::RenderFrameDesc fr{};
        set_vis.build_render_scene(3.4f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f,
                                   fr.world_vertices, fr.world_indices, fr.lights,
                                   &fr.shadow_index_count, &vp);
        fr.push.mvp = vp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 0.6f, cam_y + 0.3f, cam_z + 0.6f, 22.0f};
        fr.push.fog_color_density = {0.010f, 0.014f, 0.020f, 0.016f};
        fr.push.key_color_shade = {1.00f, 0.82f, 0.54f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 880.0f, 44.0f, 0.05f, 0.06f, 0.09f, 0.84f);
        hud.add_rect_outline(18.0f, 16.0f, 880.0f, 44.0f, 2.0f, 0.96f, 0.78f, 0.36f, 0.92f);
        hud.add_text(30.0f, 28.0f, 1.25f, "SUBTERRANEAN SETTLEMENT (0,0,1) | PARABOLIC ARCHED BRIDGE & WATERWHEEL FORGE", 0.98f, 0.92f, 0.74f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p19 = capture_dir / "19_subterranean_settlement_0_0_1.bmp";
        CHECK(vk.capture_screenshot_bmp(p19).ok());
        const auto st19 = inspect_bmp_file(p19, kW, kH);
        CHECK(st19.valid_header && st19.mean_luma > 4.0 && st19.stddev_luma > 6.0);
        check_reference_thumbnail(st19, kW, kH, kRefThumb19Settlement, "19_subterranean_settlement_0_0_1");
    }

    // 9: Procedural 3D Asset PBR Studio Turntable (UV mode) + ImmediateDeck + Arabic & en-XA Bidi HUD
    {
        const auto wk = derive_world_key(seed);
        const auto pbr = media::materials::synthesize_pbr_material(wk, media::materials::MaterialClass::Metal, 128u);
        CHECK(vk.upload_pbr_textures(pbr.width, pbr.height, pbr.albedo_ao_rgba8.data(), pbr.normal_rough_metal_rgba8.data()).ok());
        const auto subj_res = media::geometry::compile_subject_mesh(wk, media::geometry::AssetFamily::Manufactured, "item.miners_safety_lamp");
        CHECK(subj_res.has_value());
        const auto& subj = *subj_res;

        render::RenderFrameDesc fr{};
        fr.world_vertices.reserve(subj.vertices.size());
        for (const auto& v : subj.vertices) {
            const float x = static_cast<float>(v.p.x) * 0.001f;
            const float y = static_cast<float>(v.p.y) * 0.001f;
            const float z = static_cast<float>(v.p.z) * 0.001f;
            const float nx = static_cast<float>(v.nx_q16) / 65536.0f;
            const float ny = static_cast<float>(v.ny_q16) / 65536.0f;
            const float nz = static_cast<float>(v.nz_q16) / 65536.0f;
            const float u = static_cast<float>(v.u_q16) / 65536.0f;
            const float vv = static_cast<float>(v.v_q16) / 65536.0f;
            fr.world_vertices.push_back({x, y, z, nx, ny, nz, u, vv, v.r, v.g, v.b, 1.0f});
        }
        fr.world_indices = subj.indices;

        const auto proj = render::make_vulkan_perspective(0.85f, static_cast<float>(kW) / static_cast<float>(kH), 0.05f, 40.0f);
        const auto view = render::make_look_at(0.75f, 0.52f, 1.15f, 0.0f, 0.22f, 0.0f, 0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {0.75f, 0.52f, 1.15f, 0.0f}; // w=0.0 => UV-mode coupled PBR textures!
        fr.push.light_pos_radius = {1.4f, 1.6f, 1.2f, 12.0f};
        fr.push.fog_color_density = {0.02f, 0.025f, 0.035f, 0.01f};
        fr.push.key_color_shade = {1.15f, 0.98f, 0.82f, 0.0f};
        fr.lights.meta = {2.0f, 1.0f, -10.0f, 3.0f};
        fr.lights.pos_rad[0] = {-1.8f, 0.9f, 1.0f, 10.0f};
        fr.lights.col_int[0] = {0.35f, 0.68f, 1.00f, 1.8f};
        fr.lights.pos_rad[1] = {0.0f, 1.2f, -1.6f, 10.0f};
        fr.lights.col_int[1] = {1.00f, 0.65f, 0.25f, 2.0f};
        fr.render_shadows = true;

        render::HudCanvas hud(kW, kH, &atlas);
        ui::ImmediateDeck deck;
        deck.begin_frame(&hud, 0.0f, 0.0f, false, false);
        deck.begin_panel("PBR ASSET STUDIO & BIDI PROOF", 20.0f, 20.0f, 460.0f, 210.0f);
        const std::vector<std::string_view> tabs = {"Universe", "Assets", "TTS/UX"};
        (void)deck.tab_bar(tabs, 1);
        hud.add_text(34.0f, 102.0f, 1.35f, "EN: DAVY SAFETY LANTERN (UV PBR)", 0.95f, 0.92f, 0.85f, 1.0f);
        hud.add_text(34.0f, 134.0f, 1.35f, text::localize_string("en-XA", "ui.new_world"), 0.85f, 0.95f, 0.72f, 1.0f);
        hud.add_text(34.0f, 166.0f, 1.45f, text::localize_string("ar", "ui.new_world"), 0.98f, 0.84f, 0.48f, 1.0f);
        deck.end_panel();
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();

        CHECK(vk.render_frame(fr).ok());
        const auto p9 = capture_dir / "09_asset_pbr_turntable_arabic_hud.bmp";
        CHECK(vk.capture_screenshot_bmp(p9).ok());
        const auto st9 = inspect_bmp_file(p9, kW, kH);
        CHECK(st9.valid_header && st9.mean_luma > 3.0 && st9.stddev_luma > 5.0);

        // Export & verify both Natural Offline OS Voice and Pure-Q16.16 Klatt Voice .wav clips!
        const auto sp_nat = audio::synthesize_speech_48k(
            wk, "Master Delver here. Safety lamp is steady, and the cavern air is clear and breathable.", 118, 1u, true);
        const auto sp_klt = audio::synthesize_speech_48k(
            wk, "Master Delver here. Safety lamp is steady, and the cavern air is clear and breathable.", 118, 1u, false);
        CHECK(!sp_nat.pcm_mono_48k.empty() && media::audio::verify_pcm_finite_clamped(sp_nat.pcm_mono_48k));
        CHECK(!sp_klt.pcm_mono_48k.empty() && !sp_klt.used_natural_os_voice);
        if (keep_captures) {
            CHECK(audio::write_wav_mono_48k(capture_dir / "tts_natural_os.wav", sp_nat.pcm_mono_48k));
            CHECK(audio::write_wav_mono_48k(capture_dir / "tts_klatt_q16.wav", sp_klt.pcm_mono_48k));

            // End-to-end In-Game Mixer + Ambience + Prior Hammer Echo + Binaural ITD + Sabine Cavern Reverb Proof!
            audio::Mixer live_mix;
            live_mix.configure_cavern_acoustics(1950.0f, 860.0f, 0.065f);
            live_mix.trigger_echolocation_reflection(3.2f); // Previously caused permanent Dalek comb flanging!
            auto air_bed = media::audio::synthesize_nhpp_ambience(wk, media::audio::AmbienceFamily::Airflow, 4500u, 90u);
            live_mix.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, std::move(air_bed), 0.12f, 0.0f, 9000.0f, true);
            live_mix.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, sp_nat.pcm_mono_48k, 0.94f, -0.35f, 16500.0f, false);

            const std::size_t n_blocks = (sp_nat.pcm_mono_48k.size() / audio::kMixerBlockFrames) + 28u;
            std::vector<float> mixed_left;
            mixed_left.reserve(n_blocks * audio::kMixerBlockFrames);
            std::array<float, audio::kMixerBlockFrames * 2u> blk{};
            for (std::size_t bi = 0; bi < n_blocks; ++bi) {
                live_mix.render_block(blk);
                for (std::size_t f = 0; f < audio::kMixerBlockFrames; ++f) {
                    mixed_left.push_back(blk[f * 2u]);
                }
            }
            CHECK(audio::write_wav_mono_48k(capture_dir / "tts_cavern_reverb_mix.wav", mixed_left));
        }
    }

    CHECK_MSG(vk.telemetry().validation_errors == 0u,
              "Vulkan validation errors during Gate 8 rendering: " + std::to_string(vk.telemetry().validation_errors));
    vk.shutdown();
    if (!keep_captures) {
        std::filesystem::remove_all(capture_dir, ec);
    }
}

} // namespace islwe::tests
#endif // !ISLWE_HEADLESS_ONLY
