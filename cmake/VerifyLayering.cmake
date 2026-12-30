# Configure-time enforcement of ISLWE's strict acyclic dependency layers,
# #include boundaries, Ring-0 isolation, and shipping-UI isolation invariants (§1.4, §2.2).
# Also supports standalone negative self-test mode:
#   cmake -DISLWE_TEST_LAYERING_NEGATIVE=ON -P cmake/VerifyLayering.cmake

function(_islwe_target_layer target_name out_var)
    if(target_name MATCHES "^(islwe_core|islwe_generated_tables)$")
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
    elseif(target_name MATCHES "^(islwe_render_types|islwe_hud_canvas|islwe_render_vk|islwe_tools_common)$")
        set(_lvl 7)
    elseif(target_name MATCHES "^(islwe_debug_deck|islwe_runtime)$")
        set(_lvl 8)
    else()
        set(_lvl -1)
    endif()
    set(${out_var} ${_lvl} PARENT_SCOPE)
endfunction()

function(_islwe_target_own_dir target_name out_var)
    if(target_name STREQUAL "islwe_core")
        set(_d "L0_core")
    elseif(target_name STREQUAL "islwe_math")
        set(_d "L1_math")
    elseif(target_name STREQUAL "islwe_config")
        set(_d "L1_config")
    elseif(target_name STREQUAL "islwe_geometry")
        set(_d "L2_geometry")
    elseif(target_name STREQUAL "islwe_world")
        set(_d "L3_world")
    elseif(target_name STREQUAL "islwe_generation")
        set(_d "L4_generation")
    elseif(target_name STREQUAL "islwe_persistence")
        set(_d "L4_persistence")
    elseif(target_name STREQUAL "islwe_physics")
        set(_d "L4_physics")
    elseif(target_name STREQUAL "islwe_navigation")
        set(_d "L4_navigation")
    elseif(target_name STREQUAL "islwe_simulation")
        set(_d "L5_simulation")
    elseif(target_name STREQUAL "islwe_media")
        set(_d "L5_media")
    elseif(target_name STREQUAL "islwe_audio")
        set(_d "L6_audio")
    elseif(target_name STREQUAL "islwe_text")
        set(_d "L6_text")
    elseif(target_name STREQUAL "islwe_platform")
        set(_d "L6_platform")
    elseif(target_name STREQUAL "islwe_release_support")
        set(_d "L6_release_support")
    elseif(target_name MATCHES "^(islwe_render_vk|islwe_render_types|islwe_hud_canvas)$")
        set(_d "L7_render_vk")
    elseif(target_name MATCHES "^(islwe_tools_common|islwe_debug_deck)$")
        set(_d "L7_tools_common")
    elseif(target_name STREQUAL "islwe_runtime")
        set(_d "L8_runtime")
    else()
        set(_d "")
    endif()
    set(${out_var} "${_d}" PARENT_SCOPE)
endfunction()

function(_islwe_header_layer header_subdir out_var)
    if(header_subdir MATCHES "^(core|tables)$")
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
    elseif(header_subdir MATCHES "^(audio|text|platform|release_support)$")
        set(_lvl 6)
    elseif(header_subdir MATCHES "^(render|ui|tools)$")
        set(_lvl 7)
    elseif(header_subdir STREQUAL "runtime")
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

set(_ISLWE_RING0_TARGETS
    islwe_core
    islwe_math
    islwe_config
    islwe_world
    islwe_generation
    islwe_persistence
    islwe_simulation
    islwe_release_support
    islwe_tools_common
)
set(_ISLWE_FORBIDDEN_FOR_HEADLESS
    ISLWE::Vulkan
    islwe_render_vk
    islwe_hud_canvas
    islwe_debug_deck
    islwe_platform
    islwe_audio
    glslang
    shaderc
)
set(_ISLWE_PROHIBITED_EXT_RE
    "(^|[^a-z]|lib)(glslang|shaderc|raylib|imgui|icu4c|icuuc|icui18n|entt|shewchuk|lz4|cgal|ffmpeg|avcodec|avformat|avutil|swscale|cuda|cudart|optix|luajit|lua|quickjs|v8|duktape|python)([^a-z]|$)|predicates\\.c"
)
set(_ISLWE_FORBIDDEN_HEADLESS_INC_RE
    "^[ \t]*#[ \t]*include[ \t]*[\"<](vulkan(/vulkan)?\\.h|volk\\.h|vk_mem_alloc\\.h|SDL3/|Jolt/|manifold/|Recast\\.h|Detour[A-Za-z0-9_]*\\.h|meshoptimizer\\.h|ktx\\.h|mysofa\\.h|ft2build\\.h|freetype/|hb\\.h|harfbuzz/|alsa/|wayland-client|xcb/xcb\\.h|sapi\\.h|audioclient\\.h|mmdeviceapi\\.h)"
)
set(_ISLWE_FORBIDDEN_AUDIO_RING0_INC_RE
    "^[ \t]*#[ \t]*include[ \t]*[\"<](vulkan(/vulkan)?\\.h|volk\\.h|vk_mem_alloc\\.h|SDL3/|Jolt/|manifold/|Recast\\.h|Detour[A-Za-z0-9_]*\\.h|meshoptimizer\\.h|ktx\\.h|mysofa\\.h|ft2build\\.h|freetype/|hb\\.h|harfbuzz/|wayland-client|xcb/xcb\\.h)"
)

