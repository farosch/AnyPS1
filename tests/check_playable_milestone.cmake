if(WIN32)
    set(target windows)
    set(binary game.exe)
else()
    set(target linux)
    set(binary game.elf)
endif()

get_filename_component(graphics_name "${GRAPHICS_FIXTURE}" NAME)
get_filename_component(audio_name "${AUDIO_FIXTURE}" NAME)
set(work "${CMAKE_CURRENT_BINARY_DIR}/playable-milestone")
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${work}/graphics" "${work}/audio")
file(COPY "${GRAPHICS_FIXTURE}" DESTINATION "${work}/graphics")
file(COPY "${AUDIO_FIXTURE}" DESTINATION "${work}/audio")
execute_process(COMMAND python3
    "${CMAKE_CURRENT_LIST_DIR}/materialize_locator_package.py"
    --source "${RAW_TRACK}" --output "${work}/graphics/game.anyps1/disc1"
    RESULT_VARIABLE package_status)
execute_process(COMMAND python3
    "${CMAKE_CURRENT_LIST_DIR}/materialize_locator_package.py"
    --source "${RAW_TRACK}" --output "${work}/audio/game.anyps1/disc1"
    RESULT_VARIABLE package_status)

execute_process(
    COMMAND "${RELINKER}" --target "${target}" "${work}/graphics/${graphics_name}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "milestone graphics relink failed (${status}): ${error}")
endif()
file(REMOVE "${work}/graphics/game.anyps1/disc1/manifest.json")
execute_process(
    COMMAND "${work}/graphics/${binary}" --log-level trace
    WORKING_DIRECTORY "${work}/graphics"
    RESULT_VARIABLE status OUTPUT_VARIABLE graphics_trace ERROR_VARIABLE graphics_trace
    TIMEOUT 10)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "milestone graphics execution failed (${status}): ${graphics_trace}")
endif()
if(NOT graphics_trace MATCHES "runtime_frame=0x0*[1-9a-f]"
    OR NOT graphics_trace MATCHES "runtime_viewport_checksum=0x${GRAPHICS_CHECKSUM}"
    OR NOT graphics_trace MATCHES "runtime_gpu_vram=0x0*[1-9a-f]")
    message(FATAL_ERROR "milestone graphics criteria failed (${status}): ${graphics_trace}")
endif()

execute_process(
    COMMAND "${RELINKER}" --target "${target}" "${work}/audio/${audio_name}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "milestone audio relink failed (${status}): ${error}")
endif()
file(REMOVE "${work}/audio/game.anyps1/disc1/manifest.json")
execute_process(
    COMMAND "${work}/audio/${binary}" --log-level trace
    WORKING_DIRECTORY "${work}/audio"
    RESULT_VARIABLE status OUTPUT_VARIABLE audio_trace ERROR_VARIABLE audio_trace
    TIMEOUT 10)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "milestone audio execution failed (${status}): ${audio_trace}")
endif()
if(NOT audio_trace MATCHES "runtime_spu_dma_words=0x00000004"
    OR NOT audio_trace MATCHES "runtime_audio_frames=0x0*[1-9a-f]"
    OR NOT audio_trace MATCHES "runtime_audio_voices=0x0*[1-9a-f]")
    message(FATAL_ERROR "milestone audio criteria failed (${status}): ${audio_trace}")
endif()
