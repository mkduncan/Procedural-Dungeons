set(ISLWE_PREBUILT_VENDOR_DIR "" CACHE PATH "Optional directory with prebuilt Ring-1 vendor static libraries matching current toolchain/config")

set(_jolt_any_sanitizer OFF)
if(_islwe_sanitize_active OR CMAKE_CXX_FLAGS MATCHES "fsanitize=")
    set(_jolt_any_sanitizer ON)
endif()

# Compute deterministic toolchain + source fingerprint for optional prebuilt Ring-1 cache.
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/third_party.lock.toml" _islwe_vendor_lock_sha)
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt" _islwe_vendor_cmake_sha)
file(SHA256 "${CMAKE_SOURCE_DIR}/CMakeLists.txt" _islwe_root_cmake_sha)
set(_islwe_vendor_stamp
    "${CMAKE_C_COMPILER_ID}|${CMAKE_CXX_COMPILER_ID}|${CMAKE_CXX_COMPILER_VERSION}|${CMAKE_BUILD_TYPE}|${_islwe_sanitize_active}|${_jolt_any_sanitizer}|${ISLWE_BUILD_FUZZERS}|${CMAKE_CXX_FLAGS}|${_islwe_vendor_lock_sha}|${_islwe_vendor_cmake_sha}|${_islwe_root_cmake_sha}"
)

set(_manifold_gen_inc "${CMAKE_CURRENT_BINARY_DIR}/manifold_gen/include")
file(MAKE_DIRECTORY "${_manifold_gen_inc}/manifold")
file(WRITE "${_manifold_gen_inc}/manifold/version.h"
    "#pragma once\n"
    "#define MANIFOLD_VERSION_MAJOR 4\n"
    "#define MANIFOLD_VERSION_MINOR 0\n"
    "#define MANIFOLD_VERSION_PATCH 0\n"
)

if(ISLWE_PREBUILT_VENDOR_DIR)
    file(TO_CMAKE_PATH "${ISLWE_PREBUILT_VENDOR_DIR}" _islwe_vendor_cache_dir)
    set(_islwe_vendor_stamp_file "${_islwe_vendor_cache_dir}/vendor_stamp.txt")
    set(_islwe_use_prebuilt OFF)
    if(EXISTS "${_islwe_vendor_stamp_file}")
        file(READ "${_islwe_vendor_stamp_file}" _islwe_cached_stamp)
        string(STRIP "${_islwe_cached_stamp}" _islwe_cached_stamp)
        if(_islwe_cached_stamp STREQUAL _islwe_vendor_stamp)
            set(_islwe_use_prebuilt ON)
            foreach(_vt IN ITEMS zstd meshoptimizer manifold jolt recastdetour)
                if(MSVC)
                    set(_vlib_${_vt} "${_islwe_vendor_cache_dir}/islwe_vendor_${_vt}.lib")
                else()
                    set(_vlib_${_vt} "${_islwe_vendor_cache_dir}/libislwe_vendor_${_vt}.a")
                endif()
                if(NOT EXISTS "${_vlib_${_vt}}")
                    set(_islwe_use_prebuilt OFF)
                endif()
            endforeach()
        endif()
    endif()
    if(_islwe_use_prebuilt)
        message(STATUS "ISLWE: using prebuilt Ring-1 vendor libraries from ${_islwe_vendor_cache_dir}")

        add_library(islwe_vendor_zstd STATIC IMPORTED GLOBAL)
        set_target_properties(islwe_vendor_zstd PROPERTIES
            IMPORTED_LOCATION "${_vlib_zstd}"
            INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/vendor/zstd/lib"
        )
        add_library(ISLWE::vendor_zstd ALIAS islwe_vendor_zstd)

        add_library(islwe_vendor_meshoptimizer STATIC IMPORTED GLOBAL)
        set_target_properties(islwe_vendor_meshoptimizer PROPERTIES
            IMPORTED_LOCATION "${_vlib_meshoptimizer}"
            INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/vendor/meshoptimizer/src"
        )
        add_library(ISLWE::vendor_meshoptimizer ALIAS islwe_vendor_meshoptimizer)

        add_library(islwe_vendor_manifold STATIC IMPORTED GLOBAL)
        set_target_properties(islwe_vendor_manifold PROPERTIES
            IMPORTED_LOCATION "${_vlib_manifold}"
            INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/vendor/Manifold/include;${_manifold_gen_inc}"
            INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/vendor/Manifold/include;${_manifold_gen_inc}"
            INTERFACE_COMPILE_DEFINITIONS "MANIFOLD_NO_IOSTREAM=1;MANIFOLD_NO_FILESYSTEM=1"
        )
        add_library(ISLWE::vendor_manifold ALIAS islwe_vendor_manifold)

        set(_jolt_defs "JPH_CROSS_PLATFORM_DETERMINISTIC=1;JPH_OBJECT_LAYER_BITS=16")
        if(_jolt_any_sanitizer)
            list(APPEND _jolt_defs "JPH_DISABLE_TEMP_ALLOCATOR=1" "JPH_DISABLE_CUSTOM_ALLOCATOR=1")
        endif()
        add_library(islwe_vendor_jolt STATIC IMPORTED GLOBAL)
        set_target_properties(islwe_vendor_jolt PROPERTIES
            IMPORTED_LOCATION "${_vlib_jolt}"
            INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/vendor/JoltPhysics"
            INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/vendor/JoltPhysics"
            INTERFACE_COMPILE_DEFINITIONS "${_jolt_defs}"
        )
        add_library(ISLWE::vendor_jolt ALIAS islwe_vendor_jolt)

        add_library(islwe_vendor_recastdetour STATIC IMPORTED GLOBAL)
        set_target_properties(islwe_vendor_recastdetour PROPERTIES
            IMPORTED_LOCATION "${_vlib_recastdetour}"
            INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/vendor/RecastDetour/Recast/Include;${CMAKE_CURRENT_SOURCE_DIR}/vendor/RecastDetour/Detour/Include"
            INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/vendor/RecastDetour/Recast/Include;${CMAKE_CURRENT_SOURCE_DIR}/vendor/RecastDetour/Detour/Include"
        )
        add_library(ISLWE::vendor_recastdetour ALIAS islwe_vendor_recastdetour)

        file(REMOVE "${CMAKE_CURRENT_BINARY_DIR}/vendor_expected_stamp.txt")
        return()
    endif()
