# Settings for our own targets. Third-party code doesn't link this.
add_library(tracker_options INTERFACE)

if(MSVC)
    # C4324 reports padding from alignas, which is there on purpose.
    target_compile_options(tracker_options INTERFACE /W4 /wd4324 /permissive- /utf-8)
else()
    target_compile_options(tracker_options INTERFACE
        -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion)
endif()

if(TRACKER_WARNINGS_AS_ERRORS)
    if(MSVC)
        target_compile_options(tracker_options INTERFACE /WX)
    else()
        target_compile_options(tracker_options INTERFACE -Werror)
    endif()
endif()

if(TRACKER_SANITIZERS)
    if(MSVC)
        if(NOT TRACKER_SANITIZERS STREQUAL "address")
            message(FATAL_ERROR "MSVC supports only TRACKER_SANITIZERS=address")
        endif()
        target_compile_options(tracker_options INTERFACE /fsanitize=address)
        target_link_options(tracker_options INTERFACE /INCREMENTAL:NO)
    else()
        target_compile_options(tracker_options INTERFACE
            -fsanitize=${TRACKER_SANITIZERS} -fno-sanitize-recover=all -fno-omit-frame-pointer)
        target_link_options(tracker_options INTERFACE -fsanitize=${TRACKER_SANITIZERS})
    endif()
endif()
