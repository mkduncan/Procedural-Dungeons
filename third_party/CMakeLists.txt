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
    target_compile_options(islwe_vendor_zstd PRIVATE /w /WX-)
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_zstd PRIVATE /fsanitize=address)
    endif()
else()
    target_compile_options(islwe_vendor_zstd PRIVATE -w -Wno-error)
    if(_islwe_sanitize_active)
        target_compile_options(islwe_vendor_zstd PRIVATE
            -fsanitize=address,undefined
            -fno-sanitize-recover=all
            -fno-omit-frame-pointer
        )
    endif()
endif()
