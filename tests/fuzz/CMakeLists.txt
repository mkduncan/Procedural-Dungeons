# Optional libFuzzer targets (-DISLWE_BUILD_FUZZERS=ON, Clang with libFuzzer)
function(islwe_add_fuzzer target_name source_file)
    add_executable(${target_name} ${source_file})
    islwe_configure_target(${target_name})
    target_compile_options(${target_name} PRIVATE -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer)
    target_link_options(${target_name} PRIVATE -fsanitize=fuzzer,address,undefined)
endfunction()

islwe_add_fuzzer(fuzz_container_v2 fuzz_container_v2.cpp)
target_link_libraries(fuzz_container_v2 PRIVATE ISLWE::persistence ISLWE::world ISLWE::core)

islwe_add_fuzzer(fuzz_container_v3 fuzz_container_v3.cpp)
target_link_libraries(fuzz_container_v3 PRIVATE ISLWE::persistence ISLWE::core)

islwe_add_fuzzer(fuzz_upgx_event_stub fuzz_upgx_event_stub.cpp)
target_link_libraries(fuzz_upgx_event_stub PRIVATE ISLWE::world ISLWE::core)

islwe_add_fuzzer(fuzz_lz_block fuzz_lz_block.cpp)
target_link_libraries(fuzz_lz_block PRIVATE ISLWE::persistence ISLWE::core)

islwe_add_fuzzer(fuzz_utf8_json fuzz_utf8_json.cpp)
target_link_libraries(fuzz_utf8_json PRIVATE ISLWE::core)

islwe_add_fuzzer(fuzz_replay_json fuzz_replay_json.cpp)
target_link_libraries(fuzz_replay_json PRIVATE ISLWE::simulation ISLWE::core)

islwe_add_fuzzer(fuzz_islwepak fuzz_islwepak.cpp)
target_link_libraries(fuzz_islwepak PRIVATE ISLWE::tools_common ISLWE::world ISLWE::core)

islwe_add_fuzzer(fuzz_local_path fuzz_local_path.cpp)
target_link_libraries(fuzz_local_path PRIVATE ISLWE::navigation ISLWE::world ISLWE::core)

islwe_add_fuzzer(fuzz_population fuzz_population.cpp)
target_link_libraries(fuzz_population PRIVATE ISLWE::world ISLWE::core)

islwe_add_fuzzer(fuzz_moment fuzz_moment.cpp)
target_link_libraries(fuzz_moment PRIVATE ISLWE::runtime ISLWE::navigation ISLWE::world ISLWE::core)
