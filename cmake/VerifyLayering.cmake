# Configure-time enforcement of ISLWE's strict acyclic dependency layers,
# #include boundaries, and headless / shipping-UI isolation invariants (§2.2).
#
# Engine libraries (17 static targets across 8 strict layers, 0..7):
#   Layer 0: islwe_core             (libs/L0_core)
#   Layer 1: islwe_math, islwe_config (libs/L1_math, libs/L1_config)
#   Layer 2: islwe_geometry         (libs/L2_geometry)
#   Layer 3: islwe_world            (libs/L3_world)
#   Layer 4: islwe_generation, islwe_persistence, islwe_physics, islwe_navigation (libs/L4_*)
#   Layer 5: islwe_simulation, islwe_media (libs/L5_*)
#   Layer 6: islwe_audio, islwe_text, islwe_platform, islwe_release_support (libs/L6_*)
#   Layer 7: islwe_render_vk, islwe_tools_common (libs/L7_*)
#
# Application-support static libraries (2 static targets in Layer 8):
#   Layer 8: islwe_debug_deck (libs/L7_render_vk), islwe_runtime (libs/L8_runtime)

function(_islwe_target_layer target_name out_var)
    if(target_name STREQUAL "islwe_core")
        set(_lvl 0)
    elseif(target_name MATCHES "^(islwe_math|islwe_config)$")
        set(_lvl 1)
    elseif(target_name STREQUAL "islwe_geometry")
        set(_lvl 2)
    elseif(target_name STREQUAL "islwe_world")
        set(_lvl 3)
    elseif(target_name MATCHES "^(islwe_generation|islwe_persistence|islwe_physics|islwe_navigation)$")
        set(_lvl 4)
    elseif(target_name MATCHES "^(islwe_simulation|islwe_media)$")
        set(_lvl 5)
    elseif(target_name MATCHES "^(islwe_audio|islwe_text|islwe_platform|islwe_release_support)$")
        set(_lvl 6)
    elseif(target_name MATCHES "^(islwe_render_vk|islwe_tools_common)$")
        set(_lvl 7)
    elseif(target_name MATCHES "^(islwe_debug_deck|islwe_runtime)$")
        set(_lvl 8)
    else()
        set(_lvl -1)
    endif()
    set(${out_var} ${_lvl} PARENT_SCOPE)
endfunction()

function(_islwe_header_layer header_subdir out_var)
    if(header_subdir STREQUAL "core")
        set(_lvl 0)
    elseif(header_subdir MATCHES "^(math|config)$")
        set(_lvl 1)
    elseif(header_subdir STREQUAL "geometry")
        set(_lvl 2)
    elseif(header_subdir STREQUAL "world")
        set(_lvl 3)
    elseif(header_subdir MATCHES "^(generation|persistence|physics|navigation)$")
        set(_lvl 4)
    elseif(header_subdir MATCHES "^(simulation|media)$")
        set(_lvl 5)
    elseif(header_subdir MATCHES "^(audio|text|platform|release)$")
        set(_lvl 6)
    elseif(header_subdir MATCHES "^(render|ui|tools)$")
        set(_lvl 7)
    else()
        set(_lvl -1)
    endif()
    set(${out_var} ${_lvl} PARENT_SCOPE)
endfunction()

function(_islwe_normalize_dep raw_dep out_var)
    if(raw_dep MATCHES "^ISLWE::Vulkan$")
        set(_norm "ISLWE::Vulkan")
    elseif(raw_dep MATCHES "^ISLWE::(.+)$")
        set(_norm "islwe_${CMAKE_MATCH_1}")
    else()
        set(_norm "${raw_dep}")
    endif()
    set(${out_var} "${_norm}" PARENT_SCOPE)
endfunction()

