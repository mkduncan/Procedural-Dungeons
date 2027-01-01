# Layer 8 Runtime Coordinator: Infinite 3D Volumetric World Streamer + Loopback QA Server (§2.2)
add_library(islwe_runtime STATIC
    src/infinite_world_planning.cpp
    src/infinite_world_places.cpp
    src/infinite_world_air.cpp
    src/infinite_world_falls.cpp
    src/infinite_world_roofs.cpp
    src/infinite_world_spawning.cpp
    src/infinite_world_sdf.cpp
    src/infinite_world_physics.cpp
    src/infinite_world_entities.cpp
    src/infinite_world_interactions.cpp
    src/infinite_world_meshing.cpp
    src/infinite_world_scene.cpp
    src/infinite_world_measure.cpp
    src/infinite_world_sound.cpp
    src/infinite_world_walk.cpp
    src/infinite_world_moment.cpp
    src/infinite_world_levels.cpp
    src/play_moment.cpp
    src/loopback_server.cpp
)
add_library(ISLWE::runtime ALIAS islwe_runtime)
target_include_directories(islwe_runtime PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(islwe_runtime PUBLIC
    ISLWE::core
    ISLWE::math
    ISLWE::geometry
    ISLWE::world
    ISLWE::generation
    ISLWE::physics
    ISLWE::navigation
    ISLWE::simulation
    ISLWE::media
    ISLWE::text
    ISLWE::render_types
)
target_link_libraries(islwe_runtime PRIVATE ISLWE::persistence)
islwe_configure_target(islwe_runtime)
if(WIN32)
    target_link_libraries(islwe_runtime PUBLIC ws2_32)
endif()
