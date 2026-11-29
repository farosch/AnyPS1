if(WIN32)
    set(target windows)
    set(binary game.exe)
else()
    set(target linux)
    set(binary game.elf)
endif()
set(work "${CMAKE_CURRENT_BINARY_DIR}/gpu-viewport")
file(MAKE_DIRECTORY "${work}")
file(COPY "${FIXTURE}" DESTINATION "${work}")
get_filename_component(name "${FIXTURE}" NAME)
execute_process(COMMAND "${RELINKER}" --target "${target}" "${work}/${name}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "Relinking failed (${status}): ${error}")
endif()
execute_process(COMMAND "${work}/${binary}" WORKING_DIRECTORY "${work}"
    RESULT_VARIABLE status OUTPUT_VARIABLE trace ERROR_VARIABLE trace TIMEOUT 10)
# Low 32 bits of the presented RGBA word checksum for 320x240 scanout
# scaled to 1024x512, red at (0,0), green at (1,0), black elsewhere.
if(NOT trace MATCHES "runtime_viewport_checksum=0x57731f57")
    message(FATAL_ERROR "Expected red/green viewport not presented (${status}): ${trace}")
endif()
if(WIN32)
    # PE diagnoses falling off the end of the fixture after the last syscall.
    if(NOT (status STREQUAL "0" OR (status STREQUAL "17" AND trace MATCHES "undispatched_pc=0x8001007c"))
        OR NOT trace MATCHES "runtime_frame=0x00000001"
        OR NOT trace MATCHES "runtime_changed_frames=0x00000000"
        OR trace MATCHES "runtime_changed_frames=0x0*[1-9a-f]")
        message(FATAL_ERROR "Unexpected PE frame progression or termination (${status}): ${trace}")
    endif()
elseif(NOT status STREQUAL "0")
    message(FATAL_ERROR "Unexpected ELF termination (${status}): ${trace}")
endif()
