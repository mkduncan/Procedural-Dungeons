#include "islwe/render/renderer.hpp"

#include "hud_frag_spv.hpp"
#include "hud_vert_spv.hpp"
#include "presentation_frag_spv.hpp"
#include "presentation_vert_spv.hpp"
#include "shadow_cube_frag_spv.hpp"
#include "shadow_cube_vert_spv.hpp"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <vector>

namespace islwe::render {

namespace {

template <typename T>
inline T vk_init(VkStructureType st) noexcept {
    T v{};
    v.sType = st;
    return v;
}

// Zero-Dependency Vulkan Memory Selector (§16.4)
inline std::uint32_t find_memory_type(const VkPhysicalDeviceMemoryProperties& mp,
                                      std::uint32_t type_bits,
                                      VkMemoryPropertyFlags req) noexcept
{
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
    void* mapped{nullptr};
};

struct VkImageRes {
    VkImage image{VK_NULL_HANDLE};
    VkDeviceMemory memory{VK_NULL_HANDLE};
    VkImageView view{VK_NULL_HANDLE};
    std::uint32_t width{0};
    std::uint32_t height{0};
    VkFormat format{VK_FORMAT_UNDEFINED};
    VkImageLayout layout{VK_IMAGE_LAYOUT_UNDEFINED};
};

} // namespace

// Right-handed Vulkan [0, 1] Y-flipped Perspective Matrix (§16.2)
std::array<float, 16> make_vulkan_perspective(float fov_y_rad, float aspect, float zn, float zf) noexcept {
    const float f = 1.0f / std::tan(fov_y_rad * 0.5f);
    const float a = std::max(aspect, 0.01f);
    std::array<float, 16> m{};
    m[0]  = f / a;
    m[5]  = -f;
    m[10] = zf / (zn - zf);
    m[11] = -1.0f;
    m[14] = (zn * zf) / (zn - zf);
    return m;
}

std::array<float, 16> make_look_at(float ex, float ey, float ez,
                                   float cx, float cy, float cz,
                                   float ux, float uy, float uz) noexcept
{
    float fx = cx - ex, fy = cy - ey, fz = cz - ez;
    const float fl = std::max(std::sqrt(fx * fx + fy * fy + fz * fz), 1e-6f);
    fx /= fl; fy /= fl; fz /= fl;

    float sx = fy * uz - fz * uy;
    float sy = fz * ux - fx * uz;
    float sz = fx * uy - fy * ux;
    const float sl = std::max(std::sqrt(sx * sx + sy * sy + sz * sz), 1e-6f);
    sx /= sl; sy /= sl; sz /= sl;

    const float vx = sy * fz - sz * fy;
    const float vy = sz * fx - sx * fz;
    const float vz = sx * fy - sy * fx;

    std::array<float, 16> m{};
    m[0]  = sx;  m[4]  = sy;  m[8]  = sz;  m[12] = -(sx * ex + sy * ey + sz * ez);
    m[1]  = vx;  m[5]  = vy;  m[9]  = vz;  m[13] = -(vx * ex + vy * ey + vz * ez);
    m[2]  = -fx; m[6]  = -fy; m[10] = -fz; m[14] =  (fx * ex + fy * ey + fz * ez);
    m[3]  = 0.0f; m[7] = 0.0f; m[11] = 0.0f; m[15] = 1.0f;
    return m;
}

std::array<float, 16> mul_mat4(const std::array<float, 16>& a, const std::array<float, 16>& b) noexcept {
    std::array<float, 16> r{};
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            r[static_cast<std::size_t>(c * 4 + row)] =
                a[static_cast<std::size_t>(0 * 4 + row)] * b[static_cast<std::size_t>(c * 4 + 0)] +
                a[static_cast<std::size_t>(1 * 4 + row)] * b[static_cast<std::size_t>(c * 4 + 1)] +
                a[static_cast<std::size_t>(2 * 4 + row)] * b[static_cast<std::size_t>(c * 4 + 2)] +
                a[static_cast<std::size_t>(3 * 4 + row)] * b[static_cast<std::size_t>(c * 4 + 3)];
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
    case 0: rz = -1; uy = -1; wx =  1; break; // +X
    case 1: rz =  1; uy = -1; wx = -1; break; // -X
    case 2: rx =  1; uz =  1; wy =  1; break; // +Y
    case 3: rx =  1; uz = -1; wy = -1; break; // -Y
    case 4: rx =  1; uy = -1; wz =  1; break; // +Z
    default: rx = -1; uy = -1; wz = -1; break; // -Z
    }
    const float kA = zf / std::max(zf - zn, 1e-4f);
    const float kB = -(zn * zf) / std::max(zf - zn, 1e-4f);

    const float tx = -(rx * lx + ry * ly + rz * lz);
    const float ty = -(ux * lx + uy * ly + uz * lz);
    const float tw = -(wx * lx + wy * ly + wz * lz);

    // Column-major 4x4: clip = M * [x, y, z, 1]^T
    std::array<float, 16> m{};
    m[0]  = rx;        m[4]  = ry;        m[8]  = rz;        m[12] = tx;
    m[1]  = ux;        m[5]  = uy;        m[9]  = uz;        m[13] = ty;
    m[2]  = kA * wx;   m[6]  = kA * wy;   m[10] = kA * wz;   m[14] = kA * tw + kB;
    m[3]  = wx;        m[7]  = wy;        m[11] = wz;        m[15] = tw;
    return m;
}

void HudCanvas::add_rect(float x, float y, float w, float h, float r, float g, float b, float a) {
    const float x0 = to_ndc_x(x), y0 = to_ndc_y(y);
    const float x1 = to_ndc_x(x + w), y1 = to_ndc_y(y + h);
    const HudVertex v0{x0, y0, -1.0f, -1.0f, r, g, b, a};
    const HudVertex v1{x1, y0, -1.0f, -1.0f, r, g, b, a};
    const HudVertex v2{x1, y1, -1.0f, -1.0f, r, g, b, a};
    const HudVertex v3{x0, y1, -1.0f, -1.0f, r, g, b, a};
    vertices_.push_back(v0); vertices_.push_back(v1); vertices_.push_back(v2);
    vertices_.push_back(v0); vertices_.push_back(v2); vertices_.push_back(v3);
}

void HudCanvas::add_rect_outline(float x, float y, float w, float h, float thick, float r, float g, float b, float a) {
    add_rect(x, y, w, thick, r, g, b, a);
    add_rect(x, y + h - thick, w, thick, r, g, b, a);
    add_rect(x, y, thick, h, r, g, b, a);
    add_rect(x + w - thick, y, thick, h, r, g, b, a);
}

void HudCanvas::add_line(float x0, float y0, float x1, float y1, float thick, float r, float g, float b, float a) {
    const float dx = x1 - x0, dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.25f) return;
    const float nx = (-dy / len) * (thick * 0.5f);
    const float ny = ( dx / len) * (thick * 0.5f);
    const HudVertex v0{to_ndc_x(x0 + nx), to_ndc_y(y0 + ny), -1.0f, -1.0f, r, g, b, a};
    const HudVertex v1{to_ndc_x(x1 + nx), to_ndc_y(y1 + ny), -1.0f, -1.0f, r, g, b, a};
    const HudVertex v2{to_ndc_x(x1 - nx), to_ndc_y(y1 - ny), -1.0f, -1.0f, r, g, b, a};
    const HudVertex v3{to_ndc_x(x0 - nx), to_ndc_y(y0 - ny), -1.0f, -1.0f, r, g, b, a};
    vertices_.push_back(v0); vertices_.push_back(v1); vertices_.push_back(v2);
    vertices_.push_back(v0); vertices_.push_back(v2); vertices_.push_back(v3);
}

