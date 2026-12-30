add_library(islwe_navigation STATIC
    src/hier_graph.cpp
    src/navigation.cpp
    src/recast_tiles.cpp
    src/sparse_volume_tree.cpp
    src/walk_mesh.cpp
)
add_library(ISLWE::navigation ALIAS islwe_navigation)
target_include_directories(islwe_navigation PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_navigation
    PUBLIC ISLWE::core ISLWE::math ISLWE::geometry ISLWE::world
    PRIVATE ISLWE::vendor_recastdetour
)
islwe_configure_target(islwe_navigation)
