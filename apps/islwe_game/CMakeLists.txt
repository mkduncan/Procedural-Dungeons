if(NOT ISLWE_HEADLESS_ONLY)
# Shipping game executable — MUST NOT link ISLWE::debug_deck (ImmediateDeck)! (§2.2 #7, §15.5.1 #3)
add_executable(islwe_game
    main.cpp
    game_saves.cpp
    game_settings.cpp
    main_menu.cpp
    game_hud.cpp
    frame_time_overlay.cpp
    hit_marks.cpp
    first_session_guide.cpp
    game_cli_modes.cpp
    play_core.cpp
    scripted_walk.cpp
    scripted_walk_figures.cpp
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
    ISLWE::runtime
)
islwe_configure_target(islwe_game)
endif()