void HudCanvas::add_text(float x, float y, float scale, std::string_view utf8_text, float r, float g, float b, float a) {
    if (!atlas_ || utf8_text.empty()) return;
    const auto glyphs = atlas_->shape_and_layout_utf8(utf8_text);
    const float cw = static_cast<float>(text::GlyphAtlas512::kCellW) * scale;
    const float ch = static_cast<float>(text::GlyphAtlas512::kCellH) * scale;
    float pen_x = x;
    for (const auto& gl : glyphs) {
        const float x0 = to_ndc_x(pen_x), y0 = to_ndc_y(y);
        const float x1 = to_ndc_x(pen_x + cw), y1 = to_ndc_y(y + ch);
        const HudVertex v0{x0, y0, gl.u0, gl.v0, r, g, b, a};
        const HudVertex v1{x1, y0, gl.u1, gl.v0, r, g, b, a};
        const HudVertex v2{x1, y1, gl.u1, gl.v1, r, g, b, a};
        const HudVertex v3{x0, y1, gl.u0, gl.v1, r, g, b, a};
        vertices_.push_back(v0); vertices_.push_back(v1); vertices_.push_back(v2);
        vertices_.push_back(v0); vertices_.push_back(v2); vertices_.push_back(v3);
        pen_x += static_cast<float>(gl.advance_px) * scale;
    }
}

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
    VkSemaphore sem_avail{VK_NULL_HANDLE};
    VkSemaphore sem_done{VK_NULL_HANDLE};
    VkQueryPool ts_query_pool{VK_NULL_HANDLE};
    float timestamp_period_ns{0.0f};
    bool ts_written_prev_frame{false};

    // Swapchain or Offscreen render targets
    VkSwapchainKHR swapchain{VK_NULL_HANDLE};
    VkFormat color_format{VK_FORMAT_B8G8R8A8_SRGB};
    VkExtent2D extent{1440, 900};
    std::vector<VkImage> target_images;
    std::vector<VkImageView> target_views;
    std::vector<VkFramebuffer> main_framebuffers;
    VkImageRes offscreen_color{};
    VkImageRes main_depth{};
    std::uint32_t last_image_index{0};

    // 6-Face Omnidirectional Lantern Depth Cubemap (§16.1)
    std::uint32_t shadow_size{512};
    VkImage shadow_cube_image{VK_NULL_HANDLE};
    VkDeviceMemory shadow_cube_mem{VK_NULL_HANDLE};
    VkImageView shadow_cube_view{VK_NULL_HANDLE};
    std::array<VkImageView, 6> shadow_face_views{};
    std::array<VkFramebuffer, 6> shadow_framebuffers{};
    VkRenderPass shadow_render_pass{VK_NULL_HANDLE};
    VkPipelineLayout shadow_pipe_layout{VK_NULL_HANDLE};
    VkPipeline shadow_pipeline{VK_NULL_HANDLE};

    // Main Render Pass & Pipelines
    VkRenderPass main_render_pass{VK_NULL_HANDLE};
    VkSampler linear_sampler{VK_NULL_HANDLE};
    VkSampler nearest_sampler{VK_NULL_HANDLE};

    VkDescriptorPool desc_pool{VK_NULL_HANDLE};
    VkDescriptorSetLayout main_dsl{VK_NULL_HANDLE};
    VkDescriptorSet main_ds{VK_NULL_HANDLE};
    VkPipelineLayout main_pipe_layout{VK_NULL_HANDLE};
    VkPipeline main_pipeline{VK_NULL_HANDLE};

    VkDescriptorSetLayout hud_dsl{VK_NULL_HANDLE};
    VkDescriptorSet hud_ds{VK_NULL_HANDLE};
    VkPipelineLayout hud_pipe_layout{VK_NULL_HANDLE};
    VkPipeline hud_pipeline{VK_NULL_HANDLE};

    // GPU Resources
    VkBufferRes lights_ubo{};
    VkBufferRes world_vbo{};
    VkBufferRes world_ibo{};
    VkBufferRes hud_vbo{};
    VkImageRes albedo_ao_tex{};
    VkImageRes normal_rm_tex{};
    VkImageRes glyph_atlas_tex{};
    std::uint64_t uploaded_atlas_gen{0};

    void destroy_buffer(VkBufferRes& b) {
        if (b.mapped && b.memory) { vkUnmapMemory(device, b.memory); b.mapped = nullptr; }
        if (b.buffer) { vkDestroyBuffer(device, b.buffer, nullptr); b.buffer = VK_NULL_HANDLE; }
        if (b.memory) { vkFreeMemory(device, b.memory, nullptr); b.memory = VK_NULL_HANDLE; }
        b.capacity = 0;
    }

    void destroy_image(VkImageRes& img) {
        if (img.view) { vkDestroyImageView(device, img.view, nullptr); img.view = VK_NULL_HANDLE; }
        if (img.image) { vkDestroyImage(device, img.image, nullptr); img.image = VK_NULL_HANDLE; }
        if (img.memory) { vkFreeMemory(device, img.memory, nullptr); img.memory = VK_NULL_HANDLE; }
        img.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    }

    bool create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBufferRes& out, bool map_persist = false) {
        destroy_buffer(out);
        auto bi = vk_init<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        bi.size = std::max<VkDeviceSize>(size, 256u);
        bi.usage = usage;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(device, &bi, nullptr, &out.buffer) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        vkGetBufferMemoryRequirements(device, out.buffer, &mr);
        const std::uint32_t mt = find_memory_type(mem_props, mr.memoryTypeBits, props);
        if (mt == 0xFFFFFFFFu) return false;
        auto ai = vk_init<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = mt;
        if (vkAllocateMemory(device, &ai, nullptr, &out.memory) != VK_SUCCESS) return false;
        if (vkBindBufferMemory(device, out.buffer, out.memory, 0) != VK_SUCCESS) return false;
        out.capacity = bi.size;
        if (map_persist) {
            if (vkMapMemory(device, out.memory, 0, bi.size, 0, &out.mapped) != VK_SUCCESS) return false;
        }
        return true;
    }

    bool create_image_2d(std::uint32_t w, std::uint32_t h, VkFormat fmt, VkImageUsageFlags usage,
                         VkImageAspectFlags aspect, VkImageRes& out)
    {
        destroy_image(out);
        auto ii = vk_init<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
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
        if (mt == 0xFFFFFFFFu) return false;
        auto ai = vk_init<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = mt;
        if (vkAllocateMemory(device, &ai, nullptr, &out.memory) != VK_SUCCESS) return false;
        if (vkBindImageMemory(device, out.image, out.memory, 0) != VK_SUCCESS) return false;

        auto vi = vk_init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        vi.image = out.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt;
        vi.subresourceRange.aspectMask = aspect;
        vi.subresourceRange.levelCount = 1u;
        vi.subresourceRange.layerCount = 1u;
        if (vkCreateImageView(device, &vi, nullptr, &out.view) != VK_SUCCESS) return false;
        out.width = w;
        out.height = h;
        out.format = fmt;
        out.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        return true;
    }

    VkCommandBuffer begin_one_shot() {
        auto ai = vk_init<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        ai.commandPool = cmd_pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1u;
        VkCommandBuffer cb = VK_NULL_HANDLE;
        vkAllocateCommandBuffers(device, &ai, &cb);
        auto bi = vk_init<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cb, &bi);
        return cb;
    }

    void end_one_shot(VkCommandBuffer cb) {
        vkEndCommandBuffer(cb);
        if (use_vk13_dynamic && pfn_queue_submit2) {
            auto cbi = vk_init<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
            cbi.commandBuffer = cb;
            auto si2 = vk_init<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
            si2.commandBufferInfoCount = 1u;
            si2.pCommandBufferInfos = &cbi;
            pfn_queue_submit2(queue, 1u, &si2, VK_NULL_HANDLE);
        } else {
            auto si = vk_init<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
            si.commandBufferCount = 1u;
            si.pCommandBuffers = &cb;
            vkQueueSubmit(queue, 1u, &si, VK_NULL_HANDLE);
        }
        vkQueueWaitIdle(queue);
        vkFreeCommandBuffers(device, cmd_pool, 1u, &cb);
    }

    void transition_image_sync2(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect,
                                std::uint32_t layer_count,
                                VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
                                VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access,
                                VkImageLayout old_l, VkImageLayout new_l)
    {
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
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 0, nullptr, 0, nullptr, 1u, &b);
    }

    void transition_image(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect,
                          std::uint32_t layer_count, VkImageLayout old_l, VkImageLayout new_l)
    {
        transition_image_sync2(cb, img, aspect, layer_count,
                               VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                               VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT,
                               VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                               VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT,
                               old_l, new_l);
    }

    bool upload_texture_2d(VkImageRes& dst, std::uint32_t w, std::uint32_t h, VkFormat fmt,
                           const std::uint8_t* pixels, std::size_t byte_count)
    {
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
        transition_image(cb, dst.image, VK_IMAGE_ASPECT_COLOR_BIT, 1u, dst.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy reg{};
        reg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        reg.imageSubresource.layerCount = 1u;
        reg.imageExtent = {w, h, 1u};
        vkCmdCopyBufferToImage(cb, stg.buffer, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &reg);
        transition_image(cb, dst.image, VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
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
        vkCreateShaderModule(device, &ci, nullptr, &mod);
        return mod;
    }

    void update_main_descriptors() {
        VkDescriptorImageInfo img0{linear_sampler, albedo_ao_tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorBufferInfo buf1{lights_ubo.buffer, 0, sizeof(SceneLightsUbo)};
        VkDescriptorImageInfo img2{nearest_sampler, shadow_cube_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo img3{linear_sampler, normal_rm_tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};

        std::array<VkWriteDescriptorSet, 4> w{};
        w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, main_ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &img0, nullptr, nullptr};
        w[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, main_ds, 1, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &buf1, nullptr};
        w[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, main_ds, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &img2, nullptr, nullptr};
        w[3] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, main_ds, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &img3, nullptr, nullptr};
        vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(w.size()), w.data(), 0, nullptr);
    }

    void update_hud_descriptors() {
        VkDescriptorImageInfo img0{nearest_sampler, glyph_atlas_tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, hud_ds, 0, 0, 1,
                               VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &img0, nullptr, nullptr};
        vkUpdateDescriptorSets(device, 1u, &w, 0, nullptr);
    }
};

VulkanRenderer::VulkanRenderer() : impl_(new Impl()) {}
VulkanRenderer::~VulkanRenderer() {
    shutdown();
    delete impl_;
}

