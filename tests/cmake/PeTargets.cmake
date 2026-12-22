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
add_test(NAME pe_semantic_load_overwrite_delay
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-load-overwrite-delay.ps-exe)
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
add_test(NAME pe_bios_stub_memory
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-stub-memory.ps-exe)
add_test(NAME pe_bios_stub_call
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-bios-stub-call.ps-exe)
add_test(NAME relinked_bios_event_result
    COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/mips/native-bios-event-result.ps-exe"
    "-DRAW_TRACK=${FIXTURE_OUTPUT_DIR}/disc/raw-data-track.bin"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_native_exit.cmake")
set_tests_properties(relinked_bios_event_result PROPERTIES ENVIRONMENT
    "ANYPS1_TEST_HEADLESS=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
if(WIN32)
    add_test(NAME relinked_kseg1_indirect_exit
        COMMAND "${CMAKE_COMMAND}"
        "-DRELINKER=$<TARGET_FILE:anyps1>"
        "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/mips/native-kseg1-indirect-exit.ps-exe"
        "-DRAW_TRACK=${FIXTURE_OUTPUT_DIR}/disc/raw-data-track.bin"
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
add_test(NAME pe_unaligned_pair_parity
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-unaligned-pair.ps-exe)
add_test(NAME pe_divide_edge_parity
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-divide-edges.ps-exe)
add_test(NAME pe_overflow_exception
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-overflow-exception.ps-exe)
add_test(NAME pe_likely_branches
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tools/check_pe.py
        --relinker $<TARGET_FILE:anyps1>
        --fixture ${FIXTURE_OUTPUT_DIR}/mips/native-likely-branches.ps-exe)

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
add_test(NAME relinker_mismatched_ra
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-mismatched-ra.ps-exe)
add_test(NAME relinker_physical_jalr
        COMMAND anyps1_relinker_test
            ${FIXTURE_OUTPUT_DIR}/mips/native-physical-jalr.ps-exe)
add_test(NAME relinker_load_jalr
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-load-jalr.ps-exe)
set_tests_properties(relinker_physical_jalr PROPERTIES
        ENVIRONMENT "ANYPS1_TEST_HEADLESS=1"
        TIMEOUT 15)
set_tests_properties(relinker_load_jalr PROPERTIES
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
add_test(NAME relinker_native_nonbios_file_address
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-nonbios-file-address.ps-exe)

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

add_test(
    NAME pe_support_setup
    COMMAND ${CMAKE_COMMAND} -E true)
set_tests_properties(pe_support_setup
    PROPERTIES FIXTURES_SETUP pe_support)
get_property(anyps1_test_names DIRECTORY PROPERTY TESTS)
foreach(anyps1_test_name IN LISTS anyps1_test_names)
    if(anyps1_test_name MATCHES "^pe_"
       AND NOT anyps1_test_name STREQUAL "pe_support_setup")
        set_tests_properties(${anyps1_test_name}
            PROPERTIES FIXTURES_REQUIRED pe_support)
        set_property(TEST ${anyps1_test_name}
            APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "ANYPS1_CACHE_DIR=set:${CMAKE_BINARY_DIR}/pe-test-cache")
    endif()
endforeach()


