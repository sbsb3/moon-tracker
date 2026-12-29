include(FetchContent)

# doctest 2.5.3 (MIT), pinned by commit. Used by the tests only.
FetchContent_Declare(doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG 2d0a9359a60c51affe2a9bebb1be1dca47868151
    SYSTEM)
set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(doctest)

add_executable(tracker_tests
    main.cpp
    adsr_test.cpp
    allocation_counter.cpp
    allocation_counter.h
    analog_generator_test.cpp
    delay_test.cpp
    filter_test.cpp
    lfo_test.cpp
    distortion_test.cpp
    flanger_test.cpp
    loop_test.cpp
    spectravoice_test.cpp
    kicker_test.cpp
    sampler_test.cpp
    sampler_recording_test.cpp
    vocal_filter_test.cpp
    vorbis_player_test.cpp
    fm_test.cpp
    fmx_test.cpp
    reverb_test.cpp
    drum_synth_test.cpp
    byte_reader_test.cpp
    chunk_reader_test.cpp
    edit_test.cpp
    effect_modules_test.cpp
    brush_test.cpp
    editor_test.cpp
    engine_test.cpp
    feedback_test.cpp
    file_io_test.cpp
    engine_update_test.cpp
    event_modules_test.cpp
    event_recorder.h
    generator_test.cpp
    graph_test.cpp
    history_test.cpp
    input_test.cpp
    instrument_data.h
    json_test.cpp
    make_metamodule_test.cpp
    merge_test.cpp
    metamodule_data.h
    metamodule_test.cpp
    midi_file_test.cpp
    midi_song_test.cpp
    pattern_edit_test.cpp
    modules_test.cpp
    playback_songs.h
    pitch_detector_test.cpp
    fft_test.cpp
    module_midi_test.cpp
    player_test.cpp
    project_example.h
    project_file_test.cpp
    random_edits.h
    recording_test.cpp
    sequencer_test.cpp
    song_writer.h
    sunvox_builder.h
    sunvox_import_test.cpp
    temporary_folder.h
    aiff_reader_test.cpp
    flac_reader_test.cpp
    mp3_reader_test.cpp
    ogg_data.h
    ogg_reader_test.cpp
    raw_sound_test.cpp
    wav_reader_test.cpp
    wav_writer_test.cpp
    xi_reader_test.cpp
    xm_data.h
    xm_reader_test.cpp
    xm_song_test.cpp
    zip_test.cpp)
