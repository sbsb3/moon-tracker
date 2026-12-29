include(FetchContent)

# dr_mp3 0.7.4 (public domain or MIT-0), pinned by commit. We compile it ourselves: SOURCE_SUBDIR
# names a folder that doesn't exist, which keeps CMake from adding its own build files.
FetchContent_Declare(dr_libs
    URL https://github.com/mackron/dr_libs/archive/aec2dd20667f54acfdb66031217df6d240f56c52.tar.gz
    URL_HASH SHA256=6745ae523db45eac82773c5aca134fe8f949e9a3c4a832838fad261eb5780475
    DOWNLOAD_EXTRACT_TIMESTAMP ON
    SOURCE_SUBDIR not-used)
FetchContent_MakeAvailable(dr_libs)
# The fuzz targets compile it too.
set(TRACKER_DR_LIBS_DIR ${dr_libs_SOURCE_DIR} CACHE INTERNAL "")

add_library(tracker_formats_vendor STATIC dr_mp3.cpp)
target_include_directories(tracker_formats_vendor SYSTEM PUBLIC ${dr_libs_SOURCE_DIR})
if(TRACKER_SANITIZERS AND MSVC)
    # MSVC doesn't link code that uses the standard library with and without the address sanitizer.
    target_compile_options(tracker_formats_vendor PRIVATE /fsanitize=address)
elseif(TRACKER_SANITIZERS)
    target_compile_options(tracker_formats_vendor PRIVATE -fsanitize=${TRACKER_SANITIZERS})
endif()

add_library(tracker_formats STATIC
    aiff_reader.cpp
    aiff_reader.h
    byte_reader.cpp
    byte_reader.h
    chunk_reader.cpp
    chunk_reader.h
    file_io.cpp
    file_io.h
    flac_reader.cpp
    flac_reader.h
    import_result.cpp
    import_result.h
    inflate.cpp
    inflate.h
    json.cpp
    json.h
    midi_file.cpp
    midi_file.h
    mod_reader.cpp
    mod_reader.h
    mp3_reader.cpp
    mp3_reader.h
    ogg_reader.cpp
    ogg_reader.h
    project_check.cpp
    project_check.h
    project_file.h
    project_reader.cpp
    project_writer.cpp
    sound.cpp
    sound.h
    sunvox_import.cpp
    sunvox_import.h
    wav_reader.cpp
    wav_reader.h
    wav_writer.cpp
    wav_writer.h
    xi_parts.h
    xi_reader.cpp
    xi_reader.h
    xm_reader.cpp
    xm_reader.h
    zip.cpp
    zip.h)
target_include_directories(tracker_formats PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(tracker_formats PUBLIC tracker_core PRIVATE tracker_options tracker_formats_vendor)
