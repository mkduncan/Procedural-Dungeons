# Locates Vulkan headers and vulkan-1 / vulkan import library cleanly.
# Prefers official Vulkan SDK / find_package(Vulkan). On Windows hosts where
# VulkanRT (System32/vulkan-1.dll) and Vulkan headers are present without
# VULKAN_SDK/Lib/vulkan-1.lib, synthesizes a local build-tree import library
# via MSVC dumpbin + lib so direct Vulkan 1.3 linkage works portably.

find_package(Vulkan QUIET)

set(ISLWE_VULKAN_INCLUDE_DIR "" CACHE PATH "Vulkan include directory containing vulkan/vulkan.h")
set(ISLWE_VULKAN_LIBRARY "" CACHE FILEPATH "Vulkan import/shared library")

if(Vulkan_FOUND)
    if(NOT ISLWE_VULKAN_INCLUDE_DIR)
        set(ISLWE_VULKAN_INCLUDE_DIR "${Vulkan_INCLUDE_DIR}" CACHE PATH "" FORCE)
    endif()
    if(NOT ISLWE_VULKAN_LIBRARY)
        set(ISLWE_VULKAN_LIBRARY "${Vulkan_LIBRARY}" CACHE FILEPATH "" FORCE)
    endif()
endif()

set(_islwe_vk_inc_hints
    "$ENV{VULKAN_SDK}/Include"
    "$ENV{VULKAN_SDK}/include"
    "$ENV{VK_SDK_PATH}/Include"
    "$ENV{VK_SDK_PATH}/include"
)
set(_islwe_vk_lib_hints
    "$ENV{VULKAN_SDK}/Lib"
    "$ENV{VULKAN_SDK}/lib"
    "$ENV{VK_SDK_PATH}/Lib"
    "$ENV{VK_SDK_PATH}/lib"
)

set(_vcpkg_candidates
    "$ENV{VCPKG_ROOT}"
    "$ENV{VCPKG_INSTALLATION_ROOT}"
)
find_program(_islwe_vcpkg_exe NAMES vcpkg vcpkg.exe)
if(_islwe_vcpkg_exe)
    get_filename_component(_islwe_vcpkg_dir "${_islwe_vcpkg_exe}" DIRECTORY)
    list(APPEND _vcpkg_candidates "${_islwe_vcpkg_dir}")
endif()
if(WIN32)
    foreach(_drv IN ITEMS C D)
        if(EXISTS "${_drv}:/vcpkg/installed")
            list(APPEND _vcpkg_candidates "${_drv}:/vcpkg")
        endif()
    endforeach()
endif()

foreach(_vroot IN LISTS _vcpkg_candidates)
    if(_vroot AND EXISTS "${_vroot}/installed")
        foreach(_triplet IN ITEMS x64-windows x64-windows-static x64-windows-static-md x64-linux arm64-windows arm64-linux)
            if(EXISTS "${_vroot}/installed/${_triplet}/include")
                list(APPEND _islwe_vk_inc_hints "${_vroot}/installed/${_triplet}/include")
            endif()
            if(EXISTS "${_vroot}/installed/${_triplet}/lib")
                list(APPEND _islwe_vk_lib_hints "${_vroot}/installed/${_triplet}/lib")
            endif()
        endforeach()
    endif()
endforeach()

if(NOT ISLWE_VULKAN_INCLUDE_DIR OR NOT EXISTS "${ISLWE_VULKAN_INCLUDE_DIR}/vulkan/vulkan.h")
    find_path(_vk_inc_found
        NAMES vulkan/vulkan.h
        HINTS
            ${_islwe_vk_inc_hints}
            "/usr/include"
            "/usr/local/include"
    )
    if(_vk_inc_found)
        set(ISLWE_VULKAN_INCLUDE_DIR "${_vk_inc_found}" CACHE PATH "" FORCE)
    endif()
endif()

if(NOT ISLWE_VULKAN_INCLUDE_DIR OR NOT EXISTS "${ISLWE_VULKAN_INCLUDE_DIR}/vulkan/vulkan.h")
    message(FATAL_ERROR "Could not locate vulkan/vulkan.h. Install the Vulkan SDK or set ISLWE_VULKAN_INCLUDE_DIR.")
endif()

if(NOT ISLWE_VULKAN_LIBRARY OR NOT EXISTS "${ISLWE_VULKAN_LIBRARY}")
    if(WIN32)
        find_library(_vk_lib_found
            NAMES vulkan-1
            HINTS ${_islwe_vk_lib_hints}
        )
    else()
        find_library(_vk_lib_found
            NAMES vulkan
            HINTS
                ${_islwe_vk_lib_hints}
                "/usr/lib"
                "/usr/lib/x86_64-linux-gnu"
                "/usr/lib/aarch64-linux-gnu"
                "/usr/local/lib"
        )
    endif()
    if(_vk_lib_found)
        set(ISLWE_VULKAN_LIBRARY "${_vk_lib_found}" CACHE FILEPATH "" FORCE)
    endif()
