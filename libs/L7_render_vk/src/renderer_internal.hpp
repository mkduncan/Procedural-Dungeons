#pragma once

#include "islwe/render/renderer.hpp"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace islwe::render {

template <typename T> inline T vk_init(VkStructureType st) noexcept {
    T v{};
    v.sType = st;
    return v;
}

// Zero-Dependency Vulkan Memory Selector (§14.1)
inline std::uint32_t find_memory_type(const VkPhysicalDeviceMemoryProperties& mp, std::uint32_t type_bits,
                                      VkMemoryPropertyFlags req) noexcept {
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
        if (((type_bits >> i) & 1u) != 0 && (mp.memoryTypes[i].propertyFlags & req) == req) {
            return i;
        }
    }
    return 0xFFFFFFFFu;
}

struct VkBufferRes {
    VkBuffer buffer{VK_NULL_HANDLE};
    VkDeviceMemory memory{VK_NULL_HANDLE};
    VkDeviceSize capacity{0};
    VkDeviceSize alloc_bytes{0};
    void* mapped{nullptr};
};

struct VkImageRes {
    VkImage image{VK_NULL_HANDLE};
    VkDeviceMemory memory{VK_NULL_HANDLE};
    VkImageView view{VK_NULL_HANDLE};
    std::uint32_t width{0};
    std::uint32_t height{0};
    VkDeviceSize alloc_bytes{0};
    VkFormat format{VK_FORMAT_UNDEFINED};
    VkImageLayout layout{VK_IMAGE_LAYOUT_UNDEFINED};
};

struct ChunkMeshGpu {
    VkBufferRes vbo{};
    VkBufferRes ibo{};
    std::uint32_t index_count{0};
    std::uint64_t generation{0};
};

struct VulkanRenderer::Impl {
    bool ok{false};
    bool use_vk13_dynamic{false};
    RendererInitOptions opts{};
    RendererTelemetry telem{};

    PFN_vkCmdBeginRendering pfn_begin_rendering{nullptr};
    PFN_vkCmdEndRendering pfn_end_rendering{nullptr};
    PFN_vkCmdPipelineBarrier2 pfn_pipeline_barrier2{nullptr};
    PFN_vkQueueSubmit2 pfn_queue_submit2{nullptr};
    PFN_vkGetPhysicalDeviceMemoryProperties2 pfn_get_mem_props2{nullptr};
    PFN_vkDestroyDebugUtilsMessengerEXT pfn_destroy_debug_messenger{nullptr};
    VkDebugUtilsMessengerEXT debug_messenger{VK_NULL_HANDLE};

    VkInstance instance{VK_NULL_HANDLE};
    VkSurfaceKHR surface{VK_NULL_HANDLE};
    VkPhysicalDevice phys_device{VK_NULL_HANDLE};
    VkPhysicalDeviceMemoryProperties mem_props{};
    VkDevice device{VK_NULL_HANDLE};
    std::uint32_t queue_family{0};
    VkQueue queue{VK_NULL_HANDLE};
    VkCommandPool cmd_pool{VK_NULL_HANDLE};
    VkCommandBuffer cmd_buf{VK_NULL_HANDLE};
    VkFence render_fence{VK_NULL_HANDLE};
    bool render_fence_in_flight{false};   // True ONLY after a successful vkQueueSubmit/2 until waited (D5)
    VkFence upload_fence{VK_NULL_HANDLE}; // Dedicated fence for one-shot transfers instead of vkQueueWaitIdle (D13)
    VkSemaphore sem_avail{VK_NULL_HANDLE};
    std::vector<VkSemaphore> sem_done_per_image; // One render-done semaphore per swapchain image (VUID 03868)
    VkQueryPool ts_query_pool{VK_NULL_HANDLE};
    float timestamp_period_ns{0.0f};
    bool ts_written_prev_frame{false};
    bool ts_prev_frame_used_scaled{false};

    // Swapchain or Offscreen render targets
    VkSwapchainKHR swapchain{VK_NULL_HANDLE};
    VkFormat color_format{VK_FORMAT_B8G8R8A8_SRGB};
    VkFormat depth_format{VK_FORMAT_D32_SFLOAT};
    VkFormat shadow_format{VK_FORMAT_D16_UNORM};
    VkExtent2D extent{1440, 900};
    VkExtent2D scene_extent{1440, 900};
    bool target_supports_transfer_src{true};
    bool target_supports_transfer_dst{false};
    bool color_supports_blit{false};
    bool color_supports_linear_blit{false};
    std::vector<VkImage> target_images;
    std::vector<VkImageView> target_views;
    std::vector<VkFramebuffer> main_framebuffers;
    std::vector<VkFramebuffer> upscale_framebuffers;
    std::vector<VkFramebuffer> hud_framebuffers;
    VkFramebuffer scene_framebuffer{VK_NULL_HANDLE};
    VkImageRes offscreen_color{};
    VkImageRes scene_color{};
    VkImageView scene_color_sample_view{VK_NULL_HANDLE};
    VkImageRes main_depth{};
    std::uint32_t last_image_index{0};

