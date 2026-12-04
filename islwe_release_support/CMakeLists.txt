add_library(islwe_release_support STATIC
    src/release_support.cpp
)
add_library(ISLWE::release_support ALIAS islwe_release_support)
target_include_directories(islwe_release_support PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(islwe_release_support PUBLIC ISLWE::core)
islwe_configure_target(islwe_release_support)
if(WIN32)
    target_link_libraries(islwe_release_support PUBLIC dbghelp psapi ws2_32)
endif()
