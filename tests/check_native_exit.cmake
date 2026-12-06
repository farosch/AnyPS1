if(NOT WIN32)
    return()
endif()

get_filename_component(stem "${FIXTURE}" NAME_WE)
set(work "${CMAKE_CURRENT_BINARY_DIR}/native-exit-${stem}")
file(MAKE_DIRECTORY "${work}")
file(COPY "${FIXTURE}" DESTINATION "${work}")
get_filename_component(name "${FIXTURE}" NAME)
execute_process(
    COMMAND "${RELINKER}" --target windows "${work}/${name}"
    RESULT_VARIABLE relink_status
    ERROR_VARIABLE relink_trace
)
if(NOT relink_status STREQUAL "0")
    message(FATAL_ERROR "Relinking failed (${relink_status}): ${relink_trace}")
endif()
file(MAKE_DIRECTORY "${work}/game.anyps1/disc1")
file(COPY "${RAW_TRACK}" DESTINATION "${work}/game.anyps1/disc1")
file(RENAME "${work}/game.anyps1/disc1/raw-data-track.bin"
    "${work}/game.anyps1/disc1/disc.bin")
execute_process(
    COMMAND "${work}/game.exe"
    WORKING_DIRECTORY "${work}"
    RESULT_VARIABLE runtime_status
    OUTPUT_VARIABLE runtime_trace
    ERROR_VARIABLE runtime_trace
    TIMEOUT 10
)
if(NOT runtime_status STREQUAL "0")
    message(FATAL_ERROR
        "Native fixture exited with ${runtime_status}: ${runtime_trace}")
endif()
