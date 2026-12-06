if(WIN32)
    set(target windows)
    set(binary game.exe)
else()
    set(target linux)
    set(binary game.elf)
endif()

get_filename_component(name "${FIXTURE}" NAME)
set(work "${CMAKE_CURRENT_BINARY_DIR}/spu-dma-${name}")
file(MAKE_DIRECTORY "${work}")
file(COPY "${FIXTURE}" DESTINATION "${work}")
execute_process(COMMAND python3
    "${CMAKE_CURRENT_LIST_DIR}/materialize_locator_package.py"
    --source "${RAW_TRACK}" --output "${work}/game.anyps1/disc1"
    RESULT_VARIABLE package_status)
if(NOT package_status STREQUAL "0")
    message(FATAL_ERROR "Could not materialize locator package")
endif()
execute_process(
    COMMAND "${RELINKER}" --target "${target}" "${work}/${name}"
    RESULT_VARIABLE relink_status
    ERROR_VARIABLE relink_error)
if(NOT relink_status STREQUAL "0")
    message(FATAL_ERROR "SPU DMA fixture relinking failed (${relink_status}): ${relink_error}")
endif()
file(REMOVE "${work}/game.anyps1/disc1/manifest.json")

execute_process(
    COMMAND "${work}/${binary}" --log-level trace
    WORKING_DIRECTORY "${work}"
    RESULT_VARIABLE run_status
    OUTPUT_VARIABLE trace
    ERROR_VARIABLE trace
    TIMEOUT 2)
if(NOT run_status STREQUAL "0")
    message(FATAL_ERROR "SPU DMA4 execution failed (${run_status}): ${trace}")
endif()
if(NOT trace MATCHES "runtime_spu_dma_words=0x00000004" OR
   NOT trace MATCHES "runtime_audio_frames=0x0*[1-9a-f]" OR
   NOT trace MATCHES "runtime_audio_voices=0x0*[1-9a-f]")
    message(FATAL_ERROR     "SPU DMA4 did not start the delayed native audio path (${run_status}): ${trace}")
endif()
