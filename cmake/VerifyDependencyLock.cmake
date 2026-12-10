# Offline verification of vendored Ring-1 third-party dependencies against third_party/third_party.lock.toml (§1.4, §2.2).
find_package(Python3 REQUIRED COMPONENTS Interpreter)

execute_process(
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/scripts/verify_dependency_lock.py"
            --repo-root "${CMAKE_SOURCE_DIR}"
    RESULT_VARIABLE _islwe_lock_rc
    OUTPUT_VARIABLE _islwe_lock_out
    ERROR_VARIABLE _islwe_lock_err
)
if(NOT _islwe_lock_rc EQUAL 0)
    message(FATAL_ERROR
        "ISLWE third_party dependency lock verification failed:\n${_islwe_lock_out}\n${_islwe_lock_err}")
endif()
message(STATUS "${_islwe_lock_out}")
