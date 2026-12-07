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

add_executable(anyps1_memory_card_test MemoryCardTest.cpp)
target_include_directories(anyps1_memory_card_test
    PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME memory_card_semantics COMMAND anyps1_memory_card_test)

add_executable(anyps1_diagnostic_report_test DiagnosticReportTest.cpp)
target_include_directories(anyps1_diagnostic_report_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_diagnostic_report_test PRIVATE anyps1_diagnostics)
add_test(NAME diagnostic_report
    COMMAND anyps1_diagnostic_report_test)

add_executable(anyps1_gte_runtime_test GteRuntimeTest.cpp)
target_include_directories(anyps1_gte_runtime_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_gte_runtime_test PRIVATE anyps1_gte)
add_test(NAME gte_runtime COMMAND anyps1_gte_runtime_test)

