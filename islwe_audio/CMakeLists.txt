add_library(islwe_audio STATIC
    src/audio_engine.cpp
)
add_library(ISLWE::audio ALIAS islwe_audio)
target_include_directories(islwe_audio PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_audio PUBLIC ISLWE::core ISLWE::math ISLWE::media)
islwe_configure_target(islwe_audio)
if(WIN32)
    target_link_libraries(islwe_audio PUBLIC ole32 mmdevapi uuid)
elseif(UNIX AND NOT APPLE)
    target_link_libraries(islwe_audio PUBLIC asound pthread)
endif()