endif()

# Self-healing Windows fallback: generate build-tree vulkan-1.lib from System32/vulkan-1.dll
if(WIN32 AND MSVC AND (NOT ISLWE_VULKAN_LIBRARY OR NOT EXISTS "${ISLWE_VULKAN_LIBRARY}"))
    set(_sys_vk_dll "$ENV{SystemRoot}/System32/vulkan-1.dll")
    if(NOT EXISTS "${_sys_vk_dll}")
        set(_sys_vk_dll "C:/Windows/System32/vulkan-1.dll")
    endif()
    if(EXISTS "${_sys_vk_dll}")
        set(_gen_vk_dir "${CMAKE_BINARY_DIR}/generated/vulkan_import")
        file(MAKE_DIRECTORY "${_gen_vk_dir}")
        set(_gen_vk_def "${_gen_vk_dir}/vulkan-1.def")
        set(_gen_vk_lib "${_gen_vk_dir}/vulkan-1.lib")
        if(NOT EXISTS "${_gen_vk_lib}")
            find_program(_dumpbin_exe NAMES dumpbin dumpbin.exe)
            find_program(_lib_exe NAMES lib lib.exe)
            if(NOT _dumpbin_exe OR NOT _lib_exe)
                message(FATAL_ERROR "Vulkan import lib missing and MSVC dumpbin/lib not found.")
            endif()
            execute_process(
                COMMAND "${_dumpbin_exe}" /EXPORTS "${_sys_vk_dll}"
                OUTPUT_VARIABLE _dumpbin_out
                RESULT_VARIABLE _dumpbin_rc
            )
            if(NOT _dumpbin_rc EQUAL 0)
                message(FATAL_ERROR "dumpbin /EXPORTS failed on ${_sys_vk_dll}")
            endif()
            string(REGEX MATCHALL "[ \t]+(vk[A-Za-z0-9_]+)[ \t\r\n]" _vk_matches "${_dumpbin_out}")
            set(_def_content "LIBRARY vulkan-1.dll\nEXPORTS\n")
            set(_seen_syms "")
            foreach(_m IN LISTS _vk_matches)
                string(STRIP "${_m}" _sym)
                list(FIND _seen_syms "${_sym}" _idx)
                if(_idx EQUAL -1)
                    list(APPEND _seen_syms "${_sym}")
                    string(APPEND _def_content "    ${_sym}\n")
                endif()
            endforeach()
            file(WRITE "${_gen_vk_def}" "${_def_content}")
            execute_process(
                COMMAND "${_lib_exe}" /NOLOGO /MACHINE:X64 "/DEF:${_gen_vk_def}" "/OUT:${_gen_vk_lib}"
                RESULT_VARIABLE _lib_rc
            )
            if(NOT _lib_rc EQUAL 0 OR NOT EXISTS "${_gen_vk_lib}")
                message(FATAL_ERROR "Failed to generate import library from ${_sys_vk_dll}")
            endif()
            message(STATUS "Synthesized local Vulkan import library from ${_sys_vk_dll} -> ${_gen_vk_lib}")
        endif()
        set(ISLWE_VULKAN_LIBRARY "${_gen_vk_lib}" CACHE FILEPATH "" FORCE)
    endif()
endif()

if(NOT ISLWE_VULKAN_LIBRARY OR NOT EXISTS "${ISLWE_VULKAN_LIBRARY}")
    message(FATAL_ERROR "Could not locate Vulkan library (vulkan-1.lib / libvulkan.so).")
endif()

if(NOT TARGET ISLWE::Vulkan)
    add_library(ISLWE::Vulkan INTERFACE IMPORTED)
    set_target_properties(ISLWE::Vulkan PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${ISLWE_VULKAN_INCLUDE_DIR}"
        INTERFACE_LINK_LIBRARIES "${ISLWE_VULKAN_LIBRARY}"
    )
    if(WIN32)
        set_property(TARGET ISLWE::Vulkan APPEND PROPERTY INTERFACE_COMPILE_DEFINITIONS VK_USE_PLATFORM_WIN32_KHR)
    endif()
endif()

message(STATUS "ISLWE Vulkan include: ${ISLWE_VULKAN_INCLUDE_DIR}")
message(STATUS "ISLWE Vulkan library: ${ISLWE_VULKAN_LIBRARY}")
