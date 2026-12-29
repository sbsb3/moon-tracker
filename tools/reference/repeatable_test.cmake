# Renders the same song twice in separate processes and requires identical files.
file(REMOVE_RECURSE "${OUTPUT_DIR}")
file(MAKE_DIRECTORY "${OUTPUT_DIR}")

foreach(run first second)
    execute_process(
        COMMAND "${RENDERER}" "${SONG}" "${OUTPUT_DIR}/${run}.wav"
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${run} render failed: ${result}")
    endif()
    file(SHA256 "${OUTPUT_DIR}/${run}.wav" ${run}_hash)
endforeach()

message(STATUS "SHA-256 ${first_hash}")
if(NOT first_hash STREQUAL second_hash)
    message(FATAL_ERROR "The two renders differ")
endif()
