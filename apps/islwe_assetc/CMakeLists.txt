add_executable(islwe_assetc
    main.cpp
)
target_link_libraries(islwe_assetc PRIVATE
    ISLWE::core
    ISLWE::world
    ISLWE::tools_common
)
islwe_configure_target(islwe_assetc)