bool VulkanRenderer::initialized() const noexcept { return impl_ && impl_->ok; }
RendererTelemetry VulkanRenderer::telemetry() const {
    if (!impl_) return RendererTelemetry{};
    RendererTelemetry t = impl_->telem;
    if (impl_->ok && t.has_memory_budget_ext && impl_->pfn_get_mem_props2 && impl_->phys_device) {
        auto budget = vk_init<VkPhysicalDeviceMemoryBudgetPropertiesEXT>(
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT);
        auto mem2 = vk_init<VkPhysicalDeviceMemoryProperties2>(
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2);
        mem2.pNext = &budget;
        impl_->pfn_get_mem_props2(impl_->phys_device, &mem2);
        std::uint64_t used = 0, avail_budget = 0;
        for (std::uint32_t i = 0; i < mem2.memoryProperties.memoryHeapCount && i < VK_MAX_MEMORY_HEAPS; ++i) {
            if ((mem2.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0u) {
                used += budget.heapUsage[i];
                avail_budget += budget.heapBudget[i];
            }
        }
        t.device_vram_used_bytes = used;
        t.device_vram_budget_bytes = avail_budget;
    }
    return t;
}

Status VulkanRenderer::init(const RendererInitOptions& opts) {
    shutdown();
    auto& s = *impl_;
    s.opts = opts;
    s.extent = {std::max(64u, opts.width), std::max(64u, opts.height)};
    s.shadow_size = std::clamp(opts.shadow_cubemap_size, 1u, 1024u);

    auto app = vk_init<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
    app.pApplicationName = "ISLWE";
    app.applicationVersion = VK_MAKE_VERSION(ISLWE_VERSION_MAJOR, ISLWE_VERSION_MINOR, ISLWE_VERSION_PATCH);
    app.pEngineName = "ISLWE";
    app.engineVersion = VK_MAKE_VERSION(ISLWE_VERSION_MAJOR, ISLWE_VERSION_MINOR, ISLWE_VERSION_PATCH);
    app.apiVersion = VK_API_VERSION_1_3;

    const char* env_val = std::getenv("ISLWE_VK_VALIDATION");
    const bool want_validation = opts.enable_validation || (env_val && env_val[0] == '1');

    std::vector<const char*> inst_layers;
    std::vector<const char*> inst_exts;
    bool enable_debug_utils = false;
    if (want_validation) {
        std::uint32_t layer_n = 0;
        vkEnumerateInstanceLayerProperties(&layer_n, nullptr);
        std::vector<VkLayerProperties> layers(layer_n);
        if (layer_n > 0) vkEnumerateInstanceLayerProperties(&layer_n, layers.data());
        bool has_val_layer = false;
        for (const auto& lp : layers) {
            if (std::strcmp(lp.layerName, "VK_LAYER_KHRONOS_validation") == 0) {
                has_val_layer = true;
                break;
            }
        }
        std::uint32_t ext_n = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &ext_n, nullptr);
        std::vector<VkExtensionProperties> exts(ext_n);
        if (ext_n > 0) vkEnumerateInstanceExtensionProperties(nullptr, &ext_n, exts.data());
        bool has_dbg_ext = false;
        for (const auto& ep : exts) {
            if (std::strcmp(ep.extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0) {
                has_dbg_ext = true;
                break;
            }
        }
        if (has_val_layer) {
            inst_layers.push_back("VK_LAYER_KHRONOS_validation");
            if (has_dbg_ext) {
                inst_exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
                enable_debug_utils = true;
            }
        }
    }

    if (!opts.offscreen) {
        inst_exts.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
#ifdef _WIN32
        inst_exts.push_back(VK_KHR_WIN32_SURFACE_EXTENSION_NAME);
#else
        if (opts.window.backend == platform::WindowBackend::Xcb) {
#ifdef VK_USE_PLATFORM_XCB_KHR
            inst_exts.push_back(VK_KHR_XCB_SURFACE_EXTENSION_NAME);
#else
            return Status{StatusCode::Unsupported, "Vulkan XCB surface extension was not compiled in"};
#endif
        } else if (opts.window.backend == platform::WindowBackend::Wayland) {
#ifdef VK_USE_PLATFORM_WAYLAND_KHR
            inst_exts.push_back(VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME);
#else
            return Status{StatusCode::Unsupported, "Vulkan Wayland surface extension was not compiled in"};
#endif
        } else {
            return Status{StatusCode::InvalidArgument, "missing native Linux Wayland/XCB window handle for windowed Vulkan"};
        }
#endif
    }

    auto ici = vk_init<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
    ici.pApplicationInfo = &app;
    ici.enabledLayerCount = static_cast<std::uint32_t>(inst_layers.size());
    ici.ppEnabledLayerNames = inst_layers.empty() ? nullptr : inst_layers.data();
    ici.enabledExtensionCount = static_cast<std::uint32_t>(inst_exts.size());
    ici.ppEnabledExtensionNames = inst_exts.empty() ? nullptr : inst_exts.data();
    if (vkCreateInstance(&ici, nullptr, &s.instance) != VK_SUCCESS) {
        return Status{StatusCode::Unavailable, "vkCreateInstance failed"};
    }

    if (!inst_layers.empty()) {
        s.telem.validation_active = true;
        if (enable_debug_utils) {
            auto pfn_create_dbg = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(s.instance, "vkCreateDebugUtilsMessengerEXT"));
            s.pfn_destroy_debug_messenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(s.instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (pfn_create_dbg) {
                auto dbg_cb = [](VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                 VkDebugUtilsMessageTypeFlagsEXT,
                                 const VkDebugUtilsMessengerCallbackDataEXT* cb_data,
                                 void* user_data) -> VkBool32 {
                    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0u) {
                        auto* impl_ptr = static_cast<VulkanRenderer::Impl*>(user_data);
                        if (impl_ptr) ++impl_ptr->telem.validation_errors;
                        if (cb_data && cb_data->pMessage) {
                            std::cerr << "[VK_VALIDATION_ERROR] " << cb_data->pMessage << "\n";
                        }
                    }
                    return VK_FALSE;
                };
                auto dmci = vk_init<VkDebugUtilsMessengerCreateInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT);
                dmci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                                       VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
                dmci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                   VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                   VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
                dmci.pfnUserCallback = dbg_cb;
                dmci.pUserData = &s;
                (void)pfn_create_dbg(s.instance, &dmci, nullptr, &s.debug_messenger);
            }
        }
    }

    if (!opts.offscreen) {
#ifdef _WIN32
        if (!opts.window.native_window || !opts.window.native_instance) {
            return Status{StatusCode::InvalidArgument, "missing native Win32 handle for windowed Vulkan"};
        }
        auto sci = vk_init<VkWin32SurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR);
        sci.hinstance = static_cast<HINSTANCE>(opts.window.native_instance);
        sci.hwnd = static_cast<HWND>(opts.window.native_window);
        if (vkCreateWin32SurfaceKHR(s.instance, &sci, nullptr, &s.surface) != VK_SUCCESS) {
            return Status{StatusCode::BackendFailure, "vkCreateWin32SurfaceKHR failed"};
        }
#else
        if (opts.window.backend == platform::WindowBackend::Xcb) {
#ifdef VK_USE_PLATFORM_XCB_KHR
            if (!opts.window.native_instance || opts.window.xcb_window_id == 0u) {
                return Status{StatusCode::InvalidArgument, "invalid XCB window handle"};
            }
            auto sci = vk_init<VkXcbSurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR);
            sci.connection = static_cast<xcb_connection_t*>(opts.window.native_instance);
            sci.window = opts.window.xcb_window_id;
            if (vkCreateXcbSurfaceKHR(s.instance, &sci, nullptr, &s.surface) != VK_SUCCESS) {
                return Status{StatusCode::BackendFailure, "vkCreateXcbSurfaceKHR failed"};
            }
#endif
        } else if (opts.window.backend == platform::WindowBackend::Wayland) {
#ifdef VK_USE_PLATFORM_WAYLAND_KHR
            if (!opts.window.native_instance || !opts.window.native_window) {
                return Status{StatusCode::InvalidArgument, "invalid Wayland window handle"};
            }
            auto sci = vk_init<VkWaylandSurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR);
            sci.display = static_cast<wl_display*>(opts.window.native_instance);
            sci.surface = static_cast<wl_surface*>(opts.window.native_window);
            if (vkCreateWaylandSurfaceKHR(s.instance, &sci, nullptr, &s.surface) != VK_SUCCESS) {
                return Status{StatusCode::BackendFailure, "vkCreateWaylandSurfaceKHR failed"};
            }
#endif
        } else {
            return Status{StatusCode::Unsupported, "unsupported window backend for Vulkan surface"};
        }
