add_library(islwe_persistence STATIC
    src/container_v2.cpp
)
add_library(ISLWE::persistence ALIAS islwe_persistence)
target_include_directories(islwe_persistence PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_persistence PUBLIC ISLWE::core ISLWE::world)
islwe_configure_target(islwe_persistence)
