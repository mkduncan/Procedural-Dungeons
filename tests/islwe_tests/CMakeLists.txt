set(ISLWE_TEST_SOURCES
    main.cpp
    gate_1_crypto_math_config.cpp
    gate_2_spatial_predicates.cpp
    gate_3_sdf_surfacenets.cpp
    gate_4_geology_hydro_dungeons.cpp
    gate_5_ecology_economy_replay.cpp
    gate_6_persistence_sandbox.cpp
    gate_7_media_audio_voice_bidi.cpp
    gates_and_levers.cpp
    population_saves.cpp
    fights_go_on.cpp
    moment_in_saves.cpp
    population_in_play.cpp
    levels_by_distance.cpp
    rock_without_holes.cpp
    bodies_face_their_way.cpp
    receipts_come_once.cpp
    large_worlds.cpp
    rock_far_away.cpp
    rooms_left_behind.cpp
    walk_tiles.cpp
    drawn_is_solid.cpp
    near_bodies.cpp
    roofs_hold.cpp
    air_and_flame.cpp
    worlds_keep_their_generator.cpp
    lights_have_a_thing.cpp
    walkers.cpp
    ../../apps/islwe_game/air_words.cpp
    ../../apps/islwe_game/game_saves.cpp
    ../../apps/islwe_game/play_core.cpp
)
if(NOT ISLWE_HEADLESS_ONLY)
    list(APPEND ISLWE_TEST_SOURCES
        gate_8_vulkan_renders.cpp
        hits_on_screen.cpp
        light_and_dark.cpp
        play_in_the_dark.cpp
        ../../apps/islwe_game/game_hud.cpp
        ../../apps/islwe_game/game_settings.cpp
        ../../apps/islwe_game/lamp_words.cpp
        ../../apps/islwe_game/frame_time_overlay.cpp
        ../../apps/islwe_game/first_session_guide.cpp
        ../../apps/islwe_game/hit_marks.cpp
    )
endif()

add_library(islwe_upg_c11_abi STATIC upg_backend_c11_test.c)
target_compile_features(islwe_upg_c11_abi PRIVATE c_std_11)
set_target_properties(islwe_upg_c11_abi PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)
target_link_libraries(islwe_upg_c11_abi PRIVATE ISLWE::core)
if(MSVC)
    if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
        target_compile_options(islwe_upg_c11_abi PRIVATE /W4 /WX /utf-8 /fp:strict -clang:-ffp-contract=off)
    else()
        target_compile_options(islwe_upg_c11_abi PRIVATE /W4 /WX /utf-8 /fp:strict)
    endif()
    if(_islwe_sanitize_active)
        target_compile_options(islwe_upg_c11_abi PRIVATE /fsanitize=address)
    else()
        target_compile_options(islwe_upg_c11_abi PRIVATE $<$<CONFIG:Sanitize>:/fsanitize=address>)
    endif()
else()
    target_compile_options(islwe_upg_c11_abi PRIVATE
        -Wall -Wextra -Wpedantic -Wconversion -Werror
        -ffp-contract=off -fno-fast-math -fno-associative-math -fno-reciprocal-math
    )
    if(_islwe_sanitize_active)
        target_compile_options(islwe_upg_c11_abi PRIVATE
            -fsanitize=address,undefined
            -fno-sanitize-recover=all
            -fno-omit-frame-pointer
        )
    else()
        target_compile_options(islwe_upg_c11_abi PRIVATE
            $<$<CONFIG:Sanitize>:-fsanitize=address,undefined;-fno-sanitize-recover=all;-fno-omit-frame-pointer>
        )
    endif()
endif()

add_executable(islwe_tests ${ISLWE_TEST_SOURCES})

islwe_configure_target(islwe_tests)

target_link_libraries(islwe_tests PRIVATE
    islwe_upg_c11_abi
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
    ISLWE::release_support
    ISLWE::tools_common
    ISLWE::runtime
    ISLWE::generated_tables
)
target_include_directories(islwe_tests PRIVATE "${CMAKE_SOURCE_DIR}/apps/islwe_game")
target_compile_definitions(islwe_tests PRIVATE
    ISLWE_TEST_FIXTURES_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures"
)
if(NOT ISLWE_HEADLESS_ONLY)
    target_link_libraries(islwe_tests PRIVATE ISLWE::render_vk ISLWE::debug_deck)
    target_compile_definitions(islwe_tests PRIVATE
        ISLWE_TEST_REF_DIR="${CMAKE_CURRENT_SOURCE_DIR}/references"
    )
endif()