#endif
    }

    std::uint32_t gpu_count = 0;
    vkEnumeratePhysicalDevices(s.instance, &gpu_count, nullptr);
    if (gpu_count == 0) return Status{StatusCode::Unavailable, "no Vulkan GPU available"};
    std::vector<VkPhysicalDevice> gpus(gpu_count);
    vkEnumeratePhysicalDevices(s.instance, &gpu_count, gpus.data());

    std::uint32_t selected_ts_valid_bits = 0;
    for (VkPhysicalDevice pd : gpus) {
        std::uint32_t qf_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qf_count, nullptr);
        std::vector<VkQueueFamilyProperties> qfs(qf_count);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qf_count, qfs.data());
        for (std::uint32_t qi = 0; qi < qf_count; ++qi) {
            if ((qfs[qi].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0u) continue;
            VkBool32 pres = VK_TRUE;
            if (!opts.offscreen) {
                vkGetPhysicalDeviceSurfaceSupportKHR(pd, qi, s.surface, &pres);
            }
            if (pres) {
                s.phys_device = pd;
                s.queue_family = qi;
                selected_ts_valid_bits = qfs[qi].timestampValidBits;
                break;
            }
        }
        if (s.phys_device != VK_NULL_HANDLE) break;
    }
    if (s.phys_device == VK_NULL_HANDLE) {
        return Status{StatusCode::Unavailable, "no graphics/present Vulkan queue family found"};
    }

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(s.phys_device, &props);
    vkGetPhysicalDeviceMemoryProperties(s.phys_device, &s.mem_props);
    s.telem.gpu_name = props.deviceName;
    s.telem.api_version = props.apiVersion;
    s.telem.offscreen = opts.offscreen;
    s.telem.width = s.extent.width;
    s.telem.height = s.extent.height;
    s.telem.shadow_cubemap_size = s.shadow_size;
    s.timestamp_period_ns = props.limits.timestampPeriod;
    {
        std::string lower_gpu = s.telem.gpu_name;
        for (char& ch : lower_gpu) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        }
        s.telem.is_software_rasterizer =
            (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) ||
            (lower_gpu.find("llvmpipe") != std::string::npos) ||
            (lower_gpu.find("lavapipe") != std::string::npos) ||
            (lower_gpu.find("swiftshader") != std::string::npos);
    }

    const float qprio = 1.0f;
    auto qci = vk_init<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
    qci.queueFamilyIndex = s.queue_family;
    qci.queueCount = 1u;
    qci.pQueuePriorities = &qprio;

    std::vector<const char*> dev_exts;
    if (!opts.offscreen) dev_exts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);

    // Detect VK_EXT_memory_budget for device-local VRAM reporting (§19.2)
    {
        std::uint32_t dext_count = 0;
        vkEnumerateDeviceExtensionProperties(s.phys_device, nullptr, &dext_count, nullptr);
        std::vector<VkExtensionProperties> dexts(dext_count);
        if (dext_count > 0) {
            vkEnumerateDeviceExtensionProperties(s.phys_device, nullptr, &dext_count, dexts.data());
        }
        for (const auto& ep : dexts) {
            if (std::strcmp(ep.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0 &&
                props.apiVersion >= VK_API_VERSION_1_1) {
                dev_exts.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
                s.telem.has_memory_budget_ext = true;
                s.pfn_get_mem_props2 = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties2>(
                    vkGetInstanceProcAddr(s.instance, "vkGetPhysicalDeviceMemoryProperties2"));
                break;
            }
        }
    }

    // Query & enable Vulkan 1.3 Core Dynamic Rendering + Synchronization2 (§16)
    auto vk13_supported = vk_init<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
    auto vk13_enable = vk_init<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
    bool can_query_vk13 = (props.apiVersion >= VK_API_VERSION_1_3);
    if (can_query_vk13) {
        auto pfn_feat2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
            vkGetInstanceProcAddr(s.instance, "vkGetPhysicalDeviceFeatures2"));
        if (pfn_feat2) {
            auto feat2 = vk_init<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
            feat2.pNext = &vk13_supported;
            pfn_feat2(s.phys_device, &feat2);
        }
    }
    const bool want_vk13 = (vk13_supported.dynamicRendering == VK_TRUE && vk13_supported.synchronization2 == VK_TRUE);
    if (want_vk13) {
        vk13_enable.dynamicRendering = VK_TRUE;
        vk13_enable.synchronization2 = VK_TRUE;
    }

    auto dci = vk_init<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
    if (want_vk13) {
        dci.pNext = &vk13_enable;
    }
    dci.queueCreateInfoCount = 1u;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = static_cast<std::uint32_t>(dev_exts.size());
    dci.ppEnabledExtensionNames = dev_exts.data();
    if (vkCreateDevice(s.phys_device, &dci, nullptr, &s.device) != VK_SUCCESS) {
        return Status{StatusCode::BackendFailure, "vkCreateDevice failed"};
    }
    vkGetDeviceQueue(s.device, s.queue_family, 0u, &s.queue);

    if (want_vk13) {
        s.pfn_begin_rendering = reinterpret_cast<PFN_vkCmdBeginRendering>(vkGetDeviceProcAddr(s.device, "vkCmdBeginRendering"));
        s.pfn_end_rendering = reinterpret_cast<PFN_vkCmdEndRendering>(vkGetDeviceProcAddr(s.device, "vkCmdEndRendering"));
        s.pfn_pipeline_barrier2 = reinterpret_cast<PFN_vkCmdPipelineBarrier2>(vkGetDeviceProcAddr(s.device, "vkCmdPipelineBarrier2"));
        s.pfn_queue_submit2 = reinterpret_cast<PFN_vkQueueSubmit2>(vkGetDeviceProcAddr(s.device, "vkQueueSubmit2"));
        if (s.pfn_begin_rendering && s.pfn_end_rendering && s.pfn_pipeline_barrier2) {
            s.use_vk13_dynamic = true;
            s.telem.dynamic_rendering = true;
            s.telem.synchronization2 = true;
            s.telem.queue_submit2 = (s.pfn_queue_submit2 != nullptr);
        }
    }

    auto cpci = vk_init<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = s.queue_family;
    if (vkCreateCommandPool(s.device, &cpci, nullptr, &s.cmd_pool) != VK_SUCCESS) {
        return Status{StatusCode::BackendFailure, "vkCreateCommandPool failed"};
    }

    auto cbai = vk_init<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    cbai.commandPool = s.cmd_pool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1u;
    vkAllocateCommandBuffers(s.device, &cbai, &s.cmd_buf);

    auto fci = vk_init<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    vkCreateFence(s.device, &fci, nullptr, &s.render_fence);
    auto smci = vk_init<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
    vkCreateSemaphore(s.device, &smci, nullptr, &s.sem_avail);
    vkCreateSemaphore(s.device, &smci, nullptr, &s.sem_done);

    if (selected_ts_valid_bits > 0u && s.timestamp_period_ns > 0.0f) {
        auto qpci = vk_init<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
        qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpci.queryCount = 2u;
        if (vkCreateQueryPool(s.device, &qpci, nullptr, &s.ts_query_pool) == VK_SUCCESS) {
            s.telem.has_timestamp_queries = true;
        }
    }

    // Swapchain or Offscreen Color Target (§16.1: prefer SRGB, FIFO, COLOR_ATTACHMENT | TRANSFER_SRC)
    if (!opts.offscreen) {
        VkSurfaceCapabilitiesKHR caps{};
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s.phys_device, s.surface, &caps);
        std::uint32_t fmt_n = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(s.phys_device, s.surface, &fmt_n, nullptr);
        std::vector<VkSurfaceFormatKHR> fmts(fmt_n);
        vkGetPhysicalDeviceSurfaceFormatsKHR(s.phys_device, s.surface, &fmt_n, fmts.data());
        VkSurfaceFormatKHR chosen = fmts.empty() ? VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR} : fmts[0];
        for (const auto& f : fmts) {
            if (f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB) {
                chosen = f;
                break;
            }
        }
        s.color_format = chosen.format;
        s.telem.is_srgb = (s.color_format == VK_FORMAT_B8G8R8A8_SRGB || s.color_format == VK_FORMAT_R8G8B8A8_SRGB);
        if (caps.currentExtent.width != 0xFFFFFFFFu && caps.currentExtent.width > 0) {
            s.extent = caps.currentExtent;
        } else {
            s.extent.width = std::clamp(s.extent.width, caps.minImageExtent.width, std::max(caps.minImageExtent.width, caps.maxImageExtent.width));
            s.extent.height = std::clamp(s.extent.height, caps.minImageExtent.height, std::max(caps.minImageExtent.height, caps.maxImageExtent.height));
        }
        s.telem.width = s.extent.width;
        s.telem.height = s.extent.height;

        std::uint32_t img_n = std::max(2u, caps.minImageCount);
        if (caps.maxImageCount > 0 && img_n > caps.maxImageCount) img_n = caps.maxImageCount;

        VkCompositeAlphaFlagBitsKHR comp_alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        if ((caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) == 0u) {
            if ((caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) != 0u) {
                comp_alpha = VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
            } else if ((caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR) != 0u) {
                comp_alpha = VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR;
            } else {
                comp_alpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
            }
        }

        auto sw = vk_init<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
        sw.surface = s.surface;
        sw.minImageCount = img_n;
        sw.imageFormat = chosen.format;
        sw.imageColorSpace = chosen.colorSpace;
        sw.imageExtent = s.extent;
        sw.imageArrayLayers = 1u;
        sw.imageUsage = static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) |
                        ((caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0u
                             ? static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
                             : VkImageUsageFlags{0});
        sw.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sw.preTransform = caps.currentTransform;
        sw.compositeAlpha = comp_alpha;
        sw.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        sw.clipped = VK_TRUE;
        if (vkCreateSwapchainKHR(s.device, &sw, nullptr, &s.swapchain) != VK_SUCCESS) {
            return Status{StatusCode::BackendFailure, "vkCreateSwapchainKHR failed"};
        }
        std::uint32_t actual_n = 0;
        vkGetSwapchainImagesKHR(s.device, s.swapchain, &actual_n, nullptr);
        s.target_images.resize(actual_n);
        vkGetSwapchainImagesKHR(s.device, s.swapchain, &actual_n, s.target_images.data());
        s.target_views.resize(actual_n);
        for (std::uint32_t i = 0; i < actual_n; ++i) {
            auto vi = vk_init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
            vi.image = s.target_images[i];
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = s.color_format;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCreateImageView(s.device, &vi, nullptr, &s.target_views[i]);
        }
    } else {
        s.color_format = VK_FORMAT_B8G8R8A8_SRGB;
        s.telem.is_srgb = true;
        if (!s.create_image_2d(s.extent.width, s.extent.height, s.color_format,
                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                               VK_IMAGE_ASPECT_COLOR_BIT, s.offscreen_color)) {
            return Status{StatusCode::BackendFailure, "offscreen color target failed"};
        }
        s.target_images = {s.offscreen_color.image};
        s.target_views = {s.offscreen_color.view};
    }

    // Main D32_SFLOAT depth buffer (§16.1)
    if (!s.create_image_2d(s.extent.width, s.extent.height, VK_FORMAT_D32_SFLOAT,
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                           VK_IMAGE_ASPECT_DEPTH_BIT, s.main_depth)) {
        return Status{StatusCode::BackendFailure, "main D32_SFLOAT depth buffer failed"};
    }

    // 6-Face Omnidirectional Lantern Depth Cubemap (D16_UNORM, CUBE_COMPATIBLE) (§16.1)
    {
        auto ci = vk_init<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        ci.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = VK_FORMAT_D16_UNORM;
        ci.extent = {s.shadow_size, s.shadow_size, 1u};
        ci.mipLevels = 1u;
        ci.arrayLayers = 6u;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (vkCreateImage(s.device, &ci, nullptr, &s.shadow_cube_image) != VK_SUCCESS) {
            return Status{StatusCode::BackendFailure, "shadow cubemap image failed"};
        }
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(s.device, s.shadow_cube_image, &mr);
        const std::uint32_t mt = find_memory_type(s.mem_props, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        auto ai = vk_init<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = mt;
        if (vkAllocateMemory(s.device, &ai, nullptr, &s.shadow_cube_mem) != VK_SUCCESS ||
            vkBindImageMemory(s.device, s.shadow_cube_image, s.shadow_cube_mem, 0) != VK_SUCCESS) {
            return Status{StatusCode::BackendFailure, "shadow cubemap memory failed"};
        }
        auto cvi = vk_init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        cvi.image = s.shadow_cube_image;
        cvi.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        cvi.format = VK_FORMAT_D16_UNORM;
        cvi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 6};
        vkCreateImageView(s.device, &cvi, nullptr, &s.shadow_cube_view);

        for (std::uint32_t f = 0; f < 6u; ++f) {
            auto fvi = vk_init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
            fvi.image = s.shadow_cube_image;
            fvi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            fvi.format = VK_FORMAT_D16_UNORM;
            fvi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, f, 1};
            vkCreateImageView(s.device, &fvi, nullptr, &s.shadow_face_views[f]);
        }
    }

    // Shadow & Main Render Passes (skipped completely when Vulkan 1.3 Dynamic Rendering is active!)
    if (!s.use_vk13_dynamic) {
        VkAttachmentDescription att{};
        att.format = VK_FORMAT_D16_UNORM;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentReference dref{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.pDepthStencilAttachment = &dref;
        VkSubpassDependency dep{};
        dep.srcSubpass = 0;
        dep.dstSubpass = VK_SUBPASS_EXTERNAL;
        dep.srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dep.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        auto rpi = vk_init<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
        rpi.attachmentCount = 1u;
        rpi.pAttachments = &att;
        rpi.subpassCount = 1u;
        rpi.pSubpasses = &sub;
        rpi.dependencyCount = 1u;
        rpi.pDependencies = &dep;
        if (vkCreateRenderPass(s.device, &rpi, nullptr, &s.shadow_render_pass) != VK_SUCCESS) {
            return Status{StatusCode::BackendFailure, "shadow render pass failed"};
        }
        for (std::uint32_t f = 0; f < 6u; ++f) {
            auto fbi = vk_init<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
            fbi.renderPass = s.shadow_render_pass;
            fbi.attachmentCount = 1u;
            fbi.pAttachments = &s.shadow_face_views[f];
            fbi.width = s.shadow_size;
            fbi.height = s.shadow_size;
            fbi.layers = 1u;
            vkCreateFramebuffer(s.device, &fbi, nullptr, &s.shadow_framebuffers[f]);
        }

        VkAttachmentDescription atts[2]{};
        atts[0].format = s.color_format;
        atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[0].finalLayout = opts.offscreen ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

        atts[1].format = VK_FORMAT_D32_SFLOAT;
        atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference cref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference dref_m{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub_m{};
        sub_m.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub_m.colorAttachmentCount = 1u;
        sub_m.pColorAttachments = &cref;
        sub_m.pDepthStencilAttachment = &dref_m;

        auto mrpi = vk_init<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
        mrpi.attachmentCount = 2u;
        mrpi.pAttachments = atts;
        mrpi.subpassCount = 1u;
        mrpi.pSubpasses = &sub_m;
        if (vkCreateRenderPass(s.device, &mrpi, nullptr, &s.main_render_pass) != VK_SUCCESS) {
            return Status{StatusCode::BackendFailure, "main render pass failed"};
        }

        s.main_framebuffers.resize(s.target_views.size());
        for (std::size_t i = 0; i < s.target_views.size(); ++i) {
            VkImageView views[2] = {s.target_views[i], s.main_depth.view};
            auto fbi = vk_init<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
            fbi.renderPass = s.main_render_pass;
            fbi.attachmentCount = 2u;
            fbi.pAttachments = views;
            fbi.width = s.extent.width;
            fbi.height = s.extent.height;
            fbi.layers = 1u;
            vkCreateFramebuffer(s.device, &fbi, nullptr, &s.main_framebuffers[i]);
        }
    }

    // Samplers
    {
        auto sci = vk_init<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
        sci.magFilter = VK_FILTER_LINEAR;
        sci.minFilter = VK_FILTER_LINEAR;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        vkCreateSampler(s.device, &sci, nullptr, &s.linear_sampler);

        sci.magFilter = VK_FILTER_NEAREST;
        sci.minFilter = VK_FILTER_NEAREST;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        vkCreateSampler(s.device, &sci, nullptr, &s.nearest_sampler);
    }

    // Descriptor Pool & Layouts (§16.2)
    {
        VkDescriptorPoolSize ps[2] = {
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8u},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4u},
        };
        auto dpci = vk_init<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
        dpci.maxSets = 4u;
        dpci.poolSizeCount = 2u;
        dpci.pPoolSizes = ps;
        vkCreateDescriptorPool(s.device, &dpci, nullptr, &s.desc_pool);

        VkDescriptorSetLayoutBinding mb[4]{};
        mb[0] = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        mb[1] = {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        mb[2] = {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        mb[3] = {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        auto mdci = vk_init<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        mdci.bindingCount = 4u;
        mdci.pBindings = mb;
        vkCreateDescriptorSetLayout(s.device, &mdci, nullptr, &s.main_dsl);

        VkDescriptorSetLayoutBinding hb{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        auto hdci = vk_init<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        hdci.bindingCount = 1u;
        hdci.pBindings = &hb;
        vkCreateDescriptorSetLayout(s.device, &hdci, nullptr, &s.hud_dsl);

        auto dsai = vk_init<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        dsai.descriptorPool = s.desc_pool;
        dsai.descriptorSetCount = 1u;
        dsai.pSetLayouts = &s.main_dsl;
        vkAllocateDescriptorSets(s.device, &dsai, &s.main_ds);
        dsai.pSetLayouts = &s.hud_dsl;
        vkAllocateDescriptorSets(s.device, &dsai, &s.hud_ds);
    }

    // Create default 1x1 PBR textures, 512x512 glyph atlas, and 544B SceneLights UBO
    {
        s.create_buffer(sizeof(SceneLightsUbo), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, s.lights_ubo, true);
        const std::uint8_t def_aa[4] = {196, 192, 188, 255};
        const std::uint8_t def_nm[4] = {128, 128, 196, 0};
        s.upload_texture_2d(s.albedo_ao_tex, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, def_aa, 4);
        s.upload_texture_2d(s.normal_rm_tex, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, def_nm, 4);

        text::GlyphAtlas512 default_atlas;
        s.upload_texture_2d(s.glyph_atlas_tex, text::GlyphAtlas512::kAtlasSize, text::GlyphAtlas512::kAtlasSize,
                            VK_FORMAT_R8_UNORM, default_atlas.r8_pixels().data(), default_atlas.r8_pixels().size());
        s.uploaded_atlas_gen = 0;

        // Initialize shadow cubemap to SHADER_READ_ONLY_OPTIMAL
        VkCommandBuffer cb = s.begin_one_shot();
        s.transition_image(cb, s.shadow_cube_image, VK_IMAGE_ASPECT_DEPTH_BIT, 6u,
                           VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        s.end_one_shot(cb);

        s.update_main_descriptors();
        s.update_hud_descriptors();
    }

    const VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    auto dyn_ci = vk_init<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
    dyn_ci.dynamicStateCount = 2u;
    dyn_ci.pDynamicStates = dyn_states;

    // Pipelines: 1) Shadow Cubemap, 2) Main GGX 3D Presentation, 3) 2D HUD Atlas Overlay
    {
        // 1. Shadow Cubemap Pipeline
        VkPushConstantRange spcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ShadowPushConstants)};
        auto spl = vk_init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        spl.pushConstantRangeCount = 1u;
        spl.pPushConstantRanges = &spcr;
        vkCreatePipelineLayout(s.device, &spl, nullptr, &s.shadow_pipe_layout);

        VkShaderModule sv = s.make_shader(spirv::kShadowCubeVertSpv, spirv::kShadowCubeVertSpv_size_bytes);
        VkShaderModule sf = s.make_shader(spirv::kShadowCubeFragSpv, spirv::kShadowCubeFragSpv_size_bytes);
        VkPipelineShaderStageCreateInfo stg[2]{};
        stg[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, sv, "main", nullptr};
        stg[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, sf, "main", nullptr};

        VkVertexInputBindingDescription vbd{0, sizeof(GpuPresentationVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription vad{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0};
        auto vi = vk_init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
        vi.vertexBindingDescriptionCount = 1u; vi.pVertexBindingDescriptions = &vbd;
        vi.vertexAttributeDescriptionCount = 1u; vi.pVertexAttributeDescriptions = &vad;
        auto ia = vk_init<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0, 0, static_cast<float>(s.shadow_size), static_cast<float>(s.shadow_size), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, {s.shadow_size, s.shadow_size}};
        auto vps = vk_init<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
        vps.viewportCount = 1u; vps.pViewports = &vp; vps.scissorCount = 1u; vps.pScissors = &sc;
        auto rs = vk_init<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        auto ms = vk_init<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        auto ds = vk_init<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
        ds.depthTestEnable = VK_TRUE; ds.depthWriteEnable = VK_TRUE; ds.depthCompareOp = VK_COMPARE_OP_LESS;

        auto sh_dyn_info = vk_init<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
        sh_dyn_info.depthAttachmentFormat = VK_FORMAT_D16_UNORM;

        auto pci = vk_init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
        if (s.use_vk13_dynamic) pci.pNext = &sh_dyn_info;
        pci.stageCount = 2u; pci.pStages = stg;
        pci.pVertexInputState = &vi; pci.pInputAssemblyState = &ia;
        pci.pViewportState = &vps; pci.pRasterizationState = &rs;
        pci.pMultisampleState = &ms; pci.pDepthStencilState = &ds;
        pci.pDynamicState = &dyn_ci;
        pci.layout = s.shadow_pipe_layout;
        pci.renderPass = s.use_vk13_dynamic ? VK_NULL_HANDLE : s.shadow_render_pass;
        const VkResult sr = vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1u, &pci, nullptr, &s.shadow_pipeline);
        vkDestroyShaderModule(s.device, sv, nullptr);
        vkDestroyShaderModule(s.device, sf, nullptr);
        if (sr != VK_SUCCESS) return Status{StatusCode::BackendFailure, "shadow pipeline failed"};
    }

    auto main_dyn_info = vk_init<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
    main_dyn_info.colorAttachmentCount = 1u;
    main_dyn_info.pColorAttachmentFormats = &s.color_format;
    main_dyn_info.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;

    {
        // 2. Main GGX 3D Presentation Pipeline
        VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstants)};
        auto pl = vk_init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        pl.setLayoutCount = 1u; pl.pSetLayouts = &s.main_dsl;
        pl.pushConstantRangeCount = 1u; pl.pPushConstantRanges = &pcr;
        vkCreatePipelineLayout(s.device, &pl, nullptr, &s.main_pipe_layout);

        VkShaderModule mv = s.make_shader(spirv::kPresentationVertSpv, spirv::kPresentationVertSpv_size_bytes);
        VkShaderModule mf = s.make_shader(spirv::kPresentationFragSpv, spirv::kPresentationFragSpv_size_bytes);
        VkPipelineShaderStageCreateInfo stg[2]{};
        stg[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, mv, "main", nullptr};
        stg[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, mf, "main", nullptr};

        VkVertexInputBindingDescription vbd{0, sizeof(GpuPresentationVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription vad[4] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT,    0},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT,   12},
            {2, 0, VK_FORMAT_R32G32_SFLOAT,      24},
            {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT,32},
        };
        auto vi = vk_init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
        vi.vertexBindingDescriptionCount = 1u; vi.pVertexBindingDescriptions = &vbd;
        vi.vertexAttributeDescriptionCount = 4u; vi.pVertexAttributeDescriptions = vad;
        auto ia = vk_init<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0, 0, static_cast<float>(s.extent.width), static_cast<float>(s.extent.height), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, s.extent};
        auto vps = vk_init<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
        vps.viewportCount = 1u; vps.pViewports = &vp; vps.scissorCount = 1u; vps.pScissors = &sc;
        auto rs = vk_init<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE; // Cavern walls & double-sided foliage render cleanly
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        auto ms = vk_init<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        auto ds = vk_init<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
        ds.depthTestEnable = VK_TRUE; ds.depthWriteEnable = VK_TRUE; ds.depthCompareOp = VK_COMPARE_OP_LESS;
        VkPipelineColorBlendAttachmentState cba{};
        cba.colorWriteMask = 0xFu;
        auto cb = vk_init<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
        cb.attachmentCount = 1u; cb.pAttachments = &cba;

        auto pci = vk_init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
        if (s.use_vk13_dynamic) pci.pNext = &main_dyn_info;
        pci.stageCount = 2u; pci.pStages = stg;
        pci.pVertexInputState = &vi; pci.pInputAssemblyState = &ia;
        pci.pViewportState = &vps; pci.pRasterizationState = &rs;
        pci.pMultisampleState = &ms; pci.pDepthStencilState = &ds;
        pci.pColorBlendState = &cb;
        pci.pDynamicState = &dyn_ci;
        pci.layout = s.main_pipe_layout;
        pci.renderPass = s.use_vk13_dynamic ? VK_NULL_HANDLE : s.main_render_pass;
        const VkResult mr = vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1u, &pci, nullptr, &s.main_pipeline);
        vkDestroyShaderModule(s.device, mv, nullptr);
        vkDestroyShaderModule(s.device, mf, nullptr);
        if (mr != VK_SUCCESS) return Status{StatusCode::BackendFailure, "main GGX pipeline failed"};
    }

    {
        // 3. 2D HUD Atlas Pipeline (§16.4: depthTestEnable=FALSE, SRC_ALPHA / ONE_MINUS_SRC_ALPHA)
        auto pl = vk_init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        pl.setLayoutCount = 1u; pl.pSetLayouts = &s.hud_dsl;
        vkCreatePipelineLayout(s.device, &pl, nullptr, &s.hud_pipe_layout);

        VkShaderModule hv = s.make_shader(spirv::kHudVertSpv, spirv::kHudVertSpv_size_bytes);
        VkShaderModule hf = s.make_shader(spirv::kHudFragSpv, spirv::kHudFragSpv_size_bytes);
        VkPipelineShaderStageCreateInfo stg[2]{};
        stg[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, hv, "main", nullptr};
        stg[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, hf, "main", nullptr};

        VkVertexInputBindingDescription vbd{0, sizeof(HudVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription vad[3] = {
            {0, 0, VK_FORMAT_R32G32_SFLOAT,       0},
            {1, 0, VK_FORMAT_R32G32_SFLOAT,       8},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT,16},
        };
        auto vi = vk_init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
        vi.vertexBindingDescriptionCount = 1u; vi.pVertexBindingDescriptions = &vbd;
        vi.vertexAttributeDescriptionCount = 3u; vi.pVertexAttributeDescriptions = vad;
        auto ia = vk_init<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0, 0, static_cast<float>(s.extent.width), static_cast<float>(s.extent.height), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, s.extent};
        auto vps = vk_init<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
        vps.viewportCount = 1u; vps.pViewports = &vp; vps.scissorCount = 1u; vps.pScissors = &sc;
        auto rs = vk_init<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        auto ms = vk_init<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        auto ds = vk_init<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
        ds.depthTestEnable = VK_FALSE; ds.depthWriteEnable = VK_FALSE;
        VkPipelineColorBlendAttachmentState cba{};
        cba.blendEnable = VK_TRUE;
        cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cba.colorBlendOp = VK_BLEND_OP_ADD;
        cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cba.alphaBlendOp = VK_BLEND_OP_ADD;
        cba.colorWriteMask = 0xFu;
        auto cb = vk_init<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
        cb.attachmentCount = 1u; cb.pAttachments = &cba;

        auto pci = vk_init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
        if (s.use_vk13_dynamic) pci.pNext = &main_dyn_info;
        pci.stageCount = 2u; pci.pStages = stg;
        pci.pVertexInputState = &vi; pci.pInputAssemblyState = &ia;
        pci.pViewportState = &vps; pci.pRasterizationState = &rs;
        pci.pMultisampleState = &ms; pci.pDepthStencilState = &ds;
        pci.pColorBlendState = &cb;
        pci.pDynamicState = &dyn_ci;
        pci.layout = s.hud_pipe_layout;
        pci.renderPass = s.use_vk13_dynamic ? VK_NULL_HANDLE : s.main_render_pass;
        const VkResult hr = vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1u, &pci, nullptr, &s.hud_pipeline);
        vkDestroyShaderModule(s.device, hv, nullptr);
        vkDestroyShaderModule(s.device, hf, nullptr);
        if (hr != VK_SUCCESS) return Status{StatusCode::BackendFailure, "hud pipeline failed"};
    }

    s.ok = true;
    return kStatusOk;
}

