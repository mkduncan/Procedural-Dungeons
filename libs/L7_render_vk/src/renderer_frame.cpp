#include "renderer_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <vector>

namespace islwe::render {

// Right-handed Vulkan [0, 1] Y-flipped Perspective Matrix (§14.1)
std::array<float, 16> make_vulkan_perspective(float fov_y_rad, float aspect, float zn, float zf) noexcept {
    const float f = 1.0f / std::tan(fov_y_rad * 0.5f);
    const float a = std::max(aspect, 0.01f);
    std::array<float, 16> m{};
    m[0] = f / a;
    m[5] = -f;
    m[10] = zf / (zn - zf);
    m[11] = -1.0f;
    m[14] = (zn * zf) / (zn - zf);
    return m;
}

std::array<float, 16> mul_mat4(const std::array<float, 16>& a, const std::array<float, 16>& b) noexcept {
    std::array<float, 16> r{};
    for (std::size_t c = 0; c < 4u; ++c) {
        for (std::size_t row = 0; row < 4u; ++row) {
            r[c * 4u + row] = a[0u * 4u + row] * b[c * 4u + 0u] + a[1u * 4u + row] * b[c * 4u + 1u] +
                              a[2u * 4u + row] * b[c * 4u + 2u] + a[3u * 4u + row] * b[c * 4u + 3u];
        }
    }
    return r;
}

// Exact Vulkan Cube Map Face Selection (Table 20) VP matrices centered at light (lx, ly, lz)
std::array<float, 16> make_cubemap_face_vp(int face_index, float lx, float ly, float lz, float zn, float zf) noexcept {
    // Basis mapping world delta (dx, dy, dz) -> (x_clip, y_clip, w_clip):
    // Face 0 (+X): (-dz, -dy, +dx) | Face 1 (-X): (+dz, -dy, -dx)
    // Face 2 (+Y): (+dx, +dz, +dy) | Face 3 (-Y): (+dx, -dz, -dy)
    // Face 4 (+Z): (+dx, -dy, +dz) | Face 5 (-Z): (-dx, -dy, -dz)
    float rx = 0, ry = 0, rz = 0; // row 0 (x_clip)
    float ux = 0, uy = 0, uz = 0; // row 1 (y_clip)
    float wx = 0, wy = 0, wz = 0; // row 3 (w_clip)
    switch (face_index) {
    case 0:
        rz = -1;
        uy = -1;
        wx = 1;
        break; // +X
    case 1:
        rz = 1;
        uy = -1;
        wx = -1;
        break; // -X
    case 2:
        rx = 1;
        uz = 1;
        wy = 1;
        break; // +Y
    case 3:
        rx = 1;
        uz = -1;
        wy = -1;
        break; // -Y
    case 4:
        rx = 1;
        uy = -1;
        wz = 1;
        break; // +Z
    default:
        rx = -1;
        uy = -1;
        wz = -1;
        break; // -Z
    }
    const float kA = zf / std::max(zf - zn, 1e-4f);
    const float kB = -(zn * zf) / std::max(zf - zn, 1e-4f);

    const float tx = -(rx * lx + ry * ly + rz * lz);
    const float ty = -(ux * lx + uy * ly + uz * lz);
    const float tw = -(wx * lx + wy * ly + wz * lz);

    // Column-major 4x4: clip = M * [x, y, z, 1]^T
    std::array<float, 16> m{};
    m[0] = rx;
    m[4] = ry;
    m[8] = rz;
    m[12] = tx;
    m[1] = ux;
    m[5] = uy;
    m[9] = uz;
    m[13] = ty;
    m[2] = kA * wx;
    m[6] = kA * wy;
    m[10] = kA * wz;
    m[14] = kA * tw + kB;
    m[3] = wx;
    m[7] = wy;
    m[11] = wz;
    m[15] = tw;
    return m;
}

// find_memory_type_host, validate_resize_extent, and validate_screenshot_readback are inline in renderer.hpp
// so zero-Vulkan headless test targets can exercise them directly without linking islwe_render_vk.

Status VulkanRenderer::upload_pbr_textures(std::uint32_t width, std::uint32_t height,
                                           const std::uint8_t* albedo_ao_rgba8,
                                           const std::uint8_t* normal_rough_metal_rgba8) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    if (!albedo_ao_rgba8 || !normal_rough_metal_rgba8 || width == 0 || height == 0) {
        return Status{StatusCode::InvalidArgument, "invalid PBR texture arguments"};
    }
    const std::size_t bytes = static_cast<std::size_t>(width) * height * 4u;
    vkDeviceWaitIdle(impl_->device);
    if (!impl_->upload_texture_2d(impl_->albedo_ao_tex, width, height, VK_FORMAT_R8G8B8A8_UNORM, albedo_ao_rgba8,
                                  bytes) ||
        !impl_->upload_texture_2d(impl_->normal_rm_tex, width, height, VK_FORMAT_R8G8B8A8_UNORM,
                                  normal_rough_metal_rgba8, bytes)) {
        return Status{StatusCode::BackendFailure, "PBR texture upload failed"};
    }
    impl_->update_main_descriptors();
    return kStatusOk;
}

Status VulkanRenderer::upload_glyph_atlas(const text::GlyphAtlas512& atlas) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    if (atlas.dirty_generation() == impl_->uploaded_atlas_gen) return kStatusOk;
    vkDeviceWaitIdle(impl_->device);
    if (!impl_->upload_texture_2d(impl_->glyph_atlas_tex, text::GlyphAtlas512::kAtlasSize,
                                  text::GlyphAtlas512::kAtlasSize, VK_FORMAT_R8_UNORM, atlas.r8_pixels().data(),
                                  atlas.r8_pixels().size())) {
        return Status{StatusCode::BackendFailure, "glyph atlas upload failed"};
    }
    impl_->uploaded_atlas_gen = atlas.dirty_generation();
    impl_->update_hud_descriptors();
    return kStatusOk;
}

