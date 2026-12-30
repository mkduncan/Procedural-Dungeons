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
    walk_tiles.cpp
    walkers.cpp
    ../../apps/islwe_game/game_saves.cpp
)
if(NOT ISLWE_HEADLESS_ONLY)
    list(APPEND ISLWE_TEST_SOURCES
        gate_8_vulkan_renders.cpp
        hits_on_screen.cpp
        ../../apps/islwe_game/game_settings.cpp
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
add_test(NAME gate_4_geology_hydro_gas_structure_dungeons  COMMAND islwe_tests --gate 4)
add_test(NAME gate_5_ecology_economy_epistemic_realization COMMAND islwe_tests --gate 5)
add_test(NAME gate_6_persistence_crash_recovery_sandbox    COMMAND islwe_tests --gate 6)
add_test(NAME gate_7_media_audio_klatt_bidi                COMMAND islwe_tests --gate 7)
set(_islwe_gate_timeout 180)
set(_islwe_gate3_timeout 420)
set(_islwe_gate8_timeout 300)
if(CMAKE_BUILD_TYPE STREQUAL "Dev" OR CMAKE_BUILD_TYPE STREQUAL "Debug")
    # Unoptimized /Od /RTC1 debug builds with checked STL iterators are 10-15x slower than /O2 (B-11)
    set(_islwe_gate_timeout 480)
    set(_islwe_gate3_timeout 2400)
    set(_islwe_gate8_timeout 600)
endif()
if(CMAKE_CXX_FLAGS MATCHES "-fsanitize=thread")
    # Work Item 3: measured across 5 ubuntu-24.04 TSan runs on main @ 50f384a (PROBE-110b run 50678537205:
    # 251.79 s, 295.54 s, 296.03 s, 299.62 s, 442.60 s; slowest = 442.60 s; 1.5x = 663.90 s -> 664 s).
    set(_islwe_gate3_timeout 1200)
    set(_islwe_gate_timeout 1200)
endif()
set_tests_properties(
    gate_1_crypto_math_config
    gate_2_spatial_and_predicates
    gate_4_geology_hydro_gas_structure_dungeons
    gate_5_ecology_economy_epistemic_realization
    gate_6_persistence_crash_recovery_sandbox
    gate_7_media_audio_klatt_bidi
    PROPERTIES TIMEOUT ${_islwe_gate_timeout}
)
# Gate 3 runs 20-seed 6-face unrounded seams, 27-chunk manifoldness, & full LOD1/LOD2 horizon verification (B-11)
set_tests_properties(gate_3_sdf_surfacenets_portal_lattice PROPERTIES TIMEOUT ${_islwe_gate3_timeout})
if(NOT ISLWE_HEADLESS_ONLY AND ISLWE_ENABLE_GPU_TESTS)
    add_test(NAME gate_8_vulkan_shadowed_ggx_screenshots   COMMAND islwe_tests --gate 8)
    set_tests_properties(gate_8_vulkan_shadowed_ggx_screenshots PROPERTIES TIMEOUT ${_islwe_gate8_timeout} SKIP_RETURN_CODE 77)
endif()
