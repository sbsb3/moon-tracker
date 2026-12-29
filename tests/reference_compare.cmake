# Renders one part of the test songs with the reference renderer and compares our engine with the result.
file(REMOVE_RECURSE "${FOLDER}")
file(MAKE_DIRECTORY "${FOLDER}")

execute_process(COMMAND "${COMPARE}" write "${FOLDER}" ${PART} ${PARTS} RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Writing the songs failed: ${result}")
endif()

if(SAMPLE_SONG)
    file(COPY_FILE "${SAMPLE_SONG}" "${FOLDER}/tune.sunvox")
endif()

file(GLOB songs "${FOLDER}/*.sunvox")
foreach(song IN LISTS songs)
    cmake_path(REPLACE_EXTENSION song wav OUTPUT_VARIABLE wav)
    execute_process(COMMAND "${RENDERER}" "${song}" "${wav}" RESULT_VARIABLE result OUTPUT_QUIET)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "The reference renderer failed on ${song}: ${result}")
    endif()
endforeach()

execute_process(COMMAND "${COMPARE}" check "${FOLDER}" ${PART} ${PARTS} RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The renders differ from the reference")
endif()