void VulkanRenderer::shutdown() {
    if (!impl_) return;
    auto& s = *impl_;
    if (s.device) {
        vkDeviceWaitIdle(s.device);
        s.destroy_buffer(s.world_vbo);
        s.destroy_buffer(s.world_ibo);
        s.destroy_buffer(s.hud_vbo);
        s.destroy_buffer(s.lights_ubo);
        s.destroy_image(s.albedo_ao_tex);
        s.destroy_image(s.normal_rm_tex);
        s.destroy_image(s.glyph_atlas_tex);
        s.destroy_image(s.main_depth);

        if (s.hud_pipeline) vkDestroyPipeline(s.device, s.hud_pipeline, nullptr);
        if (s.hud_pipe_layout) vkDestroyPipelineLayout(s.device, s.hud_pipe_layout, nullptr);
        if (s.main_pipeline) vkDestroyPipeline(s.device, s.main_pipeline, nullptr);
        if (s.main_pipe_layout) vkDestroyPipelineLayout(s.device, s.main_pipe_layout, nullptr);
        if (s.shadow_pipeline) vkDestroyPipeline(s.device, s.shadow_pipeline, nullptr);
        if (s.shadow_pipe_layout) vkDestroyPipelineLayout(s.device, s.shadow_pipe_layout, nullptr);

        if (s.desc_pool) vkDestroyDescriptorPool(s.device, s.desc_pool, nullptr);
        if (s.main_dsl) vkDestroyDescriptorSetLayout(s.device, s.main_dsl, nullptr);
        if (s.hud_dsl) vkDestroyDescriptorSetLayout(s.device, s.hud_dsl, nullptr);
        if (s.linear_sampler) vkDestroySampler(s.device, s.linear_sampler, nullptr);
        if (s.nearest_sampler) vkDestroySampler(s.device, s.nearest_sampler, nullptr);

        for (auto fb : s.shadow_framebuffers) if (fb) vkDestroyFramebuffer(s.device, fb, nullptr);
        for (auto v : s.shadow_face_views) if (v) vkDestroyImageView(s.device, v, nullptr);
        if (s.shadow_cube_view) vkDestroyImageView(s.device, s.shadow_cube_view, nullptr);
        if (s.shadow_cube_image) vkDestroyImage(s.device, s.shadow_cube_image, nullptr);
        if (s.shadow_cube_mem) vkFreeMemory(s.device, s.shadow_cube_mem, nullptr);
        if (s.shadow_render_pass) vkDestroyRenderPass(s.device, s.shadow_render_pass, nullptr);

        for (auto fb : s.main_framebuffers) if (fb) vkDestroyFramebuffer(s.device, fb, nullptr);
        if (s.opts.offscreen) {
            s.destroy_image(s.offscreen_color);
        } else {
            for (auto v : s.target_views) if (v) vkDestroyImageView(s.device, v, nullptr);
            if (s.swapchain) vkDestroySwapchainKHR(s.device, s.swapchain, nullptr);
        }
        if (s.main_render_pass) vkDestroyRenderPass(s.device, s.main_render_pass, nullptr);
        if (s.ts_query_pool) vkDestroyQueryPool(s.device, s.ts_query_pool, nullptr);
        if (s.render_fence) vkDestroyFence(s.device, s.render_fence, nullptr);
        if (s.sem_avail) vkDestroySemaphore(s.device, s.sem_avail, nullptr);
        if (s.sem_done) vkDestroySemaphore(s.device, s.sem_done, nullptr);
        if (s.cmd_pool) vkDestroyCommandPool(s.device, s.cmd_pool, nullptr);
        vkDestroyDevice(s.device, nullptr);
    }
    if (s.surface) vkDestroySurfaceKHR(s.instance, s.surface, nullptr);
    if (s.debug_messenger && s.pfn_destroy_debug_messenger) {
        s.pfn_destroy_debug_messenger(s.instance, s.debug_messenger, nullptr);
    }
    if (s.instance) vkDestroyInstance(s.instance, nullptr);
    *impl_ = Impl{};
}

