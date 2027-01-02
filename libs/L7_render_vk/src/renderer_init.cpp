#include "renderer_internal.hpp"

#include "eye_comp_spv.hpp"
#include "fullscreen_vert_spv.hpp"
#include "hud_frag_spv.hpp"
#include "hud_vert_spv.hpp"
#include "presentation_frag_spv.hpp"
#include "presentation_vert_spv.hpp"
#include "shadow_cube_frag_spv.hpp"
#include "shadow_cube_vert_spv.hpp"
#include "tone_frag_spv.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

namespace islwe::render {

VulkanRenderer::VulkanRenderer() : impl_(new Impl()) {}
VulkanRenderer::~VulkanRenderer() {
    shutdown();
    delete impl_;
}

bool VulkanRenderer::initialized() const noexcept {
    return impl_ && impl_->ok;
}
RendererTelemetry VulkanRenderer::telemetry() const {
    if (!impl_) return RendererTelemetry{};
    RendererTelemetry t = impl_->telem;
    if (impl_->ok && t.has_memory_budget_ext && impl_->pfn_get_mem_props2 && impl_->phys_device) {
        auto budget = vk_init<VkPhysicalDeviceMemoryBudgetPropertiesEXT>(
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT);
        auto mem2 = vk_init<VkPhysicalDeviceMemoryProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2);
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

    auto emit_phase = [&](const char* phase, bool ok, const char* detail) {
        if (opts.on_startup_phase) {
            opts.on_startup_phase(opts.on_startup_phase_user, phase, ok, detail ? detail : "");
        }
    };

    auto fail = [&](StatusCode code, const char* msg, const char* phase = "vulkan_init",
                    VulkanInitFailureKind kind = VulkanInitFailureKind::Other, std::uint32_t detected_api = 0u,
                    const char* detail = nullptr) -> Status {
        emit_phase(phase, false, detail ? detail : msg);
        // The caller needs to know which device failed, to start with another one.
        const std::string gpu_name = std::move(impl_->telem.gpu_name);
        const std::uint32_t gpu_index = impl_->telem.gpu_index;
        shutdown();
        impl_->telem.gpu_name = gpu_name;
        impl_->telem.gpu_index = gpu_index;
        impl_->telem.failed_phase = phase;
        impl_->telem.failure_kind = kind;
        impl_->telem.detected_api_version = detected_api;
        return Status{code, msg};
    };

    {
        auto pfn_enum_ver = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
            vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"));
        if (!pfn_enum_ver) {
            return fail(StatusCode::Unsupported, "Vulkan loader reports 1.0.x; Vulkan 1.2 or newer is required",
                        "vulkan_instance", VulkanInitFailureKind::VulkanVersionTooOld, VK_API_VERSION_1_0);
        }
        std::uint32_t loader_api = VK_API_VERSION_1_0;
        if (pfn_enum_ver(&loader_api) == VK_SUCCESS && loader_api < VK_API_VERSION_1_2) {
            char ver_buf[128];
            std::snprintf(ver_buf, sizeof(ver_buf), "Vulkan loader reports %u.%u.%u; Vulkan 1.2 or newer is required",
                          VK_VERSION_MAJOR(loader_api), VK_VERSION_MINOR(loader_api), VK_VERSION_PATCH(loader_api));
            return fail(StatusCode::Unsupported, "Vulkan loader version is older than 1.2", "vulkan_instance",
                        VulkanInitFailureKind::VulkanVersionTooOld, loader_api, ver_buf);
        }
    }

    auto app = vk_init<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
    app.pApplicationName = "Procedural Dungeons";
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
            return fail(StatusCode::Unsupported, "Vulkan XCB surface extension was not compiled in", "vulkan_instance");
#endif
        } else if (opts.window.backend == platform::WindowBackend::Wayland) {
#ifdef VK_USE_PLATFORM_WAYLAND_KHR
            inst_exts.push_back(VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME);
#else
            return fail(StatusCode::Unsupported, "Vulkan Wayland surface extension was not compiled in",
                        "vulkan_instance");
#endif
        } else {
            return fail(StatusCode::InvalidArgument,
                        "missing native Linux Wayland/XCB window handle for windowed Vulkan", "vulkan_instance");
        }
#endif
    }

    auto ici = vk_init<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
    ici.pApplicationInfo = &app;
    ici.enabledLayerCount = static_cast<std::uint32_t>(inst_layers.size());
    ici.ppEnabledLayerNames = inst_layers.empty() ? nullptr : inst_layers.data();
    ici.enabledExtensionCount = static_cast<std::uint32_t>(inst_exts.size());
    ici.ppEnabledExtensionNames = inst_exts.empty() ? nullptr : inst_exts.data();
    const VkResult ir = vkCreateInstance(&ici, nullptr, &s.instance);
    if (ir != VK_SUCCESS) {
        char err_buf[96];
        std::snprintf(err_buf, sizeof(err_buf), "vkCreateInstance failed (VkResult=%d)", static_cast<int>(ir));
        const auto kind = (ir == VK_ERROR_INCOMPATIBLE_DRIVER || ir == VK_ERROR_INITIALIZATION_FAILED)
                              ? VulkanInitFailureKind::NoVulkanDriver
                              : VulkanInitFailureKind::Other;
        return fail(StatusCode::Unavailable, "vkCreateInstance failed", "vulkan_instance", kind, 0u, err_buf);
    }
    {
        char inst_buf[128];
        std::snprintf(inst_buf, sizeof(inst_buf), "api=1.3 validation_requested=%d layers=%zu", want_validation ? 1 : 0,
                      inst_layers.size());
        emit_phase("vulkan_instance", true, inst_buf);
    }

    if (!inst_layers.empty()) {
        s.telem.validation_active = true;
        if (enable_debug_utils) {
            auto pfn_create_dbg = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(s.instance, "vkCreateDebugUtilsMessengerEXT"));
            s.pfn_destroy_debug_messenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(s.instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (pfn_create_dbg) {
                auto dbg_cb = [](VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT,
                                 const VkDebugUtilsMessengerCallbackDataEXT* cb_data, void* user_data) -> VkBool32 {
                    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0u) {
                        auto* impl_ptr = static_cast<VulkanRenderer::Impl*>(user_data);
                        if (impl_ptr) ++impl_ptr->telem.validation_errors;
                        if (cb_data && cb_data->pMessage) {
                            std::cerr << "[VK_VALIDATION_ERROR] " << cb_data->pMessage << "\n";
                        }
                    }
                    return VK_FALSE;
                };
                auto dmci = vk_init<VkDebugUtilsMessengerCreateInfoEXT>(
                    VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT);
                dmci.messageSeverity =
                    VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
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
            return fail(StatusCode::InvalidArgument, "missing native Win32 handle for windowed Vulkan",
                        "window_surface");
        }
        auto sci = vk_init<VkWin32SurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR);
        sci.hinstance = static_cast<HINSTANCE>(opts.window.native_instance);
        sci.hwnd = static_cast<HWND>(opts.window.native_window);
        if (vkCreateWin32SurfaceKHR(s.instance, &sci, nullptr, &s.surface) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "vkCreateWin32SurfaceKHR failed", "window_surface");
        }
#else
        if (opts.window.backend == platform::WindowBackend::Xcb) {
#ifdef VK_USE_PLATFORM_XCB_KHR
            if (!opts.window.native_instance || opts.window.xcb_window_id == 0u) {
                return fail(StatusCode::InvalidArgument, "invalid XCB window handle", "window_surface");
            }
            auto sci = vk_init<VkXcbSurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR);
            sci.connection = static_cast<xcb_connection_t*>(opts.window.native_instance);
            sci.window = opts.window.xcb_window_id;
            if (vkCreateXcbSurfaceKHR(s.instance, &sci, nullptr, &s.surface) != VK_SUCCESS) {
                return fail(StatusCode::BackendFailure, "vkCreateXcbSurfaceKHR failed", "window_surface");
            }
#endif
        } else if (opts.window.backend == platform::WindowBackend::Wayland) {
#ifdef VK_USE_PLATFORM_WAYLAND_KHR
            if (!opts.window.native_instance || !opts.window.native_window) {
                return fail(StatusCode::InvalidArgument, "invalid Wayland window handle", "window_surface");
            }
            auto sci = vk_init<VkWaylandSurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR);
            sci.display = static_cast<wl_display*>(opts.window.native_instance);
            sci.surface = static_cast<wl_surface*>(opts.window.native_window);
            if (vkCreateWaylandSurfaceKHR(s.instance, &sci, nullptr, &s.surface) != VK_SUCCESS) {
                return fail(StatusCode::BackendFailure, "vkCreateWaylandSurfaceKHR failed", "window_surface");
            }
#endif
        } else {
            return fail(StatusCode::Unsupported, "unsupported window backend for Vulkan surface", "window_surface");
        }
