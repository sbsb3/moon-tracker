cmake_minimum_required(VERSION 3.25)

# "tracker" is a placeholder until the project has a name.
project(tracker VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TRACKER_BUILD_TESTS "Build the unit tests" ${PROJECT_IS_TOP_LEVEL})
option(TRACKER_BUILD_TOOLS "Build the command-line tools" ${PROJECT_IS_TOP_LEVEL})
option(TRACKER_BUILD_IO "Build audio and MIDI input and output" ${PROJECT_IS_TOP_LEVEL})
option(TRACKER_BUILD_APP "Build the interface; its window needs TRACKER_BUILD_IO" ${PROJECT_IS_TOP_LEVEL})
option(TRACKER_BUILD_FUZZERS "Build the fuzz targets (Clang only)" OFF)
option(TRACKER_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
set(TRACKER_SANITIZERS "" CACHE STRING
    "Comma-separated sanitizers, for example address,undefined (MSVC supports only address)")

include(cmake/ProjectOptions.cmake)
find_package(Threads REQUIRED)

add_subdirectory(src/core)
add_subdirectory(src/formats)
add_subdirectory(src/modules)
add_subdirectory(src/engine)
add_subdirectory(src/editor)
if(TRACKER_BUILD_IO)
    add_subdirectory(src/io)
endif()
if(TRACKER_BUILD_APP)
    add_subdirectory(src/app)
endif()

if(TRACKER_BUILD_TOOLS)
    add_subdirectory(tools/bench)
    add_subdirectory(tools/convert)
    add_subdirectory(tools/dump)
    if(TRACKER_BUILD_IO)
        add_subdirectory(tools/play)
    endif()
    add_subdirectory(tools/render)
endif()

if(TRACKER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(TRACKER_BUILD_FUZZERS)
    add_subdirectory(fuzz)
endif()
