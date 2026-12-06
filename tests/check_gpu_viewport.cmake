if(WIN32)
    set(target windows)
    set(binary game.exe)
else()
    set(target linux)
    set(binary game.elf)
endif()
get_filename_component(stem "${FIXTURE}" NAME_WE)
set(work "${CMAKE_CURRENT_BINARY_DIR}/gpu-viewport-${stem}")
file(MAKE_DIRECTORY "${work}")
file(COPY "${FIXTURE}" DESTINATION "${work}")
get_filename_component(name "${FIXTURE}" NAME)
execute_process(COMMAND "${RELINKER}" --target "${target}" "${work}/${name}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "Relinking failed (${status}): ${error}")
endif()
execute_process(COMMAND "${work}/${binary}" --log-level trace
    WORKING_DIRECTORY "${work}"
    RESULT_VARIABLE status OUTPUT_VARIABLE trace ERROR_VARIABLE trace TIMEOUT 10)
if(WIN32)
    if(NOT (status STREQUAL "0" OR (status STREQUAL "17" AND trace MATCHES "undispatched_pc=0x${END_PC}")))
        message(FATAL_ERROR "Unexpected PE termination (${status}): ${trace}")
    endif()
elseif(NOT status STREQUAL "0")
    message(FATAL_ERROR "Unexpected ELF termination (${status}): ${trace}")
endif()
# Low 32 bits of the presented RGBA word checksum for 320x240 scanout scaled to 1024x512.
if(NOT trace MATCHES "runtime_viewport_checksum=0x${CHECKSUM}")
    message(FATAL_ERROR "Expected ${stem} viewport not presented (${status}): ${trace}")
endif()
if(WIN32)
    if(NOT trace MATCHES "runtime_frame=0x00000001"
        OR NOT trace MATCHES "runtime_changed_frames=0x00000000")
        message(FATAL_ERROR "Unexpected PE frame progression or termination (${status}): ${trace}")
    endif()
    if(DEFINED IRQ_ENTRIES)
        if(NOT trace MATCHES "runtime_irq_entries=0x${IRQ_ENTRIES}" OR
            NOT trace MATCHES "runtime_changed_frames=0x00000001")
            message(FATAL_ERROR "Expected frame transition after second IRQ: ${trace}")
        endif()
    elseif(EXPECT_CHANGED)
        if(NOT trace MATCHES "runtime_changed_frames=0x00000001")
            message(FATAL_ERROR "No black-to-red transition after sector delivery: ${trace}")
        endif()
    elseif(trace MATCHES "runtime_changed_frames=0x0*[1-9a-f]")
        message(FATAL_ERROR "Static viewport unexpectedly changed: ${trace}")
    endif()
elseif(DEFINED IRQ_ENTRIES)
    if(NOT trace MATCHES "runtime_irq_entries=0x${IRQ_ENTRIES}")
        message(FATAL_ERROR "Expected Linux IRQ entries: ${trace}")
    endif()
endif()
if(DEFINED SHORT_TRACK)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env
        "ANYPS1_CD_RAW_TRACK=${SHORT_TRACK}" "${work}/${binary}"
        --log-level trace
        WORKING_DIRECTORY "${work}" RESULT_VARIABLE short_status
        OUTPUT_VARIABLE short_trace ERROR_VARIABLE short_trace TIMEOUT 10)
    if(NOT ((short_status STREQUAL "17"
            AND short_trace MATCHES "cd_track_sector_size_invalid_lba=0x00000001")
            OR (short_status STREQUAL "18"
            AND short_trace MATCHES "host_runtime_error=.*disc track length"))
        OR short_trace MATCHES "runtime_viewport_checksum=0x${CHECKSUM}")
        message(FATAL_ERROR "Short track did not fail before drawing: ${short_status}: ${short_trace}")
    endif()
endif()
if(WIN32 AND DEFINED RAW_TRACK AND DEFINED USER_TRACK)
    function(check_cd_delivery label cwd)
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env ${ARGN} "${work}/${binary}"
                --log-level trace
            WORKING_DIRECTORY "${cwd}" RESULT_VARIABLE cd_status
            OUTPUT_VARIABLE cd_trace ERROR_VARIABLE cd_trace TIMEOUT 10)
        if(NOT cd_trace MATCHES "runtime_viewport_checksum=0x${CHECKSUM}"
            OR NOT cd_trace MATCHES "runtime_changed_frames=0x00000001")
            message(FATAL_ERROR
                "${label} did not complete CD DMA3/GPU delivery (${cd_status}): ${cd_trace}")
        endif()
    endfunction()

    check_cd_delivery("explicit raw track" "${work}"
        "ANYPS1_CD_RAW_TRACK=${RAW_TRACK}" "ANYPS1_DISC_IMAGE=")
    check_cd_delivery("auto-detected raw track" "${work}"
        "ANYPS1_CD_RAW_TRACK=" "ANYPS1_DISC_IMAGE=${RAW_TRACK}")
    check_cd_delivery("2048-byte user-data track" "${work}"
        "ANYPS1_CD_RAW_TRACK=" "ANYPS1_DISC_IMAGE=${USER_TRACK}")

    file(COPY "${USER_TRACK}" DESTINATION "${work}")
    file(REMOVE "${work}/disc.bin")
    file(RENAME "${work}/user-data-track.bin" "${work}/disc.bin")
    file(MAKE_DIRECTORY "${work}/different-cwd")
    check_cd_delivery("neighboring disc.bin" "${work}/different-cwd"
        "ANYPS1_CD_RAW_TRACK=" "ANYPS1_DISC_IMAGE=")

    file(MAKE_DIRECTORY "${work}/game.anyps1/disc1")
    file(COPY "${RAW_TRACK}" DESTINATION "${work}/game.anyps1/disc1")
    file(REMOVE "${work}/game.anyps1/disc1/disc.bin")
    file(RENAME "${work}/game.anyps1/disc1/raw-data-track.bin"
        "${work}/game.anyps1/disc1/disc.bin")
    check_cd_delivery("neighboring extracted package" "${work}/different-cwd"
        "ANYPS1_CD_RAW_TRACK=" "ANYPS1_DISC_IMAGE="
        "ANYPS1_DISC_NUMBER=1")
endif()
