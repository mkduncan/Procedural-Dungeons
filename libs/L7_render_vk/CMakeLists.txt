set(_spv_dir "${CMAKE_CURRENT_BINARY_DIR}/generated_spirv")

islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_cube.vert"  "${_spv_dir}/shadow_cube_vert_spv.hpp"  "kSpirv_shadow_cube_vert"  "none")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_cube.frag"  "${_spv_dir}/shadow_cube_frag_spv.hpp"  "kSpirv_shadow_cube_frag"  "none")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/presentation.vert" "${_spv_dir}/presentation_vert_spv.hpp" "kSpirv_presentation_vert" "none")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/presentation.frag" "${_spv_dir}/presentation_frag_spv.hpp" "kSpirv_presentation_frag" "0:0,0:1,0:2,0:3")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/hud.vert"          "${_spv_dir}/hud_vert_spv.hpp"          "kSpirv_hud_vert"          "none")
islwe_compile_spirv_header("${CMAKE_CURRENT_SOURCE_DIR}/shaders/hud.frag"          "${_spv_dir}/hud_frag_spv.hpp"          "kSpirv_hud_frag"          "0:0")

set(_gen_headers
    "${_spv_dir}/shadow_cube_vert_spv.hpp"
    "${_spv_dir}/shadow_cube_frag_spv.hpp"
    "${_spv_dir}/presentation_vert_spv.hpp"
    "${_spv_dir}/presentation_frag_spv.hpp"
    "${_spv_dir}/hud_vert_spv.hpp"
    "${_spv_dir}/hud_frag_spv.hpp"
)

add_library(islwe_render_vk STATIC
    src/renderer_init.cpp
    src/renderer_frame.cpp
    ${_gen_headers}
)
add_library(ISLWE::render_vk ALIAS islwe_render_vk)
target_include_directories(islwe_render_vk
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${_spv_dir}"
)
# Strictly no dependency on islwe_media or islwe_simulation (§2.2)
target_link_libraries(islwe_render_vk PUBLIC ISLWE::core ISLWE::text ISLWE::platform ISLWE::render_types ISLWE::Vulkan)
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

# Separate developer/editor debug UI library (ImmediateDeck) — NEVER linked by islwe_game (§2.2 #7, §15.5.1 #3)
add_library(islwe_debug_deck STATIC
    src/immediate_deck.cpp
)
add_library(ISLWE::debug_deck ALIAS islwe_debug_deck)
target_include_directories(islwe_debug_deck PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_debug_deck PUBLIC ISLWE::render_vk ISLWE::text)
islwe_configure_target(islwe_debug_deck)
