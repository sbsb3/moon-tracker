add_executable(tracker_play main.cpp)
target_include_directories(tracker_play PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(tracker_play PRIVATE
    tracker_options tracker_editor tracker_engine tracker_formats tracker_io)
