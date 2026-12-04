cmake_minimum_required(VERSION 3.24)
project(ISLWE VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Supported build configurations: Dev, Release, Determinism
get_property(_is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_is_multi_config)
    set(CMAKE_CONFIGURATION_TYPES "Dev;Release;Determinism" CACHE STRING "ISLWE build configurations" FORCE)
else()
    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE "Dev" CACHE STRING "Choose Dev, Release, or Determinism" FORCE)
    endif()
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Dev" "Release" "Determinism")
endif()

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Dev>:Debug>DLL")
    set(CMAKE_CXX_FLAGS_DEV "/Od /Zi /RTC1 /DISLWE_BUILD_DEV=1" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_RELEASE "/O2 /DNDEBUG /DISLWE_BUILD_RELEASE=1" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_DETERMINISM "/O2 /DNDEBUG /WX /DISLWE_BUILD_DETERMINISM=1" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_DEV "/DEBUG" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_RELEASE "/INCREMENTAL:NO" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_DETERMINISM "/INCREMENTAL:NO" CACHE STRING "" FORCE)
    set(CMAKE_STATIC_LINKER_FLAGS_DEV "" CACHE STRING "" FORCE)
    set(CMAKE_STATIC_LINKER_FLAGS_RELEASE "" CACHE STRING "" FORCE)
    set(CMAKE_STATIC_LINKER_FLAGS_DETERMINISM "" CACHE STRING "" FORCE)
else()
    set(CMAKE_CXX_FLAGS_DEV "-O0 -g -DISLWE_BUILD_DEV=1" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG -DISLWE_BUILD_RELEASE=1" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_DETERMINISM "-O2 -DNDEBUG -Werror -DISLWE_BUILD_DETERMINISM=1" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_DEV "" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_RELEASE "" CACHE STRING "" FORCE)
    set(CMAKE_EXE_LINKER_FLAGS_DETERMINISM "" CACHE STRING "" FORCE)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/CompileSpirvHeader.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/FindOrSynthesizeVulkan.cmake")

function(islwe_configure_target target_name)
    target_compile_features(${target_name} PUBLIC cxx_std_23)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE
            /std:c++latest
            /utf-8
            /W4
            /permissive-
            /fp:strict
            /EHsc
            /Zc:__cplusplus
        )
        target_compile_definitions(${target_name} PRIVATE
            NOMINMAX
            WIN32_LEAN_AND_MEAN
            _CRT_SECURE_NO_WARNINGS
        )
    else()
        target_compile_options(${target_name} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -ffp-contract=off
            -fno-fast-math
        )
    endif()
endfunction()

enable_testing()

# Layer 0
add_subdirectory(islwe_core)

# Layer 1
add_subdirectory(islwe_math)
add_subdirectory(islwe_config)

# Layer 2
add_subdirectory(islwe_geometry)

# Layer 3
add_subdirectory(islwe_world)

# Layer 4
foreach(_mod IN ITEMS islwe_generation islwe_persistence islwe_physics islwe_navigation)
    add_subdirectory(${_mod})
endforeach()

# Layer 5
foreach(_mod IN ITEMS islwe_simulation islwe_media)
    add_subdirectory(${_mod})
endforeach()

# Layer 6
foreach(_mod IN ITEMS islwe_audio islwe_text islwe_platform islwe_render_vk islwe_release_support)
    add_subdirectory(${_mod})
endforeach()

# Layer 7
add_subdirectory(islwe_tools_common)

# Applications (8 shipping + CLI binaries)
foreach(_app IN ITEMS game showcase editor headless worldtool mediagen assetc bench)
    add_subdirectory("apps/${_app}")
endforeach()

# Unified Automated Verification Suite (Gates 1-8)
add_subdirectory(tests/islwe_tests)
