cmake_minimum_required(VERSION 3.24)
project(ISLWE VERSION 3.2.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build ISLWE and vendored Ring-1 libraries statically (§1.4)" FORCE)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

option(ISLWE_HEADLESS_ONLY "Build only headless libraries, CLI tools, and Gates 1-7 (no Vulkan or GUI)" OFF)
option(ISLWE_SANITIZE "Enable AddressSanitizer + UndefinedBehaviorSanitizer (GCC/Clang) or ASan (MSVC)" OFF)
option(ISLWE_ENABLE_GPU_TESTS "Register Gate 8 (live Vulkan GPU rendering test) in CTest" ON)
option(ISLWE_BUILD_FUZZERS "Build libFuzzer targets under tests/fuzz/ (requires Clang with libFuzzer)" OFF)
option(ISLWE_REQUIRE_PINNED_SHADER_COMPILER "Fail configure unless the pinned offline SPIR-V compiler version is present (§2.3.1)" OFF)

if(ISLWE_HEADLESS_ONLY)
    set(ISLWE_ENABLE_GPU_TESTS OFF CACHE BOOL "" FORCE)
endif()

set(_islwe_sanitize_active OFF)
if(ISLWE_SANITIZE OR CMAKE_BUILD_TYPE STREQUAL "Sanitize")
    set(_islwe_sanitize_active ON)
endif()

# Supported build configurations: Debug, Dev, Release, Determinism, Sanitize (§2.3)
get_property(_is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_is_multi_config)
    set(CMAKE_CONFIGURATION_TYPES "Debug;Dev;Release;Determinism;Sanitize" CACHE STRING "ISLWE build configurations" FORCE)
else()
    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE "Dev" CACHE STRING "Choose Debug, Dev, Release, Determinism, or Sanitize" FORCE)
    endif()
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Dev" "Release" "Determinism" "Sanitize")
endif()

if(MSVC)
    if(_islwe_sanitize_active)
        # MSVC ASan uses dynamic release CRT cleanly without /RTC1 incompatibilities
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
        set(CMAKE_CXX_FLAGS_DEV "/O1 /Zi /DISLWE_BUILD_DEV=1" CACHE STRING "" FORCE)
    else()
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<OR:$<CONFIG:Debug>,$<CONFIG:Dev>>:Debug>DLL")
        set(CMAKE_CXX_FLAGS_DEV "/Od /Zi /RTC1 /DISLWE_BUILD_DEV=1" CACHE STRING "" FORCE)
    endif()
    set(CMAKE_CXX_FLAGS_DEBUG "/Od /Zi /RTC1 /DISLWE_BUILD_DEBUG=1" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_RELEASE "/O2 /DNDEBUG /DISLWE_BUILD_RELEASE=1" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_DETERMINISM "/O2 /DNDEBUG /WX /DISLWE_BUILD_DETERMINISM=1" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_SANITIZE "/O1 /Zi /DISLWE_BUILD_SANITIZE=1" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_DEBUG "/Od /Zi" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_DEV "/Od /Zi" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_RELEASE "/O2 /DNDEBUG" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_DETERMINISM "/O2 /DNDEBUG /WX" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_SANITIZE "/O1 /Zi" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_DEBUG "/DEBUG" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_DEV "/DEBUG" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_RELEASE "/INCREMENTAL:NO" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_DETERMINISM "/INCREMENTAL:NO" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_SANITIZE "/DEBUG" CACHE STRING "" FORCE)
    set(CMAKE_STATIC_LINKER_FLAGS_DEBUG "" CACHE STRING "" FORCE)
    set(CMAKE_STATIC_LINKER_FLAGS_DEV "" CACHE STRING "" FORCE)
    set(CMAKE_STATIC_LINKER_FLAGS_RELEASE "" CACHE STRING "" FORCE)
    set(CMAKE_STATIC_LINKER_FLAGS_DETERMINISM "" CACHE STRING "" FORCE)
    set(CMAKE_STATIC_LINKER_FLAGS_SANITIZE "" CACHE STRING "" FORCE)
