set(ISLWE_TEST_SOURCES
    main.cpp
    gate_1_crypto_math_config.cpp
    gate_2_spatial_predicates.cpp
    gate_3_sdf_surfacenets.cpp
    gate_4_geology_hydro_dungeons.cpp
    gate_5_ecology_economy_replay.cpp
    gate_6_persistence_sandbox.cpp
    gate_7_media_audio_voice_bidi.cpp
)
if(NOT ISLWE_HEADLESS_ONLY)
    list(APPEND ISLWE_TEST_SOURCES gate_8_vulkan_renders.cpp ../../apps/game/game_settings.cpp)
endif()

add_executable(islwe_tests ${ISLWE_TEST_SOURCES})

islwe_configure_target(islwe_tests)

target_link_libraries(islwe_tests PRIVATE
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
    ISLWE::infinite_streamer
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
set_tests_properties(
    gate_1_crypto_math_config
    gate_2_spatial_and_predicates
    gate_4_geology_hydro_gas_structure_dungeons
    gate_5_ecology_economy_epistemic_realization
    gate_6_persistence_crash_recovery_sandbox
    gate_7_media_audio_klatt_bidi
    PROPERTIES TIMEOUT 180
)
# Unoptimized (/Od) dev builds need >180 s for Gate 3's 20-seed 6-face seam + full LOD verification (B-11)
set_tests_properties(gate_3_sdf_surfacenets_portal_lattice PROPERTIES TIMEOUT 420)
if(NOT ISLWE_HEADLESS_ONLY AND ISLWE_ENABLE_GPU_TESTS)
    add_test(NAME gate_8_vulkan_shadowed_ggx_screenshots   COMMAND islwe_tests --gate 8)
    set_tests_properties(gate_8_vulkan_shadowed_ggx_screenshots PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
endif()
