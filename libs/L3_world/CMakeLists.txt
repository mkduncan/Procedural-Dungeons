add_library(islwe_world STATIC
    src/channels.cpp
    src/flux_ledger.cpp
    src/step_lists.cpp
    src/stream_director.cpp
    src/mod_sandbox.cpp
    src/population.cpp
)
add_library(ISLWE::world ALIAS islwe_world)
target_include_directories(islwe_world PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_world PUBLIC ISLWE::core ISLWE::math ISLWE::config ISLWE::geometry)
islwe_configure_target(islwe_world)
