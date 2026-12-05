# Configure-time enforcement of ISLWE's strict acyclic dependency layers
# and headless / shipping-UI isolation invariants.
#
# Engine libraries (17 static targets across 8 strict layers, 0..7):
#   Layer 0: islwe_core
#   Layer 1: islwe_math, islwe_config
#   Layer 2: islwe_geometry
#   Layer 3: islwe_world
#   Layer 4: islwe_generation, islwe_persistence, islwe_physics, islwe_navigation
#   Layer 5: islwe_simulation, islwe_media
#   Layer 6: islwe_audio, islwe_text, islwe_platform, islwe_release_support
#   Layer 7: islwe_render_vk, islwe_tools_common
#
# Application-support static libraries (2 static targets in Layer 8):
#   Layer 8: islwe_debug_deck, islwe_infinite_streamer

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
    elseif(target_name MATCHES "^(islwe_debug_deck|islwe_infinite_streamer)$")
        set(_lvl 8)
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
        islwe_debug_deck islwe_infinite_streamer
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

    message(STATUS "ISLWE layering & isolation invariants verified.")
endfunction()