Status VulkanRenderer::upload_pbr_textures(std::uint32_t width, std::uint32_t height,
                                           const std::uint8_t* albedo_ao_rgba8,
                                           const std::uint8_t* normal_rough_metal_rgba8)
{
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    if (!albedo_ao_rgba8 || !normal_rough_metal_rgba8 || width == 0 || height == 0) {
        return Status{StatusCode::InvalidArgument, "invalid PBR texture arguments"};
    }
    const std::size_t bytes = static_cast<std::size_t>(width) * height * 4u;
    vkDeviceWaitIdle(impl_->device);
    if (!impl_->upload_texture_2d(impl_->albedo_ao_tex, width, height, VK_FORMAT_R8G8B8A8_UNORM, albedo_ao_rgba8, bytes) ||
        !impl_->upload_texture_2d(impl_->normal_rm_tex, width, height, VK_FORMAT_R8G8B8A8_UNORM, normal_rough_metal_rgba8, bytes)) {
        return Status{StatusCode::BackendFailure, "PBR texture upload failed"};
    }
    impl_->update_main_descriptors();
    return kStatusOk;
}

Status VulkanRenderer::upload_glyph_atlas(const text::GlyphAtlas512& atlas) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    if (atlas.dirty_generation() == impl_->uploaded_atlas_gen) return kStatusOk;
    vkDeviceWaitIdle(impl_->device);
    if (!impl_->upload_texture_2d(impl_->glyph_atlas_tex,
                                  text::GlyphAtlas512::kAtlasSize,
                                  text::GlyphAtlas512::kAtlasSize,
                                  VK_FORMAT_R8_UNORM,
                                  atlas.r8_pixels().data(),
                                  atlas.r8_pixels().size())) {
        return Status{StatusCode::BackendFailure, "glyph atlas upload failed"};
    }
    impl_->uploaded_atlas_gen = atlas.dirty_generation();
    impl_->update_hud_descriptors();
    return kStatusOk;
}

