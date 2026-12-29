include(FetchContent)

# Pinned by commit, as archives because the repositories are large. We compile their sources ourselves: SOURCE_SUBDIR names a folder that doesn't
# exist, which keeps CMake from adding their own build files.
#
# miniaudio 0.11.25 (public domain or MIT-0).
FetchContent_Declare(miniaudio
    URL https://github.com/mackron/miniaudio/archive/9634bedb5b5a2ca38c1ee7108a9358a4e233f14d.tar.gz
    URL_HASH SHA256=1a3a79b80fc6f0b0cc155e28b954a598e0ddfa2db64e2afa8466be88c476fa55
    DOWNLOAD_EXTRACT_TIMESTAMP ON
    SOURCE_SUBDIR not-used)
# RtMidi 6.0.0 (MIT with a request that isn't binding).
FetchContent_Declare(rtmidi
    URL https://github.com/thestk/rtmidi/archive/1e5b49925aa60065db52de44c366d446a902547b.tar.gz
    URL_HASH SHA256=c5090c14edb3e3f82dd63589041f516bb24b78091aa82574fdc17d33ee62361e
    DOWNLOAD_EXTRACT_TIMESTAMP ON
    SOURCE_SUBDIR not-used)
FetchContent_MakeAvailable(miniaudio rtmidi)

find_package(Threads REQUIRED)

add_library(tracker_io_vendor STATIC miniaudio.cpp ${rtmidi_SOURCE_DIR}/RtMidi.cpp)
target_include_directories(tracker_io_vendor SYSTEM PUBLIC
    ${miniaudio_SOURCE_DIR} ${rtmidi_SOURCE_DIR})
target_link_libraries(tracker_io_vendor PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(WIN32)
    target_compile_definitions(tracker_io_vendor PRIVATE __WINDOWS_MM__)
    target_link_libraries(tracker_io_vendor PUBLIC winmm)
elseif(APPLE)
    target_compile_definitions(tracker_io_vendor PRIVATE __MACOSX_CORE__)
    target_link_libraries(tracker_io_vendor PUBLIC
        "-framework CoreServices" "-framework CoreAudio" "-framework CoreMIDI"
        "-framework CoreFoundation" "-framework AudioToolbox")
else()
    # Audio loads its libraries when it runs, but MIDI needs ALSA's headers.
    find_package(ALSA)
    if(ALSA_FOUND)
        target_compile_definitions(tracker_io_vendor PRIVATE __LINUX_ALSA__)
        target_link_libraries(tracker_io_vendor PUBLIC ALSA::ALSA)
    else()
        message(STATUS "ALSA's headers not found; building without MIDI input")
    endif()
endif()
if(TRACKER_SANITIZERS)
    # The thread sanitizer has to see this code's synchronization, and MSVC doesn't link code that
    # uses the standard library with and without the address sanitizer.
    if(MSVC)
        target_compile_options(tracker_io_vendor PRIVATE /fsanitize=address)
    else()
        target_compile_options(tracker_io_vendor PRIVATE -fsanitize=${TRACKER_SANITIZERS})
    endif()
endif()

add_library(tracker_io STATIC
    audio_device.cpp
    audio_device.h
    midi_input.cpp
    midi_input.h
    midi_output.cpp
    midi_output.h
    midi_schedule.h
    rtmidi_tools.h)
target_include_directories(tracker_io PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(tracker_io PRIVATE tracker_options tracker_io_vendor)
