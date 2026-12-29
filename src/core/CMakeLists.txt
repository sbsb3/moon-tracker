add_library(tracker_core STATIC
    edit.cpp
    edit.h
    history.cpp
    history.h
    links.cpp
    links.h
    metamodule.cpp
    metamodule.h
    pattern_edit.cpp
    pattern_edit.h
    project.cpp
    project.h)
target_include_directories(tracker_core PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(tracker_core PRIVATE tracker_options)