add_test(NAME gate_1_crypto_math_config                    COMMAND islwe_tests --gate 1)
add_test(NAME gate_2_spatial_and_predicates                COMMAND islwe_tests --gate 2)
add_test(NAME gate_3_sdf_surfacenets_portal_lattice        COMMAND islwe_tests --gate 3)
add_test(NAME gate_4_geology_hydro_gas_structure_dungeons  COMMAND islwe_tests --gate 4 --without-long)
add_test(NAME gate_5_ecology_economy_epistemic_realization COMMAND islwe_tests --gate 5 --without-long)
add_test(NAME gate_6_persistence_crash_recovery_sandbox    COMMAND islwe_tests --gate 6 --without-long)
add_test(NAME gate_7_media_audio_klatt_bidi                COMMAND islwe_tests --gate 7)
# The long tests of gates 4 to 6: creatures on their ways, and games that are saved, loaded and gone on with
add_test(NAME long_walks_of_gates_4_and_5                  COMMAND islwe_tests --gate 4 --gate 5 --only-long)
add_test(NAME long_games_of_gate_6                         COMMAND islwe_tests --gate 6 --only-long)
# What a player sees of the rock, in thousands of pictures
add_test(NAME long_views_of_gate_5                         COMMAND islwe_tests --gate 5 --only-views)
# Where the light in hundreds of pictures comes from, and who sees the player by it
add_test(NAME lights_of_gate_5                             COMMAND islwe_tests --gate 5 --only-lights)
set(_islwe_gate_timeout 180)
set(_islwe_gate3_timeout 420)
set(_islwe_gate4_timeout 180)
set(_islwe_gate5_timeout 180)
set(_islwe_long_walks_timeout 180)
set(_islwe_long_games_timeout 180)
set(_islwe_long_views_timeout 180)
set(_islwe_gate8_timeout 300)
if(CMAKE_BUILD_TYPE STREQUAL "Dev" OR CMAKE_BUILD_TYPE STREQUAL "Debug")
    # Unoptimized /Od /RTC1 debug builds with checked STL iterators are 10-15x slower than /O2 (B-11)
    set(_islwe_gate_timeout 480)
    set(_islwe_gate3_timeout 2400)
    set(_islwe_gate4_timeout 793) # 1.5 times the slowest of the five runs of PROBE-351s
    set(_islwe_gate5_timeout 480)
    # 1.5 times the slowest of five runs: 1,068.1 s and 858.2 s (WORLD-370t)
    set(_islwe_long_walks_timeout 1602)
    set(_islwe_long_games_timeout 1287)
    set(_islwe_long_views_timeout 935) # As above, with three other tests beside it: 622.8 s (PROBE-370cc)
    set(_islwe_gate8_timeout 600)
endif()
if(CMAKE_CXX_FLAGS MATCHES "-fsanitize=thread")
    # 1.5 times the slowest run on ubuntu-24.04: 607.16 s of six, 228.38 s and 165.63 s of five (PROBE-351p, PROBE-351r)
    set(_islwe_gate3_timeout 911)
    set(_islwe_gate4_timeout 343)
    set(_islwe_gate5_timeout 249)
    # As above: 423.6 s and 392.1 s of five (WORLD-370t)
    set(_islwe_long_walks_timeout 635)
    set(_islwe_long_games_timeout 588)
    set(_islwe_long_views_timeout 336) # As above: 223.9 s of ten (PROBE-370z, PROBE-370aa)
elseif(ISLWE_SANITIZE)
    # 1.5 times the slowest of five runs on ubuntu-24.04: 164.23 s (PROBE-351q)
    set(_islwe_gate4_timeout 247)
    # As above: 260.1 s and 229.3 s (WORLD-370t)
    set(_islwe_long_walks_timeout 390)
    set(_islwe_long_games_timeout 344)
endif()
set_tests_properties(
    gate_1_crypto_math_config
    gate_2_spatial_and_predicates
    gate_6_persistence_crash_recovery_sandbox
    gate_7_media_audio_klatt_bidi
    lights_of_gate_5
    PROPERTIES TIMEOUT ${_islwe_gate_timeout}
)
# Gate 3 runs 20-seed 6-face unrounded seams, 27-chunk manifoldness, & full LOD1/LOD2 horizon verification (B-11)
set_tests_properties(gate_3_sdf_surfacenets_portal_lattice PROPERTIES TIMEOUT ${_islwe_gate3_timeout})
set_tests_properties(gate_4_geology_hydro_gas_structure_dungeons PROPERTIES TIMEOUT ${_islwe_gate4_timeout})
set_tests_properties(gate_5_ecology_economy_epistemic_realization PROPERTIES TIMEOUT ${_islwe_gate5_timeout})
set_tests_properties(long_walks_of_gates_4_and_5 PROPERTIES TIMEOUT ${_islwe_long_walks_timeout})
set_tests_properties(long_games_of_gate_6 PROPERTIES TIMEOUT ${_islwe_long_games_timeout})
set_tests_properties(long_views_of_gate_5 PROPERTIES TIMEOUT ${_islwe_long_views_timeout})
if(NOT ISLWE_HEADLESS_ONLY AND ISLWE_ENABLE_GPU_TESTS)
    add_test(NAME gate_8_vulkan_shadowed_ggx_screenshots   COMMAND islwe_tests --gate 8)
    set_tests_properties(gate_8_vulkan_shadowed_ggx_screenshots PROPERTIES TIMEOUT ${_islwe_gate8_timeout} SKIP_RETURN_CODE 77)
endif()