    // 6-Face Omnidirectional Lantern Depth Cubemap (§14.1)
    std::uint32_t shadow_size{512};
    VkImage shadow_cube_image{VK_NULL_HANDLE};
    VkDeviceMemory shadow_cube_mem{VK_NULL_HANDLE};
    VkDeviceSize shadow_cube_alloc_bytes{0};
    VkImageView shadow_cube_view{VK_NULL_HANDLE};
    std::array<VkImageView, 6> shadow_face_views{};
    std::array<VkFramebuffer, 6> shadow_framebuffers{};
    VkRenderPass shadow_render_pass{VK_NULL_HANDLE};
    VkPipelineLayout shadow_pipe_layout{VK_NULL_HANDLE};
    VkPipeline shadow_pipeline{VK_NULL_HANDLE};

    // Main Render Pass & Pipelines
    VkRenderPass main_render_pass{VK_NULL_HANDLE};
    VkRenderPass upscale_render_pass{VK_NULL_HANDLE};
    VkRenderPass hud_render_pass{VK_NULL_HANDLE};
    VkSampler linear_sampler{VK_NULL_HANDLE};
    VkSampler linear_clamp_sampler{VK_NULL_HANDLE};
    VkSampler nearest_sampler{VK_NULL_HANDLE};

    VkDescriptorPool desc_pool{VK_NULL_HANDLE};
    VkDescriptorSetLayout main_dsl{VK_NULL_HANDLE};
    VkDescriptorSet main_ds{VK_NULL_HANDLE};
    VkPipelineLayout main_pipe_layout{VK_NULL_HANDLE};
    VkPipeline depth_prepass_pipeline{VK_NULL_HANDLE};
    VkPipeline main_pipeline{VK_NULL_HANDLE};

    VkDescriptorSetLayout upscale_dsl{VK_NULL_HANDLE};
    VkDescriptorSet upscale_ds{VK_NULL_HANDLE};
    VkPipelineLayout upscale_pipe_layout{VK_NULL_HANDLE};
    VkPipeline upscale_pipeline{VK_NULL_HANDLE};

    VkDescriptorSetLayout hud_dsl{VK_NULL_HANDLE};
    VkDescriptorSet hud_ds{VK_NULL_HANDLE};
    VkPipelineLayout hud_pipe_layout{VK_NULL_HANDLE};
    VkPipeline hud_pipeline{VK_NULL_HANDLE};

    // GPU Resources
    VkBufferRes lights_ubo{};
    VkBufferRes world_vbo{};
    VkBufferRes world_ibo{};
    VkBufferRes instance_offset_vbo{};
    VkBufferRes hud_vbo{};
    std::map<RenderChunkMeshKey, ChunkMeshGpu> chunk_meshes;
    std::vector<VkBufferRes> retired_chunk_buffers;
    VkImageRes albedo_ao_tex{};
    VkImageRes normal_rm_tex{};
    VkImageRes glyph_atlas_tex{};
    std::uint64_t uploaded_atlas_gen{0};
    VkDeviceSize tracked_vram_bytes{0};
    VkDeviceSize swapchain_est_bytes{0};

    void sync_vram_telemetry() noexcept {
        telem.allocated_vram_bytes = static_cast<std::uint64_t>(tracked_vram_bytes + swapchain_est_bytes);
        telem.uploaded_chunk_meshes = static_cast<std::uint32_t>(chunk_meshes.size());
    }

    void destroy_buffer(VkBufferRes& b) {
        if (b.mapped && b.memory) {
            vkUnmapMemory(device, b.memory);
            b.mapped = nullptr;
        }
        if (b.buffer) {
            vkDestroyBuffer(device, b.buffer, nullptr);
            b.buffer = VK_NULL_HANDLE;
        }
        if (b.memory) {
            vkFreeMemory(device, b.memory, nullptr);
            b.memory = VK_NULL_HANDLE;
        }
        if (tracked_vram_bytes >= b.alloc_bytes) {
            tracked_vram_bytes -= b.alloc_bytes;
        } else {
            tracked_vram_bytes = 0;
        }
        b.alloc_bytes = 0;
        b.capacity = 0;
        sync_vram_telemetry();
    }

    void destroy_image(VkImageRes& img) {
        if (img.view) {
            vkDestroyImageView(device, img.view, nullptr);
            img.view = VK_NULL_HANDLE;
        }
        if (img.image) {
            vkDestroyImage(device, img.image, nullptr);
            img.image = VK_NULL_HANDLE;
        }
        if (img.memory) {
            vkFreeMemory(device, img.memory, nullptr);
            img.memory = VK_NULL_HANDLE;
        }
        if (tracked_vram_bytes >= img.alloc_bytes) {
            tracked_vram_bytes -= img.alloc_bytes;
        } else {
            tracked_vram_bytes = 0;
        }
        img.alloc_bytes = 0;
        img.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        sync_vram_telemetry();
    }

