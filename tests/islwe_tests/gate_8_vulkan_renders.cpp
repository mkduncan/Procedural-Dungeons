#ifndef ISLWE_HEADLESS_ONLY
#include "test_harness.hpp"

#include "hit_marks.hpp"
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
    const std::uint32_t bf_size = decode_u32_le(hdr.data() + 2);
    const std::uint32_t bf_off = decode_u32_le(hdr.data() + 10);
    const std::uint32_t bi_size = decode_u32_le(hdr.data() + 14);
    const std::uint32_t w = decode_u32_le(hdr.data() + 18);
    const std::uint32_t h = decode_u32_le(hdr.data() + 22);
    const std::uint16_t bi_planes = decode_u16_le(hdr.data() + 26);
    const std::uint16_t bpp = decode_u16_le(hdr.data() + 28);
    const std::uint32_t bi_comp = decode_u32_le(hdr.data() + 30);
    const std::uint32_t bi_img_size = decode_u32_le(hdr.data() + 34);
    const std::uint32_t stride = ((w * 3u) + 3u) & ~3u;
    const std::uint32_t expected_img_bytes = stride * h;
    if (hdr[0] != 'B' || hdr[1] != 'M' || bf_off != 54u || bi_size != 40u || w != expected_w || h != expected_h ||
        bi_planes != 1u || bpp != 24u || bi_comp != 0u || (bi_img_size != 0u && bi_img_size != expected_img_bytes) ||
        bf_size != 54u + expected_img_bytes) {
        return st;
    }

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
            st.rgb[idx + 0] = r;
            st.rgb[idx + 1] = g;
            st.rgb[idx + 2] = b;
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

// 256x144 (exact 5x5 integer box-downsampled from 1280x720) P6 PPM reference loader.
// Stored as standard binary P6 PPM under tests/islwe_tests/references/ (36,864 RGB pixels
// per scene, 256x higher spatial resolution than the earlier 16x9 thumbnails).
constexpr std::uint32_t kRefW = 256u;
constexpr std::uint32_t kRefH = 144u;

bool load_reference_ppm(const std::filesystem::path& path, std::uint32_t w, std::uint32_t h,
                        std::vector<std::uint8_t>& out_rgb) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    std::string magic;
    std::uint32_t rw = 0, rh = 0, maxval = 0;
    ifs >> magic >> rw >> rh >> maxval;
    if (!ifs || magic != "P6" || rw != w || rh != h || maxval != 255u) return false;
    // Consume the single whitespace byte separating the PPM header from binary RGB data.
    char sep = '\0';
    ifs.get(sep);
    if (!ifs) return false;
    out_rgb.resize(static_cast<std::size_t>(w) * h * 3u);
    ifs.read(reinterpret_cast<char*>(out_rgb.data()), static_cast<std::streamsize>(out_rgb.size()));
    return static_cast<bool>(ifs);
}

// Support deliberate reference regeneration via scripts/regenerate_gate8_references.py: ISLWE_UPDATE_REFS is 1 for all
// images, or a list of file names with commas between them
void update_reference_ppm(const std::filesystem::path& path, std::uint32_t w, std::uint32_t h,
                          const std::vector<std::uint8_t>& rgb) {
    const char* upd = std::getenv("ISLWE_UPDATE_REFS");
    if (upd == nullptr) return;
    const std::string wanted = "," + std::string(upd) + ",";
    if (wanted != ",1," && wanted.find("," + path.filename().string() + ",") == std::string::npos) return;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (ofs) {
        ofs << "P6\n" << w << " " << h << "\n255\n";
        ofs.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    }
}

struct ImageDrift {
    double mae{0.0}, ncc{0.0}, outlier_frac{0.0};

    [[nodiscard]] bool within_tolerance() const noexcept { return mae <= 8.0 && ncc >= 0.96 && outlier_frac <= 0.025; }
    [[nodiscard]] std::string text() const {
        return "MAE=" + std::to_string(mae) + " NCC=" + std::to_string(ncc) +
               " outliers=" + std::to_string(outlier_frac * 100.0) + "%";
    }
};

// Cross-GPU tolerance rationale (hardware Vulkan GPU vs. Mesa Lavapipe software Vulkan 1.3):
//   - MAE <= 8.0/255 (~3.1% full scale): absorbs hardware-vs-Lavapipe differences in 12-tap
//     cubemap shadow PCF texel-center tie-breaking, sRGB rounding, and GPU transcendentals
//     while rejecting lighting, exposure, shader, or material regressions.
//   - NCC >= 0.96 across all pixels and channels: enforces global spatial and
//     structural fidelity across architecture, props, shadows, and HUD banners.
//   - Outlier pixels (max channel delta > 36) <= 2.5% of image area: allows thin 1-pixel
//     triangle silhouette or shadow-edge rasterizer tie-breaks while catching localized
//     missing geometry, displaced props, or corrupted HUD regions.
ImageDrift image_drift(const std::vector<std::uint8_t>& cur, const std::vector<std::uint8_t>& ref) {
    double abs_err = 0.0, mean_c = 0.0, mean_r = 0.0;
    std::uint64_t outlier_pixels = 0;
    const std::size_t npix = cur.size() / 3u;
    for (std::size_t p = 0; p < npix; ++p) {
        const std::size_t i = p * 3u;
        int max_d = 0;
        for (std::size_t c = 0; c < 3u; ++c) {
            const double cv = static_cast<double>(cur[i + c]);
            const double rv = static_cast<double>(ref[i + c]);
            const int d = std::abs(static_cast<int>(cur[i + c]) - static_cast<int>(ref[i + c]));
            if (d > max_d) max_d = d;
            abs_err += std::fabs(cv - rv);
            mean_c += cv;
            mean_r += rv;
        }
        if (max_d > 36) ++outlier_pixels;
    }
    const double n = static_cast<double>(cur.size());
    mean_c /= n;
    mean_r /= n;
    double cov = 0.0, vc = 0.0, vr = 0.0;
    for (std::size_t i = 0; i < cur.size(); ++i) {
        const double dc = static_cast<double>(cur[i]) - mean_c;
        const double dr = static_cast<double>(ref[i]) - mean_r;
        cov += dc * dr;
        vc += dc * dc;
        vr += dr * dr;
    }
    return {abs_err / n, cov / std::sqrt(std::max(vc * vr, 1e-12)),
            static_cast<double>(outlier_pixels) / static_cast<double>(npix)};
}

void check_reference_image_256x144(const BmpStats& st, std::uint32_t w, std::uint32_t h, const char* ref_filename,
                                   const char* label) {
    if (!st.valid_header || st.rgb.size() != static_cast<std::size_t>(w) * h * 3u || w != kRefW * 5u ||
        h != kRefH * 5u) {
        CHECK_MSG(false, std::string(label) + " missing 1280x720 RGB buffer for 256x144 reference check");
        return;
    }
    const std::filesystem::path ref_path = std::filesystem::path(ISLWE_TEST_REF_DIR) / ref_filename;

    // Exact 5x5 integer box filter from 1280x720 (bottom-up BMP rows) -> 256x144 top-down RGB.
    std::vector<std::uint8_t> cur(static_cast<std::size_t>(kRefW) * kRefH * 3u, 0u);
    for (std::uint32_t ty = 0; ty < kRefH; ++ty) {
        const std::uint32_t top_y0 = ty * 5u;
        for (std::uint32_t tx = 0; tx < kRefW; ++tx) {
            const std::uint32_t x0 = tx * 5u;
            std::uint64_t sr = 0, sg = 0, sb = 0;
            for (std::uint32_t dy = 0; dy < 5u; ++dy) {
                const std::uint32_t bmp_y = h - 1u - (top_y0 + dy);
                for (std::uint32_t dx = 0; dx < 5u; ++dx) {
                    const std::size_t idx = (static_cast<std::size_t>(bmp_y) * w + (x0 + dx)) * 3u;
                    sr += st.rgb[idx + 0u];
                    sg += st.rgb[idx + 1u];
                    sb += st.rgb[idx + 2u];
                }
            }
            const std::size_t oidx = (static_cast<std::size_t>(ty) * kRefW + tx) * 3u;
            cur[oidx + 0u] = static_cast<std::uint8_t>(sr / 25u);
            cur[oidx + 1u] = static_cast<std::uint8_t>(sg / 25u);
            cur[oidx + 2u] = static_cast<std::uint8_t>(sb / 25u);
        }
    }

    update_reference_ppm(ref_path, kRefW, kRefH, cur);

    std::vector<std::uint8_t> ref;
    if (!load_reference_ppm(ref_path, kRefW, kRefH, ref)) {
        CHECK_MSG(false, std::string(label) + " failed to load 256x144 reference PPM: " + ref_path.string());
        return;
    }
    const ImageDrift drift = image_drift(cur, ref);
    CHECK_MSG(drift.within_tolerance(), std::string(label) + " 256x144 reference drift: " + drift.text());
}

// A mark is too small for a picture of the whole screen: 144x96 pixels around it are compared one to one. The same
// place with the mark of another kind must not pass.
void check_hit_mark_reference(const BmpStats& right, const BmpStats& wrong, std::uint32_t w, std::uint32_t h,
                              std::uint32_t x0, std::uint32_t y0, const char* ref_filename) {
    constexpr std::uint32_t kMarkW = 144u;
    constexpr std::uint32_t kMarkH = 96u;
    const std::size_t want_bytes = static_cast<std::size_t>(w) * h * 3u;
    if (right.rgb.size() != want_bytes || wrong.rgb.size() != want_bytes || x0 + kMarkW > w || y0 + kMarkH > h) {
        CHECK_MSG(false, std::string(ref_filename) + ": no picture to compare");
        return;
    }
    auto crop = [&](const BmpStats& st) {
        std::vector<std::uint8_t> out;
        out.reserve(static_cast<std::size_t>(kMarkW) * kMarkH * 3u);
        for (std::uint32_t y = y0; y < y0 + kMarkH; ++y) {
            const auto row =
                st.rgb.begin() + static_cast<std::ptrdiff_t>((static_cast<std::size_t>(h - 1u - y) * w + x0) * 3u);
            out.insert(out.end(), row, row + static_cast<std::ptrdiff_t>(kMarkW * 3u));
        }
        return out;
    };
    const std::filesystem::path ref_path = std::filesystem::path(ISLWE_TEST_REF_DIR) / ref_filename;
    const std::vector<std::uint8_t> cur = crop(right);
    update_reference_ppm(ref_path, kMarkW, kMarkH, cur);
    std::vector<std::uint8_t> ref;
    if (!load_reference_ppm(ref_path, kMarkW, kMarkH, ref)) {
        CHECK_MSG(false, "failed to load reference PPM: " + ref_path.string());
        return;
    }
    const ImageDrift drift = image_drift(cur, ref);
    CHECK_MSG(drift.within_tolerance(), std::string(ref_filename) + " drift: " + drift.text());
    const ImageDrift other = image_drift(crop(wrong), ref);
    CHECK_MSG(!other.within_tolerance(), std::string(ref_filename) + " passes with the wrong mark: " + other.text());
}

