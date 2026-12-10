add_library(islwe_tools_common STATIC
    src/tools_common.cpp
)
add_library(ISLWE::tools_common ALIAS islwe_tools_common)
target_include_directories(islwe_tools_common PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_tools_common PUBLIC
    ISLWE::core
    ISLWE::config
    ISLWE::world
    ISLWE::persistence
    ISLWE::generation
    ISLWE::simulation
    ISLWE::media
    ISLWE::release_support
)
islwe_configure_target(islwe_tools_common)