function(_islwe_verify_include_boundaries)
    set(_lib_specs
        "L0_core:0:core:headless"
        "L1_math:1:math:headless"
        "L1_config:1:config:headless"
        "L2_geometry:2:geometry:normal"
        "L3_world:3:world:headless"
        "L4_generation:4:generation:headless"
        "L4_persistence:4:persistence:normal"
        "L4_physics:4:physics:normal"
        "L4_navigation:4:navigation:normal"
        "L5_simulation:5:simulation:headless"
        "L5_media:5:media:normal"
        "L6_audio:6:audio:audio_ring0"
        "L6_text:6:text:normal"
        "L6_platform:6:platform:normal"
        "L6_release_support:6:release:normal"
        "L7_render_vk:7:render|ui:normal"
        "L7_tools_common:7:tools:normal"
    )
    set(_forbidden_inc_re
        "^[ \\t]*#[ \\t]*include[ \\t]*[\"<](vulkan(/vulkan)?\\.h|SDL3/|Jolt/|manifold/|Recast\\.h|meshoptimizer\\.h|mysofa\\.h|ft2build\\.h|hb\\.h|alsa/|wayland-client|xcb/xcb\\.h)"
    )

    foreach(_spec IN LISTS _lib_specs)
        string(REPLACE ":" ";" _parts "${_spec}")
        list(GET _parts 0 _dir)
        list(GET _parts 1 _lvl)
        list(GET _parts 2 _own_sub)
        list(GET _parts 3 _isolation)

        file(GLOB_RECURSE _files
            "${CMAKE_SOURCE_DIR}/libs/${_dir}/*.hpp"
            "${CMAKE_SOURCE_DIR}/libs/${_dir}/*.cpp"
            "${CMAKE_SOURCE_DIR}/libs/${_dir}/*.h"
        )
        foreach(_f IN LISTS _files)
            file(STRINGS "${_f}" _inc_lines REGEX "^[ \\t]*#[ \\t]*include[ \\t]*[\"<]")
            foreach(_line IN LISTS _inc_lines)
                if(_line MATCHES "#[ \\t]*include[ \\t]*[\"<]islwe/([a-z_]+)/")
                    set(_inc_sub "${CMAKE_MATCH_1}")
                    _islwe_header_layer("${_inc_sub}" _inc_lvl)
                    if(_inc_lvl GREATER_EQUAL 0)
                        if(_inc_lvl GREATER _lvl)
                            message(FATAL_ERROR
                                "ISLWE #include layering violation (§2.2): ${_f} (Layer ${_lvl}) includes 'islwe/${_inc_sub}/' (Layer ${_inc_lvl}).")
                        elseif(_inc_lvl EQUAL _lvl AND NOT _inc_sub MATCHES "^(${_own_sub})$")
                            message(FATAL_ERROR
                                "ISLWE intra-layer #include violation (§2.2): ${_f} (${_dir}, Layer ${_lvl}) includes sibling 'islwe/${_inc_sub}/'.")
                        endif()
                    endif()
                endif()
                if(_isolation STREQUAL "headless" AND _line MATCHES "${_forbidden_inc_re}")
                    message(FATAL_ERROR
                        "ISLWE headless/Ring-0 #include violation (§2.2 #2): ${_f} must not include external/platform header in line: ${_line}")
                elseif(_isolation STREQUAL "audio_ring0" AND _line MATCHES "^[ \\t]*#[ \\t]*include[ \\t]*[\"<](vulkan(/vulkan)?\\.h|SDL3/|Jolt/|manifold/|Recast\\.h|mysofa\\.h|ft2build\\.h|hb\\.h|wayland-client|xcb/xcb\\.h)")
                    # Note: L6_audio retains temporary v2.3.3 ALSA output until Phase 9 (3.7.0) moves audio I/O to L6_platform/SDL3.
                    message(FATAL_ERROR
                        "ISLWE audio Ring-0 #include violation (§2.2 #2): ${_f} must not include external/graphics/nav/font header in line: ${_line}")
                endif()
            endforeach()
        endforeach()
    endforeach()

    file(GLOB_RECURSE _hl_files
        "${CMAKE_SOURCE_DIR}/apps/islwe_headless/*.hpp"
        "${CMAKE_SOURCE_DIR}/apps/islwe_headless/*.cpp"
    )
    foreach(_f IN LISTS _hl_files)
        file(STRINGS "${_f}" _inc_lines REGEX "^[ \\t]*#[ \\t]*include[ \\t]*[\"<]")
        foreach(_line IN LISTS _inc_lines)
            if(_line MATCHES "${_forbidden_inc_re}")
                message(FATAL_ERROR
                    "ISLWE headless app #include violation (§2.2 #2): ${_f} must not include: ${_line}")
            endif()
        endforeach()
    endforeach()

    # Ring-1 zstd isolation (§1.4 #8): ONLY libs/L4_persistence/src/zstd_codec.cpp may include zstd headers
    file(GLOB_RECURSE _all_first_party_files
        "${CMAKE_SOURCE_DIR}/libs/*.hpp"
        "${CMAKE_SOURCE_DIR}/libs/*.cpp"
        "${CMAKE_SOURCE_DIR}/libs/*.h"
        "${CMAKE_SOURCE_DIR}/libs/*.c"
        "${CMAKE_SOURCE_DIR}/apps/*.hpp"
        "${CMAKE_SOURCE_DIR}/apps/*.cpp"
        "${CMAKE_SOURCE_DIR}/apps/*.h"
        "${CMAKE_SOURCE_DIR}/apps/*.c"
    )
    foreach(_f IN LISTS _all_first_party_files)
        if(_f MATCHES "libs/L4_persistence/src/zstd_codec\\.cpp$")
            continue()
        endif()
        file(STRINGS "${_f}" _zstd_incs REGEX "^[ \\t]*#[ \\t]*include[ \\t]*[\"<](zstd|zstd_errors)\\.h[\">]")
        if(_zstd_incs)
            message(FATAL_ERROR
                "ISLWE Ring-1 zstd isolation violation (§1.4 #8): ${_f} must NOT include zstd headers directly (only libs/L4_persistence/src/zstd_codec.cpp may).")
        endif()
    endforeach()

    # Ring-1 meshoptimizer isolation (§1.4 #7): ONLY libs/L2_geometry/src/cluster_dag.cpp may include meshoptimizer.h
    foreach(_f IN LISTS _all_first_party_files)
        if(_f MATCHES "libs/L2_geometry/src/cluster_dag\\.cpp$")
            continue()
        endif()
        file(STRINGS "${_f}" _meshopt_incs REGEX "^[ \\t]*#[ \\t]*include[ \\t]*[\"<]meshoptimizer\\.h[\">]")
        if(_meshopt_incs)
            message(FATAL_ERROR
                "ISLWE Ring-1 meshoptimizer isolation violation (§1.4 #7): ${_f} must NOT include meshoptimizer.h directly (only libs/L2_geometry/src/cluster_dag.cpp may).")
        endif()
    endforeach()

    file(GLOB_RECURSE _game_files
        "${CMAKE_SOURCE_DIR}/apps/islwe_game/*.hpp"
        "${CMAKE_SOURCE_DIR}/apps/islwe_game/*.cpp"
    )
    foreach(_f IN LISTS _game_files)
        file(STRINGS "${_f}" _inc_lines REGEX "^[ \\t]*#[ \\t]*include[ \\t]*[\"<]islwe/ui/immediate_deck\\.hpp")
        if(_inc_lines)
            message(FATAL_ERROR
                "ISLWE shipping UI #include violation (§2.2 #3): ${_f} must NEVER include immediate_deck.hpp.")
        endif()
    endforeach()
