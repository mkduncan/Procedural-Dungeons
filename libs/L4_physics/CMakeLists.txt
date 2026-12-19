add_library(islwe_physics STATIC
    src/jolt_adapter.cpp
    src/physics.cpp
)
add_library(ISLWE::physics ALIAS islwe_physics)
target_include_directories(islwe_physics PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_physics
    PUBLIC ISLWE::core ISLWE::math ISLWE::geometry ISLWE::world
    PRIVATE ISLWE::vendor_jolt
)
islwe_configure_target(islwe_physics)
