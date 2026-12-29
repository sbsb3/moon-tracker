add_executable(tracker_dump
    dump.cpp
    dump.h
    main.cpp)
target_include_directories(tracker_dump PRIVATE ${PROJECT_SOURCE_DIR}/tools)
target_link_libraries(tracker_dump PRIVATE tracker_options tracker_formats)
