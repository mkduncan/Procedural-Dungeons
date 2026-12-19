add_library(islwe_geometry STATIC
    src/cluster_dag.cpp
    src/manifold_adapter.cpp
    src/mesh_verifier.cpp
    src/sdf_graph.cpp
    src/sparse_volume.cpp
    src/surface_nets.cpp
)
add_library(ISLWE::geometry ALIAS islwe_geometry)
target_include_directories(islwe_geometry PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_geometry
    PUBLIC ISLWE::core ISLWE::math ISLWE::generated_tables
    PRIVATE ISLWE::vendor_meshoptimizer ISLWE::vendor_manifold
)
islwe_configure_target(islwe_geometry)