#endif
    }

    std::uint32_t gpu_count = 0;
    vkEnumeratePhysicalDevices(s.instance, &gpu_count, nullptr);
    if (gpu_count == 0) {
        return fail(StatusCode::Unavailable, "no Vulkan GPU available", "vulkan_device",
                    VulkanInitFailureKind::NoSuitableDevice);
    }
    std::vector<VkPhysicalDevice> gpus(gpu_count);
    vkEnumeratePhysicalDevices(s.instance, &gpu_count, gpus.data());

    auto sanitize_vk_label = [](const char* raw) {
        std::string out;
        if (!raw) return out;
        for (const char* p = raw; *p != '\0'; ++p) {
            if (*p == '\r' || *p == '\n') {
                out.push_back(' ');
            } else if (*p == '"') {
                out.push_back('\'');
            } else {
                out.push_back(*p);
            }
        }
        return out;
    };
    auto to_vk_dev_type = [](VkPhysicalDeviceType t) noexcept {
        switch (t) {
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
            return VulkanDeviceType::IntegratedGpu;
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
            return VulkanDeviceType::DiscreteGpu;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
            return VulkanDeviceType::VirtualGpu;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:
            return VulkanDeviceType::Cpu;
        default:
            return VulkanDeviceType::Other;
        }
    };
    auto is_sw_rasterizer = [](VkPhysicalDeviceType t, const std::string& name) {
        if (t == VK_PHYSICAL_DEVICE_TYPE_CPU) return true;
        std::string lower_gpu = name;
        for (char& ch : lower_gpu) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        }
        return (lower_gpu.find("llvmpipe") != std::string::npos) || (lower_gpu.find("lavapipe") != std::string::npos) ||
               (lower_gpu.find("swiftshader") != std::string::npos);
    };

    std::vector<VulkanPhysicalDeviceCandidate> candidates;
    candidates.reserve(gpu_count);
    for (std::uint32_t idx = 0u; idx < gpu_count; ++idx) {
        VkPhysicalDevice pd = gpus[idx];
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(pd, &p);

        VulkanPhysicalDeviceCandidate cand{};
        cand.index = idx;
        cand.name = p.deviceName;
        cand.api_version = p.apiVersion;
        cand.device_type = to_vk_dev_type(p.deviceType);
        cand.is_software_rasterizer = is_sw_rasterizer(p.deviceType, cand.name);

        std::uint32_t qf_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qf_count, nullptr);
        std::vector<VkQueueFamilyProperties> qfs(qf_count);
        if (qf_count > 0) {
            vkGetPhysicalDeviceQueueFamilyProperties(pd, &qf_count, qfs.data());
        }
        for (std::uint32_t qi = 0; qi < qf_count; ++qi) {
            constexpr VkQueueFlags needed = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
            if ((qfs[qi].queueFlags & needed) != needed) continue;
            VkBool32 pres = VK_TRUE;
            if (!opts.offscreen) {
                vkGetPhysicalDeviceSurfaceSupportKHR(pd, qi, s.surface, &pres);
            }
            if (pres) {
                cand.has_graphics_present_queue = true;
                cand.queue_family = qi;
                cand.timestamp_valid_bits = qfs[qi].timestampValidBits;
                break;
            }
        }

        std::uint32_t dext_count = 0;
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &dext_count, nullptr);
        std::vector<VkExtensionProperties> dexts(dext_count);
        if (dext_count > 0) {
            vkEnumerateDeviceExtensionProperties(pd, nullptr, &dext_count, dexts.data());
        }
        for (const auto& ep : dexts) {
            if (std::strcmp(ep.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) {
                cand.has_swapchain_extension = true;
                break;
            }
        }

        if (p.apiVersion >= VK_API_VERSION_1_3) {
            auto pfn_feat2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
                vkGetInstanceProcAddr(s.instance, "vkGetPhysicalDeviceFeatures2"));
            if (pfn_feat2) {
                auto vk13_probe =
                    vk_init<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
                auto feat2 = vk_init<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
                feat2.pNext = &vk13_probe;
                pfn_feat2(pd, &feat2);
                cand.supports_vk13_dynamic_and_sync2 =
                    (vk13_probe.dynamicRendering == VK_TRUE && vk13_probe.synchronization2 == VK_TRUE);
            }
        }

        const bool elig = cand.has_graphics_present_queue && (opts.offscreen || cand.has_swapchain_extension) &&
                          cand.api_version >= kMinRequiredVulkanApiVersion;
        const std::string clean_name = sanitize_vk_label(cand.name.c_str());
        char enum_buf[512];
        std::snprintf(enum_buf, sizeof(enum_buf),
                      "index=%u device=\"%s\" type=%s api=%u.%u.%u software=%d queue=%d swapchain=%d vk13=%d "
                      "eligible=%d",
                      cand.index, clean_name.c_str(), vulkan_device_type_name(cand.device_type),
                      VK_VERSION_MAJOR(cand.api_version), VK_VERSION_MINOR(cand.api_version),
                      VK_VERSION_PATCH(cand.api_version), cand.is_software_rasterizer ? 1 : 0,
                      cand.has_graphics_present_queue ? 1 : 0, cand.has_swapchain_extension ? 1 : 0,
                      cand.supports_vk13_dynamic_and_sync2 ? 1 : 0, elig ? 1 : 0);
        emit_phase("vulkan_device_enum", true, enum_buf);
        if (elig && !cand.name.empty() &&
            std::find(s.telem.available_gpu_names.begin(), s.telem.available_gpu_names.end(), cand.name) ==
                s.telem.available_gpu_names.end()) {
            s.telem.available_gpu_names.push_back(cand.name);
        }
        candidates.push_back(std::move(cand));
    }

    const VulkanDeviceSelectionResult sel = select_vulkan_physical_device(
        candidates, opts.offscreen, opts.preferred_gpu, opts.preferred_gpu_allow_fallback, opts.failed_gpu_index);
    if (!sel.ok) {
        auto static_reason_msg = [](std::string_view r, VulkanInitFailureKind k) noexcept -> const char* {
            if (r == "no Vulkan GPU available") return "no Vulkan GPU available";
            if (r == "requested --gpu index out of range") return "requested --gpu index out of range";
            if (r == "requested --gpu name matched no Vulkan device") {
                return "requested --gpu name matched no Vulkan device";
            }
            if (r == "selected --gpu device has no graphics/present queue") {
                return "selected --gpu device has no graphics/present queue";
            }
            if (r == "selected --gpu device lacks VK_KHR_swapchain") {
                return "selected --gpu device lacks VK_KHR_swapchain";
            }
            if (r == "all compatible Vulkan devices are older than 1.2") {
                return "all compatible Vulkan devices are older than 1.2";
            }
            if (k == VulkanInitFailureKind::VulkanVersionTooOld) return "Vulkan device version is older than 1.2";
            return "no suitable Vulkan graphics/present device found";
        };
        const char* static_msg = static_reason_msg(sel.reason, sel.failure_kind);
        char detail_buf[512];
        const std::string clean_override = sanitize_vk_label(opts.preferred_gpu.c_str());
        if (sel.failure_kind == VulkanInitFailureKind::VulkanVersionTooOld) {
            if (!opts.preferred_gpu.empty()) {
                std::snprintf(detail_buf, sizeof(detail_buf),
                              "override=\"%s\" detected_api=%u.%u.%u; Vulkan 1.2 or newer is required",
                              clean_override.c_str(), VK_VERSION_MAJOR(sel.highest_rejected_api_version),
                              VK_VERSION_MINOR(sel.highest_rejected_api_version),
                              VK_VERSION_PATCH(sel.highest_rejected_api_version));
            } else {
                std::snprintf(detail_buf, sizeof(detail_buf), "detected_api=%u.%u.%u; Vulkan 1.2 or newer is required",
                              VK_VERSION_MAJOR(sel.highest_rejected_api_version),
                              VK_VERSION_MINOR(sel.highest_rejected_api_version),
                              VK_VERSION_PATCH(sel.highest_rejected_api_version));
            }
            return fail(StatusCode::Unsupported, static_msg, "vulkan_device", sel.failure_kind,
                        sel.highest_rejected_api_version, detail_buf);
        }
        if (!opts.preferred_gpu.empty()) {
            std::snprintf(detail_buf, sizeof(detail_buf), "%s (override=\"%s\")", static_msg, clean_override.c_str());
        } else {
            std::snprintf(detail_buf, sizeof(detail_buf), "%s", static_msg);
        }
        return fail(StatusCode::Unavailable, static_msg, "vulkan_device", sel.failure_kind,
                    sel.highest_rejected_api_version, detail_buf);
    }

    const VulkanPhysicalDeviceCandidate& chosen_cand = candidates[sel.chosen_index];
    s.phys_device = gpus[sel.chosen_index];
    s.queue_family = chosen_cand.queue_family;
    const std::uint32_t selected_ts_valid_bits = chosen_cand.timestamp_valid_bits;
    s.telem.gpu_index = sel.chosen_index;
    s.telem.gpu_selection_reason = sel.reason;
    s.telem.gpu_fallback_used = sel.used_fallback;

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(s.phys_device, &props);
    vkGetPhysicalDeviceMemoryProperties(s.phys_device, &s.mem_props);
    s.max_image_px = props.limits.maxImageDimension2D;
    s.telem.gpu_name = props.deviceName;
    s.telem.api_version = props.apiVersion;
    s.telem.driver_version = props.driverVersion;
    if (props.apiVersion >= VK_API_VERSION_1_2) {
        auto pfn_props2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
            vkGetInstanceProcAddr(s.instance, "vkGetPhysicalDeviceProperties2"));
        if (pfn_props2) {
            auto drv_props =
                vk_init<VkPhysicalDeviceDriverProperties>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES);
            auto props2 = vk_init<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
            props2.pNext = &drv_props;
            pfn_props2(s.phys_device, &props2);
            s.telem.driver_name = drv_props.driverName;
            s.telem.driver_info = drv_props.driverInfo;
        }
    }
    s.telem.offscreen = opts.offscreen;
    s.telem.width = s.extent.width;
    s.telem.height = s.extent.height;
    s.telem.shadow_cubemap_size = s.shadow_size;
    s.timestamp_period_ns = props.limits.timestampPeriod;
    s.telem.device_type = chosen_cand.device_type;
    s.telem.is_software_rasterizer = chosen_cand.is_software_rasterizer;

    const float qprio = 1.0f;
    auto qci = vk_init<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
    qci.queueFamilyIndex = s.queue_family;
    qci.queueCount = 1u;
    qci.pQueuePriorities = &qprio;

    std::vector<const char*> dev_exts;
    if (!opts.offscreen) dev_exts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);

    // Detect VK_EXT_memory_budget for device-local VRAM reporting (§16.3.1)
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

    // Query & enable Vulkan 1.3 Core Dynamic Rendering + Synchronization2 (§14)
    auto vk13_supported =
        vk_init<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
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
    const bool want_vk13 = !opts.force_legacy_render_pass &&
                           (vk13_supported.dynamicRendering == VK_TRUE && vk13_supported.synchronization2 == VK_TRUE);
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
        return fail(StatusCode::BackendFailure, "vkCreateDevice failed", "vulkan_device");
    }
    vkGetDeviceQueue(s.device, s.queue_family, 0u, &s.queue);
    {
        const std::string clean_dev = sanitize_vk_label(s.telem.gpu_name.c_str());
        const std::string clean_drv = sanitize_vk_label(s.telem.driver_name.c_str());
        const std::string clean_info = sanitize_vk_label(s.telem.driver_info.c_str());
        char dev_buf[640];
        if (!opts.preferred_gpu.empty()) {
            const std::string clean_ov = sanitize_vk_label(opts.preferred_gpu.c_str());
            std::snprintf(
                dev_buf, sizeof(dev_buf),
                "index=%u selection=%s fallback=%d saved_gpu=\"%s\" override=\"%s\" device=\"%s\" driver=\"%s\" "
                "driver_info=\"%s\" api=%u.%u.%u device_type=%s software=%d vk13_req=%d",
                s.telem.gpu_index, s.telem.gpu_selection_reason.c_str(), s.telem.gpu_fallback_used ? 1 : 0,
                clean_ov.c_str(), clean_ov.c_str(), clean_dev.c_str(), clean_drv.c_str(), clean_info.c_str(),
                VK_VERSION_MAJOR(s.telem.api_version), VK_VERSION_MINOR(s.telem.api_version),
                VK_VERSION_PATCH(s.telem.api_version), vulkan_device_type_name(s.telem.device_type),
                s.telem.is_software_rasterizer ? 1 : 0, want_vk13 ? 1 : 0);
        } else {
            std::snprintf(
                dev_buf, sizeof(dev_buf),
                "index=%u selection=%s fallback=%d device=\"%s\" driver=\"%s\" driver_info=\"%s\" api=%u.%u.%u "
                "device_type=%s software=%d vk13_req=%d",
                s.telem.gpu_index, s.telem.gpu_selection_reason.c_str(), s.telem.gpu_fallback_used ? 1 : 0,
                clean_dev.c_str(), clean_drv.c_str(), clean_info.c_str(), VK_VERSION_MAJOR(s.telem.api_version),
                VK_VERSION_MINOR(s.telem.api_version), VK_VERSION_PATCH(s.telem.api_version),
                vulkan_device_type_name(s.telem.device_type), s.telem.is_software_rasterizer ? 1 : 0,
                want_vk13 ? 1 : 0);
        }
        emit_phase("vulkan_device", true, dev_buf);
    }
    if (opts.fail_after_device) return fail(StatusCode::BackendFailure, "failure requested by a test", "vulkan_device");

    if (want_vk13) {
        s.pfn_begin_rendering =
            reinterpret_cast<PFN_vkCmdBeginRendering>(vkGetDeviceProcAddr(s.device, "vkCmdBeginRendering"));
        s.pfn_end_rendering =
            reinterpret_cast<PFN_vkCmdEndRendering>(vkGetDeviceProcAddr(s.device, "vkCmdEndRendering"));
        s.pfn_pipeline_barrier2 =
            reinterpret_cast<PFN_vkCmdPipelineBarrier2>(vkGetDeviceProcAddr(s.device, "vkCmdPipelineBarrier2"));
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
        return fail(StatusCode::BackendFailure, "vkCreateCommandPool failed");
    }

    auto cbai = vk_init<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    cbai.commandPool = s.cmd_pool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1u;
    if (vkAllocateCommandBuffers(s.device, &cbai, &s.cmd_buf) != VK_SUCCESS) {
        return fail(StatusCode::BackendFailure, "vkAllocateCommandBuffers failed");
    }

    auto fci = vk_init<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    if (vkCreateFence(s.device, &fci, nullptr, &s.render_fence) != VK_SUCCESS) {
        return fail(StatusCode::BackendFailure, "vkCreateFence failed");
    }
    s.render_fence_in_flight = false;
    if (vkCreateFence(s.device, &fci, nullptr, &s.upload_fence) != VK_SUCCESS) {
        return fail(StatusCode::BackendFailure, "vkCreateFence(upload) failed");
    }
    auto smci = vk_init<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
    if (vkCreateSemaphore(s.device, &smci, nullptr, &s.sem_avail) != VK_SUCCESS) {
        return fail(StatusCode::BackendFailure, "vkCreateSemaphore failed", "vulkan_device");
    }

    if (selected_ts_valid_bits > 0u && s.timestamp_period_ns > 0.0f) {
        auto qpci = vk_init<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
        qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpci.queryCount = 5u;
        if (vkCreateQueryPool(s.device, &qpci, nullptr, &s.ts_query_pool) == VK_SUCCESS) {
            s.telem.has_timestamp_queries = true;
        }
    }

    auto pick_depth_format = [&](std::initializer_list<VkFormat> candidates, VkFormatFeatureFlags req) -> VkFormat {
        for (VkFormat fmt : candidates) {
            VkFormatProperties fp{};
            vkGetPhysicalDeviceFormatProperties(s.phys_device, fmt, &fp);
            if ((fp.optimalTilingFeatures & req) == req) return fmt;
        }
        return VK_FORMAT_UNDEFINED;
    };
    s.depth_format = pick_depth_format(
        {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D16_UNORM},
        VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT);
    if (s.depth_format == VK_FORMAT_UNDEFINED) {
        return fail(StatusCode::Unsupported, "no supported depth attachment format");
    }
    s.shadow_format =
        pick_depth_format({VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT},
                          VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);
    if (s.shadow_format == VK_FORMAT_UNDEFINED) {
        return fail(StatusCode::Unsupported, "no supported shadow cubemap depth format");
    }

    auto to_present_mode = [](VkPresentModeKHR m) noexcept -> VulkanPresentMode {
        switch (m) {
        case VK_PRESENT_MODE_IMMEDIATE_KHR:
            return VulkanPresentMode::Immediate;
        case VK_PRESENT_MODE_MAILBOX_KHR:
            return VulkanPresentMode::Mailbox;
        case VK_PRESENT_MODE_FIFO_KHR:
            return VulkanPresentMode::Fifo;
        case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
            return VulkanPresentMode::FifoRelaxed;
        default:
            return VulkanPresentMode::Unknown;
        }
    };

    auto pick_present_mode = [&](bool vsync) -> VkPresentModeKHR {
        if (vsync) return VK_PRESENT_MODE_FIFO_KHR;
        std::uint32_t pm_n = 0;
        if (vkGetPhysicalDeviceSurfacePresentModesKHR(s.phys_device, s.surface, &pm_n, nullptr) == VK_SUCCESS &&
            pm_n > 0u) {
            std::vector<VkPresentModeKHR> pms(pm_n);
            if (vkGetPhysicalDeviceSurfacePresentModesKHR(s.phys_device, s.surface, &pm_n, pms.data()) == VK_SUCCESS) {
                for (auto m : pms) {
                    if (m == VK_PRESENT_MODE_MAILBOX_KHR) return m;
                }
                for (auto m : pms) {
                    if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) return m;
                }
            }
        }
        return VK_PRESENT_MODE_FIFO_KHR;
    };

    // Swapchain or Offscreen Color Target (§14.1: prefer SRGB, FIFO/VSync, COLOR_ATTACHMENT | TRANSFER_SRC)
    if (!opts.offscreen) {
        VkSurfaceCapabilitiesKHR caps{};
        if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s.phys_device, s.surface, &caps) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed");
        }
        std::uint32_t fmt_n = 0;
        if (vkGetPhysicalDeviceSurfaceFormatsKHR(s.phys_device, s.surface, &fmt_n, nullptr) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "vkGetPhysicalDeviceSurfaceFormatsKHR failed");
        }
        std::vector<VkSurfaceFormatKHR> fmts(fmt_n);
        if (fmt_n > 0u &&
            vkGetPhysicalDeviceSurfaceFormatsKHR(s.phys_device, s.surface, &fmt_n, fmts.data()) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "vkGetPhysicalDeviceSurfaceFormatsKHR data failed");
        }
        VkSurfaceFormatKHR chosen =
            fmts.empty() ? VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR} : fmts[0];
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
            s.extent.width = std::clamp(s.extent.width, caps.minImageExtent.width,
                                        std::max(caps.minImageExtent.width, caps.maxImageExtent.width));
            s.extent.height = std::clamp(s.extent.height, caps.minImageExtent.height,
                                         std::max(caps.minImageExtent.height, caps.maxImageExtent.height));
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

        s.target_supports_transfer_src = ((caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0u);
        s.telem.target_supports_transfer_src = s.target_supports_transfer_src;
        const VkPresentModeKHR pm = pick_present_mode(opts.vsync);
        s.telem.vsync_active = (pm == VK_PRESENT_MODE_FIFO_KHR);
        s.telem.present_mode = to_present_mode(pm);
        s.telem.display_refresh_hz = opts.display_refresh_hz;

        auto sw = vk_init<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
        sw.surface = s.surface;
        sw.minImageCount = img_n;
        sw.imageFormat = chosen.format;
        sw.imageColorSpace = chosen.colorSpace;
        sw.imageExtent = s.extent;
        sw.imageArrayLayers = 1u;
        sw.imageUsage =
            static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) |
            (s.target_supports_transfer_src ? static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
                                            : VkImageUsageFlags{0});
        sw.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sw.preTransform = caps.currentTransform;
        sw.compositeAlpha = comp_alpha;
        sw.presentMode = pm;
        sw.clipped = VK_TRUE;
        if (vkCreateSwapchainKHR(s.device, &sw, nullptr, &s.swapchain) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "vkCreateSwapchainKHR failed");
        }
        std::uint32_t actual_n = 0;
        if (vkGetSwapchainImagesKHR(s.device, s.swapchain, &actual_n, nullptr) != VK_SUCCESS || actual_n == 0u) {
            return fail(StatusCode::BackendFailure, "vkGetSwapchainImagesKHR failed");
        }
        s.target_images.resize(actual_n);
        if (vkGetSwapchainImagesKHR(s.device, s.swapchain, &actual_n, s.target_images.data()) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "vkGetSwapchainImagesKHR data failed");
        }
        s.target_views.resize(actual_n, VK_NULL_HANDLE);
        for (std::uint32_t i = 0; i < actual_n; ++i) {
            auto vi = vk_init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
            vi.image = s.target_images[i];
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = s.color_format;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (vkCreateImageView(s.device, &vi, nullptr, &s.target_views[i]) != VK_SUCCESS) {
                return fail(StatusCode::BackendFailure, "swapchain vkCreateImageView failed", "swapchain");
            }
        }
        s.sem_done_per_image.assign(actual_n, VK_NULL_HANDLE);
        for (std::uint32_t i = 0; i < actual_n; ++i) {
            if (vkCreateSemaphore(s.device, &smci, nullptr, &s.sem_done_per_image[i]) != VK_SUCCESS) {
                return fail(StatusCode::BackendFailure, "swapchain render-done vkCreateSemaphore failed", "swapchain");
            }
        }
        s.telem.swapchain_image_count = actual_n;
        s.swapchain_est_bytes = static_cast<VkDeviceSize>(s.extent.width) * s.extent.height * 4u * actual_n;
        const ScaledExtent2D init_sc =
            compute_scaled_scene_extent(s.extent.width, s.extent.height, s.opts.render_scale_q8);
        {
            char sw_buf[288];
            std::snprintf(sw_buf, sizeof(sw_buf),
                          "mode=swapchain width=%u height=%u scene_width=%u scene_height=%u images=%u srgb=%d vsync=%d "
                          "present_mode=%s display_refresh_hz=%u",
                          s.extent.width, s.extent.height, init_sc.width, init_sc.height, actual_n,
                          s.telem.is_srgb ? 1 : 0, s.telem.vsync_active ? 1 : 0,
                          vulkan_present_mode_name(s.telem.present_mode), s.telem.display_refresh_hz);
            emit_phase("swapchain", true, sw_buf);
        }
    } else {
        if (opts.offscreen_rgba) {
            s.color_format = opts.offscreen_non_srgb ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8G8B8A8_SRGB;
        } else {
            s.color_format = opts.offscreen_non_srgb ? VK_FORMAT_B8G8R8A8_UNORM : VK_FORMAT_B8G8R8A8_SRGB;
        }
        s.telem.is_srgb = !opts.offscreen_non_srgb;
        s.target_supports_transfer_src = true;
        s.telem.target_supports_transfer_src = true;
        s.telem.vsync_active = false;
        s.telem.present_mode = VulkanPresentMode::Offscreen;
        s.telem.display_refresh_hz = 0u;
        s.swapchain_est_bytes = 0u;
        if (!s.create_image_2d(s.extent.width, s.extent.height, s.color_format,
                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                               VK_IMAGE_ASPECT_COLOR_BIT, s.offscreen_color)) {
            return fail(StatusCode::BackendFailure, "offscreen color target failed", "swapchain");
        }
        s.target_images = {s.offscreen_color.image};
        s.target_views = {s.offscreen_color.view};
        s.telem.swapchain_image_count = 1u;
        const ScaledExtent2D init_sc =
            compute_scaled_scene_extent(s.extent.width, s.extent.height, s.opts.render_scale_q8);
        {
            char sw_buf[288];
            std::snprintf(sw_buf, sizeof(sw_buf),
                          "mode=offscreen width=%u height=%u scene_width=%u scene_height=%u images=1 srgb=%d vsync=0 "
                          "present_mode=offscreen display_refresh_hz=0",
                          s.extent.width, s.extent.height, init_sc.width, init_sc.height, s.telem.is_srgb ? 1 : 0);
            emit_phase("swapchain", true, sw_buf);
        }
    }

    // Legacy Shadow, Main & HUD Render Passes (skipped completely when Vulkan 1.3 Dynamic Rendering is active)
    if (!s.use_vk13_dynamic) {
        VkAttachmentDescription att{};
        att.format = s.shadow_format;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        att.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkAttachmentReference dref{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.pDepthStencilAttachment = &dref;
        auto rpi = vk_init<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
        rpi.attachmentCount = 1u;
        rpi.pAttachments = &att;
        rpi.subpassCount = 1u;
        rpi.pSubpasses = &sub;
        bool made = vkCreateRenderPass(s.device, &rpi, nullptr, &s.shadow_render_pass) == VK_SUCCESS;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        made = made && vkCreateRenderPass(s.device, &rpi, nullptr, &s.shadow_again_render_pass) == VK_SUCCESS;
        if (!made) return fail(StatusCode::BackendFailure, "shadow render pass failed");

        VkAttachmentDescription atts[2]{};
        atts[0].format = s.light_format;
        atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        atts[1].format = s.depth_format;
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

        VkSubpassDependency main_deps[2]{};
        main_deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        main_deps[0].dstSubpass = 0u;
        main_deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        main_deps[0].dstStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        main_deps[0].srcAccessMask = 0u;
        main_deps[0].dstAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

        main_deps[1].srcSubpass = 0u;
        main_deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        main_deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        main_deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        main_deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        main_deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        auto mrpi = vk_init<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
        mrpi.attachmentCount = 2u;
        mrpi.pAttachments = atts;
        mrpi.subpassCount = 1u;
        mrpi.pSubpasses = &sub_m;
        mrpi.dependencyCount = 2u;
        mrpi.pDependencies = main_deps;
        if (vkCreateRenderPass(s.device, &mrpi, nullptr, &s.main_render_pass) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "main render pass failed");
        }

        VkAttachmentDescription up_att{};
        up_att.format = s.color_format;
        up_att.samples = VK_SAMPLE_COUNT_1_BIT;
        up_att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        up_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        up_att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        up_att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        up_att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        up_att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference up_cref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription up_sub{};
        up_sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        up_sub.colorAttachmentCount = 1u;
        up_sub.pColorAttachments = &up_cref;
        VkSubpassDependency up_deps[2]{};
        up_deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        up_deps[0].dstSubpass = 0u;
        up_deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        up_deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        up_deps[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
        up_deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        up_deps[1].srcSubpass = 0u;
        up_deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        up_deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        up_deps[1].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        up_deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        up_deps[1].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        auto urpi = vk_init<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
        urpi.attachmentCount = 1u;
        urpi.pAttachments = &up_att;
        urpi.subpassCount = 1u;
        urpi.pSubpasses = &up_sub;
        urpi.dependencyCount = 2u;
        urpi.pDependencies = up_deps;
        if (vkCreateRenderPass(s.device, &urpi, nullptr, &s.tone_render_pass) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "tone render pass failed");
        }

        VkAttachmentDescription hud_att{};
        hud_att.format = s.color_format;
        hud_att.samples = VK_SAMPLE_COUNT_1_BIT;
        hud_att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        hud_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        hud_att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        hud_att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        hud_att.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        hud_att.finalLayout = opts.offscreen ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VkAttachmentReference hud_cref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription hud_sub{};
        hud_sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        hud_sub.colorAttachmentCount = 1u;
        hud_sub.pColorAttachments = &hud_cref;
        VkSubpassDependency hud_deps[2]{};
        hud_deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        hud_deps[0].dstSubpass = 0u;
        hud_deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
        hud_deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        hud_deps[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        hud_deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        hud_deps[1].srcSubpass = 0u;
        hud_deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        hud_deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        hud_deps[1].dstStageMask =
            opts.offscreen ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        hud_deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        hud_deps[1].dstAccessMask =
            opts.offscreen ? static_cast<VkAccessFlags>(VK_ACCESS_TRANSFER_READ_BIT) : VkAccessFlags{0u};
        auto hrpi = vk_init<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
        hrpi.attachmentCount = 1u;
        hrpi.pAttachments = &hud_att;
        hrpi.subpassCount = 1u;
        hrpi.pSubpasses = &hud_sub;
        hrpi.dependencyCount = 2u;
        hrpi.pDependencies = hud_deps;
        if (vkCreateRenderPass(s.device, &hrpi, nullptr, &s.hud_render_pass) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "hud render pass failed");
        }
    }

    if (!s.rebuild_scene_and_hud_targets()) {
        return fail(StatusCode::BackendFailure, "scene/hud render target creation failed");
    }

    // 6-Face Omnidirectional Lantern Depth Cubemap (cleared to 1.0f & transitioned to SHADER_READ_ONLY_OPTIMAL)
    if (!s.build_shadow_cubemap_resources(s.shadow_size)) {
        return fail(StatusCode::BackendFailure, "shadow cubemap resources failed");
    }

    // Samplers
    {
        auto sci = vk_init<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
        sci.magFilter = VK_FILTER_LINEAR;
        sci.minFilter = VK_FILTER_LINEAR;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        if (vkCreateSampler(s.device, &sci, nullptr, &s.linear_sampler) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "linear sampler creation failed");
        }

        sci.magFilter = VK_FILTER_LINEAR;
        sci.minFilter = VK_FILTER_LINEAR;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (vkCreateSampler(s.device, &sci, nullptr, &s.linear_clamp_sampler) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "linear clamp sampler creation failed");
        }

        sci.magFilter = VK_FILTER_NEAREST;
        sci.minFilter = VK_FILTER_NEAREST;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (vkCreateSampler(s.device, &sci, nullptr, &s.nearest_sampler) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "nearest sampler creation failed");
        }

        // Mixes the answers of four places, where the format can do that
        VkFormatProperties fp{};
        vkGetPhysicalDeviceFormatProperties(s.phys_device, s.shadow_format, &fp);
        const bool mixes = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0u;
        sci.magFilter = mixes ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        sci.minFilter = sci.magFilter;
        sci.compareEnable = VK_TRUE;
        sci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        if (vkCreateSampler(s.device, &sci, nullptr, &s.shadow_sampler) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "shadow sampler creation failed");
        }
    }

    // Descriptor Pool & Layouts (§14.1)
    {
        VkDescriptorPoolSize ps[3] = {
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16u},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4u},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2u},
        };
        auto dpci = vk_init<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
        dpci.maxSets = 6u;
        dpci.poolSizeCount = 3u;
        dpci.pPoolSizes = ps;
        if (vkCreateDescriptorPool(s.device, &dpci, nullptr, &s.desc_pool) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "descriptor pool creation failed");
        }

        VkDescriptorSetLayoutBinding mb[6]{};
        mb[0] = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        mb[1] = {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        mb[2] = {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        mb[3] = {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        mb[4] = {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        mb[5] = {5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        auto mdci = vk_init<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        mdci.bindingCount = 6u;
        mdci.pBindings = mb;
        if (vkCreateDescriptorSetLayout(s.device, &mdci, nullptr, &s.main_dsl) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "main descriptor set layout failed");
        }

        VkDescriptorSetLayoutBinding hb{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                        nullptr};
        auto hdci = vk_init<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        hdci.bindingCount = 1u;
        hdci.pBindings = &hb;
        if (vkCreateDescriptorSetLayout(s.device, &hdci, nullptr, &s.hud_dsl) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "hud descriptor set layout failed");
        }

        constexpr VkShaderStageFlags eye_and_tone = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutBinding tb[2]{};
        tb[0] = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, eye_and_tone, nullptr};
        tb[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, eye_and_tone, nullptr};
        auto tdci = vk_init<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        tdci.bindingCount = 2u;
        tdci.pBindings = tb;
        if (vkCreateDescriptorSetLayout(s.device, &tdci, nullptr, &s.tone_dsl) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "tone descriptor set layout failed");
        }

        auto dsai = vk_init<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        dsai.descriptorPool = s.desc_pool;
        dsai.descriptorSetCount = 1u;
        dsai.pSetLayouts = &s.main_dsl;
        if (vkAllocateDescriptorSets(s.device, &dsai, &s.main_ds) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "main descriptor set alloc failed");
        }
        dsai.pSetLayouts = &s.hud_dsl;
        if (vkAllocateDescriptorSets(s.device, &dsai, &s.hud_ds) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "hud descriptor set alloc failed");
        }
        dsai.pSetLayouts = &s.tone_dsl;
        if (vkAllocateDescriptorSets(s.device, &dsai, &s.tone_ds) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "tone descriptor set alloc failed");
        }
    }

    // Create default 1x1 PBR textures, 512x512 glyph atlas, SceneLights UBO, and per-chunk instance offset VBO
    {
        if (!s.create_buffer(sizeof(SceneLightsUbo), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, s.lights_ubo,
                             true)) {
            return fail(StatusCode::BackendFailure, "lights UBO creation failed");
        }
        if (!s.create_buffer(sizeof(EyeState), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, s.eye_state,
                             true)) {
            return fail(StatusCode::BackendFailure, "eye state buffer creation failed");
        }
        const EyeState shut{};
        std::memcpy(s.eye_state.mapped, &shut, sizeof(shut));
        if (!s.create_buffer(4096u, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             s.instance_offset_vbo, true)) {
            return fail(StatusCode::BackendFailure, "instance offset VBO creation failed");
        }
        const std::array<float, 3> zero_off{0.0f, 0.0f, 0.0f};
        std::memcpy(s.instance_offset_vbo.mapped, zero_off.data(), sizeof(zero_off));

        const std::uint8_t def_aa[4] = {196, 192, 188, 255};
        const std::uint8_t def_nm[4] = {128, 128, 196, 0};
        if (!s.upload_texture_2d(s.albedo_ao_tex, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, def_aa, 4) ||
            !s.upload_texture_2d(s.normal_rm_tex, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, def_nm, 4)) {
            return fail(StatusCode::BackendFailure, "default PBR texture upload failed");
        }

        text::GlyphAtlas512 default_atlas;
        if (!s.upload_texture_2d(s.glyph_atlas_tex, text::GlyphAtlas512::kAtlasSize, text::GlyphAtlas512::kAtlasSize,
                                 VK_FORMAT_R8_UNORM, default_atlas.r8_pixels().data(),
                                 default_atlas.r8_pixels().size())) {
            return fail(StatusCode::BackendFailure, "default glyph atlas upload failed");
        }
        s.uploaded_atlas_gen = 0;

        if (!s.build_reflected_texture()) return fail(StatusCode::BackendFailure, "table of reflection failed");
        s.update_main_descriptors();
        s.update_hud_descriptors();
        s.update_tone_descriptors();
    }

    const VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    auto dyn_ci = vk_init<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
    dyn_ci.dynamicStateCount = 2u;
    dyn_ci.pDynamicStates = dyn_states;

    // Pipelines: 1) Shadow Cubemap, 2) Main GGX 3D Presentation, 3) 2D HUD Atlas Overlay
    {
        // 1. Shadow Cubemap Pipeline
        VkPushConstantRange spcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                 sizeof(ShadowPushConstants)};
        auto spl = vk_init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        spl.pushConstantRangeCount = 1u;
        spl.pPushConstantRanges = &spcr;
        if (vkCreatePipelineLayout(s.device, &spl, nullptr, &s.shadow_pipe_layout) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "shadow pipeline layout failed");
        }

        VkShaderModule sv = s.make_shader(spirv::kSpirv_shadow_cube_vert, spirv::kSpirv_shadow_cube_vert_size_bytes);
        VkShaderModule sf = s.make_shader(spirv::kSpirv_shadow_cube_frag, spirv::kSpirv_shadow_cube_frag_size_bytes);
        if (!sv || !sf) {
            if (sv) vkDestroyShaderModule(s.device, sv, nullptr);
            if (sf) vkDestroyShaderModule(s.device, sf, nullptr);
            return fail(StatusCode::BackendFailure, "shadow shader module failed");
        }
        VkPipelineShaderStageCreateInfo stg[2]{};
        stg[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  nullptr,
                  0,
                  VK_SHADER_STAGE_VERTEX_BIT,
                  sv,
                  "main",
                  nullptr};
        stg[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  nullptr,
                  0,
                  VK_SHADER_STAGE_FRAGMENT_BIT,
                  sf,
                  "main",
                  nullptr};

        VkVertexInputBindingDescription vbd[2] = {
            {0, sizeof(GpuPresentationVertex), VK_VERTEX_INPUT_RATE_VERTEX},
            {1, sizeof(float) * 3u, VK_VERTEX_INPUT_RATE_INSTANCE},
        };
        VkVertexInputAttributeDescription vad[3] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
            {1, 1, VK_FORMAT_R32G32B32_SFLOAT, 0},
            {2, 0, VK_FORMAT_R32G32B32_SFLOAT, 32},
        };
        auto vi =
            vk_init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
        vi.vertexBindingDescriptionCount = 2u;
        vi.pVertexBindingDescriptions = vbd;
        vi.vertexAttributeDescriptionCount = 3u;
        vi.pVertexAttributeDescriptions = vad;
        auto ia = vk_init<VkPipelineInputAssemblyStateCreateInfo>(
            VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0, 0, static_cast<float>(s.shadow_size), static_cast<float>(s.shadow_size), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, {s.shadow_size, s.shadow_size}};
        auto vps = vk_init<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
        vps.viewportCount = 1u;
        vps.pViewports = &vp;
        vps.scissorCount = 1u;
        vps.pScissors = &sc;
        auto rs =
            vk_init<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        auto ms =
            vk_init<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        auto ds =
            vk_init<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS;

        auto sh_dyn_info = vk_init<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
        sh_dyn_info.depthAttachmentFormat = s.shadow_format;

        auto pci = vk_init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
        if (s.use_vk13_dynamic) pci.pNext = &sh_dyn_info;
        pci.stageCount = 2u;
        pci.pStages = stg;
        pci.pVertexInputState = &vi;
        pci.pInputAssemblyState = &ia;
        pci.pViewportState = &vps;
        pci.pRasterizationState = &rs;
        pci.pMultisampleState = &ms;
        pci.pDepthStencilState = &ds;
        pci.pDynamicState = &dyn_ci;
        pci.layout = s.shadow_pipe_layout;
        pci.renderPass = s.use_vk13_dynamic ? VK_NULL_HANDLE : s.shadow_render_pass;
        const VkResult sr = vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1u, &pci, nullptr, &s.shadow_pipeline);
        vkDestroyShaderModule(s.device, sv, nullptr);
        vkDestroyShaderModule(s.device, sf, nullptr);
        if (sr != VK_SUCCESS) return fail(StatusCode::BackendFailure, "shadow pipeline failed");
    }

    auto main_dyn_info = vk_init<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
    main_dyn_info.colorAttachmentCount = 1u;
    main_dyn_info.pColorAttachmentFormats = &s.light_format;
    main_dyn_info.depthAttachmentFormat = s.depth_format;

    {
        // 2. Main GGX 3D Presentation Pipeline
        VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstants)};
        auto pl = vk_init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        pl.setLayoutCount = 1u;
        pl.pSetLayouts = &s.main_dsl;
        pl.pushConstantRangeCount = 1u;
        pl.pPushConstantRanges = &pcr;
        if (vkCreatePipelineLayout(s.device, &pl, nullptr, &s.main_pipe_layout) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "main pipeline layout failed");
        }

        VkShaderModule mv = s.make_shader(spirv::kSpirv_presentation_vert, spirv::kSpirv_presentation_vert_size_bytes);
        VkShaderModule mf = s.make_shader(spirv::kSpirv_presentation_frag, spirv::kSpirv_presentation_frag_size_bytes);
        if (!mv || !mf) {
            if (mv) vkDestroyShaderModule(s.device, mv, nullptr);
            if (mf) vkDestroyShaderModule(s.device, mf, nullptr);
            return fail(StatusCode::BackendFailure, "main shader module failed");
        }
        VkPipelineShaderStageCreateInfo stg[2]{};
        stg[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  nullptr,
                  0,
                  VK_SHADER_STAGE_VERTEX_BIT,
                  mv,
                  "main",
                  nullptr};
        stg[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  nullptr,
                  0,
                  VK_SHADER_STAGE_FRAGMENT_BIT,
                  mf,
                  "main",
                  nullptr};

        VkVertexInputBindingDescription vbd[2] = {
            {0, sizeof(GpuPresentationVertex), VK_VERTEX_INPUT_RATE_VERTEX},
            {1, sizeof(float) * 3u, VK_VERTEX_INPUT_RATE_INSTANCE},
        };
        VkVertexInputAttributeDescription vad[5] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12},
            {2, 0, VK_FORMAT_R32G32_SFLOAT, 24},   {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 32},
            {4, 1, VK_FORMAT_R32G32B32_SFLOAT, 0},
        };
        auto vi =
            vk_init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
        vi.vertexBindingDescriptionCount = 2u;
        vi.pVertexBindingDescriptions = vbd;
        vi.vertexAttributeDescriptionCount = 5u;
        vi.pVertexAttributeDescriptions = vad;
        auto ia = vk_init<VkPipelineInputAssemblyStateCreateInfo>(
            VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0, 0, static_cast<float>(s.extent.width), static_cast<float>(s.extent.height), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, s.extent};
        auto vps = vk_init<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
        vps.viewportCount = 1u;
        vps.pViewports = &vp;
        vps.scissorCount = 1u;
        vps.pScissors = &sc;
        auto rs =
            vk_init<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE; // Cavern walls & double-sided foliage render cleanly
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        auto ms =
            vk_init<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        auto ds =
            vk_init<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS;
        VkPipelineColorBlendAttachmentState cba{};
        cba.colorWriteMask = 0u; // Depth-only pre-pass: zero color writes, fills Hi-Z before GGX shading
        auto cb =
            vk_init<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
        cb.attachmentCount = 1u;
        cb.pAttachments = &cba;

        auto pci = vk_init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
        if (s.use_vk13_dynamic) pci.pNext = &main_dyn_info;
        pci.stageCount = 1u; // Vertex-only pre-pass (presentation.vert)
        pci.pStages = stg;
        pci.pVertexInputState = &vi;
        pci.pInputAssemblyState = &ia;
        pci.pViewportState = &vps;
        pci.pRasterizationState = &rs;
        pci.pMultisampleState = &ms;
        pci.pDepthStencilState = &ds;
        pci.pColorBlendState = &cb;
        pci.pDynamicState = &dyn_ci;
        pci.layout = s.main_pipe_layout;
        pci.renderPass = s.use_vk13_dynamic ? VK_NULL_HANDLE : s.main_render_pass;
        const VkResult dpr =
            vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1u, &pci, nullptr, &s.depth_prepass_pipeline);

        // Main Cook-Torrance GGX shading pass: Early-Z rejects all occluded cave fragments (1.0x overdraw)
        pci.stageCount = 2u;
        ds.depthWriteEnable = VK_FALSE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        cba.colorWriteMask = 0xFu;
        const VkResult mr = vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1u, &pci, nullptr, &s.main_pipeline);
        vkDestroyShaderModule(s.device, mv, nullptr);
        vkDestroyShaderModule(s.device, mf, nullptr);
        if (dpr != VK_SUCCESS || mr != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "main GGX / depth prepass pipeline failed");
        }
    }

    {
        // 3. 2D HUD Atlas Pipeline (§15.5: depthTestEnable=FALSE, SRC_ALPHA / ONE_MINUS_SRC_ALPHA)
        auto pl = vk_init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        pl.setLayoutCount = 1u;
        pl.pSetLayouts = &s.hud_dsl;
        if (vkCreatePipelineLayout(s.device, &pl, nullptr, &s.hud_pipe_layout) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "hud pipeline layout failed");
        }

        VkShaderModule hv = s.make_shader(spirv::kSpirv_hud_vert, spirv::kSpirv_hud_vert_size_bytes);
        VkShaderModule hf = s.make_shader(spirv::kSpirv_hud_frag, spirv::kSpirv_hud_frag_size_bytes);
        if (!hv || !hf) {
            if (hv) vkDestroyShaderModule(s.device, hv, nullptr);
            if (hf) vkDestroyShaderModule(s.device, hf, nullptr);
            return fail(StatusCode::BackendFailure, "hud shader module failed");
        }
        VkPipelineShaderStageCreateInfo stg[2]{};
        stg[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  nullptr,
                  0,
                  VK_SHADER_STAGE_VERTEX_BIT,
                  hv,
                  "main",
                  nullptr};
        stg[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  nullptr,
                  0,
                  VK_SHADER_STAGE_FRAGMENT_BIT,
                  hf,
                  "main",
                  nullptr};

        VkVertexInputBindingDescription vbd{0, sizeof(HudVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription vad[3] = {
            {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
            {1, 0, VK_FORMAT_R32G32_SFLOAT, 8},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16},
        };
        auto vi =
            vk_init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
        vi.vertexBindingDescriptionCount = 1u;
        vi.pVertexBindingDescriptions = &vbd;
        vi.vertexAttributeDescriptionCount = 3u;
        vi.pVertexAttributeDescriptions = vad;
        auto ia = vk_init<VkPipelineInputAssemblyStateCreateInfo>(
            VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0, 0, static_cast<float>(s.extent.width), static_cast<float>(s.extent.height), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, s.extent};
        auto vps = vk_init<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
        vps.viewportCount = 1u;
        vps.pViewports = &vp;
        vps.scissorCount = 1u;
        vps.pScissors = &sc;
        auto rs =
            vk_init<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        auto ms =
            vk_init<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        auto ds =
            vk_init<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
        ds.depthTestEnable = VK_FALSE;
        ds.depthWriteEnable = VK_FALSE;
        VkPipelineColorBlendAttachmentState cba{};
        cba.blendEnable = VK_TRUE;
        cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cba.colorBlendOp = VK_BLEND_OP_ADD;
        cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cba.alphaBlendOp = VK_BLEND_OP_ADD;
        cba.colorWriteMask = 0xFu;
        auto cb =
            vk_init<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
        cb.attachmentCount = 1u;
        cb.pAttachments = &cba;

        auto hud_dyn_info = vk_init<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
        hud_dyn_info.colorAttachmentCount = 1u;
        hud_dyn_info.pColorAttachmentFormats = &s.color_format;
        hud_dyn_info.depthAttachmentFormat = VK_FORMAT_UNDEFINED;

        auto pci = vk_init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
        if (s.use_vk13_dynamic) pci.pNext = &hud_dyn_info;
        pci.stageCount = 2u;
        pci.pStages = stg;
        pci.pVertexInputState = &vi;
        pci.pInputAssemblyState = &ia;
        pci.pViewportState = &vps;
        pci.pRasterizationState = &rs;
        pci.pMultisampleState = &ms;
        pci.pDepthStencilState = &ds;
        pci.pColorBlendState = &cb;
        pci.pDynamicState = &dyn_ci;
        pci.layout = s.hud_pipe_layout;
        pci.renderPass = s.use_vk13_dynamic ? VK_NULL_HANDLE : s.hud_render_pass;
        const VkResult hr = vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1u, &pci, nullptr, &s.hud_pipeline);
        vkDestroyShaderModule(s.device, hv, nullptr);
        vkDestroyShaderModule(s.device, hf, nullptr);
        if (hr != VK_SUCCESS) return fail(StatusCode::BackendFailure, "hud pipeline failed");
    }

    {
        // 4. Fullscreen tone pipeline: the light of the scene -> exposure, tone curve, scaling -> the target (§14.5)
        VkPushConstantRange upcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0u, sizeof(TonePushConstants)};
        auto pl = vk_init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        pl.setLayoutCount = 1u;
        pl.pSetLayouts = &s.tone_dsl;
        pl.pushConstantRangeCount = 1u;
        pl.pPushConstantRanges = &upcr;
        if (vkCreatePipelineLayout(s.device, &pl, nullptr, &s.tone_pipe_layout) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "tone pipeline layout failed");
        }

        VkShaderModule uv = s.make_shader(spirv::kSpirv_fullscreen_vert, spirv::kSpirv_fullscreen_vert_size_bytes);
        VkShaderModule uf = s.make_shader(spirv::kSpirv_tone_frag, spirv::kSpirv_tone_frag_size_bytes);
        if (!uv || !uf) {
            if (uv) vkDestroyShaderModule(s.device, uv, nullptr);
            if (uf) vkDestroyShaderModule(s.device, uf, nullptr);
            return fail(StatusCode::BackendFailure, "tone shader module failed");
        }
        VkPipelineShaderStageCreateInfo stg[2]{};
        stg[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  nullptr,
                  0,
                  VK_SHADER_STAGE_VERTEX_BIT,
                  uv,
                  "main",
                  nullptr};
        stg[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  nullptr,
                  0,
                  VK_SHADER_STAGE_FRAGMENT_BIT,
                  uf,
                  "main",
                  nullptr};
        auto vi =
            vk_init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
        auto ia = vk_init<VkPipelineInputAssemblyStateCreateInfo>(
            VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0, 0, static_cast<float>(s.extent.width), static_cast<float>(s.extent.height), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, s.extent};
        auto vps = vk_init<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
        vps.viewportCount = 1u;
        vps.pViewports = &vp;
        vps.scissorCount = 1u;
        vps.pScissors = &sc;
        auto rs =
            vk_init<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        auto ms =
            vk_init<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        auto ds =
            vk_init<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
        ds.depthTestEnable = VK_FALSE;
        ds.depthWriteEnable = VK_FALSE;
        VkPipelineColorBlendAttachmentState cba{};
        cba.blendEnable = VK_FALSE;
        cba.colorWriteMask = 0xFu;
        auto cb =
            vk_init<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
        cb.attachmentCount = 1u;
        cb.pAttachments = &cba;

        auto up_dyn_info = vk_init<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
        up_dyn_info.colorAttachmentCount = 1u;
        up_dyn_info.pColorAttachmentFormats = &s.color_format;
        up_dyn_info.depthAttachmentFormat = VK_FORMAT_UNDEFINED;

        auto pci = vk_init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
        if (s.use_vk13_dynamic) pci.pNext = &up_dyn_info;
        pci.stageCount = 2u;
        pci.pStages = stg;
        pci.pVertexInputState = &vi;
        pci.pInputAssemblyState = &ia;
        pci.pViewportState = &vps;
        pci.pRasterizationState = &rs;
        pci.pMultisampleState = &ms;
        pci.pDepthStencilState = &ds;
        pci.pColorBlendState = &cb;
        pci.pDynamicState = &dyn_ci;
        pci.layout = s.tone_pipe_layout;
        pci.renderPass = s.use_vk13_dynamic ? VK_NULL_HANDLE : s.tone_render_pass;
        const VkResult ur = vkCreateGraphicsPipelines(s.device, VK_NULL_HANDLE, 1u, &pci, nullptr, &s.tone_pipeline);
        vkDestroyShaderModule(s.device, uv, nullptr);
        vkDestroyShaderModule(s.device, uf, nullptr);
        if (ur != VK_SUCCESS) return fail(StatusCode::BackendFailure, "tone pipeline failed");
    }

    {
        // 5. What the eye is used to, from a histogram of the light (§14.5)
        VkPushConstantRange epcr{VK_SHADER_STAGE_COMPUTE_BIT, 0u, sizeof(EyePushConstants)};
        auto pl = vk_init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        pl.setLayoutCount = 1u;
        pl.pSetLayouts = &s.tone_dsl;
        pl.pushConstantRangeCount = 1u;
        pl.pPushConstantRanges = &epcr;
        if (vkCreatePipelineLayout(s.device, &pl, nullptr, &s.eye_pipe_layout) != VK_SUCCESS) {
            return fail(StatusCode::BackendFailure, "eye pipeline layout failed");
        }
        VkShaderModule cs = s.make_shader(spirv::kSpirv_eye_comp, spirv::kSpirv_eye_comp_size_bytes);
        if (!cs) return fail(StatusCode::BackendFailure, "eye shader module failed");
        auto ci = vk_init<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    nullptr,
                    0,
                    VK_SHADER_STAGE_COMPUTE_BIT,
                    cs,
                    "main",
                    nullptr};
        ci.layout = s.eye_pipe_layout;
        const VkResult er = vkCreateComputePipelines(s.device, VK_NULL_HANDLE, 1u, &ci, nullptr, &s.eye_pipeline);
        vkDestroyShaderModule(s.device, cs, nullptr);
        if (er != VK_SUCCESS) return fail(StatusCode::BackendFailure, "eye pipeline failed");
    }

    s.telem.upscale_filter = s.opts.upscale_filter;
    s.sync_vram_telemetry();
    s.ok = true;
    return kStatusOk;
}

