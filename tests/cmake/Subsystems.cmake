add_executable(anyps1_graphics_test GraphicsTest.cpp)
target_include_directories(anyps1_graphics_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_graphics_test PRIVATE anyps1_gpu)
add_test(NAME graphics_ir_spirv COMMAND anyps1_graphics_test)

add_executable(anyps1_gpu_runtime_test GpuRuntimeTest.cpp)
target_include_directories(anyps1_gpu_runtime_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME gpu_runtime COMMAND anyps1_gpu_runtime_test)
set_tests_properties(graphics_ir_spirv PROPERTIES ENVIRONMENT
    "SPIRV_VAL_EXECUTABLE=${SPIRV_VAL_EXECUTABLE};SPIRV_OPT_EXECUTABLE=${SPIRV_OPT_EXECUTABLE}")

add_executable(anyps1_input_test InputTest.cpp)
target_include_directories(anyps1_input_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(anyps1_input_test PRIVATE anyps1_input)
add_test(NAME input_mapping
    COMMAND anyps1_input_test ${CMAKE_SOURCE_DIR}/tests/fixtures/anyps1-input.ini)

function(add_host_integration_test target source test_name)
    add_executable(${target} ${source})
    target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(${target}
        PRIVATE anyps1_host anyps1_input anyps1_gpu)
    if(NOT WIN32)
        target_link_options(${target} PRIVATE
            "-Wl,-z,stack-size=16777216")
    endif()
    if(MSVC OR CMAKE_CXX_COMPILER_ID MATCHES "MSVC|Clang")
        if(WIN32)
            target_link_options(${target} PRIVATE /STACK:16777216)
        else()
            target_link_options(${target} PRIVATE
                "-Wl,-z,stack-size=67108864")
        endif()
    endif()
    add_test(NAME ${test_name} COMMAND ${target})
    set_tests_properties(${test_name} PROPERTIES
        ENVIRONMENT "ANYPS1_TEST_HEADLESS=1;PATH=$<TARGET_FILE_DIR:SDL3::SDL3>;$ENV{PATH}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
endfunction()

add_host_integration_test(
    anyps1_bios_integration_test
    integration/bios/BiosIntegrationTest.cpp
    bios_integration)
add_host_integration_test(
    anyps1_media_integration_test
    integration/media/MediaIntegrationTest.cpp
    media_integration)
add_host_integration_test(
    anyps1_storage_integration_test
    integration/storage/StorageIntegrationTest.cpp
    storage_integration)
add_host_integration_test(
    anyps1_host_integration_test
    integration/host/HostIntegrationTest.cpp
    host_integration_ir)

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

