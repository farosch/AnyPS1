cmake_minimum_required(VERSION 3.20)

project(AnyPS1 VERSION 0.1.0 LANGUAGES CXX)
include(GNUInstallDirs)

if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR
        "AnyPS1 requires LLVM Clang. Use the checked-in CMake presets.")
endif()

if(WIN32)
    get_filename_component(_anyps1_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    find_program(ANYPS1_LINKER
        NAMES lld-link
        HINTS "${_anyps1_compiler_dir}"
              "$ENV{LLVM_HOME}/bin"
              "$ENV{ProgramFiles}/LLVM/bin"
              "$ENV{VCINSTALLDIR}/Tools/Llvm/x64/bin"
              "$ENV{VCINSTALLDIR}/Tools/Llvm/bin"
        REQUIRED)
else()
    find_program(ANYPS1_ASSEMBLER clang REQUIRED)
    find_program(ANYPS1_LINKER ld.lld REQUIRED)
    find_program(ANYPS1_ARCHIVER llvm-ar REQUIRED)
    find_program(ANYPS1_RANLIB llvm-ranlib REQUIRED)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)

option(ANYPS1_STRICT_WARNINGS "Enable project compiler warnings" ON)
option(ANYPS1_BUILD_RELEASE_ARTIFACTS "Enable release packaging targets" ON)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(PYTHON_EXECUTABLE "${Python3_EXECUTABLE}")

option(ANYPS1_ENABLE_SPIRV_TOOLS "Build SPIR-V validation and optimization tools" OFF)
option(ANYPS1_ENABLE_GLSLANG "Build glslang shader tooling" OFF)

foreach(_anyps1_submodule
        SDL
        Vulkan-Headers
        SPIRV-Headers
        SPIRV-Tools
        glslang)
    if(NOT EXISTS
            "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/${_anyps1_submodule}/CMakeLists.txt")
        message(FATAL_ERROR
            "Missing 3rdparty/${_anyps1_submodule}. Run tools/bootstrap.sh "
            "or tools/bootstrap.ps1, then rebuild.")
    endif()
endforeach()

add_library(vulkan_headers INTERFACE)
target_include_directories(vulkan_headers INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/Vulkan-Headers/include
)

if(ANYPS1_ENABLE_SPIRV_TOOLS)
    set(SPIRV-Headers_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/SPIRV-Headers)
    set(SKIP_SPIRV_TOOLS_INSTALL ON)
    add_subdirectory(3rdparty/SPIRV-Tools)
endif()

if(ANYPS1_ENABLE_GLSLANG)
    if(NOT TARGET SPIRV-Tools-opt)
        message(FATAL_ERROR "ANYPS1_ENABLE_GLSLANG requires ANYPS1_ENABLE_SPIRV_TOOLS")
    endif()
    set(ALLOW_EXTERNAL_SPIRV_TOOLS ON)
    set(GLSLANG_TESTS OFF)
    set(GLSLANG_ENABLE_INSTALL OFF)
    set(ENABLE_GLSLANG_BINARIES OFF)
    set(ENABLE_HLSL OFF)
    set(BUILD_EXTERNAL OFF)
    add_subdirectory(3rdparty/glslang)
endif()

if(NOT TARGET SDL3::SDL3)
    set(SDL_SHARED ON)
    set(SDL_STATIC OFF)
    set(SDL_TEST_LIBRARY OFF)
    set(SDL_TESTS OFF)
    set(SDL_HIDAPI_LIBUSB OFF)
    set(SDL_JACK OFF)
    set(SDL_LIBURING OFF)
    set(SDL_PIPEWIRE OFF)
    set(SDL_SNDIO OFF)
    add_subdirectory(3rdparty/SDL)
endif()

add_subdirectory(src)

if(NOT TARGET SDL3::SDL3)
    message(FATAL_ERROR "AnyPS1 requires SDL3 for controller, window, audio, and video support")
endif()

add_executable(anyps1
    src/main.cpp
)

target_include_directories(anyps1 PRIVATE src)
target_link_libraries(anyps1 PRIVATE anyps1_relinker)

if(WIN32)
    add_custom_command(TARGET anyps1 POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>"
            "$<TARGET_FILE_DIR:anyps1>")
elseif(UNIX AND NOT APPLE)
    set_target_properties(anyps1 PROPERTIES
        BUILD_RPATH "$ORIGIN/../lib;$ORIGIN"
        INSTALL_RPATH "$ORIGIN/../lib;$ORIGIN")
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

if(ANYPS1_BUILD_RELEASE_ARTIFACTS)
    set(CPACK_PACKAGE_NAME "AnyPS1")
    set(CPACK_PACKAGE_VENDOR "AnyPS1")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_GENERATOR "TGZ")
    include(CPack)
endif()

install(TARGETS anyps1
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

install(FILES
    src/audio/XaAdpcm.h
    DESTINATION ${CMAKE_INSTALL_DATADIR}/anyps1/native-runtime/audio)
install(FILES
    src/host/NativeRuntimeCore.h
    src/host/BiosServices.cpp
    src/host/BiosServices.h
    src/host/BiosEventRuntime.h
    src/host/BiosTableRuntime.h
    src/host/NativeFileRuntime.h
    src/host/MemoryCardRuntime.h
    src/host/DiscPackageRuntime.h
    src/host/CdStatusPort.h
    src/host/CdRuntime.h
    src/host/DmaRuntime.h
    src/host/DiscLocator.h
    src/host/DeviceRuntime.h
    src/host/GpuDma.h
    src/host/GpuRenderer.h
    src/host/GpuUpload.h
    src/host/GuestFileRuntime.h
    src/host/GuestMemoryRuntime.h
    src/host/HostTiming.h
    src/host/InterruptRuntime.h
    src/host/JoyPort.h
    src/host/MemoryCard.h
    src/host/MdecPort.h
    src/host/SpuRuntime.h
    src/host/SpuGaussian.inc
    src/host/TimerRuntime.h
    DESTINATION ${CMAKE_INSTALL_DATADIR}/anyps1/native-runtime/host)
install(FILES
    src/input/PadRuntime.h
    DESTINATION ${CMAKE_INSTALL_DATADIR}/anyps1/native-runtime/input)

if(TARGET SDL3::SDL3)
    install(TARGETS SDL3-shared
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
endif()

