add_executable(tracker_bench main.cpp)
target_include_directories(tracker_bench PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(tracker_bench PRIVATE tracker_options tracker_core tracker_modules)
target_compile_definitions(tracker_bench PRIVATE
    TRACKER_TEST_DATA="${PROJECT_SOURCE_DIR}/tests/data")