endif()

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/vendor_expected_stamp.txt" "${_islwe_vendor_stamp}\n")

file(GLOB _zstd_common_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/zstd/lib/common/*.c")
file(GLOB _zstd_compress_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/zstd/lib/compress/*.c")
file(GLOB _zstd_decompress_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/zstd/lib/decompress/*.c")

add_library(islwe_vendor_zstd STATIC
    ${_zstd_common_sources}
    ${_zstd_compress_sources}
    ${_zstd_decompress_sources}
)
add_library(ISLWE::vendor_zstd ALIAS islwe_vendor_zstd)

set_target_properties(islwe_vendor_zstd PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(islwe_vendor_zstd
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/vendor/zstd/lib"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/vendor/zstd/lib/common"
)

target_compile_definitions(islwe_vendor_zstd PRIVATE
    ZSTD_DISABLE_ASM=1
    ZSTD_LEGACY_SUPPORT=0
    ZSTD_MULTITHREAD=0
)

if(MSVC)
    if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
        target_compile_options(islwe_vendor_zstd PRIVATE /fp:strict /utf-8 /w /WX- -clang:-ffp-contract=off)
    else()
        target_compile_options(islwe_vendor_zstd PRIVATE /fp:strict /utf-8 /w /WX-)
    endif()
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_zstd PRIVATE /fsanitize=address)
    else()
        target_compile_options(islwe_vendor_zstd PRIVATE $<$<CONFIG:Sanitize>:/fsanitize=address>)
    endif()
else()
    target_compile_options(islwe_vendor_zstd PRIVATE
        -ffp-contract=off
        -fno-fast-math
        -fno-associative-math
        -fno-reciprocal-math
        -w
        -Wno-error
    )
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_zstd PRIVATE
            -fsanitize=address,undefined
            -fno-sanitize-recover=all
            -fno-omit-frame-pointer
        )
    else()
        target_compile_options(islwe_vendor_zstd PRIVATE
            $<$<CONFIG:Sanitize>:-fsanitize=address,undefined;-fno-sanitize-recover=all;-fno-omit-frame-pointer>
        )
    endif()
endif()

file(GLOB _meshoptimizer_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/meshoptimizer/src/*.cpp")

add_library(islwe_vendor_meshoptimizer STATIC
    ${_meshoptimizer_sources}
)
add_library(ISLWE::vendor_meshoptimizer ALIAS islwe_vendor_meshoptimizer)

set_target_properties(islwe_vendor_meshoptimizer PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(islwe_vendor_meshoptimizer
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/vendor/meshoptimizer/src"
)

if(MSVC)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        target_compile_options(islwe_vendor_meshoptimizer PRIVATE /fp:strict /w /WX- /utf-8 -clang:-ffp-contract=off)
    else()
        target_compile_options(islwe_vendor_meshoptimizer PRIVATE /fp:strict /w /WX- /utf-8)
    endif()
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_meshoptimizer PRIVATE /fsanitize=address)
    else()
        target_compile_options(islwe_vendor_meshoptimizer PRIVATE $<$<CONFIG:Sanitize>:/fsanitize=address>)
    endif()
else()
    target_compile_options(islwe_vendor_meshoptimizer PRIVATE
        -ffp-contract=off
        -fno-fast-math
        -fno-associative-math
        -fno-reciprocal-math
        -w
        -Wno-error
    )
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_meshoptimizer PRIVATE
            -fsanitize=address,undefined
            -fno-sanitize-recover=all
            -fno-omit-frame-pointer
        )
    else()
        target_compile_options(islwe_vendor_meshoptimizer PRIVATE
            $<$<CONFIG:Sanitize>:-fsanitize=address,undefined;-fno-sanitize-recover=all;-fno-omit-frame-pointer>
        )
    endif()
endif()

# Ring-1 Manifold v4.0.0 (Apache-2.0, single-threaded deterministic CSG, L2_geometry adapter only, §1.4 #5)
file(GLOB _manifold_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/Manifold/src/*.cpp")

add_library(islwe_vendor_manifold STATIC
    ${_manifold_sources}
)
add_library(ISLWE::vendor_manifold ALIAS islwe_vendor_manifold)

set_target_properties(islwe_vendor_manifold PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(islwe_vendor_manifold
    SYSTEM PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/vendor/Manifold/include"
        "${_manifold_gen_inc}"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/vendor/Manifold/src"
)

target_compile_definitions(islwe_vendor_manifold
    PUBLIC
        MANIFOLD_NO_IOSTREAM=1
        MANIFOLD_NO_FILESYSTEM=1
    PRIVATE
        MANIFOLD_PAR=-1
)

if(MSVC)
    target_compile_definitions(islwe_vendor_manifold PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        target_compile_options(islwe_vendor_manifold PRIVATE /fp:strict /w /WX- /utf-8 /EHsc -clang:-ffp-contract=off)
        target_compile_definitions(islwe_vendor_manifold PRIVATE _USE_STD_VECTOR_ALGORITHMS=0)
    else()
        target_compile_options(islwe_vendor_manifold PRIVATE /fp:strict /w /WX- /utf-8 /EHsc)
    endif()
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_manifold PRIVATE /fsanitize=address)
    else()
        target_compile_options(islwe_vendor_manifold PRIVATE $<$<CONFIG:Sanitize>:/fsanitize=address>)
    endif()
else()
    target_compile_options(islwe_vendor_manifold PRIVATE
        -ffp-contract=off
        -fno-fast-math
        -fno-associative-math
        -fno-reciprocal-math
        -w
        -Wno-error
    )
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_manifold PRIVATE
            -fsanitize=address,undefined
            -fno-sanitize-recover=all
            -fno-omit-frame-pointer
        )
    else()
        target_compile_options(islwe_vendor_manifold PRIVATE
            $<$<CONFIG:Sanitize>:-fsanitize=address,undefined;-fno-sanitize-recover=all;-fno-omit-frame-pointer>
        )
    endif()
endif()

# Ring-1 JoltPhysics v5.7.0 (MIT, JPH_CROSS_PLATFORM_DETERMINISTIC, L4_physics adapter only, §1.4 #4)
file(GLOB_RECURSE _jolt_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/JoltPhysics/Jolt/*.cpp")

add_library(islwe_vendor_jolt STATIC
    ${_jolt_sources}
)
add_library(ISLWE::vendor_jolt ALIAS islwe_vendor_jolt)

set_target_properties(islwe_vendor_jolt PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(islwe_vendor_jolt
    SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/vendor/JoltPhysics"
)

# All JPH feature macros MUST be PUBLIC so JPH_VERSION_ID matches identically in islwe_physics (jolt_adapter.cpp).
target_compile_definitions(islwe_vendor_jolt PUBLIC
    JPH_CROSS_PLATFORM_DETERMINISTIC=1
    JPH_OBJECT_LAYER_BITS=16
)

if(_jolt_any_sanitizer)
    target_compile_definitions(islwe_vendor_jolt PUBLIC
        JPH_DISABLE_TEMP_ALLOCATOR=1
        JPH_DISABLE_CUSTOM_ALLOCATOR=1
    )
else()
    target_compile_definitions(islwe_vendor_jolt PUBLIC
        $<$<CONFIG:Sanitize>:JPH_DISABLE_TEMP_ALLOCATOR=1;JPH_DISABLE_CUSTOM_ALLOCATOR=1>
    )
endif()

if(MSVC)
    target_compile_definitions(islwe_vendor_jolt PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        target_compile_options(islwe_vendor_jolt PRIVATE /fp:strict /w /WX- /utf-8 /EHsc -clang:-ffp-contract=off)
        target_compile_definitions(islwe_vendor_jolt PRIVATE _USE_STD_VECTOR_ALGORITHMS=0)
    else()
        target_compile_options(islwe_vendor_jolt PRIVATE /fp:strict /w /WX- /utf-8 /EHsc)
    endif()
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_jolt PRIVATE /fsanitize=address)
    else()
        target_compile_options(islwe_vendor_jolt PRIVATE $<$<CONFIG:Sanitize>:/fsanitize=address>)
    endif()
else()
    target_compile_options(islwe_vendor_jolt PRIVATE
        -ffp-contract=off
        -fno-fast-math
        -fno-associative-math
        -fno-reciprocal-math
        -w
        -Wno-error
    )
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_jolt PRIVATE
            -fsanitize=address,undefined
            -fno-sanitize-recover=all
            -fno-omit-frame-pointer
        )
    else()
        target_compile_options(islwe_vendor_jolt PRIVATE
            $<$<CONFIG:Sanitize>:-fsanitize=address,undefined;-fno-sanitize-recover=all;-fno-omit-frame-pointer>
        )
    endif()
endif()

# Ring-1 Recast & Detour v1.6.0 (Zlib, tiles for walking, L4_navigation adapter only, §1.4 #6)
file(GLOB _recastdetour_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/RecastDetour/Recast/Source/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/RecastDetour/Detour/Source/*.cpp"
)

add_library(islwe_vendor_recastdetour STATIC
    ${_recastdetour_sources}
)
add_library(ISLWE::vendor_recastdetour ALIAS islwe_vendor_recastdetour)

set_target_properties(islwe_vendor_recastdetour PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(islwe_vendor_recastdetour
    SYSTEM PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/vendor/RecastDetour/Recast/Include"
        "${CMAKE_CURRENT_SOURCE_DIR}/vendor/RecastDetour/Detour/Include"
)

if(MSVC)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        target_compile_options(islwe_vendor_recastdetour PRIVATE /fp:strict /w /WX- /utf-8 -clang:-ffp-contract=off)
    else()
        target_compile_options(islwe_vendor_recastdetour PRIVATE /fp:strict /w /WX- /utf-8)
    endif()
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_recastdetour PRIVATE /fsanitize=address)
    else()
        target_compile_options(islwe_vendor_recastdetour PRIVATE $<$<CONFIG:Sanitize>:/fsanitize=address>)
    endif()
else()
    target_compile_options(islwe_vendor_recastdetour PRIVATE
        -ffp-contract=off
        -fno-fast-math
        -fno-associative-math
        -fno-reciprocal-math
        -w
        -Wno-error
    )
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_recastdetour PRIVATE
            -fsanitize=address,undefined
            -fno-sanitize-recover=all
            -fno-omit-frame-pointer
        )
    else()
        target_compile_options(islwe_vendor_recastdetour PRIVATE
            $<$<CONFIG:Sanitize>:-fsanitize=address,undefined;-fno-sanitize-recover=all;-fno-omit-frame-pointer>
        )
    endif()
endif()