// Verifies HUD banner text rendered legible high-contrast glyph pixels inside [x0..x1, y0..y1] (AP8-E13)
void check_hud_banner_text_legible(const BmpStats& st, std::uint32_t w, std::uint32_t h, std::uint32_t x0,
                                   std::uint32_t y0, std::uint32_t x1, std::uint32_t y1, const char* label) {
    if (!st.valid_header || x1 > w || y1 > h) {
        CHECK_MSG(false, std::string(label) + " invalid BMP for HUD text legibility check");
        return;
    }
    std::uint64_t bright_ink = 0;
    std::uint64_t dark_bg = 0;
    double ink_sum = 0.0;
    double bg_sum = 0.0;
    std::uint64_t total = 0;
    for (std::uint32_t top_y = y0; top_y < y1; ++top_y) {
        const std::uint32_t bmp_y = h - 1u - top_y;
        for (std::uint32_t x = x0; x < x1; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(bmp_y) * w + x) * 3u;
            const double lum = 0.2126 * st.rgb[idx] + 0.7152 * st.rgb[idx + 1u] + 0.0722 * st.rgb[idx + 2u];
            if (lum > 165.0) {
                ++bright_ink;
                ink_sum += lum;
            } else if (lum < 55.0) {
                ++dark_bg;
                bg_sum += lum;
            }
            ++total;
        }
    }
    const double ink_frac = (total > 0u) ? (static_cast<double>(bright_ink) / static_cast<double>(total)) : 0.0;
    const double bg_frac = (total > 0u) ? (static_cast<double>(dark_bg) / static_cast<double>(total)) : 0.0;
    const double mean_ink = (bright_ink > 0u) ? (ink_sum / static_cast<double>(bright_ink)) : 0.0;
    const double mean_bg = (dark_bg > 0u) ? (bg_sum / static_cast<double>(dark_bg)) : 255.0;
    const double contrast = mean_ink - mean_bg;
    CHECK_MSG(ink_frac >= 0.025 && ink_frac <= 0.55 && bg_frac >= 0.35 && contrast >= 80.0,
              std::string(label) + " HUD text banner legibility failed: ink=" + std::to_string(ink_frac * 100.0) +
                  "% bg=" + std::to_string(bg_frac * 100.0) + "% contrast=" + std::to_string(contrast));
}