    void wait_render_fence_if_in_flight() {
        if (render_fence_in_flight && device != VK_NULL_HANDLE && render_fence != VK_NULL_HANDLE) {
            vkWaitForFences(device, 1u, &render_fence, VK_TRUE, UINT64_MAX);
            render_fence_in_flight = false;
        }
    }

    void flush_retired_chunk_buffers() {
        for (auto& b : retired_chunk_buffers) {
            destroy_buffer(b);
        }
        retired_chunk_buffers.clear();
    }

    bool create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBufferRes& out,
                       bool map_persist = false) {
        VkBufferRes tmp{};
        auto bi = vk_init<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        bi.size = std::max<VkDeviceSize>(size, 256u);
        bi.usage = usage;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(device, &bi, nullptr, &tmp.buffer) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        vkGetBufferMemoryRequirements(device, tmp.buffer, &mr);
        const std::uint32_t mt = find_memory_type(mem_props, mr.memoryTypeBits, props);
        if (mt == 0xFFFFFFFFu) {
            destroy_buffer(tmp);
            return false;
        }
        auto ai = vk_init<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = mt;
        if (vkAllocateMemory(device, &ai, nullptr, &tmp.memory) != VK_SUCCESS) {
            destroy_buffer(tmp);
            return false;
        }
        tmp.alloc_bytes = mr.size;
        tracked_vram_bytes += mr.size;
        if (vkBindBufferMemory(device, tmp.buffer, tmp.memory, 0) != VK_SUCCESS) {
            destroy_buffer(tmp);
            return false;
        }
        tmp.capacity = bi.size;
        if (map_persist) {
            if (vkMapMemory(device, tmp.memory, 0, bi.size, 0, &tmp.mapped) != VK_SUCCESS) {
                destroy_buffer(tmp);
                return false;
            }
        }
        destroy_buffer(out);
        out = tmp;
        sync_vram_telemetry();
        return true;
    }

    bool create_static_buffer(const void* data, VkDeviceSize byte_count, VkBufferUsageFlags usage, VkBufferRes& out) {
        if (!data || byte_count == 0u) return false;
        // Prefer direct DEVICE_LOCAL | HOST_VISIBLE | HOST_COHERENT on iGPU/ReBAR, else stage into DEVICE_LOCAL.
        constexpr VkMemoryPropertyFlags kDirectFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                                                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                       VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        if (create_buffer(byte_count, usage, kDirectFlags, out, true)) {
            std::memcpy(out.mapped, data, static_cast<std::size_t>(byte_count));
            vkUnmapMemory(device, out.memory);
            out.mapped = nullptr;
            return true;
        }
        VkBufferRes stg{};
        if (create_buffer(byte_count, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                          out, false) &&
            create_buffer(byte_count, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stg, true)) {
            std::memcpy(stg.mapped, data, static_cast<std::size_t>(byte_count));
            VkCommandBuffer cb = begin_one_shot();
            if (!cb) {
                destroy_buffer(stg);
                destroy_buffer(out);
                return false;
            }
            VkBufferCopy cp{0u, 0u, byte_count};
            vkCmdCopyBuffer(cb, stg.buffer, out.buffer, 1u, &cp);
            end_one_shot(cb);
            destroy_buffer(stg);
            return true;
        }
        destroy_buffer(stg);
        if (create_buffer(byte_count, usage, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                          out, true)) {
            std::memcpy(out.mapped, data, static_cast<std::size_t>(byte_count));
            vkUnmapMemory(device, out.memory);
            out.mapped = nullptr;
            return true;
        }
        return false;
    }

    [[nodiscard]] static VkFormat unorm_alias_format(VkFormat fmt) noexcept {
        if (fmt == VK_FORMAT_B8G8R8A8_SRGB) return VK_FORMAT_B8G8R8A8_UNORM;
        if (fmt == VK_FORMAT_R8G8B8A8_SRGB) return VK_FORMAT_R8G8B8A8_UNORM;
        return fmt;
    }

    bool create_image_2d(std::uint32_t w, std::uint32_t h, VkFormat fmt, VkImageUsageFlags usage,
                         VkImageAspectFlags aspect, VkImageRes& out, VkImageCreateFlags flags = 0u,
                         const void* pnext = nullptr) {
        destroy_image(out);
        auto ii = vk_init<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        ii.pNext = pnext;
        ii.flags = flags;
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = fmt;
        ii.extent = {w, h, 1u};
        ii.mipLevels = 1u;
        ii.arrayLayers = 1u;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = usage;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(device, &ii, nullptr, &out.image) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(device, out.image, &mr);
        const std::uint32_t mt = find_memory_type(mem_props, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (mt == 0xFFFFFFFFu) {
            destroy_image(out);
            return false;
        }
        auto ai = vk_init<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = mt;
        if (vkAllocateMemory(device, &ai, nullptr, &out.memory) != VK_SUCCESS) {
            destroy_image(out);
            return false;
        }
        out.alloc_bytes = mr.size;
        tracked_vram_bytes += mr.size;
        if (vkBindImageMemory(device, out.image, out.memory, 0) != VK_SUCCESS) {
            destroy_image(out);
            return false;
        }

        auto vi = vk_init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        vi.image = out.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt;
        vi.subresourceRange.aspectMask = aspect;
        vi.subresourceRange.levelCount = 1u;
        vi.subresourceRange.layerCount = 1u;
        if (vkCreateImageView(device, &vi, nullptr, &out.view) != VK_SUCCESS) {
            destroy_image(out);
            return false;
        }
        out.width = w;
        out.height = h;
        out.format = fmt;
        out.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        sync_vram_telemetry();
        return true;
    }

    void destroy_shadow_cubemap_resources() {
        for (auto& fb : shadow_framebuffers) {
            if (fb) {
                vkDestroyFramebuffer(device, fb, nullptr);
                fb = VK_NULL_HANDLE;
            }
        }
        for (auto& v : shadow_face_views) {
            if (v) {
                vkDestroyImageView(device, v, nullptr);
                v = VK_NULL_HANDLE;
            }
        }
        if (shadow_cube_view) {
            vkDestroyImageView(device, shadow_cube_view, nullptr);
            shadow_cube_view = VK_NULL_HANDLE;
        }
        if (shadow_cube_image) {
            vkDestroyImage(device, shadow_cube_image, nullptr);
            shadow_cube_image = VK_NULL_HANDLE;
        }
        if (shadow_cube_mem) {
            vkFreeMemory(device, shadow_cube_mem, nullptr);
            shadow_cube_mem = VK_NULL_HANDLE;
        }
        if (tracked_vram_bytes >= shadow_cube_alloc_bytes) {
            tracked_vram_bytes -= shadow_cube_alloc_bytes;
        } else {
            tracked_vram_bytes = 0;
        }
        shadow_cube_alloc_bytes = 0;
        sync_vram_telemetry();
    }

    bool build_shadow_cubemap_resources(std::uint32_t req_size) {
        // Atomic build-then-swap: NEVER destroy the live cubemap before the new one succeeds (D13)
        const std::uint32_t new_size = std::clamp(req_size, 1u, 2048u);
        VkImage new_img = VK_NULL_HANDLE;
        VkDeviceMemory new_mem = VK_NULL_HANDLE;
        VkDeviceSize new_alloc = 0;
        VkImageView new_cube_view = VK_NULL_HANDLE;
        std::array<VkImageView, 6> new_face_views{};
        std::array<VkFramebuffer, 6> new_fbs{};

        auto cleanup_new = [&]() {
            for (auto& fb : new_fbs) {
                if (fb) vkDestroyFramebuffer(device, fb, nullptr);
            }
            for (auto& v : new_face_views) {
                if (v) vkDestroyImageView(device, v, nullptr);
            }
            if (new_cube_view) vkDestroyImageView(device, new_cube_view, nullptr);
            if (new_img) vkDestroyImage(device, new_img, nullptr);
            if (new_mem) vkFreeMemory(device, new_mem, nullptr);
            if (tracked_vram_bytes >= new_alloc) {
                tracked_vram_bytes -= new_alloc;
            } else {
                tracked_vram_bytes = 0;
            }
            new_alloc = 0;
            sync_vram_telemetry();
        };

        auto ci = vk_init<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        ci.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = shadow_format;
        ci.extent = {new_size, new_size, 1u};
        ci.mipLevels = 1u;
        ci.arrayLayers = 6u;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage =
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (vkCreateImage(device, &ci, nullptr, &new_img) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(device, new_img, &mr);
        const std::uint32_t mt = find_memory_type(mem_props, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (mt == 0xFFFFFFFFu) {
            cleanup_new();
            return false;
        }
        auto ai = vk_init<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = mt;
        if (vkAllocateMemory(device, &ai, nullptr, &new_mem) != VK_SUCCESS) {
            cleanup_new();
            return false;
        }
        new_alloc = mr.size;
        tracked_vram_bytes += mr.size;
        if (vkBindImageMemory(device, new_img, new_mem, 0) != VK_SUCCESS) {
            cleanup_new();
            return false;
        }
        auto cvi = vk_init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        cvi.image = new_img;
        cvi.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        cvi.format = shadow_format;
        cvi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 6};
        if (vkCreateImageView(device, &cvi, nullptr, &new_cube_view) != VK_SUCCESS) {
            cleanup_new();
            return false;
        }
        for (std::uint32_t f = 0; f < 6u; ++f) {
            auto fvi = vk_init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
            fvi.image = new_img;
            fvi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            fvi.format = shadow_format;
            fvi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, f, 1};
            if (vkCreateImageView(device, &fvi, nullptr, &new_face_views[f]) != VK_SUCCESS) {
                cleanup_new();
                return false;
            }
        }
        if (!use_vk13_dynamic && shadow_render_pass) {
            for (std::uint32_t f = 0; f < 6u; ++f) {
                auto fbi = vk_init<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
                fbi.renderPass = shadow_render_pass;
                fbi.attachmentCount = 1u;
                fbi.pAttachments = &new_face_views[f];
                fbi.width = new_size;
                fbi.height = new_size;
                fbi.layers = 1u;
                if (vkCreateFramebuffer(device, &fbi, nullptr, &new_fbs[f]) != VK_SUCCESS) {
                    cleanup_new();
                    return false;
                }
            }
        }
        // Clear all 6 depth faces to 1.0f and leave in SHADER_READ_ONLY_OPTIMAL so shadow-off frames skip shadow
        // passes.
        VkCommandBuffer cb = begin_one_shot();
        if (!cb) {
            cleanup_new();
            return false;
        }
        transition_image(cb, new_img, VK_IMAGE_ASPECT_DEPTH_BIT, 6u, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearDepthStencilValue clr{1.0f, 0u};
        VkImageSubresourceRange rng{VK_IMAGE_ASPECT_DEPTH_BIT, 0u, 1u, 0u, 6u};
        vkCmdClearDepthStencilImage(cb, new_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clr, 1u, &rng);
        transition_image(cb, new_img, VK_IMAGE_ASPECT_DEPTH_BIT, 6u, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        end_one_shot(cb);

        // Commit swap: now safe to destroy previous shadow cubemap resources
        destroy_shadow_cubemap_resources();
        shadow_size = new_size;
        shadow_cube_image = new_img;
        shadow_cube_mem = new_mem;
        shadow_cube_alloc_bytes = new_alloc;
        shadow_cube_view = new_cube_view;
        shadow_face_views = new_face_views;
        shadow_framebuffers = new_fbs;
        telem.shadow_cubemap_size = shadow_size;
        sync_vram_telemetry();
        return true;
    }

    VkCommandBuffer begin_one_shot() {
        auto ai = vk_init<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        ai.commandPool = cmd_pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1u;
        VkCommandBuffer cb = VK_NULL_HANDLE;
        if (vkAllocateCommandBuffers(device, &ai, &cb) != VK_SUCCESS) return VK_NULL_HANDLE;
        auto bi = vk_init<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vkBeginCommandBuffer(cb, &bi) != VK_SUCCESS) {
            vkFreeCommandBuffers(device, cmd_pool, 1u, &cb);
            return VK_NULL_HANDLE;
        }
        return cb;
    }

    void end_one_shot(VkCommandBuffer cb) {
        vkEndCommandBuffer(cb);
        const VkFence fence = upload_fence;
        if (fence != VK_NULL_HANDLE) {
            vkResetFences(device, 1u, &fence);
        }
        VkResult sr = VK_ERROR_UNKNOWN;
        if (use_vk13_dynamic && pfn_queue_submit2) {
            auto cbi = vk_init<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
            cbi.commandBuffer = cb;
            auto si2 = vk_init<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
            si2.commandBufferInfoCount = 1u;
            si2.pCommandBufferInfos = &cbi;
            sr = pfn_queue_submit2(queue, 1u, &si2, fence);
        } else {
            auto si = vk_init<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
            si.commandBufferCount = 1u;
            si.pCommandBuffers = &cb;
            sr = vkQueueSubmit(queue, 1u, &si, fence);
        }
        if (sr == VK_SUCCESS) {
            if (fence != VK_NULL_HANDLE) {
                vkWaitForFences(device, 1u, &fence, VK_TRUE, UINT64_MAX);
            } else {
                vkQueueWaitIdle(queue);
            }
        }
        vkFreeCommandBuffers(device, cmd_pool, 1u, &cb);
    }

    void transition_image_sync2(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect, std::uint32_t layer_count,
                                VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
                                VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access, VkImageLayout old_l,
                                VkImageLayout new_l) {
        if (use_vk13_dynamic && pfn_pipeline_barrier2) {
            auto b = vk_init<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
            b.srcStageMask = src_stage;
            b.srcAccessMask = src_access;
            b.dstStageMask = dst_stage;
            b.dstAccessMask = dst_access;
            b.oldLayout = old_l;
            b.newLayout = new_l;
            b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = img;
            b.subresourceRange.aspectMask = aspect;
            b.subresourceRange.baseMipLevel = 0;
            b.subresourceRange.levelCount = 1;
            b.subresourceRange.baseArrayLayer = 0;
            b.subresourceRange.layerCount = layer_count;
            auto dep = vk_init<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
            dep.imageMemoryBarrierCount = 1u;
            dep.pImageMemoryBarriers = &b;
            pfn_pipeline_barrier2(cb, &dep);
            return;
        }
        auto b = vk_init<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
        b.oldLayout = old_l;
        b.newLayout = new_l;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = img;
        b.subresourceRange.aspectMask = aspect;
        b.subresourceRange.baseMipLevel = 0;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.baseArrayLayer = 0;
        b.subresourceRange.layerCount = layer_count;
        b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT;
        b.dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr,
                             0, nullptr, 1u, &b);
    }

    void transition_image(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect, std::uint32_t layer_count,
                          VkImageLayout old_l, VkImageLayout new_l) {
        transition_image_sync2(cb, img, aspect, layer_count, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                               VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT,
                               VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                               VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT, old_l, new_l);
    }

    bool upload_texture_2d(VkImageRes& dst, std::uint32_t w, std::uint32_t h, VkFormat fmt, const std::uint8_t* pixels,
                           std::size_t byte_count) {
        if (dst.image == VK_NULL_HANDLE || dst.width != w || dst.height != h || dst.format != fmt) {
            if (!create_image_2d(w, h, fmt, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                 VK_IMAGE_ASPECT_COLOR_BIT, dst)) {
                return false;
            }
        }
        VkBufferRes stg{};
        if (!create_buffer(byte_count, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stg, true)) {
            return false;
        }
        std::memcpy(stg.mapped, pixels, byte_count);
        VkCommandBuffer cb = begin_one_shot();
        if (!cb) {
            destroy_buffer(stg);
            return false;
        }
        transition_image(cb, dst.image, VK_IMAGE_ASPECT_COLOR_BIT, 1u, dst.layout,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy reg{};
        reg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        reg.imageSubresource.layerCount = 1u;
        reg.imageExtent = {w, h, 1u};
        vkCmdCopyBufferToImage(cb, stg.buffer, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &reg);
        transition_image(cb, dst.image, VK_IMAGE_ASPECT_COLOR_BIT, 1u, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        end_one_shot(cb);
        dst.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        destroy_buffer(stg);
        return true;
    }

    VkShaderModule make_shader(const std::uint32_t* words, std::size_t size_bytes) {
        auto ci = vk_init<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        ci.codeSize = size_bytes;
        ci.pCode = words;
        VkShaderModule mod = VK_NULL_HANDLE;
        if (vkCreateShaderModule(device, &ci, nullptr, &mod) != VK_SUCCESS) return VK_NULL_HANDLE;
        return mod;
    }

    void update_main_descriptors() {
        VkDescriptorImageInfo img0{linear_sampler, albedo_ao_tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorBufferInfo buf1{lights_ubo.buffer, 0, sizeof(SceneLightsUbo)};
        VkDescriptorImageInfo img2{nearest_sampler, shadow_cube_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo img3{linear_sampler, normal_rm_tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};

        std::array<VkWriteDescriptorSet, 4> w{};
        w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,    nullptr, main_ds, 0,      0, 1,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &img0,   nullptr, nullptr};
        w[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, main_ds, 1,      0, 1,
                VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,      nullptr, &buf1,   nullptr};
        w[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,    nullptr, main_ds, 2,      0, 1,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &img2,   nullptr, nullptr};
        w[3] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,    nullptr, main_ds, 3,      0, 1,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &img3,   nullptr, nullptr};
        vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(w.size()), w.data(), 0, nullptr);
    }

    void update_hud_descriptors() {
        VkDescriptorImageInfo img0{nearest_sampler, glyph_atlas_tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,    nullptr, hud_ds,  0,      0, 1,
                               VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &img0,   nullptr, nullptr};
        vkUpdateDescriptorSets(device, 1u, &w, 0, nullptr);
    }

    void update_upscale_descriptors() {
        if (upscale_ds == VK_NULL_HANDLE || linear_clamp_sampler == VK_NULL_HANDLE) return;
        const VkImageView view = scene_color_sample_view ? scene_color_sample_view
                                                         : (scene_color.view ? scene_color.view : albedo_ao_tex.view);
        if (view == VK_NULL_HANDLE) return;
        VkDescriptorImageInfo img0{linear_clamp_sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,    nullptr, upscale_ds, 0,      0, 1,
                               VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &img0,   nullptr,    nullptr};
        vkUpdateDescriptorSets(device, 1u, &w, 0, nullptr);
    }

    [[nodiscard]] RenderUpscaleFilter resolve_effective_upscale_filter(RenderUpscaleFilter req) const noexcept {
        const bool can_shader = color_supports_linear_blit;
        const bool can_blit = target_supports_transfer_dst && color_supports_blit;
        if (req == RenderUpscaleFilter::SharpenedBicubic) {
            if (can_shader) return RenderUpscaleFilter::SharpenedBicubic;
            if (can_blit) return RenderUpscaleFilter::Bilinear;
            return RenderUpscaleFilter::SharpenedBicubic;
        }
        if (can_blit) return RenderUpscaleFilter::Bilinear;
        if (can_shader) return RenderUpscaleFilter::SharpenedBicubic;
        return RenderUpscaleFilter::Bilinear;
    }

    void destroy_scene_and_hud_targets() {
        if (scene_framebuffer) {
            vkDestroyFramebuffer(device, scene_framebuffer, nullptr);
            scene_framebuffer = VK_NULL_HANDLE;
        }
        for (auto fb : main_framebuffers) {
            if (fb) vkDestroyFramebuffer(device, fb, nullptr);
        }
        main_framebuffers.clear();
        for (auto fb : upscale_framebuffers) {
            if (fb) vkDestroyFramebuffer(device, fb, nullptr);
        }
        upscale_framebuffers.clear();
        for (auto fb : hud_framebuffers) {
            if (fb) vkDestroyFramebuffer(device, fb, nullptr);
        }
        hud_framebuffers.clear();
        if (scene_color_sample_view) {
            vkDestroyImageView(device, scene_color_sample_view, nullptr);
            scene_color_sample_view = VK_NULL_HANDLE;
        }
        destroy_image(scene_color);
        destroy_image(main_depth);
    }

    bool rebuild_scene_and_hud_targets() { return rebuild_scene_and_hud_targets(opts.render_scale_q8); }

    bool rebuild_scene_and_hud_targets(std::uint16_t requested_scale_q8) {
        const std::uint16_t clamped_q8 =
            static_cast<std::uint16_t>(std::clamp<std::uint32_t>(requested_scale_q8, 128u, 256u));
        const ScaledExtent2D sc = compute_scaled_scene_extent(extent.width, extent.height, clamped_q8);
        const bool can_shader_upscale = color_supports_linear_blit;
        const bool can_blit_upscale = target_supports_transfer_dst && color_supports_blit;
        const bool want_scaled =
            (sc.width != extent.width || sc.height != extent.height) && (can_shader_upscale || can_blit_upscale);
        const VkExtent2D new_scene_extent = want_scaled ? VkExtent2D{sc.width, sc.height} : extent;

        VkImageRes new_scene_color{};
        VkImageView new_scene_sample_view = VK_NULL_HANDLE;
        VkImageRes new_main_depth{};
        VkFramebuffer new_scene_fb = VK_NULL_HANDLE;
        std::vector<VkFramebuffer> new_main_fbs;
        std::vector<VkFramebuffer> new_upscale_fbs;
        std::vector<VkFramebuffer> new_hud_fbs;

        auto cleanup_new = [&]() {
            if (new_scene_fb) {
                vkDestroyFramebuffer(device, new_scene_fb, nullptr);
                new_scene_fb = VK_NULL_HANDLE;
            }
            for (auto fb : new_main_fbs) {
                if (fb) vkDestroyFramebuffer(device, fb, nullptr);
            }
            new_main_fbs.clear();
            for (auto fb : new_upscale_fbs) {
                if (fb) vkDestroyFramebuffer(device, fb, nullptr);
            }
            new_upscale_fbs.clear();
            for (auto fb : new_hud_fbs) {
                if (fb) vkDestroyFramebuffer(device, fb, nullptr);
            }
            new_hud_fbs.clear();
            if (new_scene_sample_view) {
                vkDestroyImageView(device, new_scene_sample_view, nullptr);
                new_scene_sample_view = VK_NULL_HANDLE;
            }
            destroy_image(new_main_depth);
            destroy_image(new_scene_color);
            sync_vram_telemetry();
        };

        if (want_scaled) {
            const VkFormat sample_fmt = unorm_alias_format(color_format);
            const bool need_alias_view = (sample_fmt != color_format);
            VkFormat fmt_list[2] = {color_format, sample_fmt};
            auto flci = vk_init<VkImageFormatListCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO);
            flci.viewFormatCount = 2u;
            flci.pViewFormats = fmt_list;
            const VkImageUsageFlags scene_usage =
                static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT) |
                (can_blit_upscale ? static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
                                  : VkImageUsageFlags{0});
            const VkImageCreateFlags img_flags =
                need_alias_view ? static_cast<VkImageCreateFlags>(VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT)
                                : VkImageCreateFlags{0};
            const void* img_pnext = (need_alias_view && telem.api_version >= VK_API_VERSION_1_2)
                                        ? static_cast<const void*>(&flci)
                                        : nullptr;
            if (!create_image_2d(sc.width, sc.height, color_format, scene_usage, VK_IMAGE_ASPECT_COLOR_BIT,
                                 new_scene_color, img_flags, img_pnext)) {
                cleanup_new();
                return false;
            }
            if (need_alias_view) {
                auto svi = vk_init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
                svi.image = new_scene_color.image;
                svi.viewType = VK_IMAGE_VIEW_TYPE_2D;
                svi.format = sample_fmt;
                svi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
                if (vkCreateImageView(device, &svi, nullptr, &new_scene_sample_view) != VK_SUCCESS) {
                    cleanup_new();
                    return false;
                }
            }
        }
        const VkImageUsageFlags depth_usage =
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
            (opts.readable_depth ? static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_TRANSFER_SRC_BIT) : 0u);
        if (!create_image_2d(new_scene_extent.width, new_scene_extent.height, depth_format, depth_usage,
                             VK_IMAGE_ASPECT_DEPTH_BIT, new_main_depth)) {
            cleanup_new();
            return false;
        }
        if (!use_vk13_dynamic) {
            if (main_render_pass) {
                if (want_scaled) {
                    VkImageView views[2] = {new_scene_color.view, new_main_depth.view};
                    auto fbi = vk_init<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
                    fbi.renderPass = main_render_pass;
                    fbi.attachmentCount = 2u;
                    fbi.pAttachments = views;
                    fbi.width = new_scene_extent.width;
                    fbi.height = new_scene_extent.height;
                    fbi.layers = 1u;
                    if (vkCreateFramebuffer(device, &fbi, nullptr, &new_scene_fb) != VK_SUCCESS) {
                        cleanup_new();
                        return false;
                    }
                } else {
                    new_main_fbs.resize(target_views.size(), VK_NULL_HANDLE);
                    for (std::size_t i = 0; i < target_views.size(); ++i) {
                        VkImageView views[2] = {target_views[i], new_main_depth.view};
                        auto fbi = vk_init<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
                        fbi.renderPass = main_render_pass;
                        fbi.attachmentCount = 2u;
                        fbi.pAttachments = views;
                        fbi.width = extent.width;
                        fbi.height = extent.height;
                        fbi.layers = 1u;
                        if (vkCreateFramebuffer(device, &fbi, nullptr, &new_main_fbs[i]) != VK_SUCCESS) {
                            cleanup_new();
                            return false;
                        }
                    }
                }
            }
            if (upscale_render_pass) {
                new_upscale_fbs.resize(target_views.size(), VK_NULL_HANDLE);
                for (std::size_t i = 0; i < target_views.size(); ++i) {
                    VkImageView uv[1] = {target_views[i]};
                    auto fbi = vk_init<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
                    fbi.renderPass = upscale_render_pass;
                    fbi.attachmentCount = 1u;
                    fbi.pAttachments = uv;
                    fbi.width = extent.width;
                    fbi.height = extent.height;
                    fbi.layers = 1u;
                    if (vkCreateFramebuffer(device, &fbi, nullptr, &new_upscale_fbs[i]) != VK_SUCCESS) {
                        cleanup_new();
                        return false;
                    }
                }
            }
            if (hud_render_pass) {
                new_hud_fbs.resize(target_views.size(), VK_NULL_HANDLE);
                for (std::size_t i = 0; i < target_views.size(); ++i) {
                    VkImageView hv[1] = {target_views[i]};
                    auto fbi = vk_init<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
                    fbi.renderPass = hud_render_pass;
                    fbi.attachmentCount = 1u;
                    fbi.pAttachments = hv;
                    fbi.width = extent.width;
                    fbi.height = extent.height;
                    fbi.layers = 1u;
                    if (vkCreateFramebuffer(device, &fbi, nullptr, &new_hud_fbs[i]) != VK_SUCCESS) {
                        cleanup_new();
                        return false;
                    }
                }
            }
        }

        // Commit swap: now safe to destroy previous scene/HUD targets.
        destroy_scene_and_hud_targets();
        scene_color = new_scene_color;
        scene_color_sample_view = new_scene_sample_view;
        main_depth = new_main_depth;
        scene_extent = new_scene_extent;
        scene_framebuffer = new_scene_fb;
        main_framebuffers = std::move(new_main_fbs);
        upscale_framebuffers = std::move(new_upscale_fbs);
        hud_framebuffers = std::move(new_hud_fbs);
        opts.render_scale_q8 = clamped_q8;
        telem.width = extent.width;
        telem.height = extent.height;
        telem.scene_width = scene_extent.width;
        telem.scene_height = scene_extent.height;
        telem.render_scale_q8 = clamped_q8;
        telem.upscale_filter = resolve_effective_upscale_filter(opts.upscale_filter);
        update_upscale_descriptors();
        sync_vram_telemetry();
        return true;
    }

    static Status write_rgba_or_bgra_bmp(const std::filesystem::path& out_bmp_path, std::uint32_t w, std::uint32_t h,
                                         const std::uint8_t* src, VkFormat fmt);
};

} // namespace islwe::render
