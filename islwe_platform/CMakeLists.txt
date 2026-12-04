add_library(islwe_platform STATIC
    src/platform.cpp
)
add_library(ISLWE::platform ALIAS islwe_platform)
target_include_directories(islwe_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_platform PUBLIC ISLWE::core)
islwe_configure_target(islwe_platform)
if(WIN32)
    target_link_libraries(islwe_platform PUBLIC user32 gdi32 xinput)
elseif(UNIX AND NOT APPLE)
    target_link_libraries(islwe_platform PUBLIC dl pthread)
endif()
