add_library(islwe_core STATIC
    src/crypto.cpp
    src/utf8_json.cpp
    src/job_system.cpp
)
add_library(ISLWE::core ALIAS islwe_core)
target_include_directories(islwe_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
islwe_configure_target(islwe_core)
if(UNIX AND NOT APPLE)
    target_link_libraries(islwe_core PUBLIC pthread)
endif()
