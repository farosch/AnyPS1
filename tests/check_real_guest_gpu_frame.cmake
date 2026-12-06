if(WIN32)
    set(target windows)
    set(binary game.exe)
else()
    set(target linux)
    set(binary game.elf)
endif()

get_filename_component(name "${FIXTURE}" NAME)
set(work "${CMAKE_CURRENT_BINARY_DIR}/real-guest-gpu-frame")
file(REMOVE_RECURSE "${work}")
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
    message(FATAL_ERROR
        "Real guest GPU fixture relink failed (${relink_status}): ${relink_error}")
endif()
file(REMOVE "${work}/game.anyps1/disc1/manifest.json")
execute_process(
    COMMAND "${work}/${binary}" --log-level trace
    WORKING_DIRECTORY "${work}"
    RESULT_VARIABLE run_status
    OUTPUT_VARIABLE trace
    ERROR_VARIABLE trace
    TIMEOUT 10)
if(NOT run_status STREQUAL "0")
    message(FATAL_ERROR
        "Real guest GPU execution failed (${run_status}): ${trace}")
endif()
if(NOT trace MATCHES "runtime_frame=0x0*[2-9a-f]"
    OR NOT trace MATCHES "runtime_changed_frames=0x0*[1-9a-f]"
    OR NOT trace MATCHES "runtime_viewport_checksum=0x[1-9a-f]"
    OR NOT trace MATCHES "runtime_vram_nonzero=0x0*[1-9a-f]"
    OR NOT trace MATCHES "runtime_vram_checksum=0x0*[1-9a-f]"
    OR NOT trace MATCHES "runtime_viewport_checksum=0x${VIEWPORT_CHECKSUM}"
    OR NOT trace MATCHES "runtime_vram_checksum=0x${VRAM_CHECKSUM}"
    OR NOT trace MATCHES "runtime_gpu_polygons=0x0*[1-9a-f]"
    OR NOT trace MATCHES "runtime_gpu_rectangles=0x0*[1-9a-f]"
    OR NOT trace MATCHES "runtime_gpu_transfers=0x0*[1-9a-f]"
    OR NOT trace MATCHES "runtime_gp1_commands=0x0*[5-9a-f]"
    OR NOT trace MATCHES "runtime_gpu_dma_block_words=0x0*0?8"
    OR NOT trace MATCHES "runtime_gpu_dma_linked_nodes=0x0*0?1")
    message(FATAL_ERROR
        "Real guest GPU state did not produce a verified changed frame "
        "(${run_status}): ${trace}")
endif()
