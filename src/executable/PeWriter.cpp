#include "PeWriter.h"
#include "NativeProcess.h"
#include "lowering/NativeLoweringIr.h"
#include "relinker/Relinker.h"
#include "platform/Environment.h"

#include <cstdlib>
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <thread>
#include <chrono>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace anyps1 {

namespace {

#ifdef _WIN32
bool run_windows_tool(
    const std::filesystem::path& tool,
    const std::vector<std::wstring>& arguments,
    std::string& error)
{
    const NativeProcessResult result = run_native_process(
        tool,
        arguments,
        std::chrono::seconds(10));
    if (result.timed_out) error = "native Windows cross-tool timed out";
    else if (!result.stderr_text.empty()) error = result.stderr_text;
    if (result.timed_out) error = "native Windows tool timed out";
    else if (!result.stderr_text.empty()) error = result.stderr_text;
    return result.started &&
        !result.timed_out &&
        result.exit_code == 0;
}

#endif

#ifndef _WIN32
bool run_posix_tool(
    const char* tool,
    const std::vector<std::string>& arguments,
    std::string& error)
{
    const NativeProcessResult result = run_native_process(
        tool,
        arguments,
        std::chrono::minutes(2));
    if (!result.started) {
        error = "tool could not be started";
    } else if (result.timed_out) {
        error = "tool timed out";
    } else if (!result.stderr_text.empty()) {
        error = result.stderr_text;
    } else if (!result.stdout_text.empty()) {
        error = result.stdout_text;
    }
    return result.started &&
        !result.timed_out &&
        result.exit_code == 0;
}
#endif

void remove_temporary_file(const std::filesystem::path& path)
{
#ifdef _WIN32
    for (int attempt = 0; attempt < 50; ++attempt) {
        std::error_code remove_error;
        std::filesystem::remove(path, remove_error);
        if (!remove_error) return;
        Sleep(10);
    }
#else
    std::error_code remove_error;
    std::filesystem::remove(path, remove_error);
#endif
}

}