void VulkanRenderer::shutdown() {
    if (!impl_) return;
    auto& s = *impl_;
    if (s.device) {
        vkDeviceWaitIdle(s.device);
        s.flush_retired_chunk_buffers();
        for (auto& [k, cm] : s.chunk_meshes) {
            (void)k;
            s.destroy_buffer(cm.vbo);
            s.destroy_buffer(cm.ibo);
        }
        s.chunk_meshes.clear();
        s.destroy_buffer(s.instance_offset_vbo);
        s.destroy_buffer(s.world_vbo);
        s.destroy_buffer(s.world_ibo);
        s.destroy_buffer(s.hud_vbo);
        s.destroy_buffer(s.lights_ubo);
        s.destroy_buffer(s.eye_state);
        s.destroy_image(s.albedo_ao_tex);
        s.destroy_image(s.normal_rm_tex);
        s.destroy_image(s.glyph_atlas_tex);
        s.destroy_image(s.reflected_tex);
        s.destroy_scene_and_hud_targets();

        if (s.eye_pipeline) vkDestroyPipeline(s.device, s.eye_pipeline, nullptr);
        if (s.eye_pipe_layout) vkDestroyPipelineLayout(s.device, s.eye_pipe_layout, nullptr);
        if (s.tone_pipeline) vkDestroyPipeline(s.device, s.tone_pipeline, nullptr);
        if (s.tone_pipe_layout) vkDestroyPipelineLayout(s.device, s.tone_pipe_layout, nullptr);
        if (s.hud_pipeline) vkDestroyPipeline(s.device, s.hud_pipeline, nullptr);
        if (s.hud_pipe_layout) vkDestroyPipelineLayout(s.device, s.hud_pipe_layout, nullptr);
        if (s.main_pipeline) vkDestroyPipeline(s.device, s.main_pipeline, nullptr);
        if (s.depth_prepass_pipeline) vkDestroyPipeline(s.device, s.depth_prepass_pipeline, nullptr);
        if (s.main_pipe_layout) vkDestroyPipelineLayout(s.device, s.main_pipe_layout, nullptr);
        if (s.shadow_pipeline) vkDestroyPipeline(s.device, s.shadow_pipeline, nullptr);
        if (s.shadow_pipe_layout) vkDestroyPipelineLayout(s.device, s.shadow_pipe_layout, nullptr);

        if (s.desc_pool) vkDestroyDescriptorPool(s.device, s.desc_pool, nullptr);
        if (s.main_dsl) vkDestroyDescriptorSetLayout(s.device, s.main_dsl, nullptr);
        if (s.tone_dsl) vkDestroyDescriptorSetLayout(s.device, s.tone_dsl, nullptr);
        if (s.hud_dsl) vkDestroyDescriptorSetLayout(s.device, s.hud_dsl, nullptr);
        if (s.linear_sampler) vkDestroySampler(s.device, s.linear_sampler, nullptr);
        if (s.linear_clamp_sampler) vkDestroySampler(s.device, s.linear_clamp_sampler, nullptr);
        if (s.nearest_sampler) vkDestroySampler(s.device, s.nearest_sampler, nullptr);

        s.destroy_shadow_cubemap_resources();
        if (s.shadow_render_pass) vkDestroyRenderPass(s.device, s.shadow_render_pass, nullptr);
        if (s.shadow_again_render_pass) vkDestroyRenderPass(s.device, s.shadow_again_render_pass, nullptr);
        if (s.shadow_sampler) vkDestroySampler(s.device, s.shadow_sampler, nullptr);

        if (s.opts.offscreen) {
            s.destroy_image(s.offscreen_color);
        } else {
            for (auto v : s.target_views)
                if (v) vkDestroyImageView(s.device, v, nullptr);
            if (s.swapchain) vkDestroySwapchainKHR(s.device, s.swapchain, nullptr);
        }
        if (s.hud_render_pass) vkDestroyRenderPass(s.device, s.hud_render_pass, nullptr);
        if (s.tone_render_pass) vkDestroyRenderPass(s.device, s.tone_render_pass, nullptr);
        if (s.main_render_pass) vkDestroyRenderPass(s.device, s.main_render_pass, nullptr);
        if (s.ts_query_pool) vkDestroyQueryPool(s.device, s.ts_query_pool, nullptr);
        if (s.render_fence) vkDestroyFence(s.device, s.render_fence, nullptr);
        if (s.upload_fence) vkDestroyFence(s.device, s.upload_fence, nullptr);
        s.render_fence_in_flight = false;
        if (s.sem_avail) vkDestroySemaphore(s.device, s.sem_avail, nullptr);
        for (VkSemaphore sem : s.sem_done_per_image) {
            if (sem) vkDestroySemaphore(s.device, sem, nullptr);
        }
        s.sem_done_per_image.clear();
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

Status VulkanRenderer::reconfigure_shadow_cubemap(std::uint32_t shadow_cubemap_size) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    if (shadow_cubemap_size == 0u || shadow_cubemap_size > 2048u) {
        return Status{StatusCode::InvalidArgument, "shadow cubemap size must be in [1, 2048]"};
    }
    auto& s = *impl_;
    if (shadow_cubemap_size == s.shadow_size && s.lamp_cube.image != VK_NULL_HANDLE) return kStatusOk;
    s.wait_render_fence_if_in_flight();
    vkDeviceWaitIdle(s.device);
    if (!s.build_shadow_cubemap_resources(shadow_cubemap_size)) {
        // Atomic rollback in build_shadow_cubemap_resources preserves the prior valid cubemap & descriptors (D13)
        return Status{StatusCode::BackendFailure, "failed to rebuild shadow cubemap; previous cubemap retained"};
    }
    s.opts.shadow_cubemap_size = shadow_cubemap_size;
    s.update_main_descriptors();
    return kStatusOk;
}

Status VulkanRenderer::set_render_scale(std::uint16_t render_scale_q8) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    auto& s = *impl_;
    const std::uint16_t clamped = static_cast<std::uint16_t>(std::clamp<std::uint32_t>(render_scale_q8, 128u, 256u));
    if (clamped == s.telem.render_scale_q8) {
        s.opts.render_scale_q8 = clamped;
        return kStatusOk;
    }
    s.wait_render_fence_if_in_flight();
    vkDeviceWaitIdle(s.device);
    if (!s.rebuild_scene_and_hud_targets(clamped)) {
        return Status{StatusCode::BackendFailure,
                      "failed to rebuild scene/hud targets for render scale; previous targets retained"};
    }
    return kStatusOk;
}

