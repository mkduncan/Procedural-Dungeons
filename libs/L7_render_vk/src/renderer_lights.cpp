#include "renderer_internal.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <vector>

// What stands in the way of light: the six sides around the player's lamp and around each light of the world.
namespace islwe::render {

namespace {

[[nodiscard]] std::uint16_t float_to_half(float v) noexcept { // From 0 to 2
    const auto bits = std::bit_cast<std::uint32_t>(std::max(v, 0.0f));
    const int exponent = static_cast<int>(bits >> 23u) - 127 + 15;
    if (exponent <= 0) return 0u;
    return static_cast<std::uint16_t>((static_cast<std::uint32_t>(exponent) << 10u) | ((bits & 0x7FFFFFu) >> 13u));
}

// How much light from all sides a rough mirror sends to the eye: `of_f0` times what it reflects head-on, and `rest`
// (§14.3, height-correlated Smith). Normals as the eye sees them (Heitz 2018), at places that fill the disk evenly.
void reflected(float ndotv, float rough, float& of_f0, float& rest) noexcept {
    constexpr int kSamples = 96;
    const float a = std::max(rough * rough, 0.002f), a2 = a * a;
    const std::array<float, 3> v{std::sqrt(1.0f - ndotv * ndotv), 0.0f, ndotv};
    const float stretched = std::sqrt(a2 * v[0] * v[0] + v[2] * v[2]);
    const std::array<float, 3> w{a * v[0] / stretched, 0.0f, v[2] / stretched};
    of_f0 = rest = 0.0f;
    for (int i = 0; i < kSamples; ++i) {
        const float r = std::sqrt((static_cast<float>(i) + 0.5f) / static_cast<float>(kSamples));
        const float turn = 2.0f * std::numbers::pi_v<float> * 0.61803399f * static_cast<float>(i);
        const float t1 = r * std::cos(turn), s = 0.5f * (1.0f + w[2]);
        const float t2 = (1.0f - s) * std::sqrt(1.0f - t1 * t1) + s * r * std::sin(turn);
        const float t3 = std::sqrt(std::max(1.0f - t1 * t1 - t2 * t2, 0.0f));
        // The axes are w, (0, 1, 0) and their cross product.
        const float hx = a * (-t2 * w[2] + t3 * w[0]), hy = a * t1, hz = std::max(t2 * w[0] + t3 * w[2], 1e-6f);
        const float h_len = std::sqrt(hx * hx + hy * hy + hz * hz);
        const float vdoth = std::max((v[0] * hx + v[2] * hz) / h_len, 0.0f);
        const float ndotl = 2.0f * vdoth * hz / h_len - v[2];
        if (ndotl <= 0.0f) continue;
        const float of_v = std::sqrt(ndotv * ndotv * (1.0f - a2) + a2),
                    of_l = std::sqrt(ndotl * ndotl * (1.0f - a2) + a2);
        const float gets_by = ndotl * (ndotv + of_v) / (ndotl * of_v + ndotv * of_l); // Both ways over one of them
        const float graze = std::pow(1.0f - vdoth, 5.0f);
        of_f0 += gets_by * (1.0f - graze);
        rest += gets_by * graze;
    }
    of_f0 /= static_cast<float>(kSamples);
    rest /= static_cast<float>(kSamples);
}

// Whether a ball reaches into what the picture shows
[[nodiscard]] bool ball_in_view(const std::array<float, 16>& mvp, const std::array<float, 3>& at, float r) noexcept {
    const auto row = [&](std::size_t i) {
        return std::array<float, 4>{mvp[i], mvp[4u + i], mvp[8u + i], mvp[12u + i]};
    };
    const auto w = row(3u);
    const auto inside = [&](const std::array<float, 4>& p) {
        const float len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        return p[0] * at[0] + p[1] * at[1] + p[2] * at[2] + p[3] >= -r * len;
    };
    for (const std::size_t axis : {std::size_t{0}, std::size_t{1}}) {
        const auto a = row(axis);
        if (!inside({w[0] + a[0], w[1] + a[1], w[2] + a[2], w[3] + a[3]}) ||
            !inside({w[0] - a[0], w[1] - a[1], w[2] - a[2], w[3] - a[3]})) {
            return false;
        }
    }
    return inside(w);
}

// Which sides of the lamp look at something in the picture: those whose quarter turn meets what the eye sees of the
// reach of the lamp. The corners of that are the eye, and four points as far as the light gets.
[[nodiscard]] std::array<bool, kLightSides> sides_in_view(const std::array<float, 16>& mvp,
                                                          const std::array<float, 3>& eye,
                                                          const std::array<float, 3>& at, float reach) noexcept {
    std::array<bool, kLightSides> seen;
    seen.fill(true);
    const std::array<float, 3> forward{mvp[3], mvp[7], mvp[11]}, x{mvp[0], mvp[4], mvp[8]}, y{mvp[1], mvp[5], mvp[9]};
    const auto square = [](const std::array<float, 3>& v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; };
    const float xx = square(x), yy = square(y);
    if (std::fabs(square(forward) - 1.0f) > 0.01f || xx <= 0.0f || yy <= 0.0f) return seen; // Not the view of an eye
    const std::array<float, 3> apart{eye[0] - at[0], eye[1] - at[1], eye[2] - at[2]};
    const float far_away = reach + std::sqrt(square(apart));
    std::array<std::array<float, 3>, 5> corners;
    corners.fill(apart);
    for (std::size_t c = 0; c < 4u; ++c)
        for (std::size_t k = 0; k < 3u; ++k)
            corners[c][k] +=
                far_away * (forward[k] + (c % 2u == 0u ? x[k] : -x[k]) / xx + (c / 2u == 0u ? y[k] : -y[k]) / yy);
    constexpr float kBeside = 1.05f; // A shadow is read a few texels beside its place.
    for (std::size_t side = 0; side < kLightSides; ++side) {
        const std::size_t k = side / 2u;
        const float way = side % 2u == 0u ? 1.0f : -1.0f;
        const auto all_beyond = [&](std::size_t other, float turn) {
            return std::ranges::all_of(
                corners, [&](const auto& p) { return kBeside * way * p[k] < (other == k ? 0.0f : turn * p[other]); });
        };
        seen[side] = !all_beyond(k, 0.0f);
        for (const std::size_t other : {(k + 1u) % 3u, (k + 2u) % 3u})
            if (all_beyond(other, 1.0f) || all_beyond(other, -1.0f)) seen[side] = false;
    }
    return seen;
}

// The triangles of a picture that has no meshes of its own for the rock, in runs of neighbours: a light gets only those
// that stand around it.
[[nodiscard]] std::vector<ShadowCaster> in_runs(const RenderFrameDesc& frame, std::uint32_t count, VkBuffer vbo,
                                                VkBuffer ibo) {
    constexpr std::uint32_t kRun = 3u * 512u;
    std::vector<ShadowCaster> runs;
    for (std::uint32_t first = 0; first < count; first += kRun) {
        ShadowCaster run{vbo, ibo, std::min(kRun, count - first)};
        run.first_index = first;
        run.box.lo.fill(1.0e9f);
        run.box.hi.fill(-1.0e9f);
        for (std::uint32_t i = first; i < first + run.index_count; ++i) {
            const auto& v = frame.world_vertices[frame.world_indices[i]];
            const std::array<float, 3> at{v.x, v.y, v.z};
            for (std::size_t k = 0; k < 3u; ++k) {
                run.box.lo[k] = std::min(run.box.lo[k], at[k]);
                run.box.hi[k] = std::max(run.box.hi[k], at[k]);
            }
        }
        runs.push_back(run);
    }
    return runs;
}

constexpr VkPipelineStageFlags2 kDepthStages =
    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
constexpr VkAccessFlags2 kDepthAccess =
    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;

} // namespace

bool VulkanRenderer::Impl::build_reflected_texture() {
    constexpr std::uint32_t kAcross = 64u, kDown = 32u;
    std::vector<std::uint16_t> texels(static_cast<std::size_t>(kAcross) * kDown * 2u);
    for (std::uint32_t y = 0; y < kDown; ++y) {
        for (std::uint32_t x = 0; x < kAcross; ++x) {
            float of_f0 = 0.0f, rest = 0.0f;
            reflected((static_cast<float>(x) + 0.5f) / static_cast<float>(kAcross),
                      static_cast<float>(y) / static_cast<float>(kDown - 1u), of_f0, rest); // Down to quite rough
            const std::size_t i = 2u * (static_cast<std::size_t>(y) * kAcross + x);
            texels[i] = float_to_half(of_f0);
            texels[i + 1u] = float_to_half(rest);
        }
    }
    return upload_texture_2d(reflected_tex, kAcross, kDown, VK_FORMAT_R16G16_SFLOAT,
                             reinterpret_cast<const std::uint8_t*>(texels.data()),
                             texels.size() * sizeof(std::uint16_t));
}

void VulkanRenderer::Impl::draw_shadows(const RenderFrameDesc& frame, const std::vector<ShadowCaster>& casters,
                                        bool lamp, bool lights, SceneLightsUbo& ubo) {
    // Where the origin of this picture is, in chunks: the sides of a light stay right when it moves.
    std::array<std::int64_t, 3> origin{};
    if (!frame.static_shadow_chunk_draws.empty()) {
        const auto& [key, offset] = frame.static_shadow_chunk_draws.front();
        const std::array<std::int64_t, 3> chunk{key.macro_x * kChunksPerMacroAxis + key.cx,
                                                key.macro_y * kChunksPerMacroAxis + key.cy,
                                                key.macro_z * kChunksPerMacroAxis + key.cz};
        for (std::size_t k = 0; k < 3u; ++k)
            origin[k] = chunk[k] - std::llround(offset[k] / kPictureChunkM);
    }
    const std::uint32_t moving_count =
        (frame.shadow_index_count > 0u && frame.shadow_index_count <= frame.world_indices.size())
            ? frame.shadow_index_count
            : static_cast<std::uint32_t>(frame.world_indices.size());
    const bool any_moving = moving_count > 0u && world_vbo.buffer && world_ibo.buffer;
    // A picture without meshes that stay is made of corners that are new each time. All of them stand in the way then.
    const bool all_is_moving = casters.empty();
    const auto runs = all_is_moving && any_moving && lights
                          ? in_runs(frame, moving_count, world_vbo.buffer, world_ibo.buffer)
                          : std::vector<ShadowCaster>{};

    const auto surroundings = [&](const std::array<float, 3>& at, float reach) {
        std::uint64_t h = all_is_moving ? telem.frames_rendered + 1u : 0xCBF29CE484222325ull;
        for (const auto& c : casters)
            if (c.box.near_to(at, reach)) h = (h ^ c.stamp) * 0x100000001B3ull;
        return h;
    };
    const auto draw_side = [&](const std::array<float, 3>& at, float reach, std::uint32_t side, VkOffset2D corner,
                               std::uint32_t px, bool still, bool moving) {
        const VkViewport vp{static_cast<float>(corner.x),
                            static_cast<float>(corner.y),
                            static_cast<float>(px),
                            static_cast<float>(px),
                            0.0f,
                            1.0f};
        const VkRect2D sc{corner, {px, px}};
        vkCmdSetViewport(cmd_buf, 0, 1, &vp);
        vkCmdSetScissor(cmd_buf, 0, 1, &sc);
        ShadowPushConstants spc{};
        spc.face_vp = make_cubemap_face_vp(static_cast<int>(side), at[0], at[1], at[2], 0.10f, reach);
        spc.light_pos_maxr = {at[0], at[1], at[2], reach};
        vkCmdPushConstants(cmd_buf, shadow_pipe_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(ShadowPushConstants), &spc);
        const VkDeviceSize off = 0;
        if (moving && any_moving && runs.empty()) {
            vkCmdBindVertexBuffers(cmd_buf, 0u, 1u, &world_vbo.buffer, &off);
            vkCmdBindIndexBuffer(cmd_buf, world_ibo.buffer, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd_buf, moving_count, 1u, 0u, 0, 0u);
        }
        if (!still) return;
        for (const auto& c : all_is_moving ? runs : casters) {
            if (!c.box.near_to(at, reach) || !box_on_side(c.box, at, side)) continue;
            vkCmdBindVertexBuffers(cmd_buf, 0u, 1u, &c.vbo, &off);
            vkCmdBindIndexBuffer(cmd_buf, c.ibo, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd_buf, c.index_count, 1u, c.first_index, 0, c.instance_slot);
            ++telem.last_shadow_meshes;
        }
    };
    const auto begin = [&](VkImageView view, VkFramebuffer framebuffer, VkExtent2D size, bool keep) {
        if (use_vk13_dynamic) {
            auto d_att = vk_init<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
            d_att.imageView = view;
            d_att.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            d_att.loadOp = keep ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
            d_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            d_att.clearValue.depthStencil = {1.0f, 0u};
            auto ri = vk_init<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
            ri.renderArea = {{0, 0}, size};
            ri.layerCount = 1u;
            ri.pDepthAttachment = &d_att;
            pfn_begin_rendering(cmd_buf, &ri);
        } else {
            VkClearValue nothing{};
            nothing.depthStencil = {1.0f, 0u};
            auto bi = vk_init<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
            bi.renderPass = keep ? shadow_again_render_pass : shadow_render_pass;
            bi.framebuffer = framebuffer;
            bi.renderArea = {{0, 0}, size};
            bi.clearValueCount = 1u;
            bi.pClearValues = &nothing;
            vkCmdBeginRenderPass(cmd_buf, &bi, VK_SUBPASS_CONTENTS_INLINE);
        }
        vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipeline);
        const VkDeviceSize off = 0;
        vkCmdBindVertexBuffers(cmd_buf, 1u, 1u, &instance_offset_vbo.buffer, &off);
    };
    const auto end = [&]() {
        if (use_vk13_dynamic)
            pfn_end_rendering(cmd_buf);
        else
            vkCmdEndRenderPass(cmd_buf);
    };
    const auto change = [&](VkImage image, std::uint32_t layers, VkPipelineStageFlags2 from, VkAccessFlags2 had,
                            VkPipelineStageFlags2 to, VkAccessFlags2 wants, VkImageLayout was, VkImageLayout is) {
        transition_image_sync2(cmd_buf, image, VK_IMAGE_ASPECT_DEPTH_BIT, layers, from, had, to, wants, was, is);
    };
    const auto to_draw = [&](VkImage image, std::uint32_t layers) {
        change(image, layers, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
               kDepthStages, kDepthAccess, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    };
    const auto to_read = [&](VkImage image, std::uint32_t layers) {
        change(image, layers, kDepthStages, kDepthAccess, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    };
    telem.last_shadow_meshes = 0u;

    // 1. The lamp. While it stands where it is, and so does the rock, only what moves is drawn again.
    if (lamp) {
        const std::array<float, 4> from = frame.push.light_pos_radius;
        const std::array<float, 3> at{from[0], from[1], from[2]};
        const std::uint64_t around = surroundings(at, from[3]);
        const bool stands =
            !all_is_moving && origin == lamp_origin && from == lamp_seen_from && around == lamp_surroundings;
        lamp_origin = origin;
        lamp_seen_from = from;
        lamp_surroundings = around;
        const auto& seen_from = frame.push.camera_pos_mode;
        const auto looked_at = sides_in_view(frame.push.mvp, {seen_from[0], seen_from[1], seen_from[2]}, at, from[3]);
        const auto draw_cube = [&](const DepthCube& cube, bool still, bool moving, bool keep) {
            for (std::uint32_t side = 0; side < kLightSides; ++side) {
                if (moving && !looked_at[side]) continue; // Nobody sees what this side would show.
                begin(cube.sides[side], cube.framebuffers[side], {shadow_size, shadow_size}, keep);
                draw_side(at, from[3], side, {0, 0}, shadow_size, still, moving);
                end();
            }
        };
        if (stands && !lamp_still_drawn) {
            to_draw(lamp_still.image, kLightSides);
            draw_cube(lamp_still, true, false, false);
            to_read(lamp_still.image, kLightSides);
            lamp_still_drawn = true;
        }
        if (stands) {
            change(lamp_still.image, kLightSides, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            change(lamp_cube.image, kLightSides, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                   VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageCopy all{};
            all.srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0u, 0u, kLightSides};
            all.dstSubresource = all.srcSubresource;
            all.extent = {shadow_size, shadow_size, 1u};
            vkCmdCopyImage(cmd_buf, lamp_still.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, lamp_cube.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &all);
            change(lamp_still.image, kLightSides, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            change(lamp_cube.image, kLightSides, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                   kDepthStages, kDepthAccess, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
            draw_cube(lamp_cube, false, true, true);
        } else {
            lamp_still_drawn = false;
            to_draw(lamp_cube.image, kLightSides);
            draw_cube(lamp_cube, true, true, false);
        }
        to_read(lamp_cube.image, kLightSides);
    }

    // 2. The lights of the world
    const std::size_t count =
        lights ? std::min(static_cast<std::size_t>(std::max(std::lround(frame.lights.meta[0]), 0L)), kMaxSceneLights)
               : 0u;
    std::vector<LightAsks> asks(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& p = frame.lights.pos_rad[i];
        auto& a = asks[i];
        a.id = frame.light_ids[i] != 0u ? frame.light_ids[i] : i + 1u;
        a.at_m = {p[0], p[1], p[2]};
        a.reach_m = std::max(p[3], 0.2f);
        a.surroundings = surroundings(a.at_m, a.reach_m);
        a.in_view = ball_in_view(frame.push.mvp, a.at_m, a.reach_m);
    }
    const auto& eye = frame.push.camera_pos_mode;
    const auto again = light_slots.ask(asks, origin, {eye[0], eye[1], eye[2]},
                                       all_is_moving ? 0u : frame.lights_drawn_anew_each_picture);
    if (!again.empty()) {
        const std::uint32_t px = light_side_px;
        to_draw(light_shadows.image, 1u);
        begin(light_shadows.view, light_shadows_framebuffer, {px * kLightSidesAcross, px * kLightSidesDown}, true);
        for (const std::size_t n : again) {
            const auto slot = static_cast<std::uint32_t>(n);
            const auto& l = light_slots.slot(n);
            const VkOffset2D field{static_cast<std::int32_t>(slot % kLightFieldsAcross * 3u * px),
                                   static_cast<std::int32_t>(slot / kLightFieldsAcross * 2u * px)};
            VkClearAttachment nothing{};
            nothing.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            nothing.clearValue.depthStencil = {1.0f, 0u};
            const VkClearRect all{{field, {3u * px, 2u * px}}, 0u, 1u};
            vkCmdClearAttachments(cmd_buf, 1u, &nothing, 1u, &all);
            for (std::uint32_t side = 0; side < kLightSides; ++side) {
                const VkOffset2D corner{field.x + static_cast<std::int32_t>(side % 3u * px),
                                        field.y + static_cast<std::int32_t>(side / 3u * px)};
                draw_side(l.from_m, l.reach_m, side, corner, px, true, false);
            }
        }
        end();
        to_read(light_shadows.image, 1u);
    }
    std::size_t n = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t slot = light_slots.slot_of(i);
        if (!asks[i].in_view || slot == kMaxSceneLights || !light_slots.slot(slot).drawn) continue;
        ubo.pos_rad[n] = {asks[i].at_m[0], asks[i].at_m[1], asks[i].at_m[2], asks[i].reach_m};
        ubo.col_int[n] = frame.lights.col_int[i];
        ubo.col_int[n][3] *= light_slots.slot(slot).share;
        const auto from = light_slots.from_now(slot, origin);
        ubo.drawn_from[n] = {from[0], from[1], from[2], static_cast<float>(slot)};
        ++n;
    }
    ubo.meta[0] = static_cast<float>(n);
    telem.last_lights_in_picture = static_cast<std::uint32_t>(n);
    telem.last_lights_waiting = static_cast<std::uint32_t>(light_slots.waiting());
    telem.last_lights_drawn_anew = static_cast<std::uint32_t>(again.size());
}

} // namespace islwe::render
