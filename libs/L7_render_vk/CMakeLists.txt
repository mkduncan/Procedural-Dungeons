set(_spv_dir "${CMAKE_CURRENT_BINARY_DIR}/generated_spirv")

islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_cube.vert"  "${_spv_dir}/shadow_cube_vert_spv.hpp"  "kSpirv_shadow_cube_vert"  "none")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_cube.frag"  "${_spv_dir}/shadow_cube_frag_spv.hpp"  "kSpirv_shadow_cube_frag"  "none")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/presentation.vert" "${_spv_dir}/presentation_vert_spv.hpp" "kSpirv_presentation_vert" "none")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/presentation.frag" "${_spv_dir}/presentation_frag_spv.hpp" "kSpirv_presentation_frag" "0:0,0:1,0:2,0:3,0:4,0:5")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/hud.vert"          "${_spv_dir}/hud_vert_spv.hpp"          "kSpirv_hud_vert"          "none")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/hud.frag"          "${_spv_dir}/hud_frag_spv.hpp"          "kSpirv_hud_frag"          "0:0")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/fullscreen.vert"   "${_spv_dir}/fullscreen_vert_spv.hpp"   "kSpirv_fullscreen_vert"   "none")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/tone.frag"         "${_spv_dir}/tone_frag_spv.hpp"         "kSpirv_tone_frag"         "0:0,0:1")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/eye.comp"          "${_spv_dir}/eye_comp_spv.hpp"          "kSpirv_eye_comp"          "0:0,0:1")

set(_gen_headers
    "${_spv_dir}/shadow_cube_vert_spv.hpp"
    "${_spv_dir}/shadow_cube_frag_spv.hpp"
    "${_spv_dir}/presentation_vert_spv.hpp"
    "${_spv_dir}/presentation_frag_spv.hpp"
    "${_spv_dir}/hud_vert_spv.hpp"
    "${_spv_dir}/hud_frag_spv.hpp"
    "${_spv_dir}/fullscreen_vert_spv.hpp"
    "${_spv_dir}/tone_frag_spv.hpp"
    "${_spv_dir}/eye_comp_spv.hpp"
)

add_library(islwe_render_vk STATIC
    src/renderer_init.cpp
    src/renderer_frame.cpp
    src/renderer_lights.cpp
    ${_gen_headers}
)
add_library(ISLWE::render_vk ALIAS islwe_render_vk)
target_include_directories(islwe_render_vk
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${_spv_dir}"
)
# Strictly no dependency on islwe_media or islwe_simulation (§2.2)
target_link_libraries(islwe_render_vk PUBLIC ISLWE::core ISLWE::text ISLWE::platform ISLWE::render_types ISLWE::hud_canvas ISLWE::Vulkan)
islwe_configure_target(islwe_render_vk)

if(UNIX AND NOT APPLE)
    if(ISLWE_XCB_INCLUDE_DIR AND EXISTS "${ISLWE_VULKAN_INCLUDE_DIR}/vulkan/vulkan_xcb.h")
        target_compile_definitions(islwe_render_vk PRIVATE VK_USE_PLATFORM_XCB_KHR)
        target_include_directories(islwe_render_vk PRIVATE "${ISLWE_XCB_INCLUDE_DIR}")
    endif()
    if(ISLWE_WAYLAND_ENABLED AND ISLWE_WAYLAND_INCLUDE_DIR AND EXISTS "${ISLWE_VULKAN_INCLUDE_DIR}/vulkan/vulkan_wayland.h")
        target_compile_definitions(islwe_render_vk PRIVATE VK_USE_PLATFORM_WAYLAND_KHR)
        target_include_directories(islwe_render_vk PRIVATE "${ISLWE_WAYLAND_INCLUDE_DIR}")
    endif()
endif()
