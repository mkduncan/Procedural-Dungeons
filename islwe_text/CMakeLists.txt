add_library(islwe_text STATIC
    src/text_shaper.cpp
)
add_library(ISLWE::text ALIAS islwe_text)
target_include_directories(islwe_text PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_text PUBLIC ISLWE::core)
islwe_configure_target(islwe_text)
