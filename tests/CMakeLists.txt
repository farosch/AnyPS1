set(FIXTURE_SOURCE_DIR ${CMAKE_SOURCE_DIR}/tests/fixtures/json)
set(FIXTURE_OUTPUT_DIR ${CMAKE_BINARY_DIR}/tests/fixtures)
set(FIXTURE_MANIFEST ${FIXTURE_OUTPUT_DIR}/fixture-manifest.json)

file(GLOB FIXTURE_JSON_FILES CONFIGURE_DEPENDS
    ${FIXTURE_SOURCE_DIR}/*.json
    ${FIXTURE_SOURCE_DIR}/*/*.json
    ${FIXTURE_SOURCE_DIR}/*/*/*.json
)
add_custom_command(
    OUTPUT ${FIXTURE_MANIFEST}
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tests/fixture_loader.py
        --source ${FIXTURE_SOURCE_DIR}
        --output ${FIXTURE_OUTPUT_DIR}
    DEPENDS ${FIXTURE_JSON_FILES} ${CMAKE_SOURCE_DIR}/tests/fixture_loader.py
    VERBATIM
)
add_custom_target(generate_test_fixtures DEPENDS ${FIXTURE_MANIFEST})
add_test(NAME relinked_gpu_viewport COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/direct-and-dma-frame.ps-exe"
    -DCHECKSUM=deed6e8f -DEND_PC=8001009c
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_gpu_viewport.cmake")
add_test(NAME relinked_cd_status_viewport COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/cd-status-before-frame.ps-exe"
    -DCHECKSUM=f47b2657 -DEND_PC=80010098
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_gpu_viewport.cmake")
add_test(NAME relinked_spu_dma_audio COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/mips/native-spu-dma4-frame.ps-exe"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_spu_dma_viewport.cmake")
add_test(NAME native_playable_milestone COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DGRAPHICS_FIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/direct-and-dma-frame.ps-exe"
    "-DAUDIO_FIXTURE=${FIXTURE_OUTPUT_DIR}/mips/native-spu-dma4-frame.ps-exe"
    -DGRAPHICS_CHECKSUM=deed6e8f
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_playable_milestone.cmake")
set_tests_properties(native_playable_milestone PROPERTIES ENVIRONMENT
    "ANYPS1_TEST_HEADLESS=1;ANYPS1_TRACE_VIEWPORT=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
add_test(NAME relinked_real_guest_gpu_frame COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/real-guest-frame.ps-exe"
    -DVIEWPORT_CHECKSUM=89f18073
    -DVRAM_CHECKSUM=541044ad
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_real_guest_gpu_frame.cmake")
set_tests_properties(relinked_real_guest_gpu_frame PROPERTIES ENVIRONMENT
    "ANYPS1_TEST_HEADLESS=1;ANYPS1_TRACE_VIEWPORT=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
set_tests_properties(relinked_spu_dma_audio PROPERTIES ENVIRONMENT
    "ANYPS1_TEST_HEADLESS=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
set_tests_properties(relinked_gpu_viewport relinked_cd_status_viewport PROPERTIES ENVIRONMENT
    "ANYPS1_TEST_HEADLESS=1;ANYPS1_TRACE_VIEWPORT=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
add_test(NAME relinked_irq_hook_viewport COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/interrupt-hook-frame.ps-exe"
    -DCHECKSUM=f47b2657 -DEND_PC=80010100 -DIRQ_ENTRIES=00000002
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_gpu_viewport.cmake")
set_tests_properties(relinked_irq_hook_viewport PROPERTIES ENVIRONMENT
    "ANYPS1_TEST_HEADLESS=1;ANYPS1_TRACE_VIEWPORT=1;SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
if(WIN32)
    add_test(NAME relinked_memory_copy_viewport COMMAND "${CMAKE_COMMAND}"
        "-DRELINKER=$<TARGET_FILE:anyps1>"
        "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/memory-copy-frame.ps-exe"
        -DCHECKSUM=ba1176bb -DEND_PC=800101b8
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_gpu_viewport.cmake")
    set_tests_properties(relinked_memory_copy_viewport PROPERTIES ENVIRONMENT
        "ANYPS1_TEST_HEADLESS=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
    add_test(NAME relinked_cd_sector_viewport COMMAND "${CMAKE_COMMAND}"
        "-DRELINKER=$<TARGET_FILE:anyps1>"
        "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/read-sector-frame.ps-exe"
        "-DSHORT_TRACK=${FIXTURE_OUTPUT_DIR}/disc/sector.bin"
        "-DRAW_TRACK=${FIXTURE_OUTPUT_DIR}/disc/raw-data-track.bin"
        "-DUSER_TRACK=${FIXTURE_OUTPUT_DIR}/disc/user-data-track.bin"
        -DCHECKSUM=f47b2657 -DEND_PC=80010100 -DEXPECT_CHANGED=1
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_gpu_viewport.cmake")
    set_tests_properties(relinked_cd_sector_viewport PROPERTIES ENVIRONMENT
        "ANYPS1_TEST_HEADLESS=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy;ANYPS1_CD_RAW_TRACK=${CMAKE_SOURCE_DIR}/tests/fixtures/cue/discs/Disc1.bin")
endif()

add_test(NAME layout COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tests/check_layout.py)
add_test(NAME psx_exe_header COMMAND "${PYTHON_EXECUTABLE}" -m unittest discover -s ${CMAKE_SOURCE_DIR}/tests -p "test_*.py")
set_tests_properties(psx_exe_header PROPERTIES ENVIRONMENT
    "ANYPS1_BUILD_DIR=${CMAKE_BINARY_DIR}")
add_executable(anyps1_psx_exe_test PsExeTest.cpp)
target_include_directories(anyps1_psx_exe_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_psx_exe_test PRIVATE anyps1_format)
add_test(NAME psx_exe_offset_bounds COMMAND anyps1_psx_exe_test)
add_test(NAME lowering_inventory
    COMMAND "${PYTHON_EXECUTABLE}"
        ${CMAKE_SOURCE_DIR}/tests/test_target_parity.py)
add_executable(anyps1_relinker_test RelinkerTest.cpp)
target_include_directories(anyps1_relinker_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_relinker_test PRIVATE anyps1_relinker)
add_dependencies(anyps1_relinker_test generate_test_fixtures)
if(WIN32)
    add_custom_command(TARGET anyps1_relinker_test POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>"
            "$<TARGET_FILE_DIR:anyps1_relinker_test>")
endif()
add_test(NAME relinker_artifact COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/valid.ps-exe)
add_test(NAME relinker_native_subset COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-subset.ps-exe)
add_test(NAME relinker_native_memory COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-memory.ps-exe)
add_test(NAME relinker_native_ram_mirror COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-ram-mirror.ps-exe)
add_test(NAME relinker_native_host_integration COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-host-integration.ps-exe)
add_test(NAME relinker_native_device_timer COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-device-timer.ps-exe)
add_test(NAME relinker_native_mmio_frame_tick COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-mmio-frame-tick.ps-exe)
add_test(NAME relinker_native_windows_host_loop COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-windows-host-loop.ps-exe)
add_test(NAME relinker_native_reserved_special_2d COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-reserved-special-2d.ps-exe)
add_test(NAME relinker_native_break_continuation COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-break-continuation.ps-exe)
add_test(NAME relinker_native_bios_vector COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-bios-vector.ps-exe)
add_test(NAME relinker_native_bios_jr_a0 COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-bios-jr-a0.ps-exe)
add_test(NAME relinker_native_bios_set_mem_size COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-bios-set-mem-size.ps-exe)
add_test(NAME relinker_native_startup_loop COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-startup-loop.ps-exe)
add_test(NAME relinker_native_bios_init_heap COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-bios-init-heap.ps-exe)
add_test(NAME relinker_native_load_delay COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-load-delay.ps-exe)
add_test(NAME relinker_zero_register COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/zero-register.ps-exe)
add_test(NAME relinker_taken_delay_slot COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/delay-slot-taken.ps-exe)
add_test(NAME relinker_delay_slot_data_boundary COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/delay-slot-data-boundary.ps-exe)
add_test(NAME relinker_memory_boundary COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/memory-boundary.ps-exe)
add_test(NAME relinker_platform_parity
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/platform-parity.ps-exe)
add_test(NAME relinker_native_syscall_critical
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-syscall-critical.ps-exe)
add_test(NAME relinker_native_cfg_cop0 COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-cfg-cop0.ps-exe)
add_test(NAME relinker_native_unaligned COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-unaligned.ps-exe)
add_test(NAME relinker_native_comprehensive COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/comprehensive.ps-exe)
add_test(NAME relinker_native_partial COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-unsupported.ps-exe)
add_test(NAME relinker_invalid_fixture COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/invalid.ps-exe)
add_test(NAME relinker_truncated_fixture COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/truncated.ps-exe)
add_test(NAME relinker_native_regimm_branches
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-regimm-branches.ps-exe)
add_test(NAME relinker_native_bios_next_blockers
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-bios-next-blockers.ps-exe)
add_test(NAME relinker_native_bios_strncmp
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-bios-strncmp.ps-exe)
add_test(NAME relinker_native_bios_strcmp
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-bios-strcmp.ps-exe)
add_test(NAME relinker_native_bios_guest_file
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-bios-guest-file.ps-exe)
add_test(NAME relinker_native_bios_return_leader
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-bios-return-leader.ps-exe)
add_test(NAME relinker_native_bios_overlay
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-bios-overlay.ps-exe)
add_test(NAME relinker_overlay_provenance
    COMMAND anyps1_relinker_test
        --overlay-provenance
        ${FIXTURE_OUTPUT_DIR}/mips/native-bios-overlay.ps-exe)
add_test(NAME relinker_native_bios_rfe_noirq
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-bios-rfe-noirq.ps-exe)
set_tests_properties(
    relinker_artifact
    relinker_native_subset
    relinker_native_memory
    relinker_native_ram_mirror
    relinker_native_host_integration
    relinker_native_device_timer
    relinker_native_mmio_frame_tick
    relinker_native_windows_host_loop
    relinker_native_reserved_special_2d
    relinker_native_bios_vector
    relinker_native_bios_jr_a0
    relinker_native_bios_set_mem_size
    relinker_native_startup_loop
    relinker_native_bios_init_heap
    relinker_native_bios_guest_file
    relinker_native_bios_return_leader
    relinker_native_bios_overlay
    relinker_native_bios_rfe_noirq
    relinker_native_load_delay
    relinker_zero_register
    relinker_taken_delay_slot
    relinker_delay_slot_data_boundary
    relinker_memory_boundary
    relinker_platform_parity
    relinker_native_cfg_cop0
    relinker_native_unaligned
    relinker_native_comprehensive
    relinker_native_partial
    relinker_invalid_fixture
    relinker_truncated_fixture
    PROPERTIES
        ENVIRONMENT "ANYPS1_TEST_HEADLESS=1"
        TIMEOUT 15)

find_program(SPIRV_VAL_EXECUTABLE NAMES spirv-val)
find_program(SPIRV_OPT_EXECUTABLE NAMES spirv-opt)
add_executable(anyps1_graphics_test GraphicsTest.cpp)
target_include_directories(anyps1_graphics_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_graphics_test PRIVATE anyps1_gpu)
add_test(NAME graphics_ir_spirv COMMAND anyps1_graphics_test)
set_tests_properties(graphics_ir_spirv PROPERTIES ENVIRONMENT
    "SPIRV_VAL_EXECUTABLE=${SPIRV_VAL_EXECUTABLE};SPIRV_OPT_EXECUTABLE=${SPIRV_OPT_EXECUTABLE}")

add_executable(anyps1_input_test InputTest.cpp)
target_include_directories(anyps1_input_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_input_test PRIVATE anyps1_input)
add_test(NAME input_mapping
    COMMAND anyps1_input_test ${CMAKE_SOURCE_DIR}/tests/fixtures/anyps1-input.ini)

add_executable(anyps1_host_integration_test HostIntegrationTest.cpp)
target_include_directories(anyps1_host_integration_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_host_integration_test
    PRIVATE anyps1_host anyps1_input anyps1_gpu)
if(NOT WIN32)
    target_link_options(anyps1_host_integration_test PRIVATE
        "-Wl,-z,stack-size=16777216")
endif()
if(MSVC OR CMAKE_CXX_COMPILER_ID MATCHES "MSVC|Clang")
    if(WIN32)
        target_link_options(anyps1_host_integration_test PRIVATE /STACK:16777216)
    else()
        target_link_options(anyps1_host_integration_test PRIVATE
            "-Wl,-z,stack-size=67108864")
    endif()
endif()
add_test(NAME host_integration_ir
    COMMAND anyps1_host_integration_test)
set_tests_properties(host_integration_ir PROPERTIES
    ENVIRONMENT "ANYPS1_TEST_HEADLESS=1;PATH=$<TARGET_FILE_DIR:SDL3::SDL3>;$ENV{PATH}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME unsupported_instruction_inventory
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/inventory_unsupported_instructions.py
        ${FIXTURE_OUTPUT_DIR}/mips/native-unsupported.ps-exe
        --output ${CMAKE_BINARY_DIR}/unsupported-instruction-inventory.json)

add_executable(anyps1_unsupported_instruction_test
    UnsupportedInstructionsTest.cpp)
target_include_directories(anyps1_unsupported_instruction_test
    PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_unsupported_instruction_test
    PRIVATE anyps1_lowering)
add_test(NAME unsupported_instruction_registry
    COMMAND anyps1_unsupported_instruction_test)

add_test(NAME pe_format_inspector
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/valid.ps-exe)

add_test(NAME pe_format_comprehensive
    COMMAND ${PYTHON_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/comprehensive.ps-exe)

add_test(NAME pe_format_partial
    COMMAND ${PYTHON_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-unsupported.ps-exe)
add_test(NAME pe_semantic_load_delay
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-load-delay.ps-exe)
add_test(NAME pe_semantic_zero_register
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/zero-register.ps-exe)
add_test(NAME pe_semantic_taken_delay_slot
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/delay-slot-taken.ps-exe)
add_test(NAME pe_delay_slot_data_boundary
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/delay-slot-data-boundary.ps-exe)
add_test(NAME pe_host_mmio_state
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-host-integration.ps-exe)
add_test(NAME pe_gpu_vram
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-gpu-vram.ps-exe)
add_test(NAME pe_device_timer
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-device-timer.ps-exe)
add_test(NAME pe_mmio_frame_tick
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-mmio-frame-tick.ps-exe)
add_test(NAME pe_windows_host_loop
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-windows-host-loop.ps-exe)
add_test(NAME pe_reserved_special_2d
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-reserved-special-2d.ps-exe)
add_test(NAME pe_break_continuation
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-break-continuation.ps-exe)
add_test(NAME pe_native_bios_init_heap
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-init-heap.ps-exe)
add_test(NAME pe_bios_jr_a0
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-jr-a0.ps-exe)
add_test(NAME pe_bios_set_mem_size
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-set-mem-size.ps-exe)
add_test(NAME pe_bios_next_blockers
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-next-blockers.ps-exe)
add_test(NAME pe_bios_strncmp
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-strncmp.ps-exe)
add_test(NAME pe_bios_strcmp
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-strcmp.ps-exe)
add_test(NAME pe_bios_guest_file
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-guest-file.ps-exe)
add_test(NAME pe_bios_return_leader
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-return-leader.ps-exe)
add_test(NAME pe_bios_overlay
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-overlay.ps-exe)
add_test(NAME pe_bios_rfe_noirq
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-rfe-noirq.ps-exe)
if(WIN32)
    add_test(NAME relinked_bios_event_result
        COMMAND "${CMAKE_COMMAND}"
        "-DRELINKER=$<TARGET_FILE:anyps1>"
        "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/mips/native-bios-event-result.ps-exe"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_native_exit.cmake")
    set_tests_properties(relinked_bios_event_result PROPERTIES ENVIRONMENT
        "ANYPS1_TEST_HEADLESS=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
    add_test(NAME relinked_kseg1_indirect_exit
        COMMAND "${CMAKE_COMMAND}"
        "-DRELINKER=$<TARGET_FILE:anyps1>"
        "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/mips/native-kseg1-indirect-exit.ps-exe"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_native_exit.cmake")
    set_tests_properties(relinked_kseg1_indirect_exit PROPERTIES ENVIRONMENT
        "ANYPS1_TEST_HEADLESS=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
endif()
add_test(NAME pe_bios_event_result
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-event-result.ps-exe)
add_test(NAME pe_kseg1_indirect_exit
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-kseg1-indirect-exit.ps-exe)
add_test(NAME relinker_native_bios_execution_parity
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-bios-execution-parity.ps-exe)
add_test(NAME pe_bios_execution_parity
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-execution-parity.ps-exe)
add_test(NAME pe_startup_loop
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-startup-loop.ps-exe)
add_test(NAME pe_memory_boundary
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/memory-boundary.ps-exe)
add_test(NAME pe_native_ram_mirror
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-ram-mirror.ps-exe)
add_test(NAME pe_platform_parity
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/platform-parity.ps-exe)
add_test(NAME pe_cop1_parity
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-cop1.ps-exe)
add_test(NAME pe_cop1_edge_parity
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-cop1-edge-cases.ps-exe)
add_test(NAME pe_unaligned_parity
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-unaligned.ps-exe)

add_test(NAME native_runtime_inventory
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/inventory_native_runtime.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-host-integration.ps-exe
        --output ${CMAKE_BINARY_DIR}/native-runtime-inventory.json)

add_test(NAME relinker_static_jalr
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-static-jalr.ps-exe)
add_test(NAME relinker_dynamic_jalr
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-dynamic-jalr.ps-exe)
add_test(NAME relinker_physical_jalr
        COMMAND anyps1_relinker_test
            ${FIXTURE_OUTPUT_DIR}/mips/native-physical-jalr.ps-exe)
set_tests_properties(relinker_physical_jalr PROPERTIES
        ENVIRONMENT "ANYPS1_TEST_HEADLESS=1"
        TIMEOUT 15)
add_test(NAME pe_dynamic_jalr
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-dynamic-jalr.ps-exe)
add_test(NAME pe_dma_register_sequence
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-dma-register-sequence.ps-exe)
add_test(NAME pe_regimm_branches
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-regimm-branches.ps-exe)

add_test(NAME relinker_native_cop1
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-cop1.ps-exe)

add_test(NAME relinker_native_cop1_edge_cases
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-cop1-edge-cases.ps-exe)

add_test(NAME relinker_native_a0_file_calls
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-a0-file-calls.ps-exe)
add_test(NAME relinker_native_a0_file_kseg
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-a0-file-kseg.ps-exe)

add_test(NAME relinker_native_cop2_transfers
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-cop2-transfers.ps-exe)

add_test(NAME relinker_native_cop0_lwc0
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-cop0-lwc0.ps-exe)

add_test(NAME pe_cop0_lwc0
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-cop0-lwc0.ps-exe)
add_test(NAME relinker_load_family_delay
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/load-family-delay.ps-exe)

add_test(NAME relinker_sparse_cfg
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-sparse-cfg.ps-exe)

add_test(NAME relinker_mips_edge_cases
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/mips-edge-cases.ps-exe)
add_test(NAME relinker_native_likely_branches
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-likely-branches.ps-exe)
add_test(NAME relinker_native_dma_register_sequence
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-dma-register-sequence.ps-exe)

set_tests_properties(
    relinker_native_cop1
    relinker_native_cop1_edge_cases
    relinker_native_a0_file_calls
    relinker_native_cop2_transfers
    relinker_load_family_delay
    relinker_sparse_cfg
    relinker_mips_edge_cases
    relinker_native_likely_branches
    relinker_native_dma_register_sequence
    PROPERTIES
        ENVIRONMENT "ANYPS1_TEST_HEADLESS=1"
        TIMEOUT 15)


add_executable(anyps1_payload_region_test PayloadRegionTest.cpp)
target_include_directories(anyps1_payload_region_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_payload_region_test PRIVATE anyps1_lowering)
add_test(NAME payload_region_classifier
    COMMAND anyps1_payload_region_test)

add_executable(anyps1_mips_lowering_support_test
    MipsLoweringSupportTest.cpp)
target_include_directories(anyps1_mips_lowering_support_test
    PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_mips_lowering_support_test
    PRIVATE anyps1_lowering)
add_test(NAME mips_lowering_support
    COMMAND anyps1_mips_lowering_support_test)

add_test(NAME validation_tools
    COMMAND "${PYTHON_EXECUTABLE}"
        ${CMAKE_SOURCE_DIR}/tests/test_validation_tools.py)
set_tests_properties(validation_tools PROPERTIES TIMEOUT 30)

add_test(NAME cfg_timeout
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/validate_cfg_timeout.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/valid.ps-exe
        --timeout 10)
set_tests_properties(cfg_timeout PROPERTIES TIMEOUT 15)

add_executable(anyps1_memory_map_test MemoryMapTest.cpp)
target_include_directories(anyps1_memory_map_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_memory_map_test PRIVATE anyps1_memory)
add_test(NAME memory_map_mmio_dma
    COMMAND anyps1_memory_map_test)

add_executable(anyps1_diagnostic_report_test DiagnosticReportTest.cpp)
target_include_directories(anyps1_diagnostic_report_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_diagnostic_report_test PRIVATE anyps1_diagnostics)
add_test(NAME diagnostic_report
    COMMAND anyps1_diagnostic_report_test)

add_executable(anyps1_gte_runtime_test GteRuntimeTest.cpp)
target_include_directories(anyps1_gte_runtime_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_gte_runtime_test PRIVATE anyps1_gte)
add_test(NAME gte_runtime COMMAND anyps1_gte_runtime_test)

get_property(anyps1_tests DIRECTORY PROPERTY TESTS)
foreach(anyps1_test IN LISTS anyps1_tests)
    if(anyps1_test MATCHES "^pe_")
        set_tests_properties(
            ${anyps1_test}
            PROPERTIES LABELS windows-target)
    endif()
endforeach()