Status VulkanRenderer::set_upscale_filter(RenderUpscaleFilter filter) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    auto& s = *impl_;
    s.wait_render_fence_if_in_flight();
    s.opts.upscale_filter = filter;
    s.telem.upscale_filter = filter;
    return kStatusOk;
}

Status VulkanRenderer::set_vsync(bool enabled) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    auto& s = *impl_;
    if (s.opts.vsync == enabled) return kStatusOk;
    s.opts.vsync = enabled;
    if (s.opts.offscreen) {
        s.telem.vsync_active = false;
        return kStatusOk;
    }
    return resize(s.extent.width, s.extent.height);
}

Status VulkanRenderer::upload_chunk_mesh(RenderChunkMeshKey key, std::uint64_t generation,
                                         const std::vector<GpuPresentationVertex>& vertices,
                                         const std::vector<std::uint32_t>& indices) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    if (vertices.empty() || indices.empty()) {
        evict_chunk_mesh(key);
        return kStatusOk;
    }
    auto& s = *impl_;
    auto it = s.chunk_meshes.find(key);
    if (it != s.chunk_meshes.end() && generation != 0u && it->second.generation == generation) {
        return kStatusOk;
    }
    if (it != s.chunk_meshes.end()) {
        // Defer retiring replaced buffers until the next render fence wait so uploads never stall mid-frame.
        if (it->second.vbo.buffer != VK_NULL_HANDLE || it->second.vbo.memory != VK_NULL_HANDLE) {
            s.retired_chunk_buffers.push_back(it->second.vbo);
            it->second.vbo = VkBufferRes{};
        }
        if (it->second.ibo.buffer != VK_NULL_HANDLE || it->second.ibo.memory != VK_NULL_HANDLE) {
            s.retired_chunk_buffers.push_back(it->second.ibo);
            it->second.ibo = VkBufferRes{};
        }
    }
    ChunkMeshGpu cm{};
    const VkDeviceSize vbytes = static_cast<VkDeviceSize>(vertices.size()) * sizeof(GpuPresentationVertex);
    const VkDeviceSize ibytes = static_cast<VkDeviceSize>(indices.size()) * sizeof(std::uint32_t);
    if (!s.create_static_buffer(vertices.data(), vbytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, cm.vbo) ||
        !s.create_static_buffer(indices.data(), ibytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, cm.ibo)) {
        s.destroy_buffer(cm.vbo);
        s.destroy_buffer(cm.ibo);
        if (it != s.chunk_meshes.end()) s.chunk_meshes.erase(it);
        s.sync_vram_telemetry();
        return Status{StatusCode::BackendFailure, "static chunk mesh GPU upload failed"};
    }
    cm.index_count = static_cast<std::uint32_t>(indices.size());
    cm.generation = generation;
    cm.box = {{vertices[0].x, vertices[0].y, vertices[0].z}, {vertices[0].x, vertices[0].y, vertices[0].z}};
    for (const auto& v : vertices) {
        cm.box.lo = {std::min(cm.box.lo[0], v.x), std::min(cm.box.lo[1], v.y), std::min(cm.box.lo[2], v.z)};
        cm.box.hi = {std::max(cm.box.hi[0], v.x), std::max(cm.box.hi[1], v.y), std::max(cm.box.hi[2], v.z)};
    }
    s.chunk_meshes[key] = cm;
    s.sync_vram_telemetry();
    return kStatusOk;
}

