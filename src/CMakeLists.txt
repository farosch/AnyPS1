add_library(anyps1_format
    format/PsExe.cpp
)

set(MIPS_OPCODE_REGISTRY_HEADER
    ${CMAKE_BINARY_DIR}/generated/MipsOpcodeRegistry.h)
add_custom_command(
    OUTPUT ${MIPS_OPCODE_REGISTRY_HEADER}
    COMMAND ${PYTHON_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/generate_mips_opcode_registry.py
        --registry ${CMAKE_SOURCE_DIR}/tools/mips_opcode_registry.json
        --output ${MIPS_OPCODE_REGISTRY_HEADER}
    DEPENDS
        ${CMAKE_SOURCE_DIR}/tools/mips_opcode_registry.json
        ${CMAKE_SOURCE_DIR}/tools/generate_mips_opcode_registry.py
    VERBATIM)
add_custom_target(generate_mips_opcode_registry
    DEPENDS ${MIPS_OPCODE_REGISTRY_HEADER})

add_library(anyps1_platform
    platform/Environment.cpp
)

add_library(anyps1_executable
    executable/ElfWriter.cpp
    executable/NativeProcess.cpp
    executable/PeWriter.cpp
)

find_program(ANYPS1_CLANGXX clang++ REQUIRED)
find_program(ANYPS1_DLLTOOL llvm-dlltool REQUIRED)
set(ANYPS1_PE_SUPPORT_DIR ${CMAKE_BINARY_DIR}/pe-support)
file(MAKE_DIRECTORY ${ANYPS1_PE_SUPPORT_DIR})
set(ANYPS1_PE_LOG_OBJECT ${ANYPS1_PE_SUPPORT_DIR}/StructuredLog.obj)
set(ANYPS1_PE_KERNEL32_LIB ${ANYPS1_PE_SUPPORT_DIR}/kernel32.lib)
set(ANYPS1_PE_SDL3_LIB ${ANYPS1_PE_SUPPORT_DIR}/sdl3.lib)
add_custom_command(
    OUTPUT ${ANYPS1_PE_LOG_OBJECT}
    COMMAND ${ANYPS1_CLANGXX}
        --target=x86_64-pc-windows-msvc
        -std=c++17 -fno-builtin
        -I ${CMAKE_SOURCE_DIR}/src
        -c ${CMAKE_SOURCE_DIR}/src/diagnostics/StructuredLog.cpp
        -o ${ANYPS1_PE_LOG_OBJECT}
    DEPENDS ${CMAKE_SOURCE_DIR}/src/diagnostics/StructuredLog.cpp
            ${CMAKE_SOURCE_DIR}/src/diagnostics/StructuredLog.h
    VERBATIM)
add_custom_command(
    OUTPUT ${ANYPS1_PE_KERNEL32_LIB}
    COMMAND ${ANYPS1_DLLTOOL}
        -m i386:x86-64
        -d ${CMAKE_CURRENT_SOURCE_DIR}/executable/pe/kernel32.def
        -l ${ANYPS1_PE_KERNEL32_LIB}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/executable/pe/kernel32.def
    VERBATIM)
add_custom_command(
    OUTPUT ${ANYPS1_PE_SDL3_LIB}
    COMMAND ${ANYPS1_DLLTOOL}
        -m i386:x86-64
        -d ${CMAKE_CURRENT_SOURCE_DIR}/executable/pe/sdl3.def
        -l ${ANYPS1_PE_SDL3_LIB}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/executable/pe/sdl3.def
    VERBATIM)
add_custom_target(generate_pe_support
    DEPENDS
        ${ANYPS1_PE_LOG_OBJECT}
        ${ANYPS1_PE_KERNEL32_LIB}
        ${ANYPS1_PE_SDL3_LIB})
add_dependencies(anyps1_executable generate_pe_support)

target_compile_definitions(anyps1_executable PRIVATE
    ANYPS1_BUILD_DIR="${CMAKE_BINARY_DIR}"
    ANYPS1_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    $<$<CONFIG:Debug>:ANYPS1_DEBUG_CRT>)
add_library(anyps1_lowering
    lowering/NativeLoweringIr.cpp
    lowering/MipsLowerer.cpp
    lowering/NativeLoweringCommon.cpp
    lowering/LinuxAssemblyOutput.cpp
    lowering/linux/LinuxRuntimeSource.cpp
    lowering/linux/LinuxBiosEmitter.cpp
    lowering/linux/MipsLinuxLowerer.cpp
    lowering/windows/WindowsRuntimeSource.cpp
    lowering/windows/RuntimeMedia.cpp
    lowering/windows/DevicesAudio.cpp
    lowering/windows/FileBiosServices.cpp
    lowering/windows/MainEmitter.cpp
    lowering/windows/MipsWindowsLowerer.cpp
    lowering/MipsLoweringSupport.cpp
    lowering/UnsupportedInstructions.cpp
    lowering/PayloadRegion.cpp
)
target_compile_definitions(anyps1_lowering PRIVATE
    ANYPS1_BUILD_DIR="${CMAKE_BINARY_DIR}"
    $<$<CONFIG:Debug>:ANYPS1_DEBUG_BUILD>)
add_library(anyps1_gte
    lowering/GteRuntime.cpp
)
target_include_directories(anyps1_gte PUBLIC ${CMAKE_SOURCE_DIR}/src)
add_dependencies(anyps1_lowering anyps1_gte)

add_library(anyps1_gpu
    gpu/Graphics.cpp
)

add_library(anyps1_input
    input/Input.cpp
)

add_library(anyps1_host
    host/BiosServices.cpp
    host/NativeFileRuntime.cpp
    host/MemoryCardRuntime.cpp
    host/DiscPackageRuntime.cpp
    host/HostServices.cpp
    host/NativeHostRuntime.cpp
    host/NativeHostAbi.cpp
    host/SdlHostRuntime.cpp
)
target_compile_definitions(anyps1_host PRIVATE
    $<$<CONFIG:Debug>:ANYPS1_DEBUG_BUILD>)

add_library(anyps1_host_media
    host/NativeMediaRuntime.cpp
)
target_include_directories(anyps1_host_media PUBLIC ${CMAKE_SOURCE_DIR}/src)

add_library(anyps1_memory
    memory/MemoryMap.cpp
)

add_library(anyps1_diagnostics
    diagnostics/DiagnosticReport.cpp
    diagnostics/RuntimeDiagnostics.cpp
    diagnostics/StructuredLog.cpp
)
target_compile_definitions(anyps1_diagnostics PRIVATE
    ANYPS1_VERSION="${PROJECT_VERSION}")
target_include_directories(anyps1_diagnostics PUBLIC ${CMAKE_SOURCE_DIR}/src)

add_library(anyps1_relinker
    relinker/Relinker.cpp
)
target_compile_definitions(anyps1_relinker PRIVATE
    ANYPS1_VERSION="${PROJECT_VERSION}"
    ANYPS1_BUILD_DIR="${CMAKE_BINARY_DIR}")

foreach(target anyps1_platform anyps1_format anyps1_executable anyps1_lowering anyps1_gpu anyps1_input anyps1_host anyps1_host_media anyps1_memory anyps1_diagnostics anyps1_relinker)
    target_include_directories(${target} PUBLIC ${CMAKE_SOURCE_DIR}/src)
endforeach()

if(ANYPS1_STRICT_WARNINGS)
    if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
        foreach(target anyps1_platform anyps1_format anyps1_executable anyps1_lowering anyps1_gte
                        anyps1_gpu anyps1_input anyps1_host anyps1_host_media anyps1_memory anyps1_diagnostics
                        anyps1_relinker anyps1)
            if(TARGET ${target})
                target_compile_options(${target} PRIVATE
                    -Wall -Wextra -Wpedantic -Werror)
            endif()
        endforeach()
    endif()
endif()

foreach(target anyps1_format anyps1_executable anyps1_lowering anyps1_gpu anyps1_input anyps1_host anyps1_host_media anyps1_relinker)
    target_include_directories(${target} PUBLIC ${CMAKE_BINARY_DIR}/generated)
    add_dependencies(${target} generate_mips_opcode_registry)
endforeach()

target_link_libraries(anyps1_input PUBLIC SDL3::SDL3)
target_link_libraries(anyps1_executable
    PRIVATE anyps1_platform anyps1_diagnostics)
target_link_libraries(anyps1_host PRIVATE anyps1_platform)
target_link_libraries(anyps1_lowering PUBLIC anyps1_memory)
target_link_libraries(anyps1_lowering PUBLIC anyps1_diagnostics)
target_link_libraries(anyps1_host PUBLIC SDL3::SDL3)
target_link_libraries(anyps1_host PUBLIC anyps1_input)
target_link_libraries(anyps1_host PRIVATE anyps1_diagnostics)
target_link_libraries(anyps1_host PUBLIC anyps1_gpu)
target_link_libraries(anyps1_host PUBLIC anyps1_host_media)
target_link_libraries(anyps1_host_media PRIVATE anyps1_diagnostics)
target_include_directories(anyps1_gpu PUBLIC
    ${CMAKE_SOURCE_DIR}/3rdparty/Vulkan-Headers/include)
target_link_libraries(anyps1_gpu
    PUBLIC SDL3::SDL3
    PRIVATE anyps1_diagnostics)

target_link_libraries(anyps1_lowering PUBLIC anyps1_format)
target_link_libraries(anyps1_lowering PUBLIC anyps1_executable)
target_link_libraries(anyps1_lowering PUBLIC anyps1_host)
target_link_libraries(anyps1_relinker
    PUBLIC anyps1_format anyps1_executable anyps1_lowering
)

