add_executable(islwe_worldtool
    main.cpp
    census.cpp
)
target_link_libraries(islwe_worldtool PRIVATE
    ISLWE::core
    ISLWE::runtime
    ISLWE::tools_common
)
islwe_configure_target(islwe_worldtool)
