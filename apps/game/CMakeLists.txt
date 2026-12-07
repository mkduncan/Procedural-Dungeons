# Shared Infinite 3D Volumetric World Streamer + Loopback QA Server library
add_library(islwe_infinite_streamer STATIC
    infinite_world_planning.cpp
    infinite_world_spawning.cpp
    infinite_world_sdf.cpp
    infinite_world_physics.cpp
    infinite_world_entities.cpp
    infinite_world_interactions.cpp
    infinite_world_meshing.cpp
    infinite_world_scene.cpp
    loopback_server.cpp
)
add_library(ISLWE::infinite_streamer ALIAS islwe_infinite_streamer)
target_include_directories(islwe_infinite_streamer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(islwe_infinite_streamer PUBLIC
    ISLWE::core
    ISLWE::math
    ISLWE::geometry
    ISLWE::world
    ISLWE::generation
    ISLWE::physics
    ISLWE::simulation
    ISLWE::media
    ISLWE::text
)
if(NOT ISLWE_HEADLESS_ONLY)
    target_link_libraries(islwe_infinite_streamer PUBLIC ISLWE::render_vk)
else()
    # Uses pure-CPU POD vertex/UBO structs from renderer.hpp without linking Vulkan
    target_include_directories(islwe_infinite_streamer PUBLIC
        "${CMAKE_SOURCE_DIR}/islwe_render_vk/include"
    )
    target_link_libraries(islwe_infinite_streamer PUBLIC ISLWE::platform)
endif()
islwe_configure_target(islwe_infinite_streamer)
if(WIN32)
    target_link_libraries(islwe_infinite_streamer PUBLIC ws2_32)
endif()

if(NOT ISLWE_HEADLESS_ONLY)
# Shipping game executable — MUST NOT link ISLWE::debug_deck (ImmediateDeck)! (§1.3 #7, §16.4 #3)
add_executable(islwe_game
    main.cpp
    game_settings.cpp
    game_hud.cpp
    game_cli_modes.cpp
)
target_link_libraries(islwe_game PRIVATE
    ISLWE::core
    ISLWE::math
    ISLWE::config
    ISLWE::geometry
    ISLWE::world
    ISLWE::generation
    ISLWE::persistence
    ISLWE::physics
    ISLWE::navigation
    ISLWE::simulation
    ISLWE::media
    ISLWE::audio
    ISLWE::text
    ISLWE::platform
    ISLWE::render_vk
    ISLWE::release_support
    ISLWE::tools_common
    ISLWE::infinite_streamer
)
islwe_configure_target(islwe_game)
endif()
