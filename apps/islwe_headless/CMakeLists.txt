# Strictly zero GPU / zero windowing / zero audio-device links (§2.2)
add_executable(islwe_headless
    main.cpp
    walk_probe.cpp
)
target_link_libraries(islwe_headless PRIVATE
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
    ISLWE::tools_common
    ISLWE::runtime
)
islwe_configure_target(islwe_headless)
