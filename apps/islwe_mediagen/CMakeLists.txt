add_executable(islwe_mediagen
    main.cpp
)
target_link_libraries(islwe_mediagen PRIVATE
    ISLWE::core
    ISLWE::media
    ISLWE::tools_common
)
islwe_configure_target(islwe_mediagen)