Status VulkanRenderer::render_frame(const RenderFrameDesc& frame) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    auto& s = *impl_;
    if (s.target_views.empty() || s.target_images.empty()) {
        return Status{StatusCode::Unavailable, "no active render targets"};
    }

    auto apply_timestamps = [&](const std::uint64_t ts[5], bool used_scaled) {
        const double scale_us = static_cast<double>(s.timestamp_period_ns) * 1e-3;
        if (ts[1] >= ts[0]) s.telem.last_gpu_shadow_us = static_cast<double>(ts[1] - ts[0]) * scale_us;
        if (ts[2] >= ts[1]) s.telem.last_gpu_main_us = static_cast<double>(ts[2] - ts[1]) * scale_us;
        if (used_scaled && ts[3] >= ts[2]) {
            s.telem.last_gpu_upscale_us = static_cast<double>(ts[3] - ts[2]) * scale_us;
        } else {
            s.telem.last_gpu_upscale_us = 0.0;
        }
        if (ts[4] >= ts[3]) s.telem.last_gpu_hud_us = static_cast<double>(ts[4] - ts[3]) * scale_us;
        if (ts[4] >= ts[0]) s.telem.last_gpu_frame_us = static_cast<double>(ts[4] - ts[0]) * scale_us;
    };

    std::uint64_t wait_display_us = 0u;
    std::uint64_t record_us = 0u;
    std::uint64_t submit_us = 0u;
    {
        const std::uint64_t wt0 = platform::Platform::monotonic_time_us();
        s.wait_render_fence_if_in_flight();
        s.flush_retired_chunk_buffers();
        if (s.ts_query_pool && s.ts_written_prev_frame && !s.opts.offscreen) {
            std::uint64_t ts[5]{0, 0, 0, 0, 0};
            if (vkGetQueryPoolResults(s.device, s.ts_query_pool, 0u, 5u, sizeof(ts), ts, sizeof(std::uint64_t),
                                      VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
                apply_timestamps(ts, s.ts_prev_frame_used_scaled);
            }
        }
        const std::uint64_t wt1 = platform::Platform::monotonic_time_us();
        wait_display_us += (wt1 >= wt0) ? (wt1 - wt0) : 0u;
    }

    // Prepare optional in-frame screenshot staging buffer BEFORE vkAcquireNextImageKHR so any validation or
    // allocation failure never leaves s.sem_avail signaled without a matching wait, and RAII prevents leaks.
    const bool do_frame_capture = !frame.capture_screenshot_bmp_path.empty();
    struct CaptureStgGuard {
        VulkanRenderer::Impl& impl;
        VkBufferRes buf{};
        ~CaptureStgGuard() {
            if (buf.buffer != VK_NULL_HANDLE) impl.destroy_buffer(buf);
        }
        void release() {
            if (buf.buffer != VK_NULL_HANDLE) impl.destroy_buffer(buf);
        }
    } capture_guard{s};
    auto alloc_capture_stg = [&]() -> Status {
        capture_guard.release();
        const Status vs =
            validate_screenshot_readback(s.target_supports_transfer_src, static_cast<std::uint32_t>(s.color_format));
        if (!vs.ok()) return vs;
        const VkDeviceSize read_bytes = static_cast<VkDeviceSize>(s.extent.width) * s.extent.height * 4u;
        if (!s.create_buffer(read_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             capture_guard.buf, true)) {
            return Status{StatusCode::BackendFailure, "in-frame screenshot staging buffer failed"};
        }
        return kStatusOk;
    };
    if (do_frame_capture) {
        const Status cs = alloc_capture_stg();
        if (!cs.ok()) return cs;
    }

    std::uint32_t img_idx = 0;
    if (!s.opts.offscreen) {
        const std::uint64_t acq_t0 = platform::Platform::monotonic_time_us();
        VkResult ar = vkAcquireNextImageKHR(s.device, s.swapchain, UINT64_MAX, s.sem_avail, VK_NULL_HANDLE, &img_idx);
        if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
            const VkExtent2D prev_ext = s.extent;
            const Status rs = resize(s.extent.width, s.extent.height);
            if (rs.code == StatusCode::Unavailable) return kStatusOk; // Minimized window: skip frame safely
            if (!rs.ok()) return rs;
            if (do_frame_capture && (s.extent.width != prev_ext.width || s.extent.height != prev_ext.height)) {
                const Status cs = alloc_capture_stg();
                if (!cs.ok()) return cs;
            }
            ar = vkAcquireNextImageKHR(s.device, s.swapchain, UINT64_MAX, s.sem_avail, VK_NULL_HANDLE, &img_idx);
        }
        const std::uint64_t acq_t1 = platform::Platform::monotonic_time_us();
        wait_display_us += (acq_t1 >= acq_t0) ? (acq_t1 - acq_t0) : 0u;
        if (ar != VK_SUCCESS && ar != VK_SUBOPTIMAL_KHR) {
            return Status{StatusCode::BackendFailure, "vkAcquireNextImageKHR failed"};
        }
    }
    VkBufferRes& capture_stg = capture_guard.buf;
    // Do NOT reset render_fence before fallible buffer grows / command recording (D5).
    // Reset occurs immediately before vkQueueSubmit/2 once all fallible preparation succeeds.
    s.last_image_index = img_idx;
    const std::uint64_t rec_t0 = platform::Platform::monotonic_time_us();

    // Upload SceneLights UBO (enforce bit0=is_srgb, bit1=shadows_on, optional bit2+bits3..9=flicker cap permille)
    const bool do_shadow_pass = frame.render_shadows && (s.shadow_size > 1u);
    SceneLightsUbo ubo = frame.lights;
    int flags = (s.telem.is_srgb ? 1 : 0) | (do_shadow_pass ? 2 : 0);
    if (frame.max_flicker_frac >= 0.0f) {
        const int permille = std::clamp(static_cast<int>(std::lround(frame.max_flicker_frac * 1000.0f)), 0, 127);
        flags |= 4 | (permille << 3);
    }
    ubo.meta[3] = static_cast<float>(flags);
    std::memcpy(s.lights_ubo.mapped, &ubo, sizeof(SceneLightsUbo));

    // Resolve per-chunk static GPU draws and pack their tiny 12-byte origin-chunk offsets into instance_offset_vbo.
    struct ResolvedChunkDraw {
        VkBuffer vbo{VK_NULL_HANDLE};
        VkBuffer ibo{VK_NULL_HANDLE};
        std::uint32_t index_count{0};
        std::uint32_t instance_slot{0};
    };
    std::vector<std::array<float, 3>> instance_offsets;
    instance_offsets.reserve(1u + frame.static_chunk_draws.size() + frame.static_shadow_chunk_draws.size());
    instance_offsets.push_back({0.0f, 0.0f, 0.0f}); // Slot 0: dynamic world_vertices (already in origin-chunk space)

    std::vector<ResolvedChunkDraw> resolved_shadow_chunks;
    if (do_shadow_pass && !frame.static_shadow_chunk_draws.empty()) {
        resolved_shadow_chunks.reserve(frame.static_shadow_chunk_draws.size());
        for (const auto& d : frame.static_shadow_chunk_draws) {
            const auto it = s.chunk_meshes.find(d.key);
            if (it == s.chunk_meshes.end() || it->second.index_count == 0u) continue;
            const auto slot = static_cast<std::uint32_t>(instance_offsets.size());
            instance_offsets.push_back(d.offset_m);
            resolved_shadow_chunks.push_back(
                {it->second.vbo.buffer, it->second.ibo.buffer, it->second.index_count, slot});
        }
    }
    std::vector<ResolvedChunkDraw> resolved_main_chunks;
    if (!frame.static_chunk_draws.empty()) {
        resolved_main_chunks.reserve(frame.static_chunk_draws.size());
        for (const auto& d : frame.static_chunk_draws) {
            const auto it = s.chunk_meshes.find(d.key);
            if (it == s.chunk_meshes.end() || it->second.index_count == 0u) continue;
            const auto slot = static_cast<std::uint32_t>(instance_offsets.size());
            instance_offsets.push_back(d.offset_m);
            resolved_main_chunks.push_back(
                {it->second.vbo.buffer, it->second.ibo.buffer, it->second.index_count, slot});
        }
    }

    const VkDeviceSize inst_bytes = static_cast<VkDeviceSize>(instance_offsets.size()) * sizeof(std::array<float, 3>);
    if (inst_bytes > s.instance_offset_vbo.capacity) {
        if (!s.create_buffer(std::max<VkDeviceSize>(inst_bytes * 2u, 4096u), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             s.instance_offset_vbo, true)) {
            return Status{StatusCode::BackendFailure, "instance offset VBO grow failed"};
        }
    }
    std::memcpy(s.instance_offset_vbo.mapped, instance_offsets.data(), static_cast<std::size_t>(inst_bytes));

    // Grow & upload dynamic vertex/index buffers
    const VkDeviceSize vbo_bytes =
        static_cast<VkDeviceSize>(frame.world_vertices.size()) * sizeof(GpuPresentationVertex);
    const VkDeviceSize ibo_bytes = static_cast<VkDeviceSize>(frame.world_indices.size()) * sizeof(std::uint32_t);
    const VkDeviceSize hud_bytes = static_cast<VkDeviceSize>(frame.hud_vertices.size()) * sizeof(HudVertex);

    if (vbo_bytes > s.world_vbo.capacity) {
        if (!s.create_buffer(std::max<VkDeviceSize>(vbo_bytes * 2u, 65536u), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, s.world_vbo,
                             true)) {
            return Status{StatusCode::BackendFailure, "world VBO grow failed"};
        }
    }
    if (ibo_bytes > s.world_ibo.capacity) {
        if (!s.create_buffer(std::max<VkDeviceSize>(ibo_bytes * 2u, 65536u), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, s.world_ibo,
                             true)) {
            return Status{StatusCode::BackendFailure, "world IBO grow failed"};
        }
    }
    if (hud_bytes > s.hud_vbo.capacity) {
        if (!s.create_buffer(std::max<VkDeviceSize>(hud_bytes * 2u, 32768u), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, s.hud_vbo,
                             true)) {
            return Status{StatusCode::BackendFailure, "hud VBO grow failed"};
        }
    }

    if (vbo_bytes > 0)
        std::memcpy(s.world_vbo.mapped, frame.world_vertices.data(), static_cast<std::size_t>(vbo_bytes));
    if (ibo_bytes > 0) std::memcpy(s.world_ibo.mapped, frame.world_indices.data(), static_cast<std::size_t>(ibo_bytes));
    if (hud_bytes > 0) {
        if (s.telem.is_srgb) {
            // Decode sRGB HUD colors to linear so hardware SRGB targets match intended sRGB UI values (N5).
            auto srgb_to_lin = [](float c) noexcept -> float {
                const float x = std::clamp(c, 0.0f, 1.0f);
                return (x <= 0.04045f) ? (x / 12.92f) : std::pow((x + 0.055f) / 1.055f, 2.4f);
            };
            auto* dst = static_cast<HudVertex*>(s.hud_vbo.mapped);
            for (std::size_t i = 0; i < frame.hud_vertices.size(); ++i) {
                HudVertex v = frame.hud_vertices[i];
                v.r = srgb_to_lin(v.r);
                v.g = srgb_to_lin(v.g);
                v.b = srgb_to_lin(v.b);
                dst[i] = v;
            }
        } else {
            std::memcpy(s.hud_vbo.mapped, frame.hud_vertices.data(), static_cast<std::size_t>(hud_bytes));
        }
    }

    // Screenshot staging buffer is already prepared before vkAcquireNextImageKHR (capture_guard).

    vkResetCommandBuffer(s.cmd_buf, 0);
    auto cbi = vk_init<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    vkBeginCommandBuffer(s.cmd_buf, &cbi);
    if (s.ts_query_pool) {
        vkCmdResetQueryPool(s.cmd_buf, s.ts_query_pool, 0u, 5u);
        vkCmdWriteTimestamp(s.cmd_buf, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, s.ts_query_pool, 0u);
    }

    // 1. 6-Face Omnidirectional Lantern Depth Cubemap Pass (§14.1, §14.4)
    // Completely skipped when !render_shadows or shadow_size <= 1 (cubemap stays pre-cleared to 1.0f, AP7-A1).
    const float max_sh_r = std::max(frame.push.light_pos_radius[3] * 2.0f, 10.0f);
    const std::uint32_t sh_count =
        (frame.shadow_index_count > 0u && frame.shadow_index_count <= frame.world_indices.size())
            ? frame.shadow_index_count
            : static_cast<std::uint32_t>(frame.world_indices.size());
    const VkViewport sh_vp{0.0f, 0.0f, static_cast<float>(s.shadow_size), static_cast<float>(s.shadow_size),
                           0.0f, 1.0f};
    const VkRect2D sh_sc{{0, 0}, {s.shadow_size, s.shadow_size}};

    auto draw_shadow_face = [&](int f) {
        const bool have_dyn = (sh_count > 0u && s.world_vbo.buffer && s.world_ibo.buffer);
        if (!have_dyn && resolved_shadow_chunks.empty()) return;
        vkCmdBindPipeline(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.shadow_pipeline);
        vkCmdSetViewport(s.cmd_buf, 0, 1, &sh_vp);
        vkCmdSetScissor(s.cmd_buf, 0, 1, &sh_sc);
        ShadowPushConstants spc{};
        spc.face_vp = make_cubemap_face_vp(f, frame.push.light_pos_radius[0], frame.push.light_pos_radius[1],
                                           frame.push.light_pos_radius[2], 0.10f, max_sh_r);
        spc.light_pos_maxr = {frame.push.light_pos_radius[0], frame.push.light_pos_radius[1],
                              frame.push.light_pos_radius[2], max_sh_r};
        vkCmdPushConstants(s.cmd_buf, s.shadow_pipe_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(ShadowPushConstants), &spc);
        const VkDeviceSize off = 0;
        vkCmdBindVertexBuffers(s.cmd_buf, 1u, 1u, &s.instance_offset_vbo.buffer, &off);
        if (have_dyn) {
            vkCmdBindVertexBuffers(s.cmd_buf, 0u, 1u, &s.world_vbo.buffer, &off);
            vkCmdBindIndexBuffer(s.cmd_buf, s.world_ibo.buffer, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(s.cmd_buf, sh_count, 1u, 0u, 0, 0u);
        }
        for (const auto& rc : resolved_shadow_chunks) {
            vkCmdBindVertexBuffers(s.cmd_buf, 0u, 1u, &rc.vbo, &off);
            vkCmdBindIndexBuffer(s.cmd_buf, rc.ibo, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(s.cmd_buf, rc.index_count, 1u, 0u, 0, rc.instance_slot);
        }
    };

    if (do_shadow_pass) {
        if (s.use_vk13_dynamic) {
            s.transition_image_sync2(
                s.cmd_buf, s.shadow_cube_image, VK_IMAGE_ASPECT_DEPTH_BIT, 6u, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

            for (int f = 0; f < 6; ++f) {
                auto d_att = vk_init<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
                d_att.imageView = s.shadow_face_views[static_cast<std::size_t>(f)];
                d_att.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
                d_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                d_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                d_att.clearValue.depthStencil = {1.0f, 0u};

                auto ri = vk_init<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
                ri.renderArea = sh_sc;
                ri.layerCount = 1u;
                ri.pDepthAttachment = &d_att;
                s.pfn_begin_rendering(s.cmd_buf, &ri);
                draw_shadow_face(f);
                s.pfn_end_rendering(s.cmd_buf);
            }

            s.transition_image_sync2(
                s.cmd_buf, s.shadow_cube_image, VK_IMAGE_ASPECT_DEPTH_BIT, 6u,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        } else {
            for (int f = 0; f < 6; ++f) {
                VkClearValue sh_clear{};
                sh_clear.depthStencil = {1.0f, 0u};
                auto srp = vk_init<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
                srp.renderPass = s.shadow_render_pass;
                srp.framebuffer = s.shadow_framebuffers[static_cast<std::size_t>(f)];
                srp.renderArea = sh_sc;
                srp.clearValueCount = 1u;
                srp.pClearValues = &sh_clear;
                vkCmdBeginRenderPass(s.cmd_buf, &srp, VK_SUBPASS_CONTENTS_INLINE);
                draw_shadow_face(f);
                vkCmdEndRenderPass(s.cmd_buf);
            }
        }
    }
    if (s.ts_query_pool) {
        vkCmdWriteTimestamp(s.cmd_buf, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.ts_query_pool, 1u);
    }

    // 2. Main 3D Cook-Torrance GGX PBR (scene_extent) + optional blit + full-size 2D HUD Pass (extent)
    const bool use_scaled = (s.scene_color.image != VK_NULL_HANDLE);
    const bool use_shader_upscale = use_scaled && (s.telem.upscale_filter == RenderUpscaleFilter::SharpenedBicubic) &&
                                    (s.upscale_pipeline != VK_NULL_HANDLE);
    const VkViewport scene_vp{
        0.0f, 0.0f, static_cast<float>(s.scene_extent.width), static_cast<float>(s.scene_extent.height), 0.0f, 1.0f};
    const VkRect2D scene_sc{{0, 0}, s.scene_extent};
    const VkViewport hud_vp{0.0f, 0.0f, static_cast<float>(s.extent.width), static_cast<float>(s.extent.height),
                            0.0f, 1.0f};
    const VkRect2D hud_sc{{0, 0}, s.extent};
    const VkFilter blit_filter = s.color_supports_linear_blit ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;

    auto draw_scene = [&]() {
        const bool have_dyn = (!frame.world_indices.empty() && s.world_vbo.buffer && s.world_ibo.buffer);
        if (!have_dyn && resolved_main_chunks.empty()) return;
        const VkDeviceSize off = 0;
        auto emit_scene_draws = [&]() {
            if (have_dyn) {
                vkCmdBindVertexBuffers(s.cmd_buf, 0u, 1u, &s.world_vbo.buffer, &off);
                vkCmdBindIndexBuffer(s.cmd_buf, s.world_ibo.buffer, 0, VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(s.cmd_buf, static_cast<std::uint32_t>(frame.world_indices.size()), 1u, 0u, 0, 0u);
            }
            for (const auto& rc : resolved_main_chunks) {
                vkCmdBindVertexBuffers(s.cmd_buf, 0u, 1u, &rc.vbo, &off);
                vkCmdBindIndexBuffer(s.cmd_buf, rc.ibo, 0, VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(s.cmd_buf, rc.index_count, 1u, 0u, 0, rc.instance_slot);
            }
        };

        vkCmdSetViewport(s.cmd_buf, 0, 1, &scene_vp);
        vkCmdSetScissor(s.cmd_buf, 0, 1, &scene_sc);
        vkCmdBindVertexBuffers(s.cmd_buf, 1u, 1u, &s.instance_offset_vbo.buffer, &off);

        // 2a. Vertex-only Depth Pre-Pass: primes Hi-Z so occluded cavern chunks & backfaces execute zero fragment
        // ops. Push constants after binding each pipeline so drivers (including Mesa Lavapipe) always refresh
        // stage-specific push constant blocks when switching from a vertex-only to a vertex+fragment pipeline.
        vkCmdBindPipeline(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.depth_prepass_pipeline);
        vkCmdPushConstants(s.cmd_buf, s.main_pipe_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(PushConstants), &frame.push);
        emit_scene_draws();

        // 2b. Full Cook-Torrance GGX Shading Pass at 1.0x fragment overdraw (depthCompareOp = LESS_OR_EQUAL).
        vkCmdBindPipeline(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.main_pipeline);
        vkCmdBindDescriptorSets(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.main_pipe_layout, 0, 1, &s.main_ds, 0,
                                nullptr);
        vkCmdPushConstants(s.cmd_buf, s.main_pipe_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(PushConstants), &frame.push);
        emit_scene_draws();
    };

    auto draw_hud = [&]() {
        if (frame.hud_vertices.empty() || !s.hud_vbo.buffer) return;
        vkCmdBindPipeline(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.hud_pipeline);
        vkCmdSetViewport(s.cmd_buf, 0, 1, &hud_vp);
        vkCmdSetScissor(s.cmd_buf, 0, 1, &hud_sc);
        vkCmdBindDescriptorSets(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.hud_pipe_layout, 0, 1, &s.hud_ds, 0,
                                nullptr);
        const VkDeviceSize off = 0;
        vkCmdBindVertexBuffers(s.cmd_buf, 0, 1u, &s.hud_vbo.buffer, &off);
        vkCmdDraw(s.cmd_buf, static_cast<std::uint32_t>(frame.hud_vertices.size()), 1, 0, 0);
    };

    auto draw_upscale = [&]() {
        vkCmdBindPipeline(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.upscale_pipeline);
        vkCmdSetViewport(s.cmd_buf, 0, 1, &hud_vp);
        vkCmdSetScissor(s.cmd_buf, 0, 1, &hud_sc);
        vkCmdBindDescriptorSets(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.upscale_pipe_layout, 0, 1, &s.upscale_ds,
                                0, nullptr);
        const float convert_srgb_to_lin = (s.scene_color_sample_view != VK_NULL_HANDLE) ? 1.0f : 0.0f;
        vkCmdPushConstants(s.cmd_buf, s.upscale_pipe_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0u, sizeof(float),
                           &convert_srgb_to_lin);
        vkCmdDraw(s.cmd_buf, 3u, 1u, 0u, 0u);
    };

    auto emit_scene_blit = [&]() {
        s.transition_image_sync2(s.cmd_buf, s.scene_color.image, VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                 VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        s.transition_image_sync2(s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                 VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                 VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageBlit blt{};
        blt.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 0u, 1u};
        blt.srcOffsets[0] = {0, 0, 0};
        blt.srcOffsets[1] = {static_cast<std::int32_t>(s.scene_extent.width),
                             static_cast<std::int32_t>(s.scene_extent.height), 1};
        blt.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 0u, 1u};
        blt.dstOffsets[0] = {0, 0, 0};
        blt.dstOffsets[1] = {static_cast<std::int32_t>(s.extent.width), static_cast<std::int32_t>(s.extent.height), 1};
        vkCmdBlitImage(s.cmd_buf, s.scene_color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.target_images[img_idx],
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &blt, blit_filter);
        s.transition_image_sync2(s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    };

    if (s.use_vk13_dynamic) {
        const VkImage scene_img = use_scaled ? s.scene_color.image : s.target_images[img_idx];
        const VkImageView scene_view = use_scaled ? s.scene_color.view : s.target_views[img_idx];
        s.transition_image_sync2(
            s.cmd_buf, scene_img, VK_IMAGE_ASPECT_COLOR_BIT, 1u,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
                (use_scaled ? (VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT)
                            : VK_PIPELINE_STAGE_2_NONE),
            VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        s.transition_image_sync2(
            s.cmd_buf, s.main_depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, 1u,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_NONE,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

        auto c_att = vk_init<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
        c_att.imageView = scene_view;
        c_att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        c_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        c_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        c_att.clearValue.color = {{0.0015f, 0.0022f, 0.0045f, 1.0f}};

        auto d_att = vk_init<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
        d_att.imageView = s.main_depth.view;
        d_att.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        d_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        d_att.storeOp = s.opts.readable_depth ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        d_att.clearValue.depthStencil = {1.0f, 0u};

        auto ri = vk_init<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
        ri.renderArea = scene_sc;
        ri.layerCount = 1u;
        ri.colorAttachmentCount = 1u;
        ri.pColorAttachments = &c_att;
        ri.pDepthAttachment = &d_att;
        s.pfn_begin_rendering(s.cmd_buf, &ri);
        draw_scene();
        s.pfn_end_rendering(s.cmd_buf);
        if (s.ts_query_pool) {
            vkCmdWriteTimestamp(s.cmd_buf, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.ts_query_pool, 2u);
        }

        if (use_shader_upscale) {
            s.transition_image_sync2(s.cmd_buf, s.scene_color.image, VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                     VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            s.transition_image_sync2(s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                     VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

            auto up_att = vk_init<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
            up_att.imageView = s.target_views[img_idx];
            up_att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            up_att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            up_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

            auto uri = vk_init<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
            uri.renderArea = hud_sc;
            uri.layerCount = 1u;
            uri.colorAttachmentCount = 1u;
            uri.pColorAttachments = &up_att;
            uri.pDepthAttachment = nullptr;
            s.pfn_begin_rendering(s.cmd_buf, &uri);
            draw_upscale();
            s.pfn_end_rendering(s.cmd_buf);

            s.transition_image_sync2(
                s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        } else if (use_scaled) {
            emit_scene_blit();
        } else {
            s.transition_image_sync2(
                s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        }
        if (s.ts_query_pool) {
            vkCmdWriteTimestamp(s.cmd_buf, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.ts_query_pool, 3u);
        }

        auto hud_att = vk_init<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
        hud_att.imageView = s.target_views[img_idx];
        hud_att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        hud_att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        hud_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

        auto hri = vk_init<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
        hri.renderArea = hud_sc;
        hri.layerCount = 1u;
        hri.colorAttachmentCount = 1u;
        hri.pColorAttachments = &hud_att;
        hri.pDepthAttachment = nullptr;
        s.pfn_begin_rendering(s.cmd_buf, &hri);
        draw_hud();
        s.pfn_end_rendering(s.cmd_buf);

        if (do_frame_capture) {
            s.transition_image_sync2(s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                     VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy reg{};
            reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            reg.imageExtent = {s.extent.width, s.extent.height, 1u};
            vkCmdCopyImageToBuffer(s.cmd_buf, s.target_images[img_idx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   capture_stg.buffer, 1u, &reg);
            if (!s.opts.offscreen) {
                s.transition_image_sync2(s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                                         VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, VK_ACCESS_2_NONE,
                                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            }
        } else {
            const VkImageLayout final_l =
                s.opts.offscreen ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            const VkPipelineStageFlags2 dst_st =
                s.opts.offscreen ? VK_PIPELINE_STAGE_2_TRANSFER_BIT : VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
            const VkAccessFlags2 dst_ac = s.opts.offscreen ? VK_ACCESS_2_TRANSFER_READ_BIT : VK_ACCESS_2_NONE;
            s.transition_image_sync2(s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, dst_st, dst_ac,
                                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, final_l);
        }
    } else {
        VkClearValue clears[2]{};
        clears[0].color = {{0.0015f, 0.0022f, 0.0045f, 1.0f}};
        clears[1].depthStencil = {1.0f, 0u};

        auto mrp = vk_init<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
        mrp.renderPass = s.main_render_pass;
        mrp.framebuffer = use_scaled ? s.scene_framebuffer : s.main_framebuffers[img_idx];
        mrp.renderArea = scene_sc;
        mrp.clearValueCount = 2u;
        mrp.pClearValues = clears;
        vkCmdBeginRenderPass(s.cmd_buf, &mrp, VK_SUBPASS_CONTENTS_INLINE);
        draw_scene();
        vkCmdEndRenderPass(s.cmd_buf);
        if (s.ts_query_pool) {
            vkCmdWriteTimestamp(s.cmd_buf, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.ts_query_pool, 2u);
        }
        if (use_shader_upscale) {
            s.transition_image_sync2(s.cmd_buf, s.scene_color.image, VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                     VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            auto urp = vk_init<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
            urp.renderPass = s.upscale_render_pass;
            urp.framebuffer = s.upscale_framebuffers[img_idx];
            urp.renderArea = hud_sc;
            vkCmdBeginRenderPass(s.cmd_buf, &urp, VK_SUBPASS_CONTENTS_INLINE);
            draw_upscale();
            vkCmdEndRenderPass(s.cmd_buf);
        } else if (use_scaled) {
            emit_scene_blit();
        }
        if (s.ts_query_pool) {
            vkCmdWriteTimestamp(s.cmd_buf, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.ts_query_pool, 3u);
        }
        auto hrp = vk_init<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
        hrp.renderPass = s.hud_render_pass;
        hrp.framebuffer = s.hud_framebuffers[img_idx];
        hrp.renderArea = hud_sc;
        vkCmdBeginRenderPass(s.cmd_buf, &hrp, VK_SUBPASS_CONTENTS_INLINE);
        draw_hud();
        vkCmdEndRenderPass(s.cmd_buf);
        if (do_frame_capture) {
            if (!s.opts.offscreen) {
                s.transition_image(s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                                   VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            }
            VkBufferImageCopy reg{};
            reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            reg.imageExtent = {s.extent.width, s.extent.height, 1u};
            vkCmdCopyImageToBuffer(s.cmd_buf, s.target_images[img_idx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   capture_stg.buffer, 1u, &reg);
            if (!s.opts.offscreen) {
                s.transition_image(s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            }
        }
    }
    if (s.ts_query_pool) {
        vkCmdWriteTimestamp(s.cmd_buf, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.ts_query_pool, 4u);
    }
    if (vkEndCommandBuffer(s.cmd_buf) != VK_SUCCESS) {
        return Status{StatusCode::BackendFailure, "vkEndCommandBuffer failed"};
    }
    {
        const std::uint64_t rec_t1 = platform::Platform::monotonic_time_us();
        record_us = (rec_t1 >= rec_t0) ? (rec_t1 - rec_t0) : 0u;
    }

    // Reset fence ONLY immediately before queue submission so any earlier error never deadlocks the next frame (D5)
    const std::uint64_t sub_t0 = platform::Platform::monotonic_time_us();
    if (vkResetFences(s.device, 1u, &s.render_fence) != VK_SUCCESS) {
        return Status{StatusCode::BackendFailure, "vkResetFences failed"};
    }

    const VkSemaphore render_done_sem =
        (!s.opts.offscreen && img_idx < s.sem_done_per_image.size()) ? s.sem_done_per_image[img_idx] : VK_NULL_HANDLE;
    if (!s.opts.offscreen && render_done_sem == VK_NULL_HANDLE) {
        return Status{StatusCode::BackendFailure, "missing per-image render-done semaphore"};
    }

    if (s.use_vk13_dynamic && s.pfn_queue_submit2) {
        auto cb_sub = vk_init<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
        cb_sub.commandBuffer = s.cmd_buf;
        auto wait_si = vk_init<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
        auto sig_si = vk_init<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
        auto si2 = vk_init<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
        if (!s.opts.offscreen) {
            wait_si.semaphore = s.sem_avail;
            wait_si.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT;
            sig_si.semaphore = render_done_sem;
            sig_si.stageMask = VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT;
            si2.waitSemaphoreInfoCount = 1u;
            si2.pWaitSemaphoreInfos = &wait_si;
            si2.signalSemaphoreInfoCount = 1u;
            si2.pSignalSemaphoreInfos = &sig_si;
        }
        si2.commandBufferInfoCount = 1u;
        si2.pCommandBufferInfos = &cb_sub;
        if (s.pfn_queue_submit2(s.queue, 1u, &si2, s.render_fence) != VK_SUCCESS) {
            return Status{StatusCode::BackendFailure, "vkQueueSubmit2 failed"};
        }
    } else {
        auto si = vk_init<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
        VkPipelineStageFlags wait_stage =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
        if (!s.opts.offscreen) {
            si.waitSemaphoreCount = 1u;
            si.pWaitSemaphores = &s.sem_avail;
            si.pWaitDstStageMask = &wait_stage;
            si.signalSemaphoreCount = 1u;
            si.pSignalSemaphores = &render_done_sem;
        }
        si.commandBufferCount = 1u;
        si.pCommandBuffers = &s.cmd_buf;
        if (vkQueueSubmit(s.queue, 1u, &si, s.render_fence) != VK_SUCCESS) {
            return Status{StatusCode::BackendFailure, "vkQueueSubmit failed"};
        }
    }
    {
        const std::uint64_t sub_t1 = platform::Platform::monotonic_time_us();
        submit_us = (sub_t1 >= sub_t0) ? (sub_t1 - sub_t0) : 0u;
    }
    s.render_fence_in_flight = true;

    Status capture_status = kStatusOk;
    if (do_frame_capture) {
        s.wait_render_fence_if_in_flight();
        s.flush_retired_chunk_buffers();
        capture_status = VulkanRenderer::Impl::write_rgba_or_bgra_bmp(
            frame.capture_screenshot_bmp_path, s.extent.width, s.extent.height,
            static_cast<const std::uint8_t*>(capture_stg.mapped), s.color_format);
        capture_guard.release();
    }

    const std::uint64_t pres_t0 = platform::Platform::monotonic_time_us();
    if (!s.opts.offscreen) {
        auto pi = vk_init<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
        pi.waitSemaphoreCount = 1u;
        pi.pWaitSemaphores = &render_done_sem;
        pi.swapchainCount = 1u;
        pi.pSwapchains = &s.swapchain;
        pi.pImageIndices = &img_idx;
        const VkResult pr = vkQueuePresentKHR(s.queue, &pi);
        if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR) {
            (void)resize(s.extent.width, s.extent.height);
        }
    } else {
        s.wait_render_fence_if_in_flight();
        s.flush_retired_chunk_buffers();
        if (s.ts_query_pool) {
            std::uint64_t ts[5]{0, 0, 0, 0, 0};
            if (vkGetQueryPoolResults(s.device, s.ts_query_pool, 0u, 5u, sizeof(ts), ts, sizeof(std::uint64_t),
                                      VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS) {
                apply_timestamps(ts, use_scaled);
            }
        }
    }
    {
        const std::uint64_t pres_t1 = platform::Platform::monotonic_time_us();
        wait_display_us += (pres_t1 >= pres_t0) ? (pres_t1 - pres_t0) : 0u;
    }
    if (s.ts_query_pool) {
        s.ts_written_prev_frame = true;
        s.ts_prev_frame_used_scaled = use_scaled;
    }

    s.telem.last_cpu_record_us = static_cast<double>(record_us);
    s.telem.last_cpu_submit_us = static_cast<double>(submit_us);
    s.telem.last_cpu_wait_display_us = static_cast<double>(wait_display_us);
    ++s.telem.frames_rendered;
    return capture_status;
}

Status VulkanRenderer::Impl::write_rgba_or_bgra_bmp(const std::filesystem::path& out_bmp_path, std::uint32_t w,
                                                    std::uint32_t h, const std::uint8_t* src, VkFormat fmt) {
    if (!src || w == 0u || h == 0u) {
        return Status{StatusCode::InvalidArgument, "invalid BMP pixel buffer"};
    }
    if (out_bmp_path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(out_bmp_path.parent_path(), ec);
    }

    const std::uint32_t row_stride = ((w * 3u) + 3u) & ~3u;
    const std::uint32_t pixel_bytes = row_stride * h;
    const std::uint32_t file_size = 54u + pixel_bytes;

    std::array<std::uint8_t, 54> hdr{};
    hdr[0] = 'B';
    hdr[1] = 'M';
    encode_u32_le(hdr.data() + 2, file_size);
    encode_u32_le(hdr.data() + 10, 54u);
    encode_u32_le(hdr.data() + 14, 40u);
    encode_i32_le(hdr.data() + 18, static_cast<std::int32_t>(w));
    encode_i32_le(hdr.data() + 22, static_cast<std::int32_t>(h)); // Positive = bottom-up 24-bit BMP
    encode_u16_le(hdr.data() + 26, 1u);
    encode_u16_le(hdr.data() + 28, 24u);
    encode_u32_le(hdr.data() + 34, pixel_bytes);

    std::vector<std::uint8_t> bmp_pixels(pixel_bytes, 0u);
    const bool is_bgra = (fmt == VK_FORMAT_B8G8R8A8_SRGB || fmt == VK_FORMAT_B8G8R8A8_UNORM);

    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint32_t dst_y = h - 1u - y; // Bottom-up BMP row order
        std::uint8_t* dst_row = bmp_pixels.data() + static_cast<std::size_t>(dst_y) * row_stride;
        const std::uint8_t* src_row = src + static_cast<std::size_t>(y) * w * 4u;
        for (std::uint32_t x = 0; x < w; ++x) {
            if (is_bgra) {
                dst_row[x * 3u + 0u] = src_row[x * 4u + 0u]; // B
                dst_row[x * 3u + 1u] = src_row[x * 4u + 1u]; // G
                dst_row[x * 3u + 2u] = src_row[x * 4u + 2u]; // R
            } else {
                dst_row[x * 3u + 0u] = src_row[x * 4u + 2u]; // B
                dst_row[x * 3u + 1u] = src_row[x * 4u + 1u]; // G
                dst_row[x * 3u + 2u] = src_row[x * 4u + 0u]; // R
            }
        }
    }

    std::ofstream ofs(out_bmp_path, std::ios::binary | std::ios::trunc);
    if (!ofs) return Status{StatusCode::BackendFailure, "failed to create bmp file"};
    ofs.write(reinterpret_cast<const char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
    ofs.write(reinterpret_cast<const char*>(bmp_pixels.data()), static_cast<std::streamsize>(bmp_pixels.size()));
    ofs.close();
    return ofs ? kStatusOk : Status{StatusCode::BackendFailure, "failed writing bmp"};
}

// 24-Bit .BMP Swapchain / Render-Target Readback (§14.1)
Status VulkanRenderer::capture_screenshot_bmp(const std::filesystem::path& out_bmp_path) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    auto& s = *impl_;
    const Status vs =
        validate_screenshot_readback(s.target_supports_transfer_src, static_cast<std::uint32_t>(s.color_format));
    if (!vs.ok()) return vs;
    if (s.last_image_index >= s.target_images.size()) {
        return Status{StatusCode::Unavailable, "no rendered target image available"};
    }
    vkDeviceWaitIdle(s.device);

    const std::uint32_t w = s.extent.width;
    const std::uint32_t h = s.extent.height;
    const VkDeviceSize read_bytes = static_cast<VkDeviceSize>(w) * h * 4u;

    VkBufferRes stg{};
    if (!s.create_buffer(read_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stg, true)) {
        return Status{StatusCode::BackendFailure, "screenshot staging buffer failed"};
    }

    VkImage src_img = s.target_images[s.last_image_index];
    VkCommandBuffer cb = s.begin_one_shot();
    if (!s.opts.offscreen) {
        s.transition_image(cb, src_img, VK_IMAGE_ASPECT_COLOR_BIT, 1u, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    }
    VkBufferImageCopy reg{};
    reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    reg.imageExtent = {w, h, 1u};
    vkCmdCopyImageToBuffer(cb, src_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stg.buffer, 1u, &reg);
    if (!s.opts.offscreen) {
        s.transition_image(cb, src_img, VK_IMAGE_ASPECT_COLOR_BIT, 1u, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    s.end_one_shot(cb);

    const Status wr = VulkanRenderer::Impl::write_rgba_or_bgra_bmp(
        out_bmp_path, w, h, static_cast<const std::uint8_t*>(stg.mapped), s.color_format);
    s.destroy_buffer(stg);
    return wr;
}

Status VulkanRenderer::read_picture(PictureReadback& out) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    auto& s = *impl_;
    if (!s.opts.offscreen || !s.opts.readable_depth || !s.use_vk13_dynamic || s.depth_format != VK_FORMAT_D32_SFLOAT) {
        return Status{StatusCode::Unsupported, "pictures can only be read back offscreen, with a depth of 32 bits"};
    }
    const Status vs =
        validate_screenshot_readback(s.target_supports_transfer_src, static_cast<std::uint32_t>(s.color_format));
    if (!vs.ok()) return vs;
    if (s.last_image_index >= s.target_images.size()) {
        return Status{StatusCode::Unavailable, "no rendered target image available"};
    }
    s.wait_render_fence_if_in_flight();

    const std::size_t color_pixels = static_cast<std::size_t>(s.extent.width) * s.extent.height;
    const std::size_t depth_pixels = static_cast<std::size_t>(s.scene_extent.width) * s.scene_extent.height;
    VkBufferRes stg{};
    if (!s.create_buffer(static_cast<VkDeviceSize>(color_pixels + depth_pixels) * 4u, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stg, true)) {
        return Status{StatusCode::BackendFailure, "picture staging buffer failed"};
    }
    VkCommandBuffer cb = s.begin_one_shot();
    VkBufferImageCopy colors{};
    colors.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    colors.imageExtent = {s.extent.width, s.extent.height, 1u};
    vkCmdCopyImageToBuffer(cb, s.target_images[s.last_image_index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stg.buffer,
                           1u, &colors);
    s.transition_image_sync2(cb, s.main_depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, 1u,
                             VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                             VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                             VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy depths{};
    depths.bufferOffset = static_cast<VkDeviceSize>(color_pixels) * 4u;
    depths.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
    depths.imageExtent = {s.scene_extent.width, s.scene_extent.height, 1u};
    vkCmdCopyImageToBuffer(cb, s.main_depth.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stg.buffer, 1u, &depths);
    s.transition_image_sync2(cb, s.main_depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, 1u, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                             VK_ACCESS_2_TRANSFER_READ_BIT,
                             VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                             VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    s.end_one_shot(cb);

    out.width = s.extent.width;
    out.height = s.extent.height;
    out.depth_width = s.scene_extent.width;
    out.depth_height = s.scene_extent.height;
    const auto* const bytes = static_cast<const std::uint8_t*>(stg.mapped);
    const bool red_first = s.color_format == VK_FORMAT_R8G8B8A8_SRGB || s.color_format == VK_FORMAT_R8G8B8A8_UNORM;
    out.rgb.resize(color_pixels * 3u);
    for (std::size_t i = 0; i < color_pixels; ++i) {
        out.rgb[i * 3u] = bytes[i * 4u + (red_first ? 0u : 2u)];
        out.rgb[i * 3u + 1u] = bytes[i * 4u + 1u];
        out.rgb[i * 3u + 2u] = bytes[i * 4u + (red_first ? 2u : 0u)];
    }
    out.depth.resize(depth_pixels);
    std::memcpy(out.depth.data(), bytes + color_pixels * 4u, depth_pixels * sizeof(float));
    s.destroy_buffer(stg);
    return kStatusOk;
}

} // namespace islwe::render