Status VulkanRenderer::resize(std::uint32_t width, std::uint32_t height) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    auto& s = *impl_;
    const std::uint32_t w = std::max(64u, width);
    const std::uint32_t h = std::max(64u, height);
    if (w == s.extent.width && h == s.extent.height && s.opts.offscreen) return kStatusOk;

    vkDeviceWaitIdle(s.device);
    for (auto fb : s.main_framebuffers) if (fb) vkDestroyFramebuffer(s.device, fb, nullptr);
    s.main_framebuffers.clear();
    s.destroy_image(s.main_depth);

    if (s.opts.offscreen) {
        s.extent = {w, h};
        if (!s.create_image_2d(s.extent.width, s.extent.height, s.color_format,
                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                               VK_IMAGE_ASPECT_COLOR_BIT, s.offscreen_color)) {
            return Status{StatusCode::BackendFailure, "offscreen resize color target failed"};
        }
        s.target_images = {s.offscreen_color.image};
        s.target_views = {s.offscreen_color.view};
    } else {
        for (auto v : s.target_views) if (v) vkDestroyImageView(s.device, v, nullptr);
        s.target_views.clear();
        VkSwapchainKHR old_swapchain = s.swapchain;

        VkSurfaceCapabilitiesKHR caps{};
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s.phys_device, s.surface, &caps);
        if (caps.currentExtent.width == 0 || caps.currentExtent.height == 0) {
            return kStatusOk; // Minimized window
        }
        if (caps.currentExtent.width != 0xFFFFFFFFu) {
            s.extent = caps.currentExtent;
        } else {
            s.extent = {
                std::clamp(w, caps.minImageExtent.width, caps.maxImageExtent.width),
                std::clamp(h, caps.minImageExtent.height, caps.maxImageExtent.height)
            };
        }
        std::uint32_t img_n = std::max(2u, caps.minImageCount);
        if (caps.maxImageCount > 0 && img_n > caps.maxImageCount) img_n = caps.maxImageCount;

        VkColorSpaceKHR cspace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        std::uint32_t fmt_n = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(s.phys_device, s.surface, &fmt_n, nullptr);
        if (fmt_n > 0) {
            std::vector<VkSurfaceFormatKHR> fmts(fmt_n);
            vkGetPhysicalDeviceSurfaceFormatsKHR(s.phys_device, s.surface, &fmt_n, fmts.data());
            for (const auto& f : fmts) {
                if (f.format == s.color_format) { cspace = f.colorSpace; break; }
            }
        }

        VkCompositeAlphaFlagBitsKHR comp_alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        if ((caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) == 0u) {
            if ((caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) != 0u) {
                comp_alpha = VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
            } else if ((caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR) != 0u) {
                comp_alpha = VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR;
            } else {
                comp_alpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
            }
        }

        auto sw = vk_init<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
        sw.surface = s.surface;
        sw.minImageCount = img_n;
        sw.imageFormat = s.color_format;
        sw.imageColorSpace = cspace;
        sw.imageExtent = s.extent;
        sw.imageArrayLayers = 1u;
        sw.imageUsage = static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) |
                        ((caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0u
                             ? static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
                             : VkImageUsageFlags{0});
        sw.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sw.preTransform = caps.currentTransform;
        sw.compositeAlpha = comp_alpha;
        sw.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        sw.clipped = VK_TRUE;
        sw.oldSwapchain = old_swapchain;
        const VkResult swr = vkCreateSwapchainKHR(s.device, &sw, nullptr, &s.swapchain);
        if (old_swapchain) vkDestroySwapchainKHR(s.device, old_swapchain, nullptr);
        if (swr != VK_SUCCESS) return Status{StatusCode::BackendFailure, "swapchain resize failed"};

        std::uint32_t actual_n = 0;
        vkGetSwapchainImagesKHR(s.device, s.swapchain, &actual_n, nullptr);
        s.target_images.resize(actual_n);
        vkGetSwapchainImagesKHR(s.device, s.swapchain, &actual_n, s.target_images.data());
        s.target_views.resize(actual_n);
        for (std::uint32_t i = 0; i < actual_n; ++i) {
            auto vi = vk_init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
            vi.image = s.target_images[i];
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = s.color_format;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCreateImageView(s.device, &vi, nullptr, &s.target_views[i]);
        }
    }

    if (!s.create_image_2d(s.extent.width, s.extent.height, VK_FORMAT_D32_SFLOAT,
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                           VK_IMAGE_ASPECT_DEPTH_BIT, s.main_depth)) {
        return Status{StatusCode::BackendFailure, "resize D32_SFLOAT depth buffer failed"};
    }

    if (!s.use_vk13_dynamic && s.main_render_pass) {
        s.main_framebuffers.resize(s.target_views.size());
        for (std::size_t i = 0; i < s.target_views.size(); ++i) {
            VkImageView views[2] = {s.target_views[i], s.main_depth.view};
            auto fbi = vk_init<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
            fbi.renderPass = s.main_render_pass;
            fbi.attachmentCount = 2u;
            fbi.pAttachments = views;
            fbi.width = s.extent.width;
            fbi.height = s.extent.height;
            fbi.layers = 1u;
            vkCreateFramebuffer(s.device, &fbi, nullptr, &s.main_framebuffers[i]);
        }
    }

    s.telem.width = s.extent.width;
    s.telem.height = s.extent.height;
    s.last_image_index = 0;
    return kStatusOk;
}