function(_islwe_check_prohibited_include_line file_path line out_err)
    set(_err "")
    string(TOLOWER "${line}" _line_low)
    if(_line_low MATCHES "^[ \t]*#[ \t]*include[ \t]*[\"<]([^\">]+)[\">]")
        set(_inc_path "${CMAKE_MATCH_1}")
        if(_inc_path MATCHES "(^|/)(raylib\\.h|imgui\\.h|unicode/u[a-z0-9_]+\\.h|entt/|predicates\\.c|shewchuk|lz4(hc)?\\.h|cgal/|libav(codec|format|util)/|libswscale/|cuda(_runtime)?\\.h|optix\\.h|lua(jit)?\\.h|lauxlib\\.h|quickjs\\.h|v8\\.h|duktape\\.h|python\\.h|glslang/|shaderc/)")
            set(_err "ISLWE prohibited external #include violation (§1.4, §2.3.1): ${file_path} includes '${_inc_path}'.")
        endif()
    endif()
    set(${out_err} "${_err}" PARENT_SCOPE)
endfunction()

function(_islwe_check_game_include_line file_path line out_err)
    set(_err "")
    if(line MATCHES "^[ \t]*#[ \t]*include[ \t]*[\"<][^\">]*(immediate_deck\\.hpp|islwe_editor/)")
        set(_err "ISLWE shipping/headless UI #include violation (§2.2 #3): ${file_path} must NEVER include immediate_deck.hpp or islwe_editor/ headers in line: ${line}")
    endif()
    set(${out_err} "${_err}" PARENT_SCOPE)
endfunction()

