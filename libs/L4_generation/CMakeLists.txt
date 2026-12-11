add_library(islwe_generation STATIC
    src/geology.cpp
    src/speleogenesis.cpp
    src/hydrology.cpp
    src/constructed_spaces.cpp
    src/constraint_coordinator.cpp
)
add_library(ISLWE::generation ALIAS islwe_generation)
target_include_directories(islwe_generation PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_generation PUBLIC ISLWE::core ISLWE::math ISLWE::config ISLWE::geometry ISLWE::world)
islwe_configure_target(islwe_generation)