endfunction()

function(islwe_verify_target_layering)
    set(_all_libs
        islwe_core
        islwe_math islwe_config
        islwe_geometry
        islwe_world
        islwe_generation islwe_persistence islwe_physics islwe_navigation
        islwe_simulation islwe_media
        islwe_audio islwe_text islwe_platform islwe_release_support
        islwe_render_vk islwe_tools_common
        islwe_debug_deck islwe_runtime
    )
    set(_forbidden_for_headless
        ISLWE::Vulkan
        islwe_render_vk
        islwe_debug_deck
        islwe_platform
        islwe_audio
    )

    foreach(_tgt IN LISTS _all_libs)
        if(NOT TARGET ${_tgt})
            continue()
        endif()
        _islwe_target_layer("${_tgt}" _tgt_layer)
        set(_deps "")
        get_target_property(_ll ${_tgt} LINK_LIBRARIES)
        get_target_property(_ill ${_tgt} INTERFACE_LINK_LIBRARIES)
        if(_ll)
            list(APPEND _deps ${_ll})
        endif()
        if(_ill)
            list(APPEND _deps ${_ill})
        endif()
        list(REMOVE_DUPLICATES _deps)

        foreach(_raw IN LISTS _deps)
            _islwe_normalize_dep("${_raw}" _dep)
            _islwe_target_layer("${_dep}" _dep_layer)

            # Strict acyclic rule: Layer L may depend ONLY on Layers < L
            if(_dep_layer GREATER_EQUAL 0 AND _dep_layer GREATER_EQUAL _tgt_layer)
                message(FATAL_ERROR
                    "ISLWE layering violation: ${_tgt} (Layer ${_tgt_layer}) links ${_dep} (Layer ${_dep_layer}). "
                    "Libraries may only depend on strictly lower layers.")
            endif()

            # Headless purity rule: Layers 0..5 must not depend on Vulkan, platform, or audio
            if(_tgt_layer LESS_EQUAL 5)
                list(FIND _forbidden_for_headless "${_dep}" _forb_idx)
                if(NOT _forb_idx EQUAL -1)
                    message(FATAL_ERROR
                        "ISLWE headless isolation violation: ${_tgt} (Layer ${_tgt_layer}) must not depend on ${_dep}.")
                endif()
            endif()

            # Renderer isolation rule: islwe_render_vk must not depend on islwe_media or islwe_simulation
            if(_tgt STREQUAL "islwe_render_vk" AND (_dep STREQUAL "islwe_media" OR _dep STREQUAL "islwe_simulation"))
                message(FATAL_ERROR
                    "ISLWE renderer isolation violation: islwe_render_vk must not depend on ${_dep}.")
            endif()

            # Ring-1 zstd linkage isolation: ONLY islwe_persistence may link islwe_vendor_zstd
            if(_dep STREQUAL "islwe_vendor_zstd" AND NOT _tgt STREQUAL "islwe_persistence")
                message(FATAL_ERROR
                    "ISLWE Ring-1 zstd linkage violation (§1.4 #8): ${_tgt} must NOT link islwe_vendor_zstd.")
            endif()

            # Ring-1 meshoptimizer linkage isolation: ONLY islwe_geometry may link islwe_vendor_meshoptimizer
            if(_dep STREQUAL "islwe_vendor_meshoptimizer" AND NOT _tgt STREQUAL "islwe_geometry")
                message(FATAL_ERROR
                    "ISLWE Ring-1 meshoptimizer linkage violation (§1.4 #7): ${_tgt} must NOT link islwe_vendor_meshoptimizer.")
            endif()
        endforeach()
    endforeach()

    # Shipping game UI isolation: islwe_game must NEVER link islwe_debug_deck
    if(TARGET islwe_game)
        get_target_property(_game_deps islwe_game LINK_LIBRARIES)
        foreach(_raw IN LISTS _game_deps)
            _islwe_normalize_dep("${_raw}" _dep)
            if(_dep STREQUAL "islwe_debug_deck")
                message(FATAL_ERROR
                    "ISLWE shipping UI violation: islwe_game must NEVER link islwe_debug_deck.")
            endif()
        endforeach()
    endif()

    # Headless CLI isolation: islwe_headless must NEVER link Vulkan, platform, audio, or render targets
    if(TARGET islwe_headless)
        get_target_property(_hl_deps islwe_headless LINK_LIBRARIES)
        foreach(_raw IN LISTS _hl_deps)
            _islwe_normalize_dep("${_raw}" _dep)
            list(FIND _forbidden_for_headless "${_dep}" _forb_idx)
            if(NOT _forb_idx EQUAL -1)
                message(FATAL_ERROR
                    "ISLWE headless executable violation: islwe_headless must not link ${_dep}.")
            endif()
        endforeach()
    endif()

    _islwe_verify_include_boundaries()
    message(STATUS "ISLWE layering, #include boundary & isolation invariants verified.")
endfunction()
