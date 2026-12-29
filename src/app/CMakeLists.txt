include(FetchContent)

# Dear ImGui 1.92.9b (MIT), pinned by commit. It has no build files of its own.
FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/f1cc2ae15e53a861a874c3034aae6798fde194ab.tar.gz
    URL_HASH SHA256=f30be7f3e2136615b1848a9afb72f6dfd8a60820ddf1c1a85997bf3b722e7cfc
    DOWNLOAD_EXTRACT_TIMESTAMP ON)
FetchContent_MakeAvailable(imgui)

# MSVC doesn't link code that uses the standard library with and without the address sanitizer.
function(tracker_sanitize_vendor target)
    if(TRACKER_SANITIZERS AND MSVC)
        target_compile_options(${target} PRIVATE /fsanitize=address)
    elseif(TRACKER_SANITIZERS)
        target_compile_options(${target} PRIVATE -fsanitize=${TRACKER_SANITIZERS})
    endif()
endfunction()

add_library(tracker_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp)
target_include_directories(tracker_imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR})
target_compile_definitions(tracker_imgui PUBLIC
    IMGUI_DISABLE_OBSOLETE_FUNCTIONS IMGUI_DISABLE_DEMO_WINDOWS)
tracker_sanitize_vendor(tracker_imgui)

# The program shows the notices that must come with it. They are written as numbers, because MSVC limits
# the length of strings.
foreach(notice "LICENCE_BYTES;LICENSE" "THIRD_PARTY_BYTES;THIRD_PARTY_NOTICES.md")
    list(GET notice 0 variable)
    list(GET notice 1 name)
    file(READ ${PROJECT_SOURCE_DIR}/${name} ${variable} HEX)
    string(REGEX REPLACE "(................................)" "\\1\n" ${variable} "${${variable}}")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," ${variable} "${${variable}}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/${name})
endforeach()
configure_file(notices.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/notices.cpp @ONLY)

# The interface without a window, so that tests can use it.
add_library(tracker_interface STATIC
    adsr_view.cpp
    app.cpp
    app.h
    curve_view.cpp
    effect_view.cpp
    envelope_view.cpp
    file_settings.h
    graph_view.cpp
    help.cpp
    help.h
    icons.cpp
    icons.h
    keyboard_view.cpp
    layout.cpp
    layout.h
    module_look.h
    module_view.cpp
    notices.h
    ${CMAKE_CURRENT_BINARY_DIR}/notices.cpp
    pattern_look.h
    pattern_tools.cpp
    pattern_tools.h
    pattern_view.cpp
    platform.h
    record_settings.h
    session.cpp
    session.h
    settings.cpp
    settings.h
    shortcuts.cpp
    shortcuts.h
    spectrum_view.cpp
    theme.cpp
    theme.h
    theremin_view.cpp
    timeline_view.cpp
    toolbar.cpp
    toolbar.h
    views.h
    widgets.cpp
    widgets.h
    window_settings.h)
target_include_directories(tracker_interface PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(tracker_interface PRIVATE TRACKER_VERSION="${PROJECT_VERSION}")
target_link_libraries(tracker_interface PUBLIC tracker_editor tracker_imgui PRIVATE tracker_options)

if(NOT TRACKER_BUILD_IO)
    return()
endif()

# SDL 3.4.22 (zlib licence), linked statically and without the parts that we don't use.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
foreach(part AUDIO CAMERA GPU HAPTIC HIDAPI JOYSTICK POWER SENSOR)
    set(SDL_${part} OFF CACHE BOOL "" FORCE)
endforeach()
# Each needs a development package on Linux, for things that we don't do.
set(SDL_X11_XSCRNSAVER OFF CACHE BOOL "" FORCE)
set(SDL_X11_XTEST OFF CACHE BOOL "" FORCE)
FetchContent_Declare(sdl
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz
    URL_HASH SHA256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
    DOWNLOAD_EXTRACT_TIMESTAMP ON
    SYSTEM)
FetchContent_MakeAvailable(sdl)

add_library(tracker_imgui_sdl STATIC
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp)
target_link_libraries(tracker_imgui_sdl PUBLIC tracker_imgui SDL3::SDL3-static)
tracker_sanitize_vendor(tracker_imgui_sdl)

add_executable(tracker_app WIN32 main.cpp)
target_link_libraries(tracker_app PRIVATE
    tracker_options tracker_interface tracker_io tracker_imgui_sdl)