function(_islwe_check_link_edge tgt raw_dep out_err)
    set(_err "")
    _islwe_target_layer("${tgt}" _tgt_layer)
    _islwe_normalize_dep("${raw_dep}" _dep)
    _islwe_target_layer("${_dep}" _dep_layer)

    string(TOLOWER "${_dep}" _dep_lower)
    if(_dep_lower MATCHES "${_ISLWE_PROHIBITED_EXT_RE}")
        set(${out_err} "ISLWE prohibited external link violation (§1.4, §2.3.1): ${tgt} links ${_dep}." PARENT_SCOPE)
        return()
    endif()

    # Allow Layer-7 own-module splits (render_types, hud_canvas, render_vk)
    if((tgt STREQUAL "islwe_hud_canvas" AND _dep STREQUAL "islwe_render_types") OR
       (tgt STREQUAL "islwe_render_vk" AND (_dep STREQUAL "islwe_render_types" OR _dep STREQUAL "islwe_hud_canvas")))
        set(${out_err} "" PARENT_SCOPE)
        return()
    endif()

    # Strict acyclic rule: Layer L may depend ONLY on Layers < L
    if(_dep_layer GREATER_EQUAL 0 AND _dep_layer GREATER_EQUAL _tgt_layer)
        set(${out_err} "ISLWE layering violation: ${tgt} (Layer ${_tgt_layer}) links ${_dep} (Layer ${_dep_layer}). Libraries may only depend on strictly lower layers." PARENT_SCOPE)
        return()
    endif()

    # Headless purity rule: Layers 0..5 must not depend on Vulkan, platform, or audio
    if(_tgt_layer LESS_EQUAL 5)
        list(FIND _ISLWE_FORBIDDEN_FOR_HEADLESS "${_dep}" _forb_idx)
        if(NOT _forb_idx EQUAL -1)
            set(${out_err} "ISLWE headless isolation violation: ${tgt} (Layer ${_tgt_layer}) must not depend on ${_dep}." PARENT_SCOPE)
            return()
        endif()
    endif()

    # Ring-0 zero-external-library rule (§1.4): reject non-ISLWE third-party libs (allow OS runtime/system libs only)
    list(FIND _ISLWE_RING0_TARGETS "${tgt}" _ring0_idx)
    if(NOT _ring0_idx EQUAL -1)
        if(NOT _dep MATCHES "^islwe_" AND NOT _dep MATCHES "^(\\$<|pthread$|Threads::Threads$|m$|dbghelp$|psapi$|ws2_32$)")
            set(${out_err} "ISLWE Ring-0 zero-external-link violation (§1.4): ${tgt} must not link external library '${_dep}'." PARENT_SCOPE)
            return()
        endif()
    endif()

    # Renderer isolation rule: islwe_render_vk must not depend on islwe_media or islwe_simulation
    if(tgt STREQUAL "islwe_render_vk" AND (_dep STREQUAL "islwe_media" OR _dep STREQUAL "islwe_simulation"))
        set(${out_err} "ISLWE renderer isolation violation: islwe_render_vk must not depend on ${_dep}." PARENT_SCOPE)
        return()
    endif()

    # Ring-1 zstd linkage isolation: ONLY islwe_persistence may link islwe_vendor_zstd
    if(_dep STREQUAL "islwe_vendor_zstd" AND NOT tgt STREQUAL "islwe_persistence")
        set(${out_err} "ISLWE Ring-1 zstd linkage violation (§1.4 #8): ${tgt} must NOT link islwe_vendor_zstd." PARENT_SCOPE)
        return()
    endif()

    # Ring-1 meshoptimizer linkage isolation: ONLY islwe_geometry may link islwe_vendor_meshoptimizer
    if(_dep STREQUAL "islwe_vendor_meshoptimizer" AND NOT tgt STREQUAL "islwe_geometry")
        set(${out_err} "ISLWE Ring-1 meshoptimizer linkage violation (§1.4 #7): ${tgt} must NOT link islwe_vendor_meshoptimizer." PARENT_SCOPE)
        return()
    endif()

    # Ring-1 Manifold linkage isolation: ONLY islwe_geometry may link islwe_vendor_manifold (§1.4 #5)
    if(_dep STREQUAL "islwe_vendor_manifold" AND NOT tgt STREQUAL "islwe_geometry")
        set(${out_err} "ISLWE Ring-1 Manifold linkage violation (§1.4 #5): ${tgt} must NOT link islwe_vendor_manifold." PARENT_SCOPE)
        return()
    endif()

    # Ring-1 JoltPhysics linkage isolation: ONLY islwe_physics may link islwe_vendor_jolt (§1.4 #4)
    if(_dep STREQUAL "islwe_vendor_jolt" AND NOT tgt STREQUAL "islwe_physics")
        set(${out_err} "ISLWE Ring-1 JoltPhysics linkage violation (§1.4 #4): ${tgt} must NOT link islwe_vendor_jolt." PARENT_SCOPE)
        return()
    endif()

    # Ring-1 Recast & Detour linkage isolation: ONLY islwe_navigation may link islwe_vendor_recastdetour (§1.4 #6)
    if(_dep STREQUAL "islwe_vendor_recastdetour" AND NOT tgt STREQUAL "islwe_navigation")
        set(${out_err} "ISLWE Ring-1 RecastDetour linkage violation (§1.4 #6): ${tgt} must NOT link islwe_vendor_recastdetour." PARENT_SCOPE)
        return()
    endif()

    set(${out_err} "${_err}" PARENT_SCOPE)
endfunction()

function(_islwe_check_include_line file_path lib_dir lib_lvl own_sub isolation line out_err)
    set(_err "")
    if(line MATCHES "#[ \t]*include[ \t]*[\"<]islwe/([a-z_]+)/")
        set(_inc_sub "${CMAKE_MATCH_1}")
        _islwe_header_layer("${_inc_sub}" _inc_lvl)
        if(_inc_lvl GREATER_EQUAL 0)
            if(_inc_lvl GREATER lib_lvl)
                set(_err "ISLWE #include layering violation (§2.2): ${file_path} (Layer ${lib_lvl}) includes 'islwe/${_inc_sub}/' (Layer ${_inc_lvl}).")
            elseif(_inc_lvl EQUAL lib_lvl AND NOT _inc_sub MATCHES "^(${own_sub})$")
                set(_err "ISLWE intra-layer #include violation (§2.2): ${file_path} (${lib_dir}, Layer ${lib_lvl}) includes sibling 'islwe/${_inc_sub}/'.")
            endif()
        endif()
    elseif(line MATCHES "^[ \t]*#[ \t]*include[ \t]*[\"<](infinite_world(_geom_helpers|_internal)?|loopback_server)\\.hpp[\">]")
        if(lib_lvl LESS 8)
            set(_err "ISLWE #include layering violation (§2.2): ${file_path} (Layer ${lib_lvl}) includes L8_runtime header in line: ${line}")
        endif()
    elseif(line MATCHES "^[ \t]*#[ \t]*include[ \t]*[\"<](\\.\\./)+(libs/)?(L([0-9])_[A-Za-z0-9_]+)/")
        set(_rel_dir "${CMAKE_MATCH_3}")
        set(_rel_lvl "${CMAKE_MATCH_4}")
        if(_rel_lvl GREATER lib_lvl OR (_rel_lvl EQUAL lib_lvl AND NOT lib_dir MATCHES "^${_rel_dir}"))
            set(_err "ISLWE relative #include layering violation (§2.2): ${file_path} (${lib_dir}, Layer ${lib_lvl}) includes '${_rel_dir}' (Layer ${_rel_lvl}).")
        endif()
    endif()
    if(_err STREQUAL "")
        if(isolation STREQUAL "headless" AND line MATCHES "${_ISLWE_FORBIDDEN_HEADLESS_INC_RE}")
            set(_err "ISLWE headless/Ring-0 #include violation (§2.2 #2): ${file_path} must not include external/platform header in line: ${line}")
        elseif(isolation STREQUAL "audio_ring0" AND line MATCHES "${_ISLWE_FORBIDDEN_AUDIO_RING0_INC_RE}")
            # Note: L6_audio retains temporary v2.3.3 ALSA/WASAPI output until Phase 9 moves audio I/O to L6_platform/SDL3.
            set(_err "ISLWE audio Ring-0 #include violation (§2.2 #2): ${file_path} must not include external/graphics/nav/font header in line: ${line}")
        elseif(lib_dir STREQUAL "L8_runtime" AND line MATCHES "#[ \t]*include[ \t]*[\"<](islwe/ui/immediate_deck\\.hpp|vulkan(/vulkan)?\\.h)")
            set(_err "ISLWE L8_runtime isolation violation (§2.2): ${file_path} must not include ImmediateDeck or Vulkan headers in line: ${line}")
        elseif(lib_dir MATCHES "^L7_tools_common/debug_deck_" AND line MATCHES "#[ \t]*include[ \t]*[\"<](islwe/render/renderer\\.hpp|vulkan(/vulkan)?\\.h)")
            set(_err "ISLWE ImmediateDeck pure-CPU isolation violation (§2.2, §15.5.1): ${file_path} must not include renderer.hpp or Vulkan headers in line: ${line}")
        endif()
    endif()
    set(${out_err} "${_err}" PARENT_SCOPE)