void VulkanRenderer::evict_chunk_mesh(RenderChunkMeshKey key) {
    if (!initialized()) return;
    auto& s = *impl_;
    auto it = s.chunk_meshes.find(key);
    if (it == s.chunk_meshes.end()) return;
    if (it->second.vbo.buffer != VK_NULL_HANDLE || it->second.vbo.memory != VK_NULL_HANDLE) {
        s.retired_chunk_buffers.push_back(it->second.vbo);
        it->second.vbo = VkBufferRes{};
    }
    if (it->second.ibo.buffer != VK_NULL_HANDLE || it->second.ibo.memory != VK_NULL_HANDLE) {
        s.retired_chunk_buffers.push_back(it->second.ibo);
        it->second.ibo = VkBufferRes{};
    }
    s.chunk_meshes.erase(it);
    s.sync_vram_telemetry();
}

void VulkanRenderer::clear_chunk_meshes() {
    if (!initialized()) return;
    auto& s = *impl_;
    if (s.chunk_meshes.empty() && s.retired_chunk_buffers.empty()) return;
    s.wait_render_fence_if_in_flight();
    s.flush_retired_chunk_buffers();
    for (auto& [k, cm] : s.chunk_meshes) {
        (void)k;
        s.destroy_buffer(cm.vbo);
        s.destroy_buffer(cm.ibo);
    }
    s.chunk_meshes.clear();
    s.sync_vram_telemetry();
}

