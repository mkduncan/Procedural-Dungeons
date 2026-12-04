add_library(islwe_config STATIC
    src/config.cpp
)
add_library(ISLWE::config ALIAS islwe_config)
target_include_directories(islwe_config PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_config PUBLIC ISLWE::core)
islwe_configure_target(islwe_config)