Status VulkanRenderer::render_frame(const RenderFrameDesc& frame) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    auto& s = *impl_;

    vkWaitForFences(s.device, 1u, &s.render_fence, VK_TRUE, UINT64_MAX);
    if (s.ts_query_pool && s.ts_written_prev_frame && !s.opts.offscreen) {
        std::uint64_t ts[2]{0, 0};
        if (vkGetQueryPoolResults(s.device, s.ts_query_pool, 0u, 2u, sizeof(ts), ts, sizeof(std::uint64_t),
                                  VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && ts[1] >= ts[0]) {
            s.telem.last_gpu_frame_us =
                static_cast<double>(ts[1] - ts[0]) * static_cast<double>(s.timestamp_period_ns) * 1e-3;
        }
    }

    std::uint32_t img_idx = 0;
    if (!s.opts.offscreen) {
        VkResult ar = vkAcquireNextImageKHR(s.device, s.swapchain, UINT64_MAX, s.sem_avail, VK_NULL_HANDLE, &img_idx);
        if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
            const Status rs = resize(s.extent.width, s.extent.height);
            if (!rs.ok()) return rs;
            ar = vkAcquireNextImageKHR(s.device, s.swapchain, UINT64_MAX, s.sem_avail, VK_NULL_HANDLE, &img_idx);
        }
        if (ar != VK_SUCCESS && ar != VK_SUBOPTIMAL_KHR) {
            return Status{StatusCode::BackendFailure, "vkAcquireNextImageKHR failed"};
        }
    }
    vkResetFences(s.device, 1u, &s.render_fence);
    s.last_image_index = img_idx;

    // Upload SceneLights UBO (enforce bit0=is_srgb, bit1=shadows_on)
    SceneLightsUbo ubo = frame.lights;
    int flags = (s.telem.is_srgb ? 1 : 0) | ((frame.render_shadows && s.shadow_size > 1u) ? 2 : 0);
    ubo.meta[3] = static_cast<float>(flags);
    std::memcpy(s.lights_ubo.mapped, &ubo, sizeof(SceneLightsUbo));

    // Grow & upload dynamic vertex/index buffers
    const VkDeviceSize vbo_bytes = static_cast<VkDeviceSize>(frame.world_vertices.size()) * sizeof(GpuPresentationVertex);
    const VkDeviceSize ibo_bytes = static_cast<VkDeviceSize>(frame.world_indices.size()) * sizeof(std::uint32_t);
    const VkDeviceSize hud_bytes = static_cast<VkDeviceSize>(frame.hud_vertices.size()) * sizeof(HudVertex);

    if (vbo_bytes > s.world_vbo.capacity) {
        s.create_buffer(std::max<VkDeviceSize>(vbo_bytes * 2u, 65536u), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, s.world_vbo, true);
    }
    if (ibo_bytes > s.world_ibo.capacity) {
        s.create_buffer(std::max<VkDeviceSize>(ibo_bytes * 2u, 65536u), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, s.world_ibo, true);
    }
    if (hud_bytes > s.hud_vbo.capacity) {
        s.create_buffer(std::max<VkDeviceSize>(hud_bytes * 2u, 32768u), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, s.hud_vbo, true);
    }

    if (vbo_bytes > 0) std::memcpy(s.world_vbo.mapped, frame.world_vertices.data(), static_cast<std::size_t>(vbo_bytes));
    if (ibo_bytes > 0) std::memcpy(s.world_ibo.mapped, frame.world_indices.data(), static_cast<std::size_t>(ibo_bytes));
    if (hud_bytes > 0) std::memcpy(s.hud_vbo.mapped, frame.hud_vertices.data(), static_cast<std::size_t>(hud_bytes));

    vkResetCommandBuffer(s.cmd_buf, 0);
    auto cbi = vk_init<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    vkBeginCommandBuffer(s.cmd_buf, &cbi);
    if (s.ts_query_pool) {
        vkCmdResetQueryPool(s.cmd_buf, s.ts_query_pool, 0u, 2u);
        vkCmdWriteTimestamp(s.cmd_buf, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, s.ts_query_pool, 0u);
    }

    // 1. 6-Face Omnidirectional Lantern Depth Cubemap Pass (§16.1, §16.3)
    const float max_sh_r = std::max(frame.push.light_pos_radius[3] * 2.0f, 10.0f);
    const std::uint32_t sh_count = (frame.shadow_index_count > 0u && frame.shadow_index_count <= frame.world_indices.size())
        ? frame.shadow_index_count
        : static_cast<std::uint32_t>(frame.world_indices.size());
    const VkViewport sh_vp{0.0f, 0.0f, static_cast<float>(s.shadow_size), static_cast<float>(s.shadow_size), 0.0f, 1.0f};
    const VkRect2D sh_sc{{0, 0}, {s.shadow_size, s.shadow_size}};

    auto draw_shadow_face = [&](int f) {
        if (frame.render_shadows && s.shadow_size > 1u && sh_count > 0u && s.world_vbo.buffer && s.world_ibo.buffer) {
            vkCmdBindPipeline(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.shadow_pipeline);
            vkCmdSetViewport(s.cmd_buf, 0, 1, &sh_vp);
            vkCmdSetScissor(s.cmd_buf, 0, 1, &sh_sc);
            ShadowPushConstants spc{};
            spc.face_vp = make_cubemap_face_vp(f,
                                               frame.push.light_pos_radius[0],
                                               frame.push.light_pos_radius[1],
                                               frame.push.light_pos_radius[2],
                                               0.10f, max_sh_r);
            spc.light_pos_maxr = {
                frame.push.light_pos_radius[0],
                frame.push.light_pos_radius[1],
                frame.push.light_pos_radius[2],
                max_sh_r
            };
            vkCmdPushConstants(s.cmd_buf, s.shadow_pipe_layout,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(ShadowPushConstants), &spc);
            const VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(s.cmd_buf, 0, 1, &s.world_vbo.buffer, &off);
            vkCmdBindIndexBuffer(s.cmd_buf, s.world_ibo.buffer, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(s.cmd_buf, sh_count, 1, 0, 0, 0);
        }
    };

    if (s.use_vk13_dynamic) {
        s.transition_image_sync2(
            s.cmd_buf, s.shadow_cube_image, VK_IMAGE_ASPECT_DEPTH_BIT, 6u,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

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
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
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

    // 2. Main 3D Cook-Torrance GGX PBR + 2D HUD Pass (§16.1: cave-black linear clear {0.0015, 0.0022, 0.0045, 1.0})
    const VkViewport main_vp{0.0f, 0.0f, static_cast<float>(s.extent.width), static_cast<float>(s.extent.height), 0.0f, 1.0f};
    const VkRect2D main_sc{{0, 0}, s.extent};

    auto draw_main_and_hud = [&]() {
        if (!frame.world_indices.empty() && s.world_vbo.buffer && s.world_ibo.buffer) {
            vkCmdBindPipeline(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.main_pipeline);
            vkCmdSetViewport(s.cmd_buf, 0, 1, &main_vp);
            vkCmdSetScissor(s.cmd_buf, 0, 1, &main_sc);
            vkCmdBindDescriptorSets(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.main_pipe_layout, 0, 1, &s.main_ds, 0, nullptr);
            vkCmdPushConstants(s.cmd_buf, s.main_pipe_layout,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(PushConstants), &frame.push);
            const VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(s.cmd_buf, 0, 1, &s.world_vbo.buffer, &off);
            vkCmdBindIndexBuffer(s.cmd_buf, s.world_ibo.buffer, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(s.cmd_buf, static_cast<std::uint32_t>(frame.world_indices.size()), 1, 0, 0, 0);
        }

        if (!frame.hud_vertices.empty() && s.hud_vbo.buffer) {
            vkCmdBindPipeline(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.hud_pipeline);
            vkCmdSetViewport(s.cmd_buf, 0, 1, &main_vp);
            vkCmdSetScissor(s.cmd_buf, 0, 1, &main_sc);
            vkCmdBindDescriptorSets(s.cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.hud_pipe_layout, 0, 1, &s.hud_ds, 0, nullptr);
            const VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(s.cmd_buf, 0, 1, &s.hud_vbo.buffer, &off);
            vkCmdDraw(s.cmd_buf, static_cast<std::uint32_t>(frame.hud_vertices.size()), 1, 0, 0);
        }
    };

    if (s.use_vk13_dynamic) {
        s.transition_image_sync2(
            s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        s.transition_image_sync2(
            s.cmd_buf, s.main_depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, 1u,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_NONE,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

        auto c_att = vk_init<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
        c_att.imageView = s.target_views[img_idx];
        c_att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        c_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        c_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        c_att.clearValue.color = {{0.0015f, 0.0022f, 0.0045f, 1.0f}};

        auto d_att = vk_init<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
        d_att.imageView = s.main_depth.view;
        d_att.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        d_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        d_att.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        d_att.clearValue.depthStencil = {1.0f, 0u};

        auto ri = vk_init<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
        ri.renderArea = main_sc;
        ri.layerCount = 1u;
        ri.colorAttachmentCount = 1u;
        ri.pColorAttachments = &c_att;
        ri.pDepthAttachment = &d_att;
        s.pfn_begin_rendering(s.cmd_buf, &ri);
        draw_main_and_hud();
        s.pfn_end_rendering(s.cmd_buf);

        const VkImageLayout final_l = s.opts.offscreen
            ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
            : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        const VkPipelineStageFlags2 dst_st = s.opts.offscreen
            ? VK_PIPELINE_STAGE_2_TRANSFER_BIT
            : VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
        const VkAccessFlags2 dst_ac = s.opts.offscreen
            ? VK_ACCESS_2_TRANSFER_READ_BIT
            : VK_ACCESS_2_NONE;
        s.transition_image_sync2(
            s.cmd_buf, s.target_images[img_idx], VK_IMAGE_ASPECT_COLOR_BIT, 1u,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            dst_st, dst_ac,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, final_l);
    } else {
        VkClearValue clears[2]{};
        clears[0].color = {{0.0015f, 0.0022f, 0.0045f, 1.0f}};
        clears[1].depthStencil = {1.0f, 0u};

        auto mrp = vk_init<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
        mrp.renderPass = s.main_render_pass;
        mrp.framebuffer = s.main_framebuffers[img_idx];
        mrp.renderArea = main_sc;
        mrp.clearValueCount = 2u;
        mrp.pClearValues = clears;
        vkCmdBeginRenderPass(s.cmd_buf, &mrp, VK_SUBPASS_CONTENTS_INLINE);
        draw_main_and_hud();
        vkCmdEndRenderPass(s.cmd_buf);
    }
    if (s.ts_query_pool) {
        vkCmdWriteTimestamp(s.cmd_buf, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.ts_query_pool, 1u);
    }
    vkEndCommandBuffer(s.cmd_buf);

    if (s.use_vk13_dynamic && s.pfn_queue_submit2) {
        auto cb_sub = vk_init<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
        cb_sub.commandBuffer = s.cmd_buf;
        auto wait_si = vk_init<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
        auto sig_si  = vk_init<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
        auto si2 = vk_init<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
        if (!s.opts.offscreen) {
            wait_si.semaphore = s.sem_avail;
            wait_si.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
            sig_si.semaphore  = s.sem_done;
            sig_si.stageMask  = VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT;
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
        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        if (!s.opts.offscreen) {
            si.waitSemaphoreCount = 1u;
            si.pWaitSemaphores = &s.sem_avail;
            si.pWaitDstStageMask = &wait_stage;
            si.signalSemaphoreCount = 1u;
            si.pSignalSemaphores = &s.sem_done;
        }
        si.commandBufferCount = 1u;
        si.pCommandBuffers = &s.cmd_buf;
        if (vkQueueSubmit(s.queue, 1u, &si, s.render_fence) != VK_SUCCESS) {
            return Status{StatusCode::BackendFailure, "vkQueueSubmit failed"};
        }
    }

    if (!s.opts.offscreen) {
        auto pi = vk_init<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
        pi.waitSemaphoreCount = 1u;
        pi.pWaitSemaphores = &s.sem_done;
        pi.swapchainCount = 1u;
        pi.pSwapchains = &s.swapchain;
        pi.pImageIndices = &img_idx;
        const VkResult pr = vkQueuePresentKHR(s.queue, &pi);
        if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR) {
            (void)resize(s.extent.width, s.extent.height);
        }
    } else {
        vkWaitForFences(s.device, 1u, &s.render_fence, VK_TRUE, UINT64_MAX);
        if (s.ts_query_pool) {
            std::uint64_t ts[2]{0, 0};
            if (vkGetQueryPoolResults(s.device, s.ts_query_pool, 0u, 2u, sizeof(ts), ts, sizeof(std::uint64_t),
                                      VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS &&
                ts[1] >= ts[0]) {
                s.telem.last_gpu_frame_us =
                    static_cast<double>(ts[1] - ts[0]) * static_cast<double>(s.timestamp_period_ns) * 1e-3;
            }
        }
    }
    if (s.ts_query_pool) s.ts_written_prev_frame = true;

    ++s.telem.frames_rendered;
    return kStatusOk;
}

// 24-Bit .BMP Swapchain / Render-Target Readback (§16.4)
Status VulkanRenderer::capture_screenshot_bmp(const std::filesystem::path& out_bmp_path) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    auto& s = *impl_;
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
        s.transition_image(cb, src_img, VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                           VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    }
    VkBufferImageCopy reg{};
    reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    reg.imageExtent = {w, h, 1u};
    vkCmdCopyImageToBuffer(cb, src_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stg.buffer, 1u, &reg);
    if (!s.opts.offscreen) {
        s.transition_image(cb, src_img, VK_IMAGE_ASPECT_COLOR_BIT, 1u,
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    s.end_one_shot(cb);

    if (out_bmp_path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(out_bmp_path.parent_path(), ec);
    }

    const std::uint32_t row_stride = ((w * 3u) + 3u) & ~3u;
    const std::uint32_t pixel_bytes = row_stride * h;
    const std::uint32_t file_size = 54u + pixel_bytes;

    std::array<std::uint8_t, 54> hdr{};
    hdr[0] = 'B'; hdr[1] = 'M';
    encode_u32_le(hdr.data() + 2, file_size);
    encode_u32_le(hdr.data() + 10, 54u);
    encode_u32_le(hdr.data() + 14, 40u);
    encode_i32_le(hdr.data() + 18, static_cast<std::int32_t>(w));
    encode_i32_le(hdr.data() + 22, static_cast<std::int32_t>(h)); // Positive = bottom-up 24-bit BMP
    encode_u16_le(hdr.data() + 26, 1u);
    encode_u16_le(hdr.data() + 28, 24u);
    encode_u32_le(hdr.data() + 34, pixel_bytes);

    std::vector<std::uint8_t> bmp_pixels(pixel_bytes, 0u);
    const auto* src = static_cast<const std::uint8_t*>(stg.mapped);
    const bool is_bgra = (s.color_format == VK_FORMAT_B8G8R8A8_SRGB || s.color_format == VK_FORMAT_B8G8R8A8_UNORM);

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
    s.destroy_buffer(stg);

    std::ofstream ofs(out_bmp_path, std::ios::binary | std::ios::trunc);
    if (!ofs) return Status{StatusCode::BackendFailure, "failed to create bmp file"};
    ofs.write(reinterpret_cast<const char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
    ofs.write(reinterpret_cast<const char*>(bmp_pixels.data()), static_cast<std::streamsize>(bmp_pixels.size()));
    ofs.close();
    return ofs ? kStatusOk : Status{StatusCode::BackendFailure, "failed writing bmp"};
}

} // namespace islwe::render