target_include_directories(tracker_tests PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(tracker_tests PRIVATE
    tracker_options tracker_editor tracker_engine tracker_formats doctest::doctest)

if(TRACKER_BUILD_IO)
    target_sources(tracker_tests PRIVATE io_test.cpp)
    target_link_libraries(tracker_tests PRIVATE tracker_io)
endif()

if(TRACKER_BUILD_APP)
    target_sources(tracker_tests PRIVATE interface_test.cpp)
    target_link_libraries(tracker_tests PRIVATE tracker_interface)
endif()

target_compile_definitions(tracker_tests PRIVATE
    TRACKER_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

# The slowest test cases run on their own, and so do those of the interface, so that they can run at
# the same time. The first test takes everything else, so a renamed test case is never left out.
# No commas in these names: doctest would take what follows as another filter.
set(slow_cases
    "output doesn't depend on the block size: part 1*"
    "output doesn't depend on the block size: part 2*"
    "output doesn't depend on the block size: part 3*"
    "output doesn't depend on the block size: part 4*"
    "rendering doesn't allocate: part 1*"
    "rendering doesn't allocate: part 2*"
    "rendering doesn't allocate: part 3*"
    "rendering doesn't allocate: part 4*"
    "modules don't depend on the block size*"
    "an update without changes*"
    "edits don't depend on the block size*"
    "a song can be edited while another thread*"
    "random input does no harm*")
list(JOIN slow_cases "," slow_filter)
set(interface "*interface_test.cpp")
add_test(NAME unit COMMAND tracker_tests "--test-case-exclude=${slow_filter}"
    "--source-file-exclude=${interface}")
set(unit_tests unit)
if(TRACKER_BUILD_APP)
    # Parts by number. The last one has no end, so that no test case is left out.
    foreach(part "1;--first=1;--last=29" "2;--first=30;--last=58" "3;--first=59")
        list(POP_FRONT part number)
        add_test(NAME unit_interface_${number} COMMAND tracker_tests
            "--test-case-exclude=${slow_filter}" "--source-file=${interface}" ${part})
        list(APPEND unit_tests unit_interface_${number})
    endforeach()
endif()
foreach(slow_case IN LISTS slow_cases)
    list(LENGTH unit_tests number)
    add_test(NAME unit_slow_${number} COMMAND tracker_tests "--test-case=${slow_case}")
    list(APPEND unit_tests unit_slow_${number})
endforeach()
set_tests_properties(${unit_tests} PROPERTIES TIMEOUT 180)

if(TARGET tracker_app)
    # Opens a window that nobody sees, draws some frames, and saves the last one.
    add_test(NAME app_starts COMMAND tracker_app --silent
        --folder ${CMAKE_CURRENT_BINARY_DIR}/app
        --screenshot ${CMAKE_CURRENT_BINARY_DIR}/app.bmp
        ${CMAKE_CURRENT_SOURCE_DIR}/data/project-v1.tracker)
    set_tests_properties(app_starts PROPERTIES
        TIMEOUT 60 ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software;TSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tsan.supp")
    list(APPEND unit_tests app_starts)
endif()

# The archive isn't part of this repository, so this test exists only where it is checked out.
set(TRACKER_SAMPLE_SONG
    "${PROJECT_SOURCE_DIR}/sunvox/sunvox_api_examples/interactive_sound/make/tune.sunvox")
if(EXISTS "${TRACKER_SAMPLE_SONG}")
    target_sources(tracker_tests PRIVATE sample_song_test.cpp)
    target_compile_definitions(tracker_tests PRIVATE
        TRACKER_SAMPLE_SONG="${TRACKER_SAMPLE_SONG}")
else()
    message(STATUS "Sample song not found; its test is left out")
endif()

# Compares our engine with the archived one, where its renderer was built. See tools/reference.
find_program(TRACKER_REFERENCE_RENDERER reference_renderer
    PATHS "${PROJECT_SOURCE_DIR}/build/reference/Release" "${PROJECT_SOURCE_DIR}/build/reference"
    NO_DEFAULT_PATH
    DOC "The reference renderer built from tools/reference")
add_executable(tracker_reference_compare instrument_data.h metamodule_data.h playback_songs.h reference_compare.cpp song_writer.h)
target_include_directories(tracker_reference_compare PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(tracker_reference_compare PRIVATE
    tracker_options tracker_engine tracker_formats)
target_compile_definitions(tracker_reference_compare PRIVATE
    TRACKER_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
if(TRACKER_REFERENCE_RENDERER)
    # In parts, which can run at the same time.
    set(parts 8)
    math(EXPR last_part "${parts} - 1")
    foreach(part RANGE ${last_part})
        set(sample_song)
        if(part EQUAL 0 AND EXISTS "${TRACKER_SAMPLE_SONG}")
            set(sample_song "${TRACKER_SAMPLE_SONG}")
        endif()
        add_test(NAME reference_${part}
            COMMAND ${CMAKE_COMMAND}
                -DSAMPLE_SONG=${sample_song}
                -DCOMPARE=$<TARGET_FILE:tracker_reference_compare>
                -DRENDERER=${TRACKER_REFERENCE_RENDERER}
                -DFOLDER=${CMAKE_CURRENT_BINARY_DIR}/reference/${part}
                -DPART=${part} -DPARTS=${parts}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/reference_compare.cmake)
        set_tests_properties(reference_${part} PROPERTIES TIMEOUT 300)
        list(APPEND reference_tests reference_${part})
    endforeach()
else()
    message(STATUS "Reference renderer not found; the comparison with it is left out")
endif()

if(MSVC AND TRACKER_SANITIZERS)
    # The sanitizer runtime DLL is next to the compiler, which may not be on PATH.
    cmake_path(GET CMAKE_CXX_COMPILER PARENT_PATH compiler_dir)
    set_tests_properties(${unit_tests} ${reference_tests} PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${compiler_dir}")
endif()