else()
    if(_islwe_sanitize_active)
        set(CMAKE_CXX_FLAGS_DEV "-O1 -g -DISLWE_BUILD_DEV=1" CACHE STRING "" FORCE)
    else()
        set(CMAKE_CXX_FLAGS_DEV "-O0 -g -DISLWE_BUILD_DEV=1" CACHE STRING "" FORCE)
    endif()
    set(CMAKE_CXX_FLAGS_DEBUG "-O0 -g -DISLWE_BUILD_DEBUG=1" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG -DISLWE_BUILD_RELEASE=1" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_DETERMINISM "-O2 -DNDEBUG -Werror -DISLWE_BUILD_DETERMINISM=1" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_SANITIZE "-O1 -g -DISLWE_BUILD_SANITIZE=1" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_DEBUG "-O0 -g" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_DEV "-O0 -g" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_DETERMINISM "-O2 -DNDEBUG -Werror" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_SANITIZE "-O1 -g" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_DEBUG "" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_DEV "" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_RELEASE "" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_DETERMINISM "" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_SANITIZE "" CACHE STRING "" FORCE)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/VerifyDependencyLock.cmake")
if(NOT ISLWE_HEADLESS_ONLY)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/CompileSpirvHeader.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/FindOrSynthesizeVulkan.cmake")
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/VerifyLayering.cmake")

function(islwe_configure_target target_name)
    target_compile_features(${target_name} PUBLIC cxx_std_23)
    target_compile_definitions(${target_name} PUBLIC
        ISLWE_VERSION_STRING="${PROJECT_VERSION}"
        ISLWE_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        ISLWE_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        ISLWE_VERSION_PATCH=${PROJECT_VERSION_PATCH}
    )
    if(ISLWE_HEADLESS_ONLY)
        target_compile_definitions(${target_name} PUBLIC ISLWE_HEADLESS_ONLY=1)
    endif()
    if(MSVC)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
            target_compile_options(${target_name} PRIVATE
                $<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/fp:strict;/EHsc;-clang:-ffp-contract=off>
            )
            # VS 18 STL 14.51 std::_Find_vectorized hits static_assert on 24-byte structs under clang-cl 23
            target_compile_definitions(${target_name} PRIVATE _USE_STD_VECTOR_ALGORITHMS=0)
        else()
            target_compile_options(${target_name} PRIVATE
                $<$<COMPILE_LANGUAGE:CXX>:/std:c++latest;/utf-8;/W4;/permissive-;/fp:strict;/EHsc;/Zc:__cplusplus>
            )
        endif()
        target_compile_definitions(${target_name} PRIVATE
            NOMINMAX
            WIN32_LEAN_AND_MEAN
            _CRT_SECURE_NO_WARNINGS
        )
        if(_islwe_sanitize_active)
            target_compile_options(${target_name} PRIVATE /fsanitize=address)
            target_compile_definitions(${target_name} PRIVATE ISLWE_SANITIZED_BUILD=1)
        else()
            target_compile_options(${target_name} PRIVATE $<$<CONFIG:Sanitize>:/fsanitize=address>)
            target_compile_definitions(${target_name} PRIVATE $<$<CONFIG:Sanitize>:ISLWE_SANITIZED_BUILD=1>)
        endif()
    else()
        target_compile_options(${target_name} PRIVATE
            $<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wpedantic;-Wconversion;-ffp-contract=off;-fno-fast-math;-fno-associative-math;-fno-reciprocal-math>
        )
        if(ISLWE_BUILD_FUZZERS AND CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT target_name MATCHES "^fuzz_")
            target_compile_options(${target_name} PRIVATE -fsanitize=fuzzer-no-link)
        endif()
        if(_islwe_sanitize_active)
            target_compile_options(${target_name} PRIVATE
                -fsanitize=address,undefined
                -fno-sanitize-recover=all
                -fno-omit-frame-pointer
            )
            target_compile_definitions(${target_name} PRIVATE ISLWE_SANITIZED_BUILD=1)
            target_link_options(${target_name} PRIVATE
                -fsanitize=address,undefined
                -fno-sanitize-recover=all
            )
        else()
            target_compile_options(${target_name} PRIVATE
                $<$<CONFIG:Sanitize>:-fsanitize=address,undefined;-fno-sanitize-recover=all;-fno-omit-frame-pointer>
            )
            target_compile_definitions(${target_name} PRIVATE $<$<CONFIG:Sanitize>:ISLWE_SANITIZED_BUILD=1>)
            target_link_options(${target_name} PRIVATE
                $<$<CONFIG:Sanitize>:-fsanitize=address,undefined;-fno-sanitize-recover=all>
            )
        endif()
    endif()
endfunction()

enable_testing()

# Ring-1 vendored third-party libraries (isolated strictly behind Ring-1 adapters)
add_subdirectory(third_party)

# Layer 0
add_subdirectory(libs/L0_core)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenerateLookupTables.cmake")