endfunction()

if(DEFINED ISLWE_TEST_LAYERING_NEGATIVE AND ISLWE_TEST_LAYERING_NEGATIVE)
    _islwe_header_layer("release_support" _rs_lvl)
    if(NOT _rs_lvl EQUAL 6)
        message(FATAL_ERROR "Negative test failed: release_support expected Layer 6, got ${_rs_lvl}")
    endif()

    _islwe_check_include_line("libs/L0_core/foo.cpp" "L0_core" 0 "core" "headless" "#include \"islwe/world/channels.hpp\"" _e1)
    if(_e1 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: L0_core -> islwe/world/ was not rejected")
    endif()

    _islwe_check_include_line("libs/L6_release_support/foo.cpp" "L6_release_support" 6 "release_support" "normal" "#include \"islwe/platform/platform.hpp\"" _e2)
    if(_e2 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: L6_release_support -> islwe/platform/ sibling include was not rejected")
    endif()

    _islwe_check_include_line("libs/L4_persistence/foo.cpp" "L4_persistence" 4 "persistence" "headless" "#include <volk.h>" _e3)
    if(_e3 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: L4_persistence -> <volk.h> was not rejected")
    endif()

    _islwe_check_include_line("libs/L4_persistence/foo.cpp" "L4_persistence" 4 "persistence" "headless" "#include <sapi.h>" _e4)
    if(_e4 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: L4_persistence -> <sapi.h> was not rejected")
    endif()

    _islwe_check_include_line("libs/L8_runtime/foo.cpp" "L8_runtime" 8 "runtime" "normal" "#include \"islwe/ui/immediate_deck.hpp\"" _e5)
    if(_e5 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: L8_runtime -> immediate_deck.hpp was not rejected")
    endif()

    _islwe_check_include_line("libs/L8_runtime/foo.cpp" "L8_runtime" 8 "runtime" "normal" "#include \"islwe/render/render_types.hpp\"" _e6)
    if(NOT _e6 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: L8_runtime -> islwe/render/render_types.hpp was wrongly rejected: ${_e6}")
    endif()

    _islwe_check_include_line("libs/L7_tools_common/src/tools_common.cpp" "L7_tools_common/src" 7 "tools" "headless" "#include \"islwe/ui/immediate_deck.hpp\"" _e7)
    if(_e7 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: Ring-0 L7_tools_common/src -> immediate_deck.hpp was not rejected")
    endif()

    _islwe_check_include_line("libs/L7_tools_common/debug_deck_src/immediate_deck.cpp" "L7_tools_common/debug_deck_src" 8 "ui" "headless" "#include \"islwe/render/renderer.hpp\"" _e8)
    if(_e8 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: ImmediateDeck -> renderer.hpp was not rejected")
    endif()

    _islwe_check_include_line("libs/L7_tools_common/debug_deck_src/immediate_deck.cpp" "L7_tools_common/debug_deck_src" 8 "ui" "headless" "#include <vulkan/vulkan.h>" _e9)
    if(_e9 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: ImmediateDeck -> <vulkan/vulkan.h> was not rejected")
    endif()

    _islwe_check_include_line("libs/L7_tools_common/debug_deck_include/islwe/ui/immediate_deck.hpp" "L7_tools_common/debug_deck_include" 8 "ui" "headless" "#include \"islwe/render/hud_canvas.hpp\"" _e10)
    if(NOT _e10 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: ImmediateDeck -> hud_canvas.hpp was wrongly rejected: ${_e10}")
    endif()

    _islwe_check_include_line("libs/L4_physics/src/foo.cpp" "L4_physics" 4 "physics" "normal" "#include \"infinite_world.hpp\"" _e11)
    if(_e11 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: L4_physics -> infinite_world.hpp was not rejected")
    endif()

    _islwe_check_include_line("libs/L0_core/src/foo.cpp" "L0_core" 0 "core" "headless" "#include \"../../L3_world/include/foo.hpp\"" _e12)
    if(_e12 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: L0_core -> relative ../../L3_world/ was not rejected")
    endif()

    _islwe_check_link_edge("islwe_core" "ISLWE::world" _le1)
    if(_le1 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: link islwe_core -> ISLWE::world was not rejected")
    endif()
    _islwe_check_link_edge("islwe_simulation" "ISLWE::media" _le2)
    if(_le2 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: link islwe_simulation -> ISLWE::media was not rejected")
    endif()
    _islwe_check_link_edge("islwe_core" "foo_ext" _le3)
    if(_le3 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: Ring-0 link islwe_core -> foo_ext was not rejected")
    endif()
    _islwe_check_link_edge("islwe_world" "islwe_render_vk" _le4)
    if(_le4 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: headless link islwe_world -> islwe_render_vk was not rejected")
    endif()
    _islwe_check_link_edge("islwe_world" "islwe_vendor_zstd" _le5)
    if(_le5 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: link islwe_world -> islwe_vendor_zstd was not rejected")
    endif()
    _islwe_check_link_edge("islwe_world" "islwe_vendor_meshoptimizer" _le6)
    if(_le6 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: link islwe_world -> islwe_vendor_meshoptimizer was not rejected")
    endif()
    _islwe_check_link_edge("islwe_world" "islwe_vendor_manifold" _le7)
    if(_le7 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: link islwe_world -> islwe_vendor_manifold was not rejected")
    endif()
    _islwe_check_link_edge("islwe_simulation" "islwe_vendor_jolt" _le8)
    if(_le8 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: link islwe_simulation -> islwe_vendor_jolt was not rejected")
    endif()
    _islwe_check_link_edge("islwe_physics" "islwe_vendor_recastdetour" _le9)
    if(_le9 STREQUAL "")
        message(FATAL_ERROR "Negative test failed: link islwe_physics -> islwe_vendor_recastdetour was not rejected")
    endif()
    foreach(_ok_pair IN ITEMS "islwe_world|ISLWE::core" "islwe_persistence|ISLWE::vendor_zstd" "islwe_geometry|ISLWE::vendor_manifold" "islwe_physics|ISLWE::vendor_jolt" "islwe_navigation|ISLWE::vendor_recastdetour" "islwe_render_vk|islwe_hud_canvas" "islwe_render_vk|armv8_helper")
        string(REPLACE "|" ";" _op "${_ok_pair}")
        list(GET _op 0 _ot)
        list(GET _op 1 _od)
        _islwe_check_link_edge("${_ot}" "${_od}" _le_ok)
        if(NOT _le_ok STREQUAL "")
            message(FATAL_ERROR "Negative test failed: allowed link ${_ot} -> ${_od} was rejected: ${_le_ok}")
        endif()
    endforeach()

    foreach(_banned_lib IN ITEMS raylib imgui icu4c icuuc entt predicates.c shewchuk lz4 cgal ffmpeg avcodec avutil swscale cuda cudart optix lua luajit quickjs v8 duktape python glslang shaderc)
        _islwe_check_link_edge("islwe_render_vk" "${_banned_lib}" _be)
        if(_be STREQUAL "")
            message(FATAL_ERROR "Negative test failed: prohibited link '${_banned_lib}' was not rejected")
        endif()
    endforeach()

    foreach(_banned_hdr IN ITEMS "raylib.h" "imgui.h" "unicode/uchar.h" "entt/entt.hpp" "predicates.c" "lz4.h" "CGAL/Exact_predicates_inexact_constructions_kernel.h" "libavcodec/avcodec.h" "cuda_runtime.h" "lua.h" "luajit.h" "quickjs.h" "v8.h" "duktape.h" "Python.h" "glslang/Public/ShaderLang.h" "shaderc/shaderc.hpp")
        _islwe_check_prohibited_include_line("libs/L7_render_vk/src/foo.cpp" "#include <${_banned_hdr}>" _ie)
        if(_ie STREQUAL "")
            message(FATAL_ERROR "Negative test failed: prohibited include '<${_banned_hdr}>' was not rejected")
        endif()
    endforeach()
    _islwe_check_prohibited_include_line("libs/L7_render_vk/src/foo.cpp" "#include <vulkan/vulkan.h>" _ie_ok)
    if(NOT _ie_ok STREQUAL "")
        message(FATAL_ERROR "Negative test failed: allowed include <vulkan/vulkan.h> was rejected: ${_ie_ok}")
    endif()

    foreach(_bad_ginc IN ITEMS "#include \"islwe/ui/immediate_deck.hpp\"" "#include \"../../libs/L7_tools_common/debug_deck_include/islwe/ui/immediate_deck.hpp\"" "#include \"../islwe_editor/panel.hpp\"")
        _islwe_check_game_include_line("apps/islwe_game/main.cpp" "${_bad_ginc}" _ge)
        if(_ge STREQUAL "")
            message(FATAL_ERROR "Negative test failed: shipping/headless forbidden include '${_bad_ginc}' was not rejected")
        endif()
    endforeach()
    _islwe_check_game_include_line("apps/islwe_game/main.cpp" "#include \"infinite_world.hpp\"" _ge_ok)
    if(NOT _ge_ok STREQUAL "")
        message(FATAL_ERROR "Negative test failed: allowed game include infinite_world.hpp was rejected: ${_ge_ok}")
    endif()

    message(STATUS "OK: VerifyLayering negative self-tests passed (link, include, 10-family banlist, and shipping-UI isolation).")
    return()
endif()

function(_islwe_collect_transitive_deps root_tgt out_var)
    set(_visited "")
    set(_queue "${root_tgt}")
    while(_queue)
        list(POP_FRONT _queue _cur)
        if(NOT TARGET "${_cur}")
            continue()
        endif()
        set(_raw_deps "")
        get_target_property(_ll "${_cur}" LINK_LIBRARIES)
        get_target_property(_ill "${_cur}" INTERFACE_LINK_LIBRARIES)
        if(_ll)
            list(APPEND _raw_deps ${_ll})
        endif()
        if(_ill)
            list(APPEND _raw_deps ${_ill})
        endif()
        foreach(_raw IN LISTS _raw_deps)
            _islwe_normalize_dep("${_raw}" _dep)
            list(FIND _visited "${_dep}" _seen_idx)
            if(_seen_idx EQUAL -1)
                list(APPEND _visited "${_dep}")
                if(TARGET "${_dep}")
                    list(APPEND _queue "${_dep}")
                endif()
            endif()
        endforeach()
    endwhile()
    set(${out_var} "${_visited}" PARENT_SCOPE)
endfunction()

function(_islwe_verify_include_boundaries)
    set(_lib_specs
        "L0_core:0:core:headless"
        "L1_math:1:math:headless"
        "L1_config:1:config:headless"
        "L2_geometry:2:geometry:normal"
        "L3_world:3:world:headless"
        "L4_generation:4:generation:headless"
        "L4_persistence:4:persistence:headless"
        "L4_physics:4:physics:normal"
        "L4_navigation:4:navigation:normal"
        "L5_simulation:5:simulation:headless"
        "L5_media:5:media:normal"
        "L6_audio:6:audio:audio_ring0"
        "L6_text:6:text:normal"
        "L6_platform:6:platform:normal"
        "L6_release_support:6:release_support:normal"
        "L7_render_vk/types_include:7:render:headless"
        "L7_render_vk/hud_include:7:render:headless"
        "L7_render_vk:7:render:normal"
        "L7_tools_common/include:7:tools:headless"
        "L7_tools_common/src:7:tools:headless"
        "L7_tools_common/debug_deck_include:8:ui:headless"
        "L7_tools_common/debug_deck_src:8:ui:headless"
        "L8_runtime:8:runtime:normal"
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
            "${CMAKE_SOURCE_DIR}/libs/${_dir}/*.c"
        )
        foreach(_f IN LISTS _files)
            file(STRINGS "${_f}" _inc_lines REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]")
            foreach(_line IN LISTS _inc_lines)
                _islwe_check_include_line("${_f}" "${_dir}" "${_lvl}" "${_own_sub}" "${_isolation}" "${_line}" _err)
                if(NOT _err STREQUAL "")
                    message(FATAL_ERROR "${_err}")
                endif()
            endforeach()
        endforeach()
    endforeach()

    file(GLOB_RECURSE _hl_files
        "${CMAKE_SOURCE_DIR}/apps/islwe_headless/*.hpp"
        "${CMAKE_SOURCE_DIR}/apps/islwe_headless/*.cpp"
        "${CMAKE_SOURCE_DIR}/apps/islwe_headless/*.h"
        "${CMAKE_SOURCE_DIR}/apps/islwe_headless/*.c"
    )
    foreach(_f IN LISTS _hl_files)
        file(STRINGS "${_f}" _inc_lines REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]")
        foreach(_line IN LISTS _inc_lines)
            if(_line MATCHES "${_ISLWE_FORBIDDEN_HEADLESS_INC_RE}")
                message(FATAL_ERROR
                    "ISLWE headless app #include violation (§2.2 #2): ${_f} must not include: ${_line}")
            endif()
            _islwe_check_game_include_line("${_f}" "${_line}" _hge)
            if(NOT _hge STREQUAL "")
                message(FATAL_ERROR "${_hge}")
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
        file(STRINGS "${_f}" _zstd_incs REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<](zstd|zstd_errors)\\.h[\">]")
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
        file(STRINGS "${_f}" _meshopt_incs REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]meshoptimizer\\.h[\">]")
        if(_meshopt_incs)
            message(FATAL_ERROR
                "ISLWE Ring-1 meshoptimizer isolation violation (§1.4 #7): ${_f} must NOT include meshoptimizer.h directly (only libs/L2_geometry/src/cluster_dag.cpp may).")
        endif()
    endforeach()

    # Ring-1 Manifold isolation (§1.4 #5): ONLY libs/L2_geometry/src/manifold_adapter.cpp may include manifold/ headers
    foreach(_f IN LISTS _all_first_party_files)
        if(_f MATCHES "libs/L2_geometry/src/manifold_adapter\\.cpp$")
            continue()
        endif()
        file(STRINGS "${_f}" _manifold_incs REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]manifold/")
        if(_manifold_incs)
            message(FATAL_ERROR
                "ISLWE Ring-1 Manifold isolation violation (§1.4 #5): ${_f} must NOT include manifold/ headers directly (only libs/L2_geometry/src/manifold_adapter.cpp may).")
        endif()
    endforeach()

    # Ring-1 JoltPhysics isolation (§1.4 #4): ONLY libs/L4_physics/src/jolt_adapter.cpp may include Jolt/ headers
    foreach(_f IN LISTS _all_first_party_files)
        if(_f MATCHES "libs/L4_physics/src/jolt_adapter\\.cpp$")
            continue()
        endif()
        file(STRINGS "${_f}" _jolt_incs REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]Jolt/")
        if(_jolt_incs)
            message(FATAL_ERROR
                "ISLWE Ring-1 JoltPhysics isolation violation (§1.4 #4): ${_f} must NOT include Jolt/ headers directly (only libs/L4_physics/src/jolt_adapter.cpp may).")
        endif()
    endforeach()

    # Ring-1 Recast & Detour isolation (§1.4 #6): ONLY libs/L4_navigation/src/recast_tiles.cpp may include their headers
    foreach(_f IN LISTS _all_first_party_files)
        if(_f MATCHES "libs/L4_navigation/src/recast_tiles\\.cpp$")
            continue()
        endif()
        file(STRINGS "${_f}" _recast_incs REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<](Recast|Detour)[A-Za-z0-9_]*\\.h[\">]")
        if(_recast_incs)
            message(FATAL_ERROR
                "ISLWE Ring-1 RecastDetour isolation violation (§1.4 #6): ${_f} must NOT include Recast or Detour headers directly (only libs/L4_navigation/src/recast_tiles.cpp may).")
        endif()
    endforeach()

    # Prohibited external library #include banlist across all first-party libs/ & apps/ (§1.4, §2.3.1)
    foreach(_f IN LISTS _all_first_party_files)
        file(STRINGS "${_f}" _inc_lines REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]")
        foreach(_line IN LISTS _inc_lines)
            _islwe_check_prohibited_include_line("${_f}" "${_line}" _perr)
            if(NOT _perr STREQUAL "")
                message(FATAL_ERROR "${_perr}")
            endif()
        endforeach()
    endforeach()

    file(GLOB_RECURSE _game_files
        "${CMAKE_SOURCE_DIR}/apps/islwe_game/*.hpp"
        "${CMAKE_SOURCE_DIR}/apps/islwe_game/*.cpp"
        "${CMAKE_SOURCE_DIR}/apps/islwe_game/*.h"
        "${CMAKE_SOURCE_DIR}/apps/islwe_game/*.c"
    )
    foreach(_f IN LISTS _game_files)
        file(STRINGS "${_f}" _inc_lines REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]")
        foreach(_line IN LISTS _inc_lines)
            _islwe_check_game_include_line("${_f}" "${_line}" _gerr)
            if(NOT _gerr STREQUAL "")
                message(FATAL_ERROR "${_gerr}")
            endif()
        endforeach()
    endforeach()
endfunction()

function(islwe_verify_target_layering)
    set(_all_libs
        islwe_core islwe_generated_tables
        islwe_math islwe_config
        islwe_geometry
        islwe_world
        islwe_generation islwe_persistence islwe_physics islwe_navigation
        islwe_simulation islwe_media
        islwe_audio islwe_text islwe_platform islwe_release_support
        islwe_render_types islwe_hud_canvas islwe_render_vk islwe_tools_common
        islwe_debug_deck islwe_runtime
    )
    foreach(_tgt IN LISTS _all_libs)
        if(NOT TARGET ${_tgt})
            continue()
        endif()
        _islwe_target_own_dir("${_tgt}" _own_dir)

        # Reject cross-module raw include-directory bypasses (§2.2)
        set(_inc_dirs "")
        get_target_property(_idirs ${_tgt} INCLUDE_DIRECTORIES)
        get_target_property(_iidirs ${_tgt} INTERFACE_INCLUDE_DIRECTORIES)
        if(_idirs)
            list(APPEND _inc_dirs ${_idirs})
        endif()
        if(_iidirs)
            list(APPEND _inc_dirs ${_iidirs})
        endif()
        foreach(_inc IN LISTS _inc_dirs)
            if(_inc MATCHES "/libs/(L[0-9]_[A-Za-z0-9_]+)/(include|hud_include|types_include|debug_deck_include)")
                set(_inc_owner "${CMAKE_MATCH_1}")
                if(NOT _inc_owner STREQUAL "${_own_dir}")
                    message(FATAL_ERROR
                        "ISLWE include-dir bypass violation (§2.2): ${_tgt} (${_own_dir}) directly adds ${_inc} instead of linking a target.")
                endif()
            endif()
        endforeach()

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
            _islwe_check_link_edge("${_tgt}" "${_raw}" _lerr)
            if(NOT _lerr STREQUAL "")
                message(FATAL_ERROR "${_lerr}")
            endif()
        endforeach()
    endforeach()

    # Prohibited external libs check & raw include-dir bypass check across all 8 applications
    foreach(_app IN ITEMS islwe_game islwe_showcase islwe_editor islwe_headless islwe_worldtool islwe_mediagen islwe_assetc islwe_bench)
        if(NOT TARGET ${_app})
            continue()
        endif()
        get_target_property(_app_idirs ${_app} INCLUDE_DIRECTORIES)
        if(_app_idirs)
            foreach(_inc IN LISTS _app_idirs)
                if(_inc MATCHES "/libs/(L[0-9]_[A-Za-z0-9_]+)/(include|hud_include|types_include|debug_deck_include)")
                    message(FATAL_ERROR
                        "ISLWE app include-dir bypass violation (§2.2): ${_app} directly adds ${_inc} instead of linking a target.")
                endif()
            endforeach()
        endif()
        _islwe_collect_transitive_deps(${_app} _app_trans)
        foreach(_dep IN LISTS _app_trans)
            string(TOLOWER "${_dep}" _dep_lower)
            if(_dep_lower MATCHES "${_ISLWE_PROHIBITED_EXT_RE}")
                message(FATAL_ERROR
                    "ISLWE prohibited external link violation (§1.4, §2.3.1): ${_app} transitively links ${_dep}.")
            endif()
        endforeach()
    endforeach()

    # ImmediateDeck pure-CPU isolation (transitive): islwe_debug_deck must NEVER link islwe_render_vk or ISLWE::Vulkan (§15.5.1)
    if(TARGET islwe_debug_deck)
        _islwe_collect_transitive_deps(islwe_debug_deck _deck_trans)
        foreach(_dep IN LISTS _deck_trans)
            if(_dep STREQUAL "islwe_render_vk" OR _dep STREQUAL "ISLWE::Vulkan")
                message(FATAL_ERROR
                    "ISLWE ImmediateDeck isolation violation (§15.5.1): islwe_debug_deck must NEVER transitively link ${_dep}.")
            endif()
        endforeach()
    endif()

    # Shipping game UI isolation (transitive): islwe_game must NEVER link islwe_debug_deck
    if(TARGET islwe_game)
        _islwe_collect_transitive_deps(islwe_game _game_trans)
        list(FIND _game_trans "islwe_debug_deck" _dbg_idx)
        if(NOT _dbg_idx EQUAL -1)
            message(FATAL_ERROR
                "ISLWE shipping UI violation: islwe_game must NEVER link islwe_debug_deck.")
        endif()
    endif()

    # Headless CLI isolation (transitive): islwe_headless must NEVER link Vulkan, platform, audio, or render targets
    if(TARGET islwe_headless)
        _islwe_collect_transitive_deps(islwe_headless _hl_trans)
        foreach(_dep IN LISTS _hl_trans)
            list(FIND _ISLWE_FORBIDDEN_FOR_HEADLESS "${_dep}" _forb_idx)
            if(NOT _forb_idx EQUAL -1)
                message(FATAL_ERROR
                    "ISLWE headless executable violation: islwe_headless transitively links ${_dep}.")
            endif()
        endforeach()
    endif()

    _islwe_verify_include_boundaries()
    message(STATUS "ISLWE layering, #include boundary & isolation invariants verified.")
endfunction()
