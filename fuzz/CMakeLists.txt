if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "The fuzz targets need Clang with libFuzzer")
endif()

get_target_property(format_sources tracker_formats SOURCES)
list(TRANSFORM format_sources PREPEND "${PROJECT_SOURCE_DIR}/src/formats/")
# Every module, so that new ones are fuzzed too.
get_target_property(module_sources tracker_modules SOURCES)
list(TRANSFORM module_sources PREPEND "${PROJECT_SOURCE_DIR}/src/modules/")
set(engine_sources
    ${PROJECT_SOURCE_DIR}/src/core/edit.cpp
    ${PROJECT_SOURCE_DIR}/src/core/pattern_edit.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/control_targets.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/curves.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/instrument.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/make_metamodule.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/merge.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/metamodule.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/module_tools.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/module_types.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/notes.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/recording.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/song_stack.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/engine.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/graph.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/metamodule.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/metronome.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/midi_player.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/midi_sender.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/module_factory.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/module_midi.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/live_patterns.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/sequencer.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/signals.cpp
    ${PROJECT_SOURCE_DIR}/src/engine/sound_recorder.cpp
    ${module_sources})

# The code under test is compiled again for each target, with coverage instrumentation.
function(add_fuzz_target name)
    add_executable(${name}
        ${name}.cpp
        ${PROJECT_SOURCE_DIR}/src/core/links.cpp
        ${PROJECT_SOURCE_DIR}/src/core/metamodule.cpp
        ${PROJECT_SOURCE_DIR}/src/core/project.cpp
        ${PROJECT_SOURCE_DIR}/src/formats/dr_mp3.cpp
        ${format_sources}
        ${ARGN})
    target_include_directories(${name} PRIVATE
        ${PROJECT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/tools)
    target_include_directories(${name} SYSTEM PRIVATE ${TRACKER_DR_LIBS_DIR})
    target_link_libraries(${name} PRIVATE tracker_options)
    target_compile_options(${name} PRIVATE
        -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all)
    target_link_options(${name} PRIVATE -fsanitize=fuzzer,address,undefined)
    if(WIN32)
        # libFuzzer is built against the static runtime, without the STL's container annotations.
        set_target_properties(${name} PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
        target_compile_definitions(${name} PRIVATE _DISABLE_STL_ANNOTATION)
    endif()
endfunction()

add_fuzz_target(fuzz_sunvox ${PROJECT_SOURCE_DIR}/tools/dump/dump.cpp)
add_fuzz_target(fuzz_engine ${engine_sources})
add_fuzz_target(fuzz_project ${engine_sources})
add_fuzz_target(fuzz_wav
    ${PROJECT_SOURCE_DIR}/src/editor/instrument.cpp
    ${module_sources})
add_fuzz_target(fuzz_midi
    ${PROJECT_SOURCE_DIR}/src/editor/midi_export.cpp
    ${PROJECT_SOURCE_DIR}/src/editor/midi_import.cpp
    ${engine_sources})
add_fuzz_target(fuzz_xm
    ${PROJECT_SOURCE_DIR}/src/editor/xm_import.cpp
    ${engine_sources})
add_fuzz_target(fuzz_theme ${PROJECT_SOURCE_DIR}/src/app/theme.cpp)

add_executable(make_seeds make_seeds.cpp ${PROJECT_SOURCE_DIR}/src/app/theme.cpp)
target_include_directories(make_seeds PRIVATE ${PROJECT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(make_seeds PRIVATE tracker_options tracker_formats)
target_compile_definitions(make_seeds PRIVATE
    TRACKER_TEST_DATA="${PROJECT_SOURCE_DIR}/tests/data")