# Layer 1
add_subdirectory(libs/L1_math)
add_subdirectory(libs/L1_config)

# Layer 2
add_subdirectory(libs/L2_geometry)

# Layer 3
add_subdirectory(libs/L3_world)

# Layer 4
foreach(_mod IN ITEMS L4_generation L4_persistence L4_physics L4_navigation)
    add_subdirectory("libs/${_mod}")
endforeach()

# Layer 5
foreach(_mod IN ITEMS L5_simulation L5_media)
    add_subdirectory("libs/${_mod}")
endforeach()

# Layer 6 (Platform, Text, Audio, Release Support — zero intra-layer deps)
foreach(_mod IN ITEMS L6_audio L6_text L6_platform L6_release_support)
    add_subdirectory("libs/${_mod}")
endforeach()

# Pure-CPU Render Types Interface (shared by headless L8_runtime and Vulkan L7_render_vk; §2.2)
add_library(islwe_render_types INTERFACE)
add_library(ISLWE::render_types ALIAS islwe_render_types)
target_include_directories(islwe_render_types INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/libs/L7_render_vk/types_include")
target_link_libraries(islwe_render_types INTERFACE ISLWE::core)

# Pure-CPU 2D HUD Canvas builder (shared by L7_render_vk and dev-only L7_tools_common ImmediateDeck; zero Vulkan; §2.2, §15.5.1)
add_library(islwe_hud_canvas STATIC
    libs/L7_render_vk/src/hud_canvas.cpp
)
add_library(ISLWE::hud_canvas ALIAS islwe_hud_canvas)
target_include_directories(islwe_hud_canvas PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/libs/L7_render_vk/hud_include")
target_link_libraries(islwe_hud_canvas PUBLIC ISLWE::render_types ISLWE::text)
islwe_configure_target(islwe_hud_canvas)

# Layer 7 (Renderer & Tools Common — depend strictly on Layers 0..6)
if(NOT ISLWE_HEADLESS_ONLY)
    add_subdirectory(libs/L7_render_vk)
endif()
add_subdirectory(libs/L7_tools_common)

# Layer 8 Runtime Coordinator
add_subdirectory(libs/L8_runtime)

# Applications (headless CLI tools + bench always built; GUI/Vulkan apps built unless ISLWE_HEADLESS_ONLY)
foreach(_app IN ITEMS islwe_headless islwe_worldtool islwe_mediagen islwe_assetc islwe_game islwe_bench)
    add_subdirectory("apps/${_app}")
endforeach()
if(NOT ISLWE_HEADLESS_ONLY)
    foreach(_app IN ITEMS islwe_showcase islwe_editor)
        add_subdirectory("apps/${_app}")
    endforeach()
endif()

# Unified Automated Verification Suite (per-gate CTest entries)
add_subdirectory(tests/islwe_tests)

if(ISLWE_BUILD_FUZZERS)
    add_subdirectory(tests/fuzz)
endif()

# Configure-time strict layering & isolation check
islwe_verify_target_layering()

# Emit configure-time provenance manifest build_manifest.json (§2.3.1)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(_islwe_manifest_cfg "${CMAKE_BUILD_TYPE}")
if(NOT _islwe_manifest_cfg)
    set(_islwe_manifest_cfg "MultiConfig")
endif()
set(_islwe_hl_flag "")
if(ISLWE_HEADLESS_ONLY)
    set(_islwe_hl_flag "--headless-only")
endif()
execute_process(
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/scripts/generate_build_manifest.py"
        --repo-root "${CMAKE_SOURCE_DIR}"
        --out "${CMAKE_BINARY_DIR}/build_manifest.json"
        --engine-version "${PROJECT_VERSION}"
        --build-config "${_islwe_manifest_cfg}"
        --compiler-id "${CMAKE_CXX_COMPILER_ID}"
        --compiler-version "${CMAKE_CXX_COMPILER_VERSION}"
        --target-arch "${CMAKE_SYSTEM_PROCESSOR}"
        --shader-compiler-name "${ISLWE_SPIRV_COMPILER_NAME}"
        --shader-compiler-version "${ISLWE_SPIRV_COMPILER_VERSION}"
        ${_islwe_hl_flag}
    RESULT_VARIABLE _islwe_manifest_rc
    ERROR_VARIABLE _islwe_manifest_err
)
if(NOT _islwe_manifest_rc EQUAL 0)
    message(FATAL_ERROR "Failed to generate build_manifest.json: ${_islwe_manifest_err}")
endif()
