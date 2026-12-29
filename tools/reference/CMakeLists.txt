# Builds the archived SunVox 1.3b engine, unmodified, as a 32-bit command-line renderer.
# It is a test tool: separate from the main build, and never shipped. See README.md here.
cmake_minimum_required(VERSION 3.25)
project(reference_renderer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(SUNVOX_ARCHIVE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../sunvox" CACHE PATH
    "Checkout of https://github.com/bohwaz/sunvox")
get_filename_component(archive "${SUNVOX_ARCHIVE_DIR}" ABSOLUTE)
if(NOT EXISTS "${archive}/sunvox_engine/sunvox_engine.cpp")
    message(FATAL_ERROR
        "SunVox archive not found in ${archive}. See tools/reference/README.md.")
endif()

add_executable(reference_renderer
    main.cpp
    platform.cpp
    "${archive}/sundog_engine/utils/code/utils.cpp"
    "${archive}/sunvox_engine/sunvox_engine.cpp"
    "${archive}/sunvox_engine/psynth/psynth_net.cpp"
    "${archive}/sunvox_engine/psynth/psynths_delay.cpp"
    "${archive}/sunvox_engine/psynth/psynths_distortion.cpp"
    "${archive}/sunvox_engine/psynth/psynths_echo.cpp"
    "${archive}/sunvox_engine/psynth/psynths_filter.cpp"
    "${archive}/sunvox_engine/psynth/psynths_flanger.cpp"
    "${archive}/sunvox_engine/psynth/psynths_fm.cpp"
    "${archive}/sunvox_engine/psynth/psynths_generator.cpp"
    "${archive}/sunvox_engine/psynth/psynths_kicker.cpp"
    "${archive}/sunvox_engine/psynth/psynths_lfo.cpp"
    "${archive}/sunvox_engine/psynth/psynths_loop.cpp"
    "${archive}/sunvox_engine/psynth/psynths_reverb.cpp"
    "${archive}/sunvox_engine/psynth/psynths_sampler.cpp"
    "${archive}/sunvox_engine/psynth/psynths_spectravoice.cpp"
    "${archive}/sunvox_engine/psynth/psynths_vocal_filter.cpp")
target_include_directories(reference_renderer PRIVATE
    "${archive}/sundog_engine" "${archive}/sunvox_engine")

# No operating system macro is set: platform.cpp replaces that layer.
target_compile_definitions(reference_renderer PRIVATE ARCH_X86 STYPE_FLOAT)

# SSE2 instead of x87 keeps float results independent of register spills.
if(MSVC)
    target_compile_definitions(reference_renderer PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(reference_renderer PRIVATE /W0 /arch:SSE2 /fp:precise)
else()
    # The archive puns pointers, relies on signed overflow and uses multi-character constants.
    target_compile_options(reference_renderer PRIVATE
        -m32 -msse2 -mfpmath=sse -ffp-contract=off -fno-strict-aliasing -fwrapv -w)
    target_link_options(reference_renderer PRIVATE -m32)
endif()

enable_testing()
add_test(NAME repeatable
    COMMAND ${CMAKE_COMMAND}
        -DRENDERER=$<TARGET_FILE:reference_renderer>
        -DSONG=${archive}/sunvox_api_examples/interactive_sound/make/tune.sunvox
        -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/repeatable
        -P ${CMAKE_CURRENT_SOURCE_DIR}/repeatable_test.cmake)
set_tests_properties(repeatable PROPERTIES TIMEOUT 60)