// All reference PPMs are mandatory; missing files MUST fail loudly (never silently skipped, N6).
void check_required_reference_image_256x144(const BmpStats& st, std::uint32_t w, std::uint32_t h,
                                            const char* ref_filename, const char* label) {
    check_reference_image_256x144(st, w, h, ref_filename, label);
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

    auto render_chunk_shot = [&](const char* filename, ChunkCoord3D c, float shade_mode, bool shadows, float ch4_halo,
                                 const std::string& hud_title) -> BmpStats {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, true);
        // Back camera slightly off-center while guaranteeing camera stays strictly inside open void.
        float cam_x = lx - 1.2f;
        float cam_y = ly + 0.55f;
        float cam_z = lz + 5.6f;
        for (int pull = 0; pull < 8; ++pull) {
            if (streamer.eval_local_sdf(cam_x, cam_y, cam_z) > 0.55f) break;
            cam_x = lx + (cam_x - lx) * 0.72f;
            cam_y = ly + (cam_y - ly) * 0.72f;
            cam_z = lz + (cam_z - lz) * 0.72f;
        }
        const float tgt_x = lx + 0.4f;
        const float tgt_y = ly + 0.15f;
        const float tgt_z = lz - 4.2f;

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, ch4_halo, 0.0f, 0.0f, shade_mode, fr.world_vertices,
                                    fr.world_indices, fr.lights, &fr.shadow_index_count);
        CHECK(!fr.world_vertices.empty() && !fr.world_indices.empty());

        const auto proj =
            render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        // Offset lantern slightly to the side of camera so shadows cast visibly behind pillars.
        fr.push.light_pos_radius = {cam_x + 2.2f, cam_y + 0.4f, cam_z - 1.6f, 18.0f};
        fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.022f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.46f, shade_mode};
        fr.render_shadows = shadows;

        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 700.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.94f);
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

    // Fixed causal chunks (pinned from prior spiral scan; relocations recorded in GATE-2-R1)
    constexpr ChunkCoord3D c_dng{-1, -2, -1};
    constexpr ChunkCoord3D c_mine{-2, -1, 1};
    constexpr ChunkCoord3D c_rift{0, -3, 1};
    constexpr ChunkCoord3D c_flood{0, -3, -1};
    {
        const auto pd = streamer.ensure_plan(c_dng.x, c_dng.y, c_dng.z);
        const auto pm = streamer.ensure_plan(c_mine.x, c_mine.y, c_mine.z);
        const auto pr = streamer.ensure_plan(c_rift.x, c_rift.y, c_rift.z);
        const auto pf = streamer.ensure_plan(c_flood.x, c_flood.y, c_flood.z);
        CHECK(pd && pd->archetype == runtime::ChunkArchetype::AncientDungeon);
        CHECK(pm && pm->archetype == runtime::ChunkArchetype::DelverMine && pm->has_mine_plan &&
              pm->mine_plan_v3.base.has_minecart_rails);
        CHECK(pr && pr->archetype == runtime::ChunkArchetype::CrystalRift);
        CHECK(pf && pf->archetype == runtime::ChunkArchetype::FloodedGrotto && pf->has_water);
    }

    // 1.8: Multi-chunk, multi-depth, multi-mode subterranean captures + Shadow ON vs OFF proof.
    const auto shot_lit = render_chunk_shot("01_chunk_0_0_0_ancient_dungeon_lit.bmp", c_dng, 0.0f, true, 0.0f,
                                            "ANCIENT DUNGEON | GGX + 6-FACE SHADOWS");
    check_hud_banner_text_legible(shot_lit, kW, kH, 28u, 22u, 620u, 52u, "01_chunk_0_0_0_ancient_dungeon_lit");
    check_reference_image_256x144(shot_lit, kW, kH, "01_ancient_dungeon_256x144.ppm",
                                  "01_chunk_0_0_0_ancient_dungeon_lit");
    const auto shot_noshad = render_chunk_shot("01b_chunk_0_0_0_no_shadows.bmp", c_dng, 0.0f, false, 0.0f,
                                               "ANCIENT DUNGEON | SHADOWS OFF COMPARE");
    // Prove 6-face cubemap shadows actively occlude light (pixel delta between shadows ON vs OFF)
    std::uint64_t diff_pixels = 0;
    for (std::size_t i = 0; i + 2 < shot_lit.rgb.size() && i + 2 < shot_noshad.rgb.size(); i += 3) {
        const int dr = std::abs(static_cast<int>(shot_lit.rgb[i]) - static_cast<int>(shot_noshad.rgb[i]));
        const int dg = std::abs(static_cast<int>(shot_lit.rgb[i + 1]) - static_cast<int>(shot_noshad.rgb[i + 1]));
        const int db = std::abs(static_cast<int>(shot_lit.rgb[i + 2]) - static_cast<int>(shot_noshad.rgb[i + 2]));
        if (dr + dg + db > 12) ++diff_pixels;
    }
    CHECK_MSG(diff_pixels > 5000u, "Shadow cubemap diff_pixels=" + std::to_string(diff_pixels));
    std::filesystem::remove(capture_dir / "01b_chunk_0_0_0_no_shadows.bmp", ec);

    const auto st02 =
        render_chunk_shot("02_chunk_0_0_0_normals.bmp", c_dng, 1.0f, true, 0.0f, "SMOOTH ANALYTICAL NORMALS");
    check_required_reference_image_256x144(st02, kW, kH, "02_normals_256x144.ppm", "02_chunk_0_0_0_normals");
    const auto st03 = render_chunk_shot("03_chunk_0_0_0_albedo.bmp", c_dng, 2.0f, true, 0.0f, "LINEAR ALBEDO");
    check_required_reference_image_256x144(st03, kW, kH, "03_albedo_256x144.ppm", "03_chunk_0_0_0_albedo");
    const auto st04 = render_chunk_shot("04_chunk_0_0_0_depth.bmp", c_dng, 3.0f, true, 0.0f, "EXPONENTIAL DEPTH");
    check_required_reference_image_256x144(st04, kW, kH, "04_depth_256x144.ppm", "04_chunk_0_0_0_depth");
    const auto shot_mine =
        render_chunk_shot("05_chunk_1_0_0_delver_mine.bmp", c_mine, 0.0f, true, 0.35f, "DELVER MINE | CH4 HALO 2.5%");
    check_reference_image_256x144(shot_mine, kW, kH, "05_delver_mine_256x144.ppm", "05_chunk_1_0_0_delver_mine");
    const auto shot_rift =
        render_chunk_shot("06_chunk_neg1_0_0_crystal_rift.bmp", c_rift, 0.0f, true, 0.0f, "CRYSTAL RIFT");
    check_reference_image_256x144(shot_rift, kW, kH, "06_crystal_rift_256x144.ppm", "06_chunk_neg1_0_0_crystal_rift");
    const auto st07 =
        render_chunk_shot("07_chunk_0_neg1_0_flooded_grotto.bmp", c_flood, 0.0f, true, 0.0f, "FLOODED GROTTO");
    check_required_reference_image_256x144(st07, kW, kH, "07_flooded_grotto_256x144.ppm",
                                           "07_chunk_0_neg1_0_flooded_grotto");
    const auto st08 = render_chunk_shot("08_chunk_0_neg3_0_deep_cavern.bmp", {0, -3, 0}, 0.0f, true, 0.0f,
                                        "CHUNK (0,-3,0) | DEPTH -98m | DEEP CAVERN");
    check_required_reference_image_256x144(st08, kW, kH, "08_deep_cavern_256x144.ppm", "08_chunk_0_neg3_0_deep_cavern");

    // 10: Hierarchical 3-Tier LOD Visualization (LOD0 Emerald / LOD1 Amber / LOD2 Azure) down multi-chunk corridor
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        const auto pn = generation::speleogenesis::compute_shared_portal_3d(streamer.world_key(), 0, 0, 0, 2);
        const float cam_x = static_cast<float>(pn.offset_u_mm) * 0.001f;
        const float cam_y = 13.0f;
        const float cam_z = 22.0f;
        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 4.0f, fr.world_vertices,
                                    fr.world_indices, fr.lights);
        const auto proj =
            render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view =
            render::make_look_at(cam_x, cam_y, cam_z, cam_x, cam_y - 0.3f, cam_z - 28.0f, 0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 1.4f, cam_y + 0.4f, cam_z - 2.0f, 24.0f};
        fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.014f};
        fr.push.key_color_shade = {1.00f, 0.82f, 0.56f, 4.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 780.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.94f);
        hud.add_rect_outline(18.0f, 16.0f, 780.0f, 44.0f, 2.0f, 0.30f, 0.88f, 0.55f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.35f, "HIERARCHICAL LOD TIERS | EMERALD=LOD0  AMBER=LOD1  AZURE=LOD2", 0.94f, 0.96f,
                     0.92f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p10 = capture_dir / "10_lod_tiers_visualization.bmp";
        CHECK(vk.capture_screenshot_bmp(p10).ok());
        const auto st10 = inspect_bmp_file(p10, kW, kH);
        CHECK(st10.valid_header && st10.mean_luma > 4.0 && st10.stddev_luma > 6.0);
        check_required_reference_image_256x144(st10, kW, kH, "10_lod_tiers_256x144.ppm", "10_lod_tiers_visualization");
    }

    // 11: Open Vertical Drop Shaft & Walkable Helical Spiral Ramp Descent into (0,-1,0)
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        const auto p0 = streamer.ensure_plan(0, 0, 0);
        // Position camera on the chamber side of the drop shaft rim, looking down into the open drop pit.
        const float dx_to_hub = p0->hub_lx - p0->down_shaft_lx;
        const float dz_to_hub = p0->hub_lz - p0->down_shaft_lz;
        const float dl = std::max(std::sqrt(dx_to_hub * dx_to_hub + dz_to_hub * dz_to_hub), 0.1f);
        float cam_x = p0->down_shaft_lx + (dx_to_hub / dl) * (p0->down_shaft_r + 2.6f);
        float cam_z = p0->down_shaft_lz + (dz_to_hub / dl) * (p0->down_shaft_r + 2.6f);
        float cam_y = p0->floor_ly + 2.65f;
        if (streamer.eval_local_sdf(cam_x, cam_y, cam_z) <= 0.35f) {
            cam_x = lx;
            cam_y = ly + 0.5f;
            cam_z = lz;
        }
        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f, fr.world_vertices,
                                    fr.world_indices, fr.lights);
        const auto proj =
            render::make_vulkan_perspective(1.12f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, p0->down_shaft_lx, p0->floor_ly - 7.5f,
                                               p0->down_shaft_lz, 0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {p0->down_shaft_lx, p0->floor_ly + 1.8f, p0->down_shaft_lz, 24.0f};
        fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.018f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.46f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 760.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.94f);
        hud.add_rect_outline(18.0f, 16.0f, 760.0f, 44.0f, 2.0f, 0.85f, 0.65f, 0.28f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.35f, "OPEN DROP SHAFT + WALKABLE SPIRAL RAMP | (0,0,0) TO (0,-1,0)", 0.96f, 0.92f,
                     0.82f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p11 = capture_dir / "11_vertical_shaft_and_spiral_ramp.bmp";
        CHECK(vk.capture_screenshot_bmp(p11).ok());
        const auto st11 = inspect_bmp_file(p11, kW, kH);
        CHECK(st11.valid_header && st11.mean_luma > 4.0 && st11.stddev_luma > 6.0);
        check_required_reference_image_256x144(st11, kW, kH, "11_vertical_shaft_256x144.ppm",
                                               "11_vertical_shaft_and_spiral_ramp");
    }

    // 12: Live 3D NPC Warden + Sanctum Map Dais + 1st-Person Davy Safety Lamp & Survey Hammer
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(c_dng.x, c_dng.y, c_dng.z, lx, ly, lz, true);
        const auto p0 = streamer.ensure_plan(c_dng.x, c_dng.y, c_dng.z);
        const float cam_x = p0->hub_lx + 1.2f;
        const float cam_y = p0->floor_ly + 1.68f;
        const float cam_z = p0->hub_lz + 0.6f;
        const float tgt_x = p0->hub_lx + 2.9f;
        const float tgt_y = p0->floor_ly + 1.05f;
        const float tgt_z = p0->hub_lz - 2.6f;
        const float yaw_12 = std::atan2(tgt_x - cam_x, -(tgt_z - cam_z));
        const float pitch_12 = -0.14f;
        runtime::FpsControllerState vm_ctrl{};
        vm_ctrl.lantern_lit = true;

        const auto proj =
            render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f, fr.world_vertices,
                                    fr.world_indices, fr.lights, &fr.shadow_index_count, &mvp, &vm_ctrl, yaw_12,
                                    pitch_12);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 0.3f, cam_y - 0.15f, cam_z - 0.3f, 20.0f};
        fr.push.fog_color_density = {0.008f, 0.012f, 0.018f, 0.020f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.48f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 830.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.94f);
        hud.add_rect_outline(18.0f, 16.0f, 830.0f, 44.0f, 2.0f, 0.90f, 0.70f, 0.32f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.32f, "LIVE 3D WARDEN NPC + MAP DAIS + 1ST-PERSON DAVY LAMP + HAMMER", 0.96f, 0.92f,
                     0.82f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p12 = capture_dir / "12_npc_and_first_person_tools.bmp";
        CHECK(vk.capture_screenshot_bmp(p12).ok());
        const auto st12 = inspect_bmp_file(p12, kW, kH);
        CHECK(st12.valid_header && st12.mean_luma > 4.0 && st12.stddev_luma > 6.0);
        check_required_reference_image_256x144(st12, kW, kH, "12_npc_tools_256x144.ppm",
                                               "12_npc_and_first_person_tools");
    }

    // 13: Delver Mine — Riveted Iron Minecart on Steel Haulage Rails + Master Delver NPC
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(c_mine.x, c_mine.y, c_mine.z, lx, ly, lz, true);
        const auto pm = streamer.ensure_plan(c_mine.x, c_mine.y, c_mine.z);
        const float cam_x = pm->hub_lx + 1.6f;
        const float cam_y = pm->floor_ly + 1.68f;
        const float cam_z = pm->hub_lz + 2.4f;
        const float tgt_x = pm->hub_lx - 1.2f;
        const float tgt_y = pm->floor_ly + 0.85f;
        const float tgt_z = pm->hub_lz - 2.2f;
        const auto proj =
            render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.10f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.18f, 0.0f, 0.0f, 0.0f, fr.world_vertices,
                                    fr.world_indices, fr.lights, &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x, cam_y + 0.2f, cam_z, 20.0f};
        fr.push.fog_color_density = {0.008f, 0.011f, 0.018f, 0.022f};
        fr.push.key_color_shade = {1.00f, 0.78f, 0.48f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 800.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.94f);
        hud.add_rect_outline(18.0f, 16.0f, 800.0f, 44.0f, 2.0f, 0.90f, 0.70f, 0.32f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.32f, "DELVER MINE (1,0,0) | OPERABLE MINECART + MASTER DELVER NPC", 0.96f, 0.92f,
                     0.82f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p13 = capture_dir / "13_delver_mine_cart_and_npc.bmp";
        CHECK(vk.capture_screenshot_bmp(p13).ok());
        const auto st13 = inspect_bmp_file(p13, kW, kH);
        CHECK(st13.valid_header && st13.mean_luma > 4.0 && st13.stddev_luma > 6.0);
        check_required_reference_image_256x144(st13, kW, kH, "13_mine_cart_npc_256x144.ppm",
                                               "13_delver_mine_cart_and_npc");
    }

    // 14: Underwater Beer-Lambert Siphon Dive Optics + Caustics + Blind Cavefish in FloodedGrotto
    {
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(c_flood.x, c_flood.y, c_flood.z, lx, ly, lz, true);
        const auto pf = streamer.ensure_plan(c_flood.x, c_flood.y, c_flood.z);
        const float local_wy = pf->water_ly;
        const float cam_x = pf->hub_lx - 2.2f;
        const float cam_y = local_wy - 0.62f; // Submerged below water_ly.
        const float cam_z = pf->hub_lz + 3.2f;
        const float tgt_x = pf->hub_lx + 1.6f;
        const float tgt_y = local_wy - 0.30f;
        const float tgt_z = pf->hub_lz - 1.5f;
        const auto proj =
            render::make_vulkan_perspective(1.12f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 128.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.12f, 0.0f, fr.world_vertices,
                                    fr.world_indices, fr.lights, &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 0.4f, cam_y + 0.3f, cam_z - 0.4f, 16.0f};
        fr.push.fog_color_density = {0.015f, 0.085f, 0.095f, 0.095f};
        fr.push.key_color_shade = {0.58f, 0.92f, 0.88f, 0.0f};
        fr.render_shadows = false;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.03f, 0.10f, 0.12f, 0.94f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.25f, 0.88f, 0.85f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.30f, "SUBMERGED SIPHON DIVE | BEER-LAMBERT OPTICS + CAUSTICS + CAVEFISH", 0.82f,
                     0.98f, 0.96f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p14 = capture_dir / "14_underwater_siphon_dive_optics.bmp";
        CHECK(vk.capture_screenshot_bmp(p14).ok());
        const auto st14 = inspect_bmp_file(p14, kW, kH);
        CHECK(st14.valid_header && st14.mean_luma > 3.0 && st14.stddev_luma > 4.0);
        check_required_reference_image_256x144(st14, kW, kH, "14_underwater_siphon_256x144.ppm",
                                               "14_underwater_siphon_dive_optics");
    }

    // 15: Hostile Blind Chitinous Echo Stalker + Bioluminescent Glow-Fungus Grove + Mycelial Webs
    {
        constexpr ChunkCoord3D c_stalk{1, 0, 0};
        float st_x = 14.8f, st_z = 14.9f;
        {
            runtime::InfiniteWorldStreamer probe_st(seed, 0u);
            bool found_stalk = false;
            float plx = 16.384f, ply = 12.4f, plz = 16.384f;
            probe_st.teleport_to_chunk(c_stalk.x, c_stalk.y, c_stalk.z, plx, ply, plz, false);
            probe_st.flush_streaming();
            for (const auto& e : probe_st.snapshot_entities()) {
                if (e.active && e.kind == runtime::InteractiveKind::HostilePredator && e.subtype == 0u &&
                    e.home_chunk == c_stalk) {
                    st_x = static_cast<float>(e.pos_mm.x) * 0.001f;
                    st_z = static_cast<float>(e.pos_mm.z) * 0.001f;
                    found_stalk = true;
                    break;
                }
            }
            CHECK(found_stalk);
        }
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(c_stalk.x, c_stalk.y, c_stalk.z, lx, ly, lz, true);
        const auto pnc = streamer.ensure_plan(c_stalk.x, c_stalk.y, c_stalk.z);
        const float cam_x = st_x + 2.15f;
        const float cam_y = pnc->floor_ly + 1.48f;
        const float cam_z = st_z + 2.05f;
        const float tgt_x = st_x - 0.55f;
        const float tgt_y = pnc->floor_ly + 0.55f;
        const float tgt_z = st_z - 0.50f;
        const auto proj =
            render::make_vulkan_perspective(1.08f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f, fr.world_vertices,
                                    fr.world_indices, fr.lights, &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x - 0.3f, cam_y + 0.25f, cam_z - 0.3f, 20.0f};
        fr.push.fog_color_density = {0.008f, 0.012f, 0.018f, 0.020f};
        fr.push.key_color_shade = {1.00f, 0.80f, 0.52f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.05f, 0.07f, 0.11f, 0.94f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.22f, 0.92f, 0.72f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.30f, "HOSTILE ECHO STALKER + BIOLUMINESCENT FLORA + VAULT BATS (0,0,-1)", 0.92f,
                     0.98f, 0.94f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p15 = capture_dir / "15_echo_stalker_and_biolum_flora.bmp";
        CHECK(vk.capture_screenshot_bmp(p15).ok());
        const auto st15 = inspect_bmp_file(p15, kW, kH);
        CHECK(st15.valid_header && st15.mean_luma > 4.0 && st15.stddev_luma > 6.0);
        check_required_reference_image_256x144(st15, kW, kH, "15_echo_stalker_256x144.ppm",
                                               "15_echo_stalker_and_biolum_flora");
    }

    // 16: Flooded Hole Seamless Rimstone Collar + Plunging 3D Waterfall Curtain (Zero Water Gaps)
    {
        constexpr ChunkCoord3D kWaterfallChunk{-3, -1, -3};
        const std::int64_t fcx = kWaterfallChunk.x;
        const std::int64_t fcy = kWaterfallChunk.y;
        const std::int64_t fcz = kWaterfallChunk.z;
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        streamer.teleport_to_chunk(fcx, fcy, fcz, lx, ly, lz, true);
        const auto pfh = streamer.ensure_plan(fcx, fcy, fcz);
        CHECK_MSG(pfh != nullptr && pfh->has_water && pfh->portal_down,
                  "Gate 8 shot 16 named chunk {-3,-1,-3} must have water and downward shaft");
        const float sx_l = pfh->down_shaft_lx;
        const float sz_l = pfh->down_shaft_lz;
        const float wy_l = pfh->water_ly;
        const float dx_h = pfh->hub_lx - sx_l;
        const float dz_h = pfh->hub_lz - sz_l;
        const float dl = std::max(std::hypot(dx_h, dz_h), 0.1f);
        float cam_x = sx_l + (dx_h / dl) * (pfh->down_shaft_r + 2.55f);
        float cam_z = sz_l + (dz_h / dl) * (pfh->down_shaft_r + 2.55f);
        float cam_y = wy_l + 2.35f;
        if (streamer.eval_local_sdf(cam_x, cam_y, cam_z) <= 0.35f) {
            cam_x = lx;
            cam_y = ly + 0.6f;
            cam_z = lz;
        }
        const auto proj =
            render::make_vulkan_perspective(1.12f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, sx_l, wy_l - 3.6f, sz_l, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f, fr.world_vertices,
                                    fr.world_indices, fr.lights, &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {sx_l + (dx_h / dl) * 0.8f, wy_l + 1.8f, sz_l + (dz_h / dl) * 0.8f, 22.0f};
        fr.push.fog_color_density = {0.006f, 0.012f, 0.016f, 0.018f};
        fr.push.key_color_shade = {0.96f, 0.84f, 0.62f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.04f, 0.08f, 0.12f, 0.94f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.30f, 0.88f, 0.92f, 0.90f);
        hud.add_text(30.0f, 28.0f, 1.30f, "FLOODED DROP SHAFT | RADIAL WATER COLLAR + 3D PLUNGING WATERFALL", 0.92f,
                     0.98f, 1.0f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p16 = capture_dir / "16_flooded_hole_3d_waterfall.bmp";
        CHECK(vk.capture_screenshot_bmp(p16).ok());
        const auto st16 = inspect_bmp_file(p16, kW, kH);
        CHECK(st16.valid_header && st16.mean_luma > 4.0 && st16.stddev_luma > 6.0);
        check_required_reference_image_256x144(st16, kW, kH, "16_waterfall_256x144.ppm",
                                               "16_flooded_hole_3d_waterfall");
    }

    // 17: Epistemic Checkpoint Breadcrumb Waystone + Glowing Directional Chevron Return Path Trail.
    {
        runtime::InfiniteWorldStreamer bc_vis(seed, 0u);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        bc_vis.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        const auto p0v = bc_vis.ensure_plan(0, 0, 0);
        const float bc_x = p0v->portal_n_u - 0.25f;
        const float bc_z = 11.8f;
        lx = bc_x;
        lz = bc_z;
        ly = p0v->floor_ly + 1.68f;
        runtime::FpsControllerState vctrl{};
        (void)bc_vis.place_checkpoint_breadcrumb(lx, ly, lz, vctrl, 0.0f);
        for (int s = 0; s < 75; ++s) {
            const float wx = (s < 38) ? 0.28f : -0.22f;
            const float wz = -1.0f;
            bc_vis.step_fps_controller(lx, ly, lz, vctrl, wx, wz, 0.0f, false, false, false, false, 0.025f, 0.0f, 0.0f);
        }
        (void)bc_vis.set_breadcrumb_beacon_active(true, lx, ly, lz, vctrl, 3.14f);

        const float cam_x = lx + 0.30f;
        const float cam_y = p0v->floor_ly + 1.62f;
        const float cam_z = lz - 0.65f;
        const float tgt_x = bc_x;
        const float tgt_y = p0v->floor_ly + 0.52f;
        const float tgt_z = bc_z;
        const auto proj =
            render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        bc_vis.build_render_scene(2.4f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f, fr.world_vertices,
                                  fr.world_indices, fr.lights, &fr.shadow_index_count, &mvp);
        fr.push.mvp = mvp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x, cam_y + 0.2f, cam_z, 18.5f};
        fr.push.fog_color_density = {0.007f, 0.011f, 0.017f, 0.020f};
        fr.push.key_color_shade = {0.95f, 0.78f, 0.50f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 860.0f, 44.0f, 0.04f, 0.08f, 0.11f, 0.94f);
        hud.add_rect_outline(18.0f, 16.0f, 860.0f, 44.0f, 2.0f, 0.30f, 0.94f, 0.80f, 0.92f);
        hud.add_text(30.0f, 28.0f, 1.28f, "CHECKPOINT BREADCRUMB WAYSTONE + EXPLORED-ONLY GLOWING BEACON PATH", 0.90f,
                     1.0f, 0.96f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p17 = capture_dir / "17_breadcrumb_beacon_glowing_path.bmp";
        CHECK(vk.capture_screenshot_bmp(p17).ok());
        const auto st17 = inspect_bmp_file(p17, kW, kH);
        CHECK(st17.valid_header && st17.mean_luma > 4.0 && st17.stddev_luma > 6.0);
        check_required_reference_image_256x144(st17, kW, kH, "17_breadcrumb_beacon_256x144.ppm",
                                               "17_breadcrumb_beacon_glowing_path");
    }

    // 18: DelverMine Vertical Hoist Cage Lift + Graded Forged-Steel Haulage Rails & Timber Shoring
    {
        runtime::InfiniteWorldStreamer hoist_vis(seed, 0u);
        constexpr ChunkCoord3D c_hoist{3, -3, -1};
        {
            const auto ph_chk = hoist_vis.ensure_plan(c_hoist.x, c_hoist.y, c_hoist.z);
            CHECK(ph_chk && ph_chk->archetype == runtime::ChunkArchetype::DelverMine && ph_chk->portal_down &&
                  ph_chk->has_mine_plan && ph_chk->mine_plan_v3.base.has_counterweight_hoist);
        }
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        hoist_vis.teleport_to_chunk(c_hoist.x, c_hoist.y, c_hoist.z, lx, ly, lz, true);
        const auto p4 = hoist_vis.ensure_plan(c_hoist.x, c_hoist.y, c_hoist.z);
        const float hsx = p4->down_shaft_lx;
        const float hsz = p4->down_shaft_lz;
        const float cam_x = hsx - 3.8f;
        const float cam_y = p4->floor_ly + 1.85f;
        const float cam_z = hsz - 3.6f;
        const auto proj =
            render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, hsx, p4->floor_ly + 0.95f, hsz, 0.0f, 1.0f, 0.0f);
        const auto vp = render::mul_mat4(proj, view);

        render::RenderFrameDesc fr{};
        hoist_vis.build_render_scene(2.8f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f, fr.world_vertices,
                                     fr.world_indices, fr.lights, &fr.shadow_index_count, &vp);
        fr.push.mvp = vp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x, cam_y + 0.25f, cam_z, 19.0f};
        fr.push.fog_color_density = {0.010f, 0.013f, 0.019f, 0.022f};
        fr.push.key_color_shade = {1.00f, 0.80f, 0.50f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 840.0f, 44.0f, 0.05f, 0.06f, 0.09f, 0.94f);
        hud.add_rect_outline(18.0f, 16.0f, 840.0f, 44.0f, 2.0f, 0.92f, 0.68f, 0.32f, 0.92f);
        hud.add_text(30.0f, 28.0f, 1.25f, "DELVER MINE (2,0,3) | COUNTERWEIGHT HOIST CAGE LIFT & TIMBER SHORING", 0.98f,
                     0.90f, 0.72f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p18 = capture_dir / "18_mine_hoist_cage_and_rails.bmp";
        CHECK(vk.capture_screenshot_bmp(p18).ok());
        const auto st18 = inspect_bmp_file(p18, kW, kH);
        CHECK(st18.valid_header && st18.mean_luma > 3.5 && st18.stddev_luma > 5.0);
        check_required_reference_image_256x144(st18, kW, kH, "18_mine_hoist_256x144.ppm",
                                               "18_mine_hoist_cage_and_rails");
    }

    // 19: Subterranean Settlement — Parabolic Arched Stone Bridge, Flowing River, Rotating Undershot Waterwheel &
    // Forge (§10.3) + Live Offscreen Resize.
    {
        runtime::InfiniteWorldStreamer set_vis(seed, 0u);
        constexpr ChunkCoord3D c_set{-1, -3, 0};
        {
            const auto ps_chk = set_vis.ensure_plan(c_set.x, c_set.y, c_set.z);
            CHECK(ps_chk && ps_chk->archetype == runtime::ChunkArchetype::SubterraneanSettlement && ps_chk->has_water &&
                  ps_chk->has_settlement && ps_chk->city_plan_v3.hydraulics.has_arched_bridge);
        }
        float sx = 16.384f, sy = 12.4f, sz = 16.384f;
        set_vis.teleport_to_chunk(c_set.x, c_set.y, c_set.z, sx, sy, sz, true);
        const auto ps = set_vis.ensure_plan(c_set.x, c_set.y, c_set.z);
        const float cam_x = ps->hub_lx - 2.1f;
        const float cam_y = ps->floor_ly + 2.55f;
        const float cam_z = ps->hub_lz - 5.2f;
        const float tgt_x = ps->hub_lx + 3.0f;
        const float tgt_y = ps->floor_ly + 1.15f;
        const float tgt_z = ps->hub_lz + 2.2f;

        // Verify live VulkanRenderer::resize(960, 540) -> render -> resize(1280, 720) cleanly recreates attachments.
        CHECK(vk.resize(960u, 540u).ok());
        CHECK(vk.telemetry().width == 960u && vk.telemetry().height == 540u);
        {
            const auto proj_sm = render::make_vulkan_perspective(1.10f, 960.0f / 540.0f, 0.08f, 256.0f);
            const auto view_sm = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
            const auto vp_sm = render::mul_mat4(proj_sm, view_sm);
            render::RenderFrameDesc fr_sm{};
            set_vis.build_render_scene(3.1f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f, fr_sm.world_vertices,
                                       fr_sm.world_indices, fr_sm.lights, &fr_sm.shadow_index_count, &vp_sm);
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

        const auto proj =
            render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.08f, 256.0f);
        const auto view = render::make_look_at(cam_x, cam_y, cam_z, tgt_x, tgt_y, tgt_z, 0.0f, 1.0f, 0.0f);
        const auto vp = render::mul_mat4(proj, view);
        render::RenderFrameDesc fr{};
        set_vis.build_render_scene(3.4f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f, fr.world_vertices,
                                   fr.world_indices, fr.lights, &fr.shadow_index_count, &vp);
        fr.push.mvp = vp;
        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
        fr.push.light_pos_radius = {cam_x + 0.6f, cam_y + 0.3f, cam_z + 0.6f, 22.0f};
        fr.push.fog_color_density = {0.010f, 0.014f, 0.020f, 0.016f};
        fr.push.key_color_shade = {1.00f, 0.82f, 0.54f, 0.0f};
        fr.render_shadows = true;
        render::HudCanvas hud(kW, kH, &atlas);
        hud.add_rect(18.0f, 16.0f, 880.0f, 44.0f, 0.05f, 0.06f, 0.09f, 0.94f);
        hud.add_rect_outline(18.0f, 16.0f, 880.0f, 44.0f, 2.0f, 0.96f, 0.78f, 0.36f, 0.92f);
        hud.add_text(30.0f, 28.0f, 1.25f,
                     "SUBTERRANEAN SETTLEMENT (0,0,1) | PARABOLIC ARCHED BRIDGE & WATERWHEEL FORGE", 0.98f, 0.92f,
                     0.74f, 1.0f);
        CHECK(vk.upload_glyph_atlas(atlas).ok());
        fr.hud_vertices = hud.vertices();
        CHECK(vk.render_frame(fr).ok());
        const auto p19 = capture_dir / "19_subterranean_settlement_0_0_1.bmp";
        CHECK(vk.capture_screenshot_bmp(p19).ok());
        const auto st19 = inspect_bmp_file(p19, kW, kH);
        CHECK(st19.valid_header && st19.mean_luma > 4.0 && st19.stddev_luma > 6.0);
        check_reference_image_256x144(st19, kW, kH, "19_settlement_256x144.ppm", "19_subterranean_settlement_0_0_1");

        // 20: the marks of a hit, each at its own edge of the same view
        auto mark = [](runtime::HitKind kind, std::int64_t x_mm, std::int64_t z_mm) {
            return runtime::HitMark{{kind, Vec3Mm{x_mm, 0LL, z_mm}}, runtime::HitMark::kShownS};
        };
        auto shot_with = [&](const std::array<runtime::HitMark, 4>& marks, const char* filename) {
            runtime::FpsControllerState hurt{};
            hurt.hit_marks = marks;
            render::HudCanvas marks_hud(kW, kH, &atlas);
            game::draw_hit_marks(marks_hud, 1.0f, hurt, Vec3Mm{}, 0.0f);
            fr.hud_vertices = marks_hud.vertices();
            CHECK(vk.render_frame(fr).ok());
            CHECK(vk.capture_screenshot_bmp(capture_dir / filename).ok());
            return inspect_bmp_file(capture_dir / filename, kW, kH);
        };
        using runtime::HitKind;
        const auto right = shot_with({mark(HitKind::Bite, -2'000LL, 0LL), mark(HitKind::Dart, 2'000LL, 0LL),
                                      mark(HitKind::Blast, 0LL, 2'000LL), mark(HitKind::FallingRock, 0LL, 0LL)},
                                     "20_hit_marks.bmp");
        const auto wrong = shot_with({mark(HitKind::Dart, -2'000LL, 0LL), mark(HitKind::Blast, 2'000LL, 0LL),
                                      mark(HitKind::Bite, 0LL, 2'000LL), mark(HitKind::Bite, 0LL, -2'000LL)},
                                     "20_hit_marks_swapped.bmp");
        check_hit_mark_reference(right, wrong, kW, kH, 0u, 312u, "20_hit_bite_144x96.ppm");
        check_hit_mark_reference(right, wrong, kW, kH, kW - 144u, 312u, "21_hit_dart_144x96.ppm");
        check_hit_mark_reference(right, wrong, kW, kH, kW / 2u - 72u, 512u, "22_hit_blast_144x96.ppm");
        check_hit_mark_reference(right, wrong, kW, kH, kW / 2u - 72u, 70u, "23_hit_falling_rock_144x96.ppm");
    }

    // 9: Procedural 3D Asset PBR Studio Turntable (UV mode) + ImmediateDeck + Arabic & en-XA Bidi HUD
    {
        const auto wk = derive_world_key(seed);
        const auto pbr = media::materials::synthesize_pbr_material(wk, media::materials::MaterialClass::Metal, 128u);
        CHECK(vk.upload_pbr_textures(pbr.width, pbr.height, pbr.albedo_ao_rgba8.data(),
                                     pbr.normal_rough_metal_rgba8.data())
                  .ok());
        const auto subj_res = media::geometry::compile_subject_mesh(wk, media::geometry::AssetFamily::Manufactured,
                                                                    "item.miners_safety_lamp");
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

        const auto proj =
            render::make_vulkan_perspective(0.85f, static_cast<float>(kW) / static_cast<float>(kH), 0.05f, 40.0f);
        const auto view = render::make_look_at(0.75f, 0.52f, 1.15f, 0.0f, 0.22f, 0.0f, 0.0f, 1.0f, 0.0f);
        fr.push.mvp = render::mul_mat4(proj, view);
        fr.push.camera_pos_mode = {0.75f, 0.52f, 1.15f, 0.0f}; // w=0.0 => UV-mode coupled PBR textures.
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
        check_required_reference_image_256x144(st9, kW, kH, "09_asset_pbr_turntable_256x144.ppm",
                                               "09_asset_pbr_turntable_arabic_hud");

        // Export & verify both Natural Offline OS Voice and Pure-Q16.16 Klatt Voice .wav clips.
        const auto sp_nat = audio::synthesize_speech_48k(
            wk, "Master Delver here. Safety lamp is steady, and the cavern air is clear and breathable.", 118, 1u,
            true);
        const auto sp_klt = audio::synthesize_speech_48k(
            wk, "Master Delver here. Safety lamp is steady, and the cavern air is clear and breathable.", 118, 1u,
            false);
        CHECK(!sp_nat.pcm_mono_48k.empty() && media::audio::verify_pcm_finite_clamped(sp_nat.pcm_mono_48k));
        CHECK(!sp_klt.pcm_mono_48k.empty() && !sp_klt.used_natural_os_voice);
        if (keep_captures) {
            CHECK(audio::write_wav_mono_48k(capture_dir / "tts_natural_os.wav", sp_nat.pcm_mono_48k));
            CHECK(audio::write_wav_mono_48k(capture_dir / "tts_klatt_q16.wav", sp_klt.pcm_mono_48k));

            // End-to-end In-Game Mixer + Ambience + Prior Hammer Echo + Binaural ITD + Sabine Cavern Reverb Proof.
            audio::Mixer live_mix;
            live_mix.configure_cavern_acoustics(1950.0f, 860.0f, 0.065f);
            live_mix.trigger_echolocation_reflection(3.2f); // Previously caused permanent Dalek comb flanging.
            auto air_bed =
                media::audio::synthesize_nhpp_ambience(wk, media::audio::AmbienceFamily::Airflow, 4500u, 90u);
            live_mix.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, std::move(air_bed), 0.12f, 0.0f,
                               9000.0f, true);
            live_mix.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, sp_nat.pcm_mono_48k, 0.94f,
                               -0.35f, 16500.0f, false);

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

    // Commit K (AP7-E22): Per-chunk static GPU buffers, Low-tier 1x1x6 shadow skip, legacy render-pass, non-sRGB & RGBA
    // targets
    {
        // 1. Static per-chunk GPU upload / instanced draw / eviction & VRAM accounting
        const auto m0_gpu = streamer.build_chunk_mesh(0, 0, 0, 0u);
        const render::RenderChunkMeshKey ck{0, 0, 0, 0, 0, 0, 0u};
        CHECK(vk.upload_chunk_mesh(ck, 1u, m0_gpu.vertices, m0_gpu.indices).ok());
        CHECK(vk.has_chunk_mesh(ck, 1u) && vk.uploaded_chunk_count() >= 1u);
        const std::uint64_t vram_after_upload = vk.telemetry().allocated_vram_bytes;
        CHECK(vram_after_upload > 0u);

        render::RenderFrameDesc sfd{};
        sfd.static_chunk_draws.push_back({ck, {0.0f, 0.0f, 0.0f}});
        sfd.static_shadow_chunk_draws.push_back({ck, {0.0f, 0.0f, 0.0f}});
        const auto pproj =
            render::make_vulkan_perspective(1.10f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 128.0f);
        const auto pview = render::make_look_at(16.0f, 12.6f, 20.0f, 16.0f, 12.2f, 12.0f, 0.0f, 1.0f, 0.0f);
        sfd.push.mvp = render::mul_mat4(pproj, pview);
        sfd.push.camera_pos_mode = {16.0f, 12.6f, 20.0f, 1.0f};
        sfd.push.light_pos_radius = {16.0f, 13.0f, 18.0f, 18.0f};
        sfd.push.fog_color_density = {0.008f, 0.010f, 0.015f, 0.028f};
        sfd.push.key_color_shade = {1.0f, 0.80f, 0.50f, 0.0f};
        sfd.lights.env_params = {0.45f, 0.0f, 0.0f, 0.0f}; // High-tier volumetric dust scatter + 512^2 cubemap shadows
        sfd.render_shadows = true;
        CHECK(vk.render_frame(sfd).ok());
        const auto p_high = capture_dir / "20h_high_tier_cube512.bmp";
        CHECK(vk.capture_screenshot_bmp(p_high).ok());
        const auto st_hi = inspect_bmp_file(p_high, kW, kH);
        CHECK(st_hi.valid_header);
        std::filesystem::remove(p_high, ec);

        // Low-tier 1x1x6 pre-cleared shadow cubemap skips shadow pass cleanly, matches render_shadows=false,
        // AND visibly differs from High-tier shadowed+volumetric render (closes 3.T Gate 8 tier tautology).
        CHECK(vk.reconfigure_shadow_cubemap(1u).ok());
        CHECK(vk.telemetry().shadow_cubemap_size == 1u);
        sfd.lights.env_params = {0.0f, 0.0f, 0.0f, 0.0f}; // Low-tier zero volumetric dust scatter
        sfd.render_shadows = true;
        CHECK(vk.render_frame(sfd).ok());
        const auto p_low1 = capture_dir / "20a_low_tier_cube1.bmp";
        CHECK(vk.capture_screenshot_bmp(p_low1).ok());
        sfd.render_shadows = false;
        CHECK(vk.render_frame(sfd).ok());
        const auto p_low2 = capture_dir / "20b_low_tier_noshad.bmp";
        CHECK(vk.capture_screenshot_bmp(p_low2).ok());
        const auto st_l1 = inspect_bmp_file(p_low1, kW, kH);
        const auto st_l2 = inspect_bmp_file(p_low2, kW, kH);
        CHECK(st_l1.valid_header && st_l2.valid_header && st_l1.rgb == st_l2.rgb);
        std::uint64_t tier_diff_pixels = 0;
        for (std::size_t pi = 0; pi + 2u < st_hi.rgb.size() && pi + 2u < st_l1.rgb.size(); pi += 3u) {
            const int dr = std::abs(static_cast<int>(st_hi.rgb[pi]) - static_cast<int>(st_l1.rgb[pi]));
            const int dg = std::abs(static_cast<int>(st_hi.rgb[pi + 1u]) - static_cast<int>(st_l1.rgb[pi + 1u]));
            const int db = std::abs(static_cast<int>(st_hi.rgb[pi + 2u]) - static_cast<int>(st_l1.rgb[pi + 2u]));
            if (dr + dg + db > 12) ++tier_diff_pixels;
        }
        CHECK_MSG(
            tier_diff_pixels > 500u,
            "3.T: High-tier (512^2 shadows + dust) and Low-tier (1x1x6 no-shadow) renders must visually differ; diff=" +
                std::to_string(tier_diff_pixels));
        std::filesystem::remove(p_low1, ec);
        std::filesystem::remove(p_low2, ec);

        // Deferred buffer retirement (v3.3.1 PR 1): replace and evict queue old GPU buffers until next render_frame.
        CHECK(vk.upload_chunk_mesh(ck, 2u, m0_gpu.vertices, m0_gpu.indices).ok());
        CHECK(vk.has_chunk_mesh(ck, 2u));
        CHECK(vk.render_frame(sfd).ok());
        vk.evict_chunk_mesh(ck);
        CHECK(!vk.has_chunk_mesh(ck, 2u));
        CHECK(vk.render_frame(sfd).ok());
        CHECK(vk.telemetry().allocated_vram_bytes < vram_after_upload);

        // D5 & D13 regression guard: rejected shadow cubemap reconfigure MUST fail cleanly without
        // leaving a dangling view or unsignalled fence, and subsequent render_frame must succeed.
        const std::uint32_t prev_sh_size = vk.telemetry().shadow_cubemap_size;
        CHECK_MSG(!vk.reconfigure_shadow_cubemap(0u).ok(), "D13: shadow_cubemap_size=0 must return error");
        CHECK_MSG(!vk.reconfigure_shadow_cubemap(8192u).ok(), "D13: shadow_cubemap_size=8192 must return error");
        CHECK_MSG(vk.telemetry().shadow_cubemap_size == prev_sh_size,
                  "D13: failed reconfigure_shadow_cubemap must retain previous valid shadow size");
        CHECK_MSG(vk.render_frame(sfd).ok(),
                  "D5/D13: render_frame after failed shadow reconfigure must succeed without fence hang");
        CHECK(vk.reconfigure_shadow_cubemap(256u).ok());
        CHECK(vk.telemetry().shadow_cubemap_size == 256u);
        CHECK(vk.render_frame(sfd).ok());
        CHECK(vk.telemetry().validation_errors == 0u);

        // 2. Legacy VkRenderPass fallback + non-sRGB UNORM + RGBA offscreen target smoke verification
        auto run_variant_vk = [&](bool legacy, bool non_srgb, bool rgba, const char* tag) {
            render::VulkanRenderer v2;
            render::RendererInitOptions o2{};
            o2.width = 320u;
            o2.height = 180u;
            o2.offscreen = true;
            o2.shadow_cubemap_size = 1u;
            o2.force_legacy_render_pass = legacy;
            o2.offscreen_non_srgb = non_srgb;
            o2.offscreen_rgba = rgba;
            CHECK_MSG(v2.init(o2).ok(), std::string("VulkanRenderer variant init failed: ") + tag);
            if (!v2.initialized()) return;
            if (legacy) CHECK(!v2.telemetry().dynamic_rendering);
            CHECK(v2.upload_chunk_mesh(ck, 1u, m0_gpu.vertices, m0_gpu.indices).ok());
            render::RenderFrameDesc f2 = sfd;
            f2.render_shadows = false;
            CHECK_MSG(v2.render_frame(f2).ok(), std::string("VulkanRenderer variant render failed: ") + tag);
            const auto pv = capture_dir / (std::string("variant_") + tag + ".bmp");
            CHECK(v2.capture_screenshot_bmp(pv).ok());
            const auto stv = inspect_bmp_file(pv, 320u, 180u);
            CHECK_MSG(stv.valid_header && stv.mean_luma > 2.0, std::string("Variant BMP check failed: ") + tag);
            CHECK(v2.telemetry().validation_errors == 0u);
            v2.shutdown();
            std::filesystem::remove(pv, ec);
        };
        run_variant_vk(true, false, false, "legacy_rp");
        run_variant_vk(false, true, false, "non_srgb");
        run_variant_vk(false, false, true, "rgba_swizzle");

        // 3. mat.glacial_ice (mat_id == 12, IOR = 1.310, cyan-blue transmission) vs mat_id == 7 live Vulkan check
        auto render_mat_quad = [&](std::uint16_t mat_id, const char* tag) -> BmpStats {
            render::RenderFrameDesc mf{};
            const float tag_u = 100.0f + static_cast<float>(mat_id);
            mf.world_vertices = {
                {-4.0f, -3.0f, 0.0f, 0.0f, 0.0f, 1.0f, tag_u, 1.0f, 0.72f, 0.86f, 0.94f, 0.72f},
                {4.0f, -3.0f, 0.0f, 0.0f, 0.0f, 1.0f, tag_u, 1.0f, 0.72f, 0.86f, 0.94f, 0.72f},
                {4.0f, 3.0f, 0.0f, 0.0f, 0.0f, 1.0f, tag_u, 1.0f, 0.72f, 0.86f, 0.94f, 0.72f},
                {-4.0f, 3.0f, 0.0f, 0.0f, 0.0f, 1.0f, tag_u, 1.0f, 0.72f, 0.86f, 0.94f, 0.72f},
            };
            mf.world_indices = {0u, 1u, 2u, 0u, 2u, 3u};
            mf.shadow_index_count = 6u;
            const auto mp =
                render::make_vulkan_perspective(1.0f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 64.0f);
            const auto mv = render::make_look_at(0.0f, 0.0f, 3.2f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
            mf.push.mvp = render::mul_mat4(mp, mv);
            mf.push.camera_pos_mode = {0.0f, 0.0f, 3.2f, 1.0f};
            mf.push.light_pos_radius = {0.6f, 0.4f, 2.8f, 12.0f};
            mf.push.fog_color_density = {0.005f, 0.008f, 0.012f, 0.015f};
            mf.push.key_color_shade = {1.0f, 0.86f, 0.72f, 0.0f};
            mf.lights.meta = {1.0f, 1.0f, -99.0f, 1.0f};
            mf.lights.pos_rad[0] = {-0.8f, 0.3f, 2.4f, 10.0f};
            mf.lights.col_int[0] = {0.85f, 0.92f, 1.00f, 2.5f};
            mf.render_shadows = false;
            CHECK(vk.render_frame(mf).ok());
            const auto mp_out = capture_dir / (std::string("mat_check_") + tag + ".bmp");
            CHECK(vk.capture_screenshot_bmp(mp_out).ok());
            const auto mst = inspect_bmp_file(mp_out, kW, kH);
            std::filesystem::remove(mp_out, ec);
            return mst;
        };
        const auto st_ice = render_mat_quad(12u, "glacial_ice");
        const auto st_flow = render_mat_quad(7u, "flowstone");
        CHECK(st_ice.valid_header && st_flow.valid_header && st_ice.mean_luma > 8.0);
        double ice_r = 0.0, ice_b = 0.0;
        std::uint64_t ice_diff = 0u;
        const std::size_t np_m = st_ice.rgb.size() / 3u;
        for (std::size_t i = 0; i + 2u < st_ice.rgb.size(); i += 3u) {
            ice_r += static_cast<double>(st_ice.rgb[i]);
            ice_b += static_cast<double>(st_ice.rgb[i + 2u]);
            if (std::abs(static_cast<int>(st_ice.rgb[i]) - static_cast<int>(st_flow.rgb[i])) +
                    std::abs(static_cast<int>(st_ice.rgb[i + 2u]) - static_cast<int>(st_flow.rgb[i + 2u])) >
                8) {
                ++ice_diff;
            }
        }
        CHECK_MSG(ice_b > ice_r && np_m > 0u, "mat.glacial_ice (mat_id=12) render must exhibit cyan-blue transmission");
        CHECK_MSG(ice_diff > 10'000u, "mat_id=12 glacial ice render must visually differ from mat_id=7 flowstone");

        // 4. Synthesized mat.glacial_ice PBR texture upload & UV-mode live Vulkan render (5.2-R2c)
        {
            const auto ice_pbr = media::materials::synthesize_glacial_ice_material(derive_world_key(seed), 128u, 0u);
            CHECK(vk.upload_pbr_textures(ice_pbr.width, ice_pbr.height, ice_pbr.albedo_ao_rgba8.data(),
                                         ice_pbr.normal_rough_metal_rgba8.data())
                      .ok());
            render::RenderFrameDesc mf{};
            mf.world_vertices = {
                {-4.0f, -3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f},
                {4.0f, -3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f},
                {4.0f, 3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f},
                {-4.0f, 3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f},
            };
            mf.world_indices = {0u, 1u, 2u, 0u, 2u, 3u};
            mf.shadow_index_count = 6u;
            const auto mp =
                render::make_vulkan_perspective(1.0f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 64.0f);
            const auto mv = render::make_look_at(0.0f, 0.0f, 3.2f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
            mf.push.mvp = render::mul_mat4(mp, mv);
            mf.push.camera_pos_mode = {0.0f, 0.0f, 3.2f, 0.0f};
            mf.push.light_pos_radius = {0.6f, 0.4f, 2.8f, 12.0f};
            mf.push.fog_color_density = {0.005f, 0.008f, 0.012f, 0.015f};
            mf.push.key_color_shade = {1.0f, 0.96f, 0.92f, 0.0f};
            mf.lights.meta = {1.0f, 1.0f, -99.0f, 1.0f};
            mf.lights.pos_rad[0] = {-0.8f, 0.3f, 2.4f, 10.0f};
            mf.lights.col_int[0] = {0.85f, 0.92f, 1.00f, 2.5f};
            mf.render_shadows = false;
            CHECK(vk.render_frame(mf).ok());
            const auto p_uv_ice = capture_dir / "mat_check_glacial_ice_pbr_uv.bmp";
            CHECK(vk.capture_screenshot_bmp(p_uv_ice).ok());
            const auto st_uv_ice = inspect_bmp_file(p_uv_ice, kW, kH);
            std::filesystem::remove(p_uv_ice, ec);
            double uv_r = 0.0, uv_b = 0.0;
            for (std::size_t i = 0; i + 2u < st_uv_ice.rgb.size(); i += 3u) {
                uv_r += static_cast<double>(st_uv_ice.rgb[i]);
                uv_b += static_cast<double>(st_uv_ice.rgb[i + 2u]);
            }
            CHECK(st_uv_ice.valid_header && st_uv_ice.mean_luma > 8.0 && uv_b > uv_r);
        }
        CHECK(vk.telemetry().validation_errors == 0u);
    }

    vk.shutdown();

    // 5. Scaled 3D scene target (render_scale_q8 = 172 -> 968x605 at 1440x900) + full-size HUD & CPU timing breakdown
    //    Verified on BOTH Vulkan 1.3 dynamic rendering and legacy VkRenderPass paths (Work Item 2A/2B).
    for (int legacy_mode = 0; legacy_mode < 2; ++legacy_mode) {
        render::VulkanRenderer svk;
        render::RendererInitOptions sopts{};
        sopts.width = 1440u;
        sopts.height = 900u;
        sopts.offscreen = true;
        sopts.enable_validation = true;
        sopts.force_legacy_render_pass = (legacy_mode == 1);
        sopts.shadow_cubemap_size = 1u;
        sopts.render_scale_q8 = 172u;
        const Status sis = svk.init(sopts);
        CHECK_MSG(sis.ok(), std::string("scaled renderer init failed (legacy=") + std::to_string(legacy_mode) +
                                "): " + (sis.message ? sis.message : "unknown"));
        if (sis.ok()) {
            const auto t0 = svk.telemetry();
            CHECK(t0.width == 1440u && t0.height == 900u && t0.scene_width == 968u && t0.scene_height == 605u &&
                  t0.render_scale_q8 == 172u);
            CHECK(t0.upscale_filter == render::RenderUpscaleFilter::SharpenedBicubic);

            text::GlyphAtlas512 satlas;
            render::HudCanvas shud(1440u, 900u, &satlas);
            // Bright cyan corner marker in full 1440x900 display coordinates (outside 968x605!)
            shud.add_rect(1360.0f, 820.0f, 60.0f, 60.0f, 0.0f, 1.0f, 1.0f, 1.0f);
            CHECK(svk.upload_glyph_atlas(satlas).ok());

            render::RenderFrameDesc sf{};
            sf.world_vertices = {
                {-4.0f, -3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.4f, 0.4f, 0.4f, 1.0f},
                {4.0f, -3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.4f, 0.4f, 0.4f, 1.0f},
                {4.0f, 3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.4f, 0.4f, 0.4f, 1.0f},
                {-4.0f, 3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.4f, 0.4f, 0.4f, 1.0f},
            };
            sf.world_indices = {0u, 1u, 2u, 0u, 2u, 3u};
            const auto sp = render::make_vulkan_perspective(1.0f, 1440.0f / 900.0f, 0.1f, 64.0f);
            const auto sv = render::make_look_at(0.0f, 0.0f, 3.2f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
            sf.push.mvp = render::mul_mat4(sp, sv);
            sf.push.camera_pos_mode = {0.0f, 0.0f, 3.2f, 1.0f};
            sf.push.light_pos_radius = {0.0f, 0.0f, 2.8f, 10.0f};
            sf.push.fog_color_density = {0.005f, 0.008f, 0.012f, 0.01f};
            sf.push.key_color_shade = {1.0f, 0.96f, 0.92f, 0.0f};
            sf.lights.meta = {0.0f, 1.0f, -99.0f, 1.0f};
            sf.hud_vertices = shud.vertices();
            sf.render_shadows = false;
            const auto p_scaled = capture_dir / ("scaled_hud_legacy_" + std::to_string(legacy_mode) + ".bmp");
            sf.capture_screenshot_bmp_path = p_scaled;
            CHECK(svk.render_frame(sf).ok());
            const auto t1 = svk.telemetry();
            CHECK(t1.last_cpu_record_us >= 0.0 && t1.last_cpu_submit_us >= 0.0 && t1.last_cpu_wait_display_us >= 0.0);
            CHECK(t1.last_gpu_upscale_us >= 0.0);

            const auto sst = inspect_bmp_file(p_scaled, 1440u, 900u);
            std::filesystem::remove(p_scaled, ec);
            CHECK(sst.valid_header);
            if (sst.valid_header) {
                // BMP bottom-up row for display y=850 at 1440x900 is 900 - 1 - 850 = 49
                const std::size_t pix = (static_cast<std::size_t>(49u) * 1440u + 1390u) * 3u;
                CHECK_MSG(sst.rgb[pix + 0u] < 40u && sst.rgb[pix + 1u] > 180u && sst.rgb[pix + 2u] > 180u,
                          "Full-size 1440x900 HUD marker must render cleanly at (1390,850) over 968x605 scene");
            }

            CHECK(svk.set_render_scale(256u).ok());
            const auto t_full = svk.telemetry();
            CHECK(t_full.scene_width == 1440u && t_full.scene_height == 900u && t_full.render_scale_q8 == 256u);
            sf.capture_screenshot_bmp_path.clear();
            CHECK(svk.render_frame(sf).ok());
            CHECK(svk.telemetry().last_gpu_upscale_us == 0.0);

            CHECK(svk.set_render_scale(172u).ok());
            CHECK(svk.resize(1280u, 720u).ok());
            const auto t_720 = svk.telemetry();
            CHECK(t_720.width == 1280u && t_720.height == 720u && t_720.scene_width == 860u &&
                  t_720.scene_height == 484u);
            CHECK(svk.telemetry().validation_errors == 0u);
            svk.shutdown();
        }
    }

    // 6. 8-heading frustum-culling pixel-identity proof (culled vs unculled BMPs identical across 8 headings,
    //    both Low-tier shadowless and shadows-enabled paths, non-vacuous vertex reduction).
    {
        constexpr std::uint32_t kCW = 640u;
        constexpr std::uint32_t kCH = 360u;
        render::VulkanRenderer cvk;
        render::RendererInitOptions copts{};
        copts.width = kCW;
        copts.height = kCH;
        copts.offscreen = true;
        copts.enable_validation = true;
        copts.shadow_cubemap_size = 256u;
        const Status cis = cvk.init(copts);
        CHECK_MSG(cis.ok(), std::string("culling renderer init failed: ") + (cis.message ? cis.message : "unknown"));
        if (cis.ok()) {
            text::GlyphAtlas512 catlas;
            CHECK(cvk.upload_glyph_atlas(catlas).ok());

            // Fixed real Delver Mine hoist chunk with counterweight hoist lowered down the 32.8 m shaft
            runtime::InfiniteWorldStreamer cull_vis(seed, 0u);
            constexpr ChunkCoord3D kCullChunk{3, -3, -1};
            float lx = 16.384f, ly = 12.4f, lz = 16.384f;
            cull_vis.teleport_to_chunk(kCullChunk.x, kCullChunk.y, kCullChunk.z, lx, ly, lz, true);
            const auto pc = cull_vis.ensure_plan(kCullChunk.x, kCullChunk.y, kCullChunk.z);
            CHECK(pc && pc->archetype == runtime::ChunkArchetype::DelverMine && pc->portal_down && pc->has_mine_plan &&
                  pc->mine_plan_v3.base.has_counterweight_hoist);
            if (pc) {
                const float ix = pc->down_shaft_lx - 1.8f;
                const float iy = pc->floor_ly + 1.5f;
                const float iz = pc->down_shaft_lz - 1.8f;
                const auto ir = cull_vis.try_interact(ix, iy, iz, 0.7071f, -0.15f, 0.7071f, nullptr);
                CHECK_MSG(ir.triggered && ir.gate_toggled,
                          "8-heading culling setup: failed to release hoist counterweight");
                runtime::FpsControllerState dummy_ctrl{};
                for (int step = 0; step < 200; ++step) {
                    cull_vis.step_living_entities(ix, iy, iz, dummy_ctrl, 0.05f);
                }
            }
            const float cam_x = pc ? (pc->down_shaft_lx - 3.8f) : lx;
            const float cam_y = pc ? (pc->floor_ly + 1.85f) : (ly + 1.2f);
            const float cam_z = pc ? (pc->down_shaft_lz - 3.6f) : lz;
            const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kCW) / static_cast<float>(kCH),
                                                              0.10f, 256.0f);

            for (int shadow_mode = 0; shadow_mode < 2; ++shadow_mode) {
                const bool use_shadows = (shadow_mode == 1);
                bool any_skipped_verts = false;
                for (int heading = 0; heading < 8; ++heading) {
                    constexpr float kPi = 3.14159265358979323846f;
                    const float yaw = static_cast<float>(heading) * (kPi * 0.25f);
                    const float dx = std::sin(yaw);
                    const float dz = -std::cos(yaw);
                    const auto view = render::make_look_at(cam_x, cam_y, cam_z, cam_x + dx * 6.0f, cam_y,
                                                           cam_z + dz * 6.0f, 0.0f, 1.0f, 0.0f);
                    const auto mvp = render::mul_mat4(proj, view);

                    auto render_cull_variant = [&](bool enable_obj_cull, std::size_t& out_verts) -> BmpStats {
                        runtime::ScenePresentationOptions popt{};
                        popt.enable_object_frustum_culling = enable_obj_cull;
                        render::RenderFrameDesc fr{};
                        cull_vis.build_render_scene(
                            2.5f, cam_x, cam_y, cam_z, 0.0f, 0.0f, 0.0f, 0.0f, fr.world_vertices, fr.world_indices,
                            fr.lights, use_shadows ? &fr.shadow_index_count : nullptr, &mvp, nullptr, yaw, 0.0f, &popt);
                        out_verts = fr.world_vertices.size();
                        fr.push.mvp = mvp;
                        fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
                        fr.push.light_pos_radius = {cam_x, cam_y + 0.35f, cam_z, 18.0f};
                        fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.022f};
                        fr.push.key_color_shade = {1.00f, 0.85f, 0.62f, 0.0f};
                        fr.render_shadows = use_shadows;
                        const auto p_out =
                            capture_dir / ("cull_h" + std::to_string(heading) + "_s" + std::to_string(shadow_mode) +
                                           "_c" + std::to_string(enable_obj_cull ? 1 : 0) + ".bmp");
                        fr.capture_screenshot_bmp_path = p_out;
                        CHECK(cvk.render_frame(fr).ok());
                        const auto st = inspect_bmp_file(p_out, kCW, kCH);
                        std::filesystem::remove(p_out, ec);
                        CHECK(st.valid_header);
                        return st;
                    };

                    std::size_t verts_culled = 0u;
                    std::size_t verts_unculled = 0u;
                    const auto img_culled = render_cull_variant(true, verts_culled);
                    const auto img_unculled = render_cull_variant(false, verts_unculled);
                    if (verts_culled < verts_unculled) any_skipped_verts = true;

                    std::uint64_t diff_bytes = 0u;
                    const std::size_t nbytes = std::min(img_culled.rgb.size(), img_unculled.rgb.size());
                    for (std::size_t i = 0; i < nbytes; ++i) {
                        if (img_culled.rgb[i] != img_unculled.rgb[i]) ++diff_bytes;
                    }
                    CHECK_MSG(img_culled.rgb.size() == img_unculled.rgb.size() && diff_bytes == 0u,
                              "8-heading frustum culling pixel mismatch at heading=" + std::to_string(heading) +
                                  " shadows=" + std::to_string(shadow_mode) +
                                  " diff_bytes=" + std::to_string(diff_bytes) +
                                  " verts=" + std::to_string(verts_culled) + "/" + std::to_string(verts_unculled));
                }
                CHECK_MSG(
                    any_skipped_verts,
                    "8-heading frustum culling test must skip dynamic vertices on at least one heading (shadows=" +
                        std::to_string(shadow_mode) + ")");
            }
            CHECK(cvk.telemetry().validation_errors == 0u);
            cvk.shutdown();
        }
    }

    // 7. Sharper Low-tier upscaling quality proof (anti-ringing Catmull-Rom bicubic vs bilinear against 100% native
    //    across 4 fixed reference scenes, plus non-sRGB and RGBA offscreen format validation checks).
    {
        constexpr std::uint32_t kQW = 1280u;
        constexpr std::uint32_t kQH = 720u;
        constexpr std::uint16_t kLowScaleQ8 = 172u;
        render::VulkanRenderer qvk;
        render::RendererInitOptions qopts{};
        qopts.width = kQW;
        qopts.height = kQH;
        qopts.offscreen = true;
        qopts.enable_validation = true;
        qopts.shadow_cubemap_size = 1u;
        qopts.render_scale_q8 = 256u;
        qopts.upscale_filter = render::RenderUpscaleFilter::SharpenedBicubic;
        const Status qis = qvk.init(qopts);
        CHECK_MSG(qis.ok(), std::string("upscale quality renderer init failed: ") + (qis.message ? qis.message : "?"));
        if (qis.ok()) {
            text::GlyphAtlas512 qatlas;
            CHECK(qvk.upload_glyph_atlas(qatlas).ok());
            runtime::InfiniteWorldStreamer qstream(seed, 0u);
            struct QScene {
                const char* name;
                ChunkCoord3D chunk;
                float ch4_halo;
            };
            const std::array<QScene, 4> kQScenes = {{
                {"01_ancient_dungeon", ChunkCoord3D{-1, -2, -1}, 0.0f},
                {"05_delver_mine", ChunkCoord3D{-2, -1, 1}, 0.35f},
                {"06_crystal_rift", ChunkCoord3D{0, -3, 1}, 0.0f},
                {"19_subterranean_settlement", ChunkCoord3D{0, 0, 1}, 0.0f},
            }};
            auto compute_rgb_err = [](const std::vector<std::uint8_t>& ref,
                                      const std::vector<std::uint8_t>& tst) -> std::pair<double, double> {
                if (ref.empty() || ref.size() != tst.size()) return {1e9, 1e9};
                double sq = 0.0;
                double ab = 0.0;
                for (std::size_t i = 0; i < ref.size(); ++i) {
                    const double d = static_cast<double>(tst[i]) - static_cast<double>(ref[i]);
                    sq += d * d;
                    ab += std::abs(d);
                }
                const double n = static_cast<double>(ref.size());
                return {std::sqrt(sq / n), ab / n};
            };
            const auto proj = render::make_vulkan_perspective(1.10f, static_cast<float>(kQW) / static_cast<float>(kQH),
                                                              0.10f, 256.0f);
            for (const auto& qs : kQScenes) {
                float lx = 16.384f;
                float ly = 12.4f;
                float lz = 16.384f;
                qstream.teleport_to_chunk(qs.chunk.x, qs.chunk.y, qs.chunk.z, lx, ly, lz, true);
                float cam_x = lx - 1.2f;
                float cam_y = ly + 0.55f;
                float cam_z = lz + 5.6f;
                for (int pull = 0; pull < 8; ++pull) {
                    if (qstream.eval_local_sdf(cam_x, cam_y, cam_z) > 0.55f) break;
                    cam_x = lx + (cam_x - lx) * 0.72f;
                    cam_y = ly + (cam_y - ly) * 0.72f;
                    cam_z = lz + (cam_z - lz) * 0.72f;
                }
                render::RenderFrameDesc fr{};
                qstream.build_render_scene(2.5f, cam_x, cam_y, cam_z, qs.ch4_halo, 0.0f, 0.0f, 0.0f, fr.world_vertices,
                                           fr.world_indices, fr.lights, nullptr);
                const auto view =
                    render::make_look_at(cam_x, cam_y, cam_z, lx + 0.4f, ly + 0.15f, lz - 4.2f, 0.0f, 1.0f, 0.0f);
                fr.push.mvp = render::mul_mat4(proj, view);
                fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
                fr.push.light_pos_radius = {cam_x + 2.2f, cam_y + 0.4f, cam_z - 1.6f, 18.0f};
                fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.022f};
                fr.push.key_color_shade = {1.00f, 0.78f, 0.46f, 0.0f};
                fr.lights.env_params = {0.0f, 0.0f, 0.0f, 0.0f};
                fr.render_shadows = false;

                const auto p_ref = capture_dir / (std::string("up_ref_") + qs.name + ".bmp");
                const auto p_bil = capture_dir / (std::string("up_bil_") + qs.name + ".bmp");
                const auto p_bic = capture_dir / (std::string("up_bic_") + qs.name + ".bmp");

                CHECK(qvk.set_render_scale(256u).ok());
                fr.capture_screenshot_bmp_path = p_ref;
                CHECK(qvk.render_frame(fr).ok());
                const auto st_ref = inspect_bmp_file(p_ref, kQW, kQH);

                CHECK(qvk.set_render_scale(kLowScaleQ8).ok());
                CHECK(qvk.set_upscale_filter(render::RenderUpscaleFilter::Bilinear).ok());
                CHECK(qvk.telemetry().upscale_filter == render::RenderUpscaleFilter::Bilinear);
                fr.capture_screenshot_bmp_path = p_bil;
                CHECK(qvk.render_frame(fr).ok());
                const auto st_bil = inspect_bmp_file(p_bil, kQW, kQH);

                CHECK(qvk.set_upscale_filter(render::RenderUpscaleFilter::SharpenedBicubic).ok());
                CHECK(qvk.telemetry().upscale_filter == render::RenderUpscaleFilter::SharpenedBicubic);
                fr.capture_screenshot_bmp_path = p_bic;
                CHECK(qvk.render_frame(fr).ok());
                const auto st_bic = inspect_bmp_file(p_bic, kQW, kQH);

                std::filesystem::remove(p_ref, ec);
                std::filesystem::remove(p_bil, ec);
                std::filesystem::remove(p_bic, ec);

                CHECK(st_ref.valid_header && st_bil.valid_header && st_bic.valid_header);
                const auto [bil_rmse, bil_mae] = compute_rgb_err(st_ref.rgb, st_bil.rgb);
                const auto [bic_rmse, bic_mae] = compute_rgb_err(st_ref.rgb, st_bic.rgb);
                std::cout << "  [Upscale] " << qs.name << ": bilinear(RMSE=" << bil_rmse << ", MAE=" << bil_mae
                          << ") bicubic(RMSE=" << bic_rmse << ", MAE=" << bic_mae << ")\n";
                CHECK_MSG(bic_rmse < bil_rmse, std::string(qs.name) + ": bicubic_rmse=" + std::to_string(bic_rmse) +
                                                   " must be < bilinear_rmse=" + std::to_string(bil_rmse));
                CHECK_MSG(bic_mae < bil_mae, std::string(qs.name) + ": bicubic_mae=" + std::to_string(bic_mae) +
                                                 " must be < bilinear_mae=" + std::to_string(bil_mae));
            }
            CHECK(qvk.telemetry().validation_errors == 0u);
            qvk.shutdown();
        }

        // Validate SharpenedBicubic cleanly on non-sRGB and RGBA offscreen formats with 0 validation errors.
        for (int fmt_case = 0; fmt_case < 2; ++fmt_case) {
            render::VulkanRenderer fvk;
            render::RendererInitOptions fopts{};
            fopts.width = 640u;
            fopts.height = 360u;
            fopts.offscreen = true;
            fopts.enable_validation = true;
            fopts.offscreen_non_srgb = (fmt_case == 0);
            fopts.offscreen_rgba = (fmt_case == 1);
            fopts.shadow_cubemap_size = 1u;
            fopts.render_scale_q8 = 172u;
            fopts.upscale_filter = render::RenderUpscaleFilter::SharpenedBicubic;
            const Status fis = fvk.init(fopts);
            CHECK_MSG(fis.ok(), std::string("upscale format check init failed (case=") + std::to_string(fmt_case) +
                                    "): " + (fis.message ? fis.message : "?"));
            if (fis.ok()) {
                render::RenderFrameDesc ff{};
                ff.world_vertices = {
                    {-4.0f, -3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.6f, 0.5f, 0.4f, 1.0f},
                    {4.0f, -3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.6f, 0.5f, 0.4f, 1.0f},
                    {4.0f, 3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.6f, 0.5f, 0.4f, 1.0f},
                    {-4.0f, 3.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.6f, 0.5f, 0.4f, 1.0f},
                };
                ff.world_indices = {0u, 1u, 2u, 0u, 2u, 3u};
                const auto fp = render::make_vulkan_perspective(1.0f, 640.0f / 360.0f, 0.1f, 64.0f);
                const auto fv = render::make_look_at(0.0f, 0.0f, 3.2f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
                ff.push.mvp = render::mul_mat4(fp, fv);
                ff.push.camera_pos_mode = {0.0f, 0.0f, 3.2f, 1.0f};
                ff.push.light_pos_radius = {0.0f, 0.0f, 2.8f, 10.0f};
                ff.push.fog_color_density = {0.005f, 0.008f, 0.012f, 0.01f};
                ff.push.key_color_shade = {1.0f, 0.96f, 0.92f, 0.0f};
                ff.lights.meta = {0.0f, 1.0f, -99.0f, 1.0f};
                ff.render_shadows = false;
                CHECK(fvk.render_frame(ff).ok());
                CHECK(fvk.telemetry().upscale_filter == render::RenderUpscaleFilter::SharpenedBicubic);
                CHECK(fvk.telemetry().validation_errors == 0u);
                fvk.shutdown();
            }
        }
    }

    // Graphics settings live Vulkan checks: device enumeration, missing-device fallback & 50%/75%/100% scale extents
    {
        render::VulkanRenderer fb_vk;
        render::RendererInitOptions fb_opts{};
        fb_opts.width = 640u;
        fb_opts.height = 360u;
        fb_opts.offscreen = true;
        fb_opts.shadow_cubemap_size = 0u;
        fb_opts.preferred_gpu = "Nonexistent-Unplugged-GPU-9999";
        fb_opts.preferred_gpu_allow_fallback = true;
        CHECK(fb_vk.init(fb_opts).ok());
        const auto fb_tel = fb_vk.telemetry();
        CHECK_MSG(!fb_tel.available_gpu_names.empty(), "available_gpu_names must list at least one eligible GPU");
        const bool has_cur = std::find(fb_tel.available_gpu_names.begin(), fb_tel.available_gpu_names.end(),
                                       fb_tel.gpu_name) != fb_tel.available_gpu_names.end();
        CHECK(has_cur);
        CHECK(fb_tel.gpu_fallback_used);
        CHECK(fb_tel.gpu_selection_reason == "fallback_best_available");
        fb_vk.shutdown();

        render::VulkanRenderer exact_vk;
        render::RendererInitOptions ex_opts{};
        ex_opts.width = 640u;
        ex_opts.height = 360u;
        ex_opts.offscreen = true;
        ex_opts.shadow_cubemap_size = 0u;
        ex_opts.preferred_gpu = fb_tel.gpu_name;
        ex_opts.preferred_gpu_allow_fallback = true;
        CHECK(exact_vk.init(ex_opts).ok());
        CHECK(exact_vk.telemetry().gpu_name == fb_tel.gpu_name);
        CHECK(!exact_vk.telemetry().gpu_fallback_used);
        CHECK(exact_vk.telemetry().gpu_selection_reason == "saved_name");
        for (std::uint16_t sq8 : {std::uint16_t{128u}, std::uint16_t{192u}, std::uint16_t{256u}}) {
            CHECK(exact_vk.set_render_scale(sq8).ok());
            const auto exp = render::compute_scaled_scene_extent(640u, 360u, sq8);
            const auto t = exact_vk.telemetry();
            CHECK(t.render_scale_q8 == sq8 && t.scene_width == exp.width && t.scene_height == exp.height);
        }
        exact_vk.shutdown();

        // A device that does not start is named, so that the next attempt can take another one.
        ex_opts.fail_after_device = true;
        CHECK(!exact_vk.init(ex_opts).ok());
        CHECK(exact_vk.telemetry().failed_phase == "vulkan_device");
        CHECK(exact_vk.telemetry().gpu_name == fb_tel.gpu_name);
        CHECK(exact_vk.telemetry().gpu_index == fb_tel.gpu_index);
    }

    if (!keep_captures) {
        std::filesystem::remove_all(capture_dir, ec);
    }
}

} // namespace islwe::tests
#endif // !ISLWE_HEADLESS_ONLY
