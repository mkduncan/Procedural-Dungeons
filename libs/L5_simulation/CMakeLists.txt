add_library(islwe_simulation STATIC
    src/hydro_gas_fire.cpp
    src/rock_mechanics.cpp
    src/living_world.cpp
    src/perception.cpp
    src/realization.cpp
)
add_library(ISLWE::simulation ALIAS islwe_simulation)
target_include_directories(islwe_simulation PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_simulation PUBLIC
    ISLWE::core
    ISLWE::math
    ISLWE::config
    ISLWE::geometry
    ISLWE::world
    ISLWE::generation
    ISLWE::physics
    ISLWE::navigation
)
islwe_configure_target(islwe_simulation)
