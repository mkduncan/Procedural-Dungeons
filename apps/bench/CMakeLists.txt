add_executable(islwe_bench
    main.cpp
)
target_link_libraries(islwe_bench PRIVATE
    ISLWE::core
    ISLWE::config
    ISLWE::audio
    ISLWE::media
    ISLWE::simulation
    ISLWE::release_support
    ISLWE::tools_common
    ISLWE::infinite_streamer
)
if(NOT ISLWE_HEADLESS_ONLY)
    target_link_libraries(islwe_bench PRIVATE ISLWE::render_vk)
endif()
islwe_configure_target(islwe_bench)