void write_pe_ir(
    const RelinkOptions& options,
    const NativeLoweringIr& ir)
{
    std::filesystem::path selected_sdl_directory;
    if (ir.target != TargetPlatform::Windows) {
        throw std::runtime_error(
            "cannot emit a Windows PE image from a non-Windows lowering IR");
    }
    if (ir.chunks.empty()) {
        throw std::runtime_error(
            "native Windows lowering IR has no chunk sources");
    }

    std::vector<std::filesystem::path> sources;
    std::vector<std::filesystem::path> objects;
    sources.reserve(ir.chunks.size());
    objects.reserve(ir.chunks.size());
    for (std::size_t index = 0; index < ir.chunks.size(); ++index) {
        sources.push_back(std::filesystem::path(
            options.output + ".native-pe." +
            std::to_string(index) + ".cpp"));
        objects.push_back(std::filesystem::path(
            options.output + ".native-pe." +
            std::to_string(index) + ".obj"));
    }
    for (std::size_t index = 0; index < sources.size(); ++index) {
        std::ofstream source_output(sources[index], std::ios::trunc);
        if (!source_output) {
            throw std::runtime_error(
                "cannot create native Windows lowering source");
        }
        source_output << ir.chunks[index];
        source_output.close();
    }

#ifdef _WIN32
    const std::string clang_environment = environment_value("ANYPS1_CLANG_CL");
    const std::string lld_environment = environment_value("ANYPS1_LLD_LINK");
    std::filesystem::path clang =
        std::filesystem::path(
            clang_environment.empty() ? "clang-cl" : clang_environment);
    std::filesystem::path lld =
        std::filesystem::path(
            lld_environment.empty() ? "lld-link" : lld_environment);
    if (clang_environment.empty()) {
        const std::filesystem::path llvm_clang =
            std::filesystem::path("C:\\Program Files\\LLVM\\bin\\clang-cl.exe");
        if (std::filesystem::is_regular_file(llvm_clang)) clang = llvm_clang;
    }
    if (lld_environment.empty()) {
        const std::filesystem::path llvm_lld =
            std::filesystem::path("C:\\Program Files\\LLVM\\bin\\lld-link.exe");
        if (std::filesystem::is_regular_file(llvm_lld)) lld = llvm_lld;
    }

    const std::size_t concurrency = std::max<std::size_t>(
        1u,
        std::min<std::size_t>(
            8u,
            std::max<unsigned>(1u, std::thread::hardware_concurrency())));
    std::atomic_size_t next_source{0u};
    std::mutex error_mutex;
    std::string compilation_error;
    const auto compile = [&]() {
        for (;;) {
            const std::size_t index = next_source.fetch_add(1u);
            if (index >= sources.size()) return;
            std::vector<std::wstring> compile_arguments{
                L"/nologo",
                L"/c",
                L"/Od",
                L"/GS-",
                L"/GR-",
                L"/EHs-c-",
                L"/Brepro",
#ifdef ANYPS1_DEBUG_CRT
                L"/MDd",
#else
                L"/MD",
#endif
                L"/Fo:" + objects[index].wstring(),
                sources[index].wstring(),
            };
            std::string error;
            if (run_windows_tool(clang, compile_arguments, error)) continue;
            const std::lock_guard<std::mutex> lock(error_mutex);
            if (compilation_error.empty()) compilation_error = error;
            return;
        }
    };
    std::vector<std::future<void>> workers;
    for (std::size_t index = 0;
         index < (std::min)(concurrency, sources.size());
         ++index) {
        workers.push_back(std::async(std::launch::async, compile));
    }
    for (auto& worker : workers) worker.get();
    if (!compilation_error.empty()) {
        throw std::runtime_error(
            "native Windows lowering Clang compilation failed: " +
            compilation_error);
    }

    std::vector<std::wstring> link_arguments{
        L"/nologo",
        L"/SUBSYSTEM:CONSOLE",
        L"/ENTRY:mainCRTStartup",
        L"/BASE:0x140000000",
        L"/TIMESTAMP:0",
        L"/OUT:" + std::filesystem::path(options.output).wstring(),
    };
    for (const auto& object : objects) {
        link_arguments.push_back(object.wstring());
    }
    link_arguments.push_back(L"kernel32.lib");
    link_arguments.push_back(
        (std::filesystem::path(ANYPS1_BUILD_DIR) /
         "src" / "anyps1_host.lib").wstring());
    link_arguments.push_back(
        (std::filesystem::path(ANYPS1_BUILD_DIR) /
         "src" / "anyps1_host_media.lib").wstring());
    link_arguments.push_back(
        (std::filesystem::path(ANYPS1_BUILD_DIR) /
         "src" / "anyps1_input.lib").wstring());
    link_arguments.push_back(
        (std::filesystem::path(ANYPS1_BUILD_DIR) /
         "src" / "anyps1_gpu.lib").wstring());
    link_arguments.push_back(
        (std::filesystem::path(ANYPS1_BUILD_DIR) /
         "src" / "anyps1_platform.lib").wstring());
    std::vector<std::filesystem::path> sdl3_lib_candidates;
    const std::filesystem::path configured_build_directory =
        std::filesystem::path(ANYPS1_BUILD_DIR);
    const std::string sdl3_environment =
        environment_value("ANYPS1_SDL3_DIR");
    if (!sdl3_environment.empty()) {
        sdl3_lib_candidates.push_back(
            std::filesystem::path(sdl3_environment) / "SDL3.lib");
    }
    sdl3_lib_candidates.push_back(
        configured_build_directory / "3rdparty" / "SDL" / "SDL3.lib");
    bool sdl3_linked = false;
    for (const std::filesystem::path& candidate : sdl3_lib_candidates) {
        if (std::filesystem::is_regular_file(candidate)) {
            link_arguments.push_back(candidate.wstring());
            sdl3_linked = true;
            selected_sdl_directory = candidate.parent_path();
            break;
        }
    }
    if (!sdl3_linked) {
        throw std::runtime_error(
            "missing SDL3 linker dependency: SDL3.lib "
            "(build 3rdparty/SDL or SDL3 search path)");
    }
    std::string tool_error;
    if (!run_windows_tool(lld, link_arguments, tool_error)) {
        throw std::runtime_error(
            "native Windows lowering LLD link failed" +
                (tool_error.empty()
                     ? std::string{}
                     : std::string(": ") + tool_error));
    }
#else
    const std::filesystem::path kernel32_def =
        std::filesystem::path(options.output + ".kernel32.def");
    const std::filesystem::path kernel32_import =
        std::filesystem::path(options.output + ".kernel32.lib");
    {
        std::ofstream def_output(kernel32_def, std::ios::trunc);
        if (!def_output) {
            throw std::runtime_error(
                "cannot create kernel32 import definition");
        }
        def_output << "LIBRARY kernel32.dll\n";
        def_output << "EXPORTS\n";
        def_output << "GetStdHandle\n";
        def_output << "CreateFileA\nCloseHandle\nReadFile\nSetFilePointer\n"
                      "GetEnvironmentVariableA\nGetModuleFileNameA\n"
                      "GetFileSize\nGetLastError\n";
        def_output << "WriteFile\n";
        def_output << "ExitProcess\n";
        def_output.close();
    }
    std::string tool_error;
    if (!run_posix_tool(
            "llvm-dlltool",
            {
                "-m",
                "i386:x86-64",
                "-d",
                kernel32_def.string(),
                "-l",
                kernel32_import.string(),
            },
            tool_error)) {
        throw std::runtime_error(
            "cannot create kernel32 import library" +
                (tool_error.empty()
                     ? std::string{}
                     : std::string(": ") + tool_error));
    }
    const std::filesystem::path sdl3_def =
        std::filesystem::path(options.output + ".sdl3.def");
    const std::filesystem::path sdl3_import =
        std::filesystem::path(options.output + ".sdl3.lib");
    {
        std::ofstream def_output(sdl3_def, std::ios::trunc);
        if (!def_output) {
            throw std::runtime_error("cannot create SDL3 import definition");
        }
        def_output << "LIBRARY SDL3.dll\nEXPORTS\n";
        def_output << "SDL_Init\nSDL_SetHint\nSDL_CreateWindowAndRenderer\n";
        def_output << "SDL_CreateWindow\nSDL_CreateRenderer\n";
        def_output << "SDL_GetRendererName\n";
        def_output << "SDL_CreateTexture\nSDL_UpdateTexture\n";
        def_output << "SDL_RenderClear\nSDL_RenderTexture\n";
        def_output << "SDL_RenderPresent\nSDL_PollEvent\n";
        def_output << "SDL_Delay\nSDL_GetTicks\nSDL_SetWindowTitle\n";
        def_output << "SDL_Quit\nSDL_DestroyTexture\n";
        def_output << "SDL_DestroyRenderer\nSDL_DestroyWindow\n";
        def_output << "SDL_OpenAudioDeviceStream\n";
        def_output << "SDL_PutAudioStreamData\n";
        def_output << "SDL_ResumeAudioStreamDevice\n";
        def_output << "SDL_GetError\n";
        def_output.close();
    }
    tool_error.clear();
    if (!run_posix_tool(
            "llvm-dlltool",
            {
                "-m",
                "i386:x86-64",
                "-d",
                sdl3_def.string(),
                "-l",
                sdl3_import.string(),
            },
            tool_error)) {
        throw std::runtime_error(
            "cannot create SDL3 import library" +
                (tool_error.empty()
                     ? std::string{}
                     : std::string(": ") + tool_error));
    }
    for (std::size_t index = 0; index < sources.size(); ++index) {
        std::string tool_error;
        if (!run_posix_tool(
                "clang++",
                {
                    "--target=x86_64-pc-windows-msvc",
                    "-c",
                    "-O2",
                    "-o",
                    objects[index].string(),
                    sources[index].string(),
                },
                tool_error)) {
            throw std::runtime_error(
                "native Windows lowering Clang compilation failed" +
                    (tool_error.empty()
                         ? std::string{}
                         : std::string(": ") + tool_error));
        }
    }
    std::vector<std::string> posix_link_arguments{
        "/nologo",
        "/NODEFAULTLIB",
        "/SUBSYSTEM:CONSOLE",
        "/ENTRY:" + ir.entry_symbol,
        "/BASE:0x140000000",
        "/TIMESTAMP:0",
        "/OUT:" + options.output,
    };
    for (const std::filesystem::path& object : objects) {
        posix_link_arguments.push_back(object.string());
    }
    posix_link_arguments.push_back(kernel32_import.string());
    posix_link_arguments.push_back(
        std::filesystem::path(options.output + ".sdl3.lib").string());
    tool_error.clear();
    if (!run_posix_tool("lld-link", posix_link_arguments, tool_error)) {
        throw std::runtime_error(
            "native Windows lowering LLD link failed" +
                (tool_error.empty()
                     ? std::string{}
                     : std::string(": ") + tool_error));
    }
#endif

    std::vector<std::filesystem::path> sdl_dll_candidates;
    if (!selected_sdl_directory.empty()) {
        sdl_dll_candidates.push_back(
            selected_sdl_directory / "SDL3.dll");
    }
    if (selected_sdl_directory.empty()) {
#ifdef _WIN32
        const std::string sdl3_environment =
            environment_value("ANYPS1_SDL3_DIR");
        if (!sdl3_environment.empty()) {
            sdl_dll_candidates.push_back(
                std::filesystem::path(sdl3_environment) / "SDL3.dll");
        }
        sdl_dll_candidates.push_back(
            std::filesystem::path(ANYPS1_BUILD_DIR) /
            "3rdparty" / "SDL" / "SDL3.dll");
#endif
    }
    for (const std::filesystem::path& candidate : sdl_dll_candidates) {
        if (!std::filesystem::is_regular_file(candidate)) continue;
        const std::filesystem::path output_dll =
            std::filesystem::path(options.output).parent_path() / "SDL3.dll";
        std::error_code copy_error;
        std::filesystem::copy_file(
            candidate,
            output_dll,
            std::filesystem::copy_options::overwrite_existing,
            copy_error);
        if (copy_error) {
            throw std::runtime_error(
                "cannot copy SDL3.dll beside native Windows executable: " +
                copy_error.message());
        }
        break;
    }
    const std::filesystem::path output_dll =
        std::filesystem::path(options.output).parent_path() / "SDL3.dll";
    if (!std::filesystem::is_regular_file(output_dll)) {
#ifdef _WIN32
        throw std::runtime_error(
            "missing SDL3 runtime dependency: SDL3.dll "
            "(expected beside native Windows executable)");
#endif
    }

#ifdef _WIN32
    const std::string keep_value =
        environment_value("ANYPS1_KEEP_ASSEMBLY");
#else
    const char* keep_environment = std::getenv("ANYPS1_KEEP_ASSEMBLY");
    const std::string keep_value =
        keep_environment == nullptr ? "" : keep_environment;
#endif
    if (keep_value.empty()) {
        for (const std::filesystem::path& source_path : sources) {
            remove_temporary_file(source_path);
        }
        for (const std::filesystem::path& object_path : objects) {
            remove_temporary_file(object_path);
        }
        remove_temporary_file(
            std::filesystem::path(options.output + ".kernel32.def"));
        remove_temporary_file(
            std::filesystem::path(options.output + ".kernel32.lib"));
        remove_temporary_file(
            std::filesystem::path(options.output + ".sdl3.def"));
        remove_temporary_file(
            std::filesystem::path(options.output + ".sdl3.lib"));
    }
}

}
