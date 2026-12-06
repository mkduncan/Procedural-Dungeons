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
    if(NOT ISLWE_HEADLESS_ONLY)
        find_path(ISLWE_XCB_INCLUDE_DIR NAMES xcb/xcb.h)
        find_library(ISLWE_XCB_LIBRARY NAMES xcb)
        if(ISLWE_XCB_INCLUDE_DIR AND ISLWE_XCB_LIBRARY)
            target_compile_definitions(islwe_platform PUBLIC ISLWE_HAS_XCB=1)
            target_include_directories(islwe_platform PRIVATE "${ISLWE_XCB_INCLUDE_DIR}")
            target_link_libraries(islwe_platform PUBLIC "${ISLWE_XCB_LIBRARY}")
            message(STATUS "ISLWE Linux XCB backend enabled: ${ISLWE_XCB_LIBRARY}")
        endif()

        find_path(ISLWE_WAYLAND_INCLUDE_DIR NAMES wayland-client.h)
        find_library(ISLWE_WAYLAND_CLIENT_LIBRARY NAMES wayland-client)
        find_program(ISLWE_WAYLAND_SCANNER NAMES wayland-scanner)
        find_file(ISLWE_XDG_SHELL_XML
            NAMES stable/xdg-shell/xdg-shell.xml
            PATHS
                /usr/share/wayland-protocols
                /usr/local/share/wayland-protocols
        )
        if(ISLWE_WAYLAND_INCLUDE_DIR AND ISLWE_WAYLAND_CLIENT_LIBRARY AND ISLWE_WAYLAND_SCANNER AND ISLWE_XDG_SHELL_XML)
            set(_wl_gen_dir "${CMAKE_CURRENT_BINARY_DIR}/generated_wayland")
            file(MAKE_DIRECTORY "${_wl_gen_dir}")
            set(_xdg_hdr "${_wl_gen_dir}/xdg-shell-client-protocol.h")
            set(_xdg_src "${_wl_gen_dir}/xdg-shell-protocol.c")
            add_custom_command(
                OUTPUT "${_xdg_hdr}"
                COMMAND "${ISLWE_WAYLAND_SCANNER}" client-header "${ISLWE_XDG_SHELL_XML}" "${_xdg_hdr}"
                DEPENDS "${ISLWE_XDG_SHELL_XML}"
                COMMENT "Generating Wayland xdg-shell client protocol header"
                VERBATIM
            )
            add_custom_command(
                OUTPUT "${_xdg_src}"
                COMMAND "${ISLWE_WAYLAND_SCANNER}" private-code "${ISLWE_XDG_SHELL_XML}" "${_xdg_src}"
                DEPENDS "${ISLWE_XDG_SHELL_XML}"
                COMMENT "Generating Wayland xdg-shell client protocol code"
                VERBATIM
            )
            set_source_files_properties("${_xdg_src}" PROPERTIES COMPILE_OPTIONS "-w")
            target_sources(islwe_platform PRIVATE "${_xdg_hdr}" "${_xdg_src}")
            target_include_directories(islwe_platform PRIVATE "${ISLWE_WAYLAND_INCLUDE_DIR}" "${_wl_gen_dir}")
            target_compile_definitions(islwe_platform PUBLIC ISLWE_HAS_WAYLAND=1)
            target_link_libraries(islwe_platform PUBLIC "${ISLWE_WAYLAND_CLIENT_LIBRARY}")
            set(ISLWE_WAYLAND_ENABLED ON CACHE INTERNAL "Wayland xdg-shell backend compiled")
            message(STATUS "ISLWE Linux Wayland xdg-shell backend enabled: ${ISLWE_WAYLAND_CLIENT_LIBRARY} (${ISLWE_XDG_SHELL_XML})")
        endif()
    endif()

    find_path(ISLWE_LINUX_INPUT_INC NAMES linux/input.h)
    if(ISLWE_LINUX_INPUT_INC)
        target_compile_definitions(islwe_platform PRIVATE ISLWE_HAS_LINUX_EVDEV=1)
    endif()
    find_path(ISLWE_LINUX_JOYSTICK_INC NAMES linux/joystick.h)
    if(ISLWE_LINUX_JOYSTICK_INC)
        target_compile_definitions(islwe_platform PRIVATE ISLWE_HAS_LINUX_JOYSTICK=1)
    endif()
endif()
