add_library(islwe_tools_common STATIC
    src/tools_common.cpp
)
add_library(ISLWE::tools_common ALIAS islwe_tools_common)
target_include_directories(islwe_tools_common PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_tools_common PUBLIC
    ISLWE::core
    ISLWE::config
    ISLWE::world
    ISLWE::persistence
    ISLWE::generation
    ISLWE::simulation
    ISLWE::media
    ISLWE::release_support
)
islwe_configure_target(islwe_tools_common)

# Developer-only immediate-mode debug UI deck (ImmediateDeck) — physically hosted in L7_tools_common,
# isolated target/headers from Ring-0 islwe_tools_common so islwe_game and islwe_headless NEVER include or link it,
# and pure-CPU (links ONLY ISLWE::hud_canvas + ISLWE::text; ZERO ISLWE::render_vk / vulkan.h) (§2.2, §15.5.1)
add_library(islwe_debug_deck STATIC
    debug_deck_src/immediate_deck.cpp
)
add_library(ISLWE::debug_deck ALIAS islwe_debug_deck)
target_include_directories(islwe_debug_deck PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/debug_deck_include")
target_link_libraries(islwe_debug_deck PUBLIC ISLWE::hud_canvas ISLWE::text)
islwe_configure_target(islwe_debug_deck)
