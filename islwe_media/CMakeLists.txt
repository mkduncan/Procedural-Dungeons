add_library(islwe_media STATIC
    src/geometry_assets.cpp
    src/materials.cpp
    src/audio_synth.cpp
    src/voice_klatt.cpp
)
add_library(ISLWE::media ALIAS islwe_media)
target_include_directories(islwe_media PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_media PUBLIC ISLWE::core ISLWE::math ISLWE::geometry)
islwe_configure_target(islwe_media)
