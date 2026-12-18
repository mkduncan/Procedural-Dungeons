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