bool VulkanRenderer::has_chunk_mesh(RenderChunkMeshKey key, std::uint64_t generation) const noexcept {
    if (!initialized()) return false;
    const auto it = impl_->chunk_meshes.find(key);
    if (it == impl_->chunk_meshes.end()) return false;
    return (generation == 0u) || (it->second.generation == generation);
}

std::size_t VulkanRenderer::uploaded_chunk_count() const noexcept {
    return impl_ ? impl_->chunk_meshes.size() : 0u;
}

Status VulkanRenderer::resize(std::uint32_t width, std::uint32_t height) {
    if (!initialized()) return Status{StatusCode::Unavailable, "renderer not initialized"};
    const Status es = validate_resize_extent(width, height);
    if (!es.ok()) return es;
    auto& s = *impl_;
    const std::uint32_t w = std::max(64u, width);
    const std::uint32_t h = std::max(64u, height);
    if (w == s.extent.width && h == s.extent.height && s.opts.offscreen) return kStatusOk;

    // Query surface capabilities BEFORE destroying framebuffers/depth/target_views so minimized windows
    // leave all existing resources intact (AP7-B12).
    VkSurfaceCapabilitiesKHR caps{};
    if (!s.opts.offscreen) {
        if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s.phys_device, s.surface, &caps) != VK_SUCCESS) {
            return Status{StatusCode::BackendFailure, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed"};
        }
        if (caps.currentExtent.width == 0u || caps.currentExtent.height == 0u) {
            return Status{StatusCode::Unavailable, "surface minimized (zero extent)"};
        }
    }

    vkDeviceWaitIdle(s.device);
    s.flush_retired_chunk_buffers();
    s.destroy_scene_and_hud_targets();

    if (s.opts.offscreen) {
        s.extent = {w, h};
        if (!s.create_image_2d(s.extent.width, s.extent.height, s.color_format,
                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                               VK_IMAGE_ASPECT_COLOR_BIT, s.offscreen_color)) {
            return Status{StatusCode::BackendFailure, "offscreen resize color target failed"};
        }
        s.target_images = {s.offscreen_color.image};
        s.target_views = {s.offscreen_color.view};
        s.target_supports_transfer_src = true;
        s.telem.target_supports_transfer_src = true;
        s.swapchain_est_bytes = 0u;
    } else {
        for (auto v : s.target_views)
            if (v) vkDestroyImageView(s.device, v, nullptr);
        s.target_views.clear();
        VkSwapchainKHR old_swapchain = s.swapchain;

        if (caps.currentExtent.width != 0xFFFFFFFFu) {
            s.extent = caps.currentExtent;
        } else {
            s.extent = {std::clamp(w, caps.minImageExtent.width, caps.maxImageExtent.width),
                        std::clamp(h, caps.minImageExtent.height, caps.maxImageExtent.height)};
        }
        std::uint32_t img_n = std::max(2u, caps.minImageCount);
        if (caps.maxImageCount > 0 && img_n > caps.maxImageCount) img_n = caps.maxImageCount;

        VkColorSpaceKHR cspace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        std::uint32_t fmt_n = 0;
        if (vkGetPhysicalDeviceSurfaceFormatsKHR(s.phys_device, s.surface, &fmt_n, nullptr) == VK_SUCCESS &&
            fmt_n > 0u) {
            std::vector<VkSurfaceFormatKHR> fmts(fmt_n);
            if (vkGetPhysicalDeviceSurfaceFormatsKHR(s.phys_device, s.surface, &fmt_n, fmts.data()) == VK_SUCCESS) {
                for (const auto& f : fmts) {
                    if (f.format == s.color_format) {
                        cspace = f.colorSpace;
                        break;
                    }
                }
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

        VkPresentModeKHR pm = VK_PRESENT_MODE_FIFO_KHR;
        if (!s.opts.vsync) {
            std::uint32_t pm_n = 0;
            if (vkGetPhysicalDeviceSurfacePresentModesKHR(s.phys_device, s.surface, &pm_n, nullptr) == VK_SUCCESS &&
                pm_n > 0u) {
                std::vector<VkPresentModeKHR> pms(pm_n);
                if (vkGetPhysicalDeviceSurfacePresentModesKHR(s.phys_device, s.surface, &pm_n, pms.data()) ==
                    VK_SUCCESS) {
                    for (auto m : pms) {
                        if (m == VK_PRESENT_MODE_MAILBOX_KHR) {
                            pm = m;
                            break;
                        }
                    }
                    if (pm == VK_PRESENT_MODE_FIFO_KHR) {
                        for (auto m : pms) {
                            if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) {
                                pm = m;
                                break;
                            }
                        }
                    }
                }
            }
        }
        s.telem.vsync_active = (pm == VK_PRESENT_MODE_FIFO_KHR);
        switch (pm) {
        case VK_PRESENT_MODE_IMMEDIATE_KHR:
            s.telem.present_mode = VulkanPresentMode::Immediate;
            break;
        case VK_PRESENT_MODE_MAILBOX_KHR:
            s.telem.present_mode = VulkanPresentMode::Mailbox;
            break;
        case VK_PRESENT_MODE_FIFO_KHR:
            s.telem.present_mode = VulkanPresentMode::Fifo;
            break;
        case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
            s.telem.present_mode = VulkanPresentMode::FifoRelaxed;
            break;
        default:
            s.telem.present_mode = VulkanPresentMode::Unknown;
            break;
        }
        s.telem.display_refresh_hz = s.opts.display_refresh_hz;
        s.target_supports_transfer_src = ((caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0u);
        s.telem.target_supports_transfer_src = s.target_supports_transfer_src;

        auto sw = vk_init<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
        sw.surface = s.surface;
        sw.minImageCount = img_n;
        sw.imageFormat = s.color_format;
        sw.imageColorSpace = cspace;
        sw.imageExtent = s.extent;
        sw.imageArrayLayers = 1u;
        sw.imageUsage =
            static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) |
            (s.target_supports_transfer_src ? static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
                                            : VkImageUsageFlags{0});
        sw.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sw.preTransform = caps.currentTransform;
        sw.compositeAlpha = comp_alpha;
        sw.presentMode = pm;
        sw.clipped = VK_TRUE;
        sw.oldSwapchain = old_swapchain;
        const VkResult swr = vkCreateSwapchainKHR(s.device, &sw, nullptr, &s.swapchain);
        if (old_swapchain) vkDestroySwapchainKHR(s.device, old_swapchain, nullptr);
        if (swr != VK_SUCCESS) {
            s.swapchain = VK_NULL_HANDLE;
            return Status{StatusCode::BackendFailure, "swapchain resize failed"};
        }

        std::uint32_t actual_n = 0;
        if (vkGetSwapchainImagesKHR(s.device, s.swapchain, &actual_n, nullptr) != VK_SUCCESS || actual_n == 0u) {
            return Status{StatusCode::BackendFailure, "swapchain resize images failed"};
        }
        s.target_images.resize(actual_n);
        if (vkGetSwapchainImagesKHR(s.device, s.swapchain, &actual_n, s.target_images.data()) != VK_SUCCESS) {
            return Status{StatusCode::BackendFailure, "swapchain resize image query failed"};
        }
        s.target_views.resize(actual_n, VK_NULL_HANDLE);
        for (std::uint32_t i = 0; i < actual_n; ++i) {
            auto vi = vk_init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
            vi.image = s.target_images[i];
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = s.color_format;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (vkCreateImageView(s.device, &vi, nullptr, &s.target_views[i]) != VK_SUCCESS) {
                return Status{StatusCode::BackendFailure, "swapchain resize image view failed"};
            }
        }
        for (VkSemaphore sem : s.sem_done_per_image) {
            if (sem) vkDestroySemaphore(s.device, sem, nullptr);
        }
        s.sem_done_per_image.assign(actual_n, VK_NULL_HANDLE);
        auto smci = vk_init<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
        for (std::uint32_t i = 0; i < actual_n; ++i) {
            if (vkCreateSemaphore(s.device, &smci, nullptr, &s.sem_done_per_image[i]) != VK_SUCCESS) {
                return Status{StatusCode::BackendFailure, "swapchain resize render-done semaphore failed"};
            }
        }
        s.telem.swapchain_image_count = actual_n;
        s.swapchain_est_bytes = static_cast<VkDeviceSize>(s.extent.width) * s.extent.height * 4u * actual_n;
    }

    if (!s.rebuild_scene_and_hud_targets()) {
        return Status{StatusCode::BackendFailure, "resize scene/hud targets failed"};
    }

    s.last_image_index = 0;
    s.sync_vram_telemetry();
    return kStatusOk;
}

} // namespace islwe::render
