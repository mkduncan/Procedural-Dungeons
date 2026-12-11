# Portable GLSL 460 -> SPIR-V -> validated constexpr uint32_t[] C++23 header embedder (§2.3, §2.3.1).
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(ISLWE_SPIRV_VERIFY_SCRIPT "${CMAKE_SOURCE_DIR}/scripts/verify_spirv_header.py" CACHE INTERNAL "Path to verify_spirv_header.py")

set(_islwe_shader_hints
    "$ENV{VULKAN_SDK}/Bin"
    "$ENV{VULKAN_SDK}/bin"
    "$ENV{VK_SDK_PATH}/Bin"
    "$ENV{VK_SDK_PATH}/bin"
)
if(WIN32)
    file(GLOB _ndk_shader_dirs
        "C:/Program Files (x86)/Android/AndroidNDK/*/shader-tools/windows-x86_64"
        "C:/Android/Sdk/ndk/*/shader-tools/windows-x86_64"
        "$ENV{ANDROID_NDK_HOME}/shader-tools/windows-x86_64"
        "$ENV{ANDROID_NDK_ROOT}/shader-tools/windows-x86_64"
    )
    list(APPEND _islwe_shader_hints ${_ndk_shader_dirs})
endif()

find_program(ISLWE_GLSLANG_EXECUTABLE
    NAMES glslangValidator glslangValidator.exe
    HINTS ${_islwe_shader_hints}
)
find_program(ISLWE_GLSLC_EXECUTABLE
    NAMES glslc glslc.exe
    HINTS ${_islwe_shader_hints}
)
find_program(ISLWE_SPIRV_VAL_EXECUTABLE
    NAMES spirv-val spirv-val.exe
    HINTS ${_islwe_shader_hints}
)

if(ISLWE_GLSLANG_EXECUTABLE)
    execute_process(
        COMMAND "${ISLWE_GLSLANG_EXECUTABLE}" --version
        RESULT_VARIABLE _ver_rc
        OUTPUT_VARIABLE _ver_out
        ERROR_VARIABLE _ver_err
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    set(_raw_ver "${_ver_out}\n${_ver_err}")
    string(REGEX REPLACE "[\r\n]+" ", " _ver_one_line "${_raw_ver}")
    set(ISLWE_SPIRV_COMPILER_NAME "glslangValidator" CACHE INTERNAL "Selected offline SPIR-V compiler")
    set(ISLWE_SPIRV_COMPILER_VERSION "${_ver_one_line}" CACHE INTERNAL "Selected offline SPIR-V compiler version")
    message(STATUS "ISLWE SPIR-V compiler: ${ISLWE_GLSLANG_EXECUTABLE} (${_ver_one_line})")
    if(ISLWE_REQUIRE_PINNED_SHADER_COMPILER)
        if(WIN32)
            if(NOT "${_raw_ver}" MATCHES "1\\.4\\.363\\.1" AND NOT "$ENV{VULKAN_SDK}" MATCHES "1\\.4\\.363\\.1")
                message(FATAL_ERROR "Pinned Windows Vulkan SDK 1.4.363.1 glslangValidator required (§2.3.1), got: ${_ver_one_line} / VULKAN_SDK=$ENV{VULKAN_SDK}")
            endif()
        elseif(UNIX AND NOT APPLE)
            if(NOT "${_raw_ver}" MATCHES "16\\.7\\.0")
                message(FATAL_ERROR "Pinned Linux KhronosGroup/glslang 16.7.0 required (§2.3.1), got: ${_ver_one_line}")
            endif()
        endif()
    endif()
elseif(ISLWE_GLSLC_EXECUTABLE)
    if(ISLWE_REQUIRE_PINNED_SHADER_COMPILER)
        message(FATAL_ERROR "ISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON requires pinned glslangValidator, found only glslc: ${ISLWE_GLSLC_EXECUTABLE}")
    endif()
    execute_process(
        COMMAND "${ISLWE_GLSLC_EXECUTABLE}" --version
        RESULT_VARIABLE _ver_rc
        OUTPUT_VARIABLE _ver_out
        ERROR_VARIABLE _ver_err
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    string(REGEX REPLACE "[\r\n]+" ", " _ver_one_line "${_ver_out}")
    set(ISLWE_SPIRV_COMPILER_NAME "glslc" CACHE INTERNAL "Selected offline SPIR-V compiler")
    set(ISLWE_SPIRV_COMPILER_VERSION "${_ver_one_line}" CACHE INTERNAL "Selected offline SPIR-V compiler version")
    message(STATUS "ISLWE SPIR-V compiler: ${ISLWE_GLSLC_EXECUTABLE} (${_ver_one_line})")
else()
    message(FATAL_ERROR "Neither glslangValidator nor glslc was found. Install Vulkan SDK or pinned glslang 16.7.0.")
endif()

function(islwe_compile_spirv_header SHADER_SOURCE OUT_HEADER SYMBOL_NAME)
    set(_expected_bindings "none")
    if(ARGC GREATER 3)
        set(_expected_bindings "${ARGV3}")
    endif()
    get_filename_component(_shader_abs "${SHADER_SOURCE}" ABSOLUTE)
    get_filename_component(_shader_dir "${_shader_abs}" DIRECTORY)
    get_filename_component(_shader_name "${_shader_abs}" NAME)
    get_filename_component(_out_dir "${OUT_HEADER}" DIRECTORY)
    set(_spv_file "${_out_dir}/${_shader_name}.spv")

    if(ISLWE_GLSLANG_EXECUTABLE)
        set(_compile_cmd "${ISLWE_GLSLANG_EXECUTABLE}" -V --target-env vulkan1.3 --quiet -o "${_spv_file}" "${_shader_name}")
    else()
        set(_compile_cmd "${ISLWE_GLSLC_EXECUTABLE}" --target-env=vulkan1.3 -O -o "${_spv_file}" "${_shader_name}")
    endif()

    set(_verify_args
        --spv "${_spv_file}"
        --out "${OUT_HEADER}"
        --symbol "${SYMBOL_NAME}"
        --expected-bindings "${_expected_bindings}"
    )
    if(ISLWE_SPIRV_VAL_EXECUTABLE)
        list(APPEND _verify_args --spirv-val "${ISLWE_SPIRV_VAL_EXECUTABLE}")
    endif()

    add_custom_command(
        OUTPUT "${OUT_HEADER}" "${_spv_file}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_out_dir}"
        COMMAND ${_compile_cmd}
        COMMAND "${Python3_EXECUTABLE}" -B "${ISLWE_SPIRV_VERIFY_SCRIPT}" ${_verify_args}
        WORKING_DIRECTORY "${_shader_dir}"
        DEPENDS "${_shader_abs}" "${ISLWE_SPIRV_VERIFY_SCRIPT}"
        COMMENT "Compiling GLSL 460 -> SPIR-V header: ${_shader_name} (${SYMBOL_NAME})"
        VERBATIM
    )
endfunction()
