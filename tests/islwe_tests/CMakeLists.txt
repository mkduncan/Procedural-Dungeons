add_executable(islwe_tests
    main.cpp
)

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
else()
    target_compile_definitions(islwe_tests PRIVATE ISLWE_HEADLESS_ONLY=1)
endif()

add_test(NAME islwe_all_gates COMMAND islwe_tests)
