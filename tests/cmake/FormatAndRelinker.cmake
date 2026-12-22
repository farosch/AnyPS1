add_test(NAME layout COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tests/check_layout.py)
add_test(NAME python_validation COMMAND "${PYTHON_EXECUTABLE}" -m unittest discover -s ${CMAKE_SOURCE_DIR}/tests -p "test_*.py")
set_tests_properties(python_validation PROPERTIES ENVIRONMENT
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
add_executable(anyps1_relinker_project_test RelinkerProjectTest.cpp)
target_include_directories(
    anyps1_relinker_project_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(
    anyps1_relinker_project_test PRIVATE anyps1_relinker)
add_dependencies(anyps1_relinker_project_test generate_test_fixtures)
add_test(
    NAME relinker_multidisc_project
    COMMAND anyps1_relinker_project_test
        ${FIXTURE_OUTPUT_DIR}/packages/two-disc)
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
add_test(NAME relinker_native_load_overwrite_delay COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-load-overwrite-delay.ps-exe)
add_test(NAME relinker_native_wrap_arithmetic COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-wrap-arithmetic.ps-exe)
add_test(NAME relinker_native_divide_edges COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-divide-edges.ps-exe)
add_test(NAME relinker_native_overflow_exception COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-overflow-exception.ps-exe)
add_test(NAME relinker_zero_register COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/zero-register.ps-exe)
add_test(NAME relinker_taken_delay_slot COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/delay-slot-taken.ps-exe)
add_test(NAME relinker_delay_slot_data_boundary COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/delay-slot-data-boundary.ps-exe)
add_test(NAME relinker_branch_mmio_delay_slot
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-branch-mmio-delay-slot.ps-exe)
add_test(NAME relinker_cache_control
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-cache-control.ps-exe)
add_test(NAME relinker_memory_boundary COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/memory-boundary.ps-exe)
add_test(NAME relinker_platform_parity
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/platform-parity.ps-exe)
add_test(NAME relinker_native_syscall_critical
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-syscall-critical.ps-exe)
add_test(NAME relinker_native_cfg_cop0 COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-cfg-cop0.ps-exe)
add_test(NAME relinker_native_unaligned COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-unaligned.ps-exe)
add_test(NAME relinker_native_unaligned_pair COMMAND anyps1_relinker_test ${FIXTURE_OUTPUT_DIR}/mips/native-unaligned-pair.ps-exe)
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
add_test(NAME relinker_native_ascii_looking_addu
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-ascii-looking-addu.ps-exe)
add_test(NAME relinker_native_bios_stub_memory
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-bios-stub-memory.ps-exe)
add_test(NAME relinker_native_bios_stub_call
    COMMAND anyps1_relinker_test
        ${FIXTURE_OUTPUT_DIR}/mips/native-bios-stub-call.ps-exe)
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
    relinker_native_ascii_looking_addu
    relinker_native_bios_stub_memory
    relinker_native_bios_stub_call
    relinker_native_load_delay
    relinker_native_wrap_arithmetic
    relinker_native_divide_edges
    relinker_native_overflow_exception
    relinker_zero_register
    relinker_taken_delay_slot
    relinker_delay_slot_data_boundary
    relinker_branch_mmio_delay_slot
    relinker_cache_control
    relinker_memory_boundary
    relinker_platform_parity
    relinker_native_cfg_cop0
    relinker_native_unaligned
    relinker_native_unaligned_pair
    relinker_native_comprehensive
    relinker_native_partial
    relinker_invalid_fixture
    relinker_truncated_fixture
    PROPERTIES
        ENVIRONMENT "ANYPS1_TEST_HEADLESS=1"
        TIMEOUT 15)

get_property(anyps1_relink_test_names DIRECTORY PROPERTY TESTS)
foreach(anyps1_relink_test_name IN LISTS anyps1_relink_test_names)
    if(anyps1_relink_test_name MATCHES "^relinker_")
        set_property(TEST ${anyps1_relink_test_name}
            APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "ANYPS1_CACHE_DIR=set:${CMAKE_BINARY_DIR}/relink-test-cache")
    endif()
endforeach()

find_program(SPIRV_VAL_EXECUTABLE NAMES spirv-val)
find_program(SPIRV_OPT_EXECUTABLE NAMES spirv-opt)
