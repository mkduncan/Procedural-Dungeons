# Build-time deterministic lookup-table generator (§2.2, §2.3, §15.2.2)

add_executable(islwe_tablegen
    "${CMAKE_SOURCE_DIR}/tools/islwe_tablegen/main.cpp"
)
target_link_libraries(islwe_tablegen PRIVATE ISLWE::core)
islwe_configure_target(islwe_tablegen)

set(_islwe_tablegen_dir "${CMAKE_BINARY_DIR}/generated_tables")
set(_islwe_generated_headers
    "${_islwe_tablegen_dir}/islwe/tables/mc_dc_tables.hpp"
    "${_islwe_tablegen_dir}/islwe/tables/blue_noise_64.hpp"
    "${_islwe_tablegen_dir}/islwe/tables/hrtf_table_72.hpp"
)

add_custom_command(
    OUTPUT ${_islwe_generated_headers}
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_islwe_tablegen_dir}/islwe/tables"
    COMMAND islwe_tablegen --out-dir "${_islwe_tablegen_dir}"
    DEPENDS islwe_tablegen "${CMAKE_SOURCE_DIR}/tools/islwe_tablegen/main.cpp"
    COMMENT "Generating deterministic MC/DC, blue-noise & 72-direction HRTF lookup tables (§2.3)"
    VERBATIM
)

add_custom_target(islwe_tablegen_generate ALL DEPENDS ${_islwe_generated_headers})

add_library(islwe_generated_tables INTERFACE)
add_library(ISLWE::generated_tables ALIAS islwe_generated_tables)
target_include_directories(islwe_generated_tables INTERFACE "${_islwe_tablegen_dir}")
add_dependencies(islwe_generated_tables islwe_tablegen_generate)
