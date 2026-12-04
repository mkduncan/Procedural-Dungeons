add_library(islwe_math STATIC
    src/noise.cpp
    src/predicates.cpp
)
add_library(ISLWE::math ALIAS islwe_math)
target_include_directories(islwe_math PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_math PUBLIC ISLWE::core)
islwe_configure_target(islwe_math)
