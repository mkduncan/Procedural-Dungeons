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
set(_manifold_gen_inc "${CMAKE_CURRENT_BINARY_DIR}/manifold_gen/include")
file(MAKE_DIRECTORY "${_manifold_gen_inc}/manifold")
file(WRITE "${_manifold_gen_inc}/manifold/version.h"
    "#pragma once\n"
    "#define MANIFOLD_VERSION_MAJOR 4\n"
    "#define MANIFOLD_VERSION_MINOR 0\n"
    "#define MANIFOLD_VERSION_PATCH 0\n"
)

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

set(_jolt_any_sanitizer OFF)
if(_islwe_sanitize_active OR CMAKE_CXX_FLAGS MATCHES "fsanitize=")
    set(_jolt_any_sanitizer ON)
endif()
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
