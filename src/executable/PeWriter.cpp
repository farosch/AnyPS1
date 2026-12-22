#include "PeWriter.h"
#include "NativeProcess.h"
#include "lowering/NativeLoweringIr.h"
#include "relinker/Relinker.h"
#include "diagnostics/StructuredLog.h"

#include <cstdlib>
#include <array>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <atomic>
#include <stdexcept>
#include <string>
#include <sstream>
#include <thread>
#include <vector>
#include <unistd.h>

namespace anyps1 {

namespace {

bool run_posix_tool(
    const char* tool,
    const std::vector<std::string>& arguments,
    std::string& error)
{
    const auto started = std::chrono::steady_clock::now();
    const NativeProcessResult result = run_native_process(
        tool,
        arguments,
        std::chrono::minutes(2));
    anyps1_log_subprocess(
        "linker",
        tool,
        result.exit_code,
        result.stdout_text.c_str(),
        result.stderr_text.c_str());
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started)
            .count();
    if (anyps1_log_enabled("linker", ANYPS1_LOG_DEBUG)) {
        std::ostringstream fields;
        fields << "{\"tool\":\"" << tool
               << "\",\"durationMs\":" << elapsed << '}';
        anyps1_log_record(
            "linker",
            ANYPS1_LOG_DEBUG,
            "tool_complete",
            tool,
            fields.str().c_str());
    }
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

void remove_temporary_file(const std::filesystem::path& path)
{
    std::error_code remove_error;
    std::filesystem::remove(path, remove_error);
}

class PeTransaction {
public:
    explicit PeTransaction(std::filesystem::path output)
        : output_(std::move(output)),
          staged_(output_.string() + ".tmp." +
              std::to_string(
                  std::chrono::steady_clock::now()
                      .time_since_epoch()
                      .count())),
          staged_dll_(staged_.string() + ".SDL3.dll"),
          keep_(std::getenv("ANYPS1_KEEP_ASSEMBLY") != nullptr &&
              std::getenv("ANYPS1_KEEP_ASSEMBLY")[0] != '\0')
    {
    }

    ~PeTransaction()
    {
        if (keep_) return;
        remove_temporary_file(staged_);
        remove_temporary_file(staged_dll_);
        for (const auto& path : paths_) remove_temporary_file(path);
    }

    void track(const std::filesystem::path& path)
    {
        paths_.push_back(path);
    }

    const std::filesystem::path& staged() const { return staged_; }
    const std::filesystem::path& staged_dll() const { return staged_dll_; }

    bool publish(bool has_dll, std::string& error)
    {
        std::error_code filesystem_error;
        std::filesystem::rename(staged_, output_, filesystem_error);
        if (filesystem_error) {
            error = "cannot publish native PE output: " +
                filesystem_error.message();
            return false;
        }
        if (has_dll) {
            const std::filesystem::path output_dll =
                output_.parent_path() / "SDL3.dll";
            std::filesystem::rename(
                staged_dll_, output_dll, filesystem_error);
            if (filesystem_error) {
                error = "cannot publish SDL3 runtime beside native PE: " +
                    filesystem_error.message();
                std::error_code cleanup_error;
                std::filesystem::remove(output_, cleanup_error);
                return false;
            }
        }
        error.clear();
        return true;
    }

private:
    std::filesystem::path output_;
    std::filesystem::path staged_;
    std::filesystem::path staged_dll_;
    std::vector<std::filesystem::path> paths_;
    bool keep_;
};

bool is_native_runtime_include_directory(
    const std::filesystem::path& candidate)
{
    return std::filesystem::is_regular_file(
               candidate / "host" / "SpuRuntime.h") &&
           std::filesystem::is_regular_file(
               candidate / "host" / "SpuGaussian.inc") &&
           std::filesystem::is_regular_file(
               candidate / "host" / "GpuRenderer.h") &&
           std::filesystem::is_regular_file(
               candidate / "host" / "MemoryCard.h") &&
           std::filesystem::is_regular_file(
               candidate / "input" / "PadRuntime.h");
}

std::filesystem::path pe_support_directory()
{
    return std::filesystem::path(ANYPS1_BUILD_DIR) / "pe-support";
}

bool reusable_file(const std::filesystem::path& path)
{
    std::error_code error;
    return std::filesystem::is_regular_file(path, error) &&
        !error &&
        std::filesystem::file_size(path, error) != 0u &&
        !error;
}

std::uint64_t fnv1a_64(const std::string& value)
{
    std::uint64_t hash = 14695981039346656037ull;
    for (const unsigned char byte : value) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::uint64_t runtime_include_cache_identity(
    const std::filesystem::path& directory)
{
    std::uint64_t hash = 14695981039346656037ull;
    std::vector<std::filesystem::path> files;
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(directory)) {
        if (entry.is_regular_file()) files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    for (const auto& path : files) {
        const std::string relative =
            std::filesystem::relative(path, directory).generic_string();
        for (const unsigned char byte : relative) {
            hash ^= byte;
            hash *= 1099511628211ull;
        }
        std::ifstream input(path, std::ios::binary);
        std::array<char, 8192> buffer{};
        while (input) {
            input.read(
                buffer.data(),
                static_cast<std::streamsize>(buffer.size()));
            const std::streamsize count = input.gcount();
            for (std::streamsize index = 0; index < count; ++index) {
                hash ^= static_cast<unsigned char>(
                    buffer[static_cast<std::size_t>(index)]);
                hash *= 1099511628211ull;
            }
        }
        hash ^= 0xffu;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::filesystem::path native_runtime_include_directory()
{
    std::vector<std::filesystem::path> candidates;
    if (const char* configured =
            std::getenv("ANYPS1_NATIVE_RUNTIME_INCLUDE_DIR")) {
        candidates.emplace_back(configured);
    }

    std::filesystem::path executable;
    std::array<char, 4096> executable_name{};
    const ssize_t length = ::readlink(
        "/proc/self/exe",
        executable_name.data(),
        executable_name.size() - 1u);
    if (length > 0) {
        executable = std::string(
            executable_name.data(),
            static_cast<std::size_t>(length));
    }
    if (!executable.empty()) {
        const std::filesystem::path executable_directory =
            executable.parent_path();
        candidates.push_back(
            executable_directory / "native-runtime");
        candidates.push_back(
            executable_directory.parent_path() / "share" / "anyps1" /
            "native-runtime");
    }
#ifdef ANYPS1_SOURCE_DIR
    candidates.emplace_back(ANYPS1_SOURCE_DIR);
#endif
    for (const std::filesystem::path& candidate : candidates) {
        std::error_code error;
        const std::filesystem::path canonical =
            std::filesystem::weakly_canonical(candidate, error);
        if (!error && is_native_runtime_include_directory(canonical)) {
            return canonical;
        }
    }
    throw std::runtime_error(
        "native runtime headers are unavailable; reinstall AnyPS1 or set "
        "ANYPS1_NATIVE_RUNTIME_INCLUDE_DIR");
}

}

void write_pe_ir(
    const RelinkOptions& options,
    const NativeLoweringIr& ir)
{
    PeTransaction transaction(options.output);
    std::filesystem::path selected_sdl_dll;
    std::filesystem::path selected_sdl_directory;
    if (const char* configured =
            std::getenv("ANYPS1_SDL3_DLL")) {
        selected_sdl_dll = configured;
    }
    if (const char* configured =
            std::getenv("ANYPS1_SDL3_DIRECTORY")) {
        selected_sdl_directory = configured;
    }
    if (ir.target != TargetPlatform::Windows) {
        throw std::runtime_error(
            "cannot emit a Windows PE image from a non-Windows lowering IR");
    }
    if (ir.chunks.empty()) {
        throw std::runtime_error(
            "native Windows lowering IR has no chunk sources");
    }
    const std::filesystem::path runtime_include =
        native_runtime_include_directory();

    std::vector<std::string> source_units;
    std::size_t emitted_size = 0u;
    for (const std::string& chunk : ir.chunks) emitted_size += chunk.size();
    const bool amalgamate =
        ir.chunks.size() <= 32u &&
        emitted_size <= 2u * 1024u * 1024u;
    if (amalgamate) {
        std::ostringstream combined;
        for (const std::string& chunk : ir.chunks) {
            combined << chunk << '\n';
        }
        source_units.push_back(combined.str());
    } else {
        source_units = ir.chunks;
    }
    std::vector<std::filesystem::path> sources;
    std::vector<std::filesystem::path> objects;
    std::vector<std::filesystem::path> cached_objects;
    sources.reserve(source_units.size());
    objects.reserve(source_units.size());
    cached_objects.reserve(source_units.size());
    const std::filesystem::path chunk_cache =
        pe_support_directory() / "chunks";
    std::filesystem::create_directories(chunk_cache);
    const std::uint64_t runtime_include_hash =
        runtime_include_cache_identity(runtime_include);
    for (std::size_t index = 0; index < source_units.size(); ++index) {
        sources.emplace_back(
            options.output + ".native-pe." +
            std::to_string(index) + ".cpp");
        std::ostringstream cache_name;
        std::string cache_input = source_units[index];
        cache_input += '\0';
        cache_input += std::to_string(runtime_include_hash);
        if (const char* fingerprint =
                std::getenv("ANYPS1_TOOLCHAIN_FINGERPRINT")) {
            cache_input.push_back('\0');
            cache_input += fingerprint;
        }
        cache_name << "v1-" << std::hex
                  << fnv1a_64(cache_input) << ".obj";
        cached_objects.emplace_back(chunk_cache / cache_name.str());
        objects.emplace_back(
            reusable_file(cached_objects.back())
                ? cached_objects.back()
                : std::filesystem::path(
                    options.output + ".native-pe." +
                    std::to_string(index) + ".obj"));
        transaction.track(sources.back());
        if (objects.back() != cached_objects.back()) {
            transaction.track(objects.back());
        }
    }
    for (std::size_t index = 0; index < sources.size(); ++index) {
        std::ofstream source_output(sources[index], std::ios::trunc);
        if (!source_output) {
            throw std::runtime_error(
                "cannot create native Windows lowering source");
        }
        source_output << source_units[index];
        source_output.close();
    }
    const std::filesystem::path support_directory =
        pe_support_directory();
    const std::filesystem::path cached_log_object =
        support_directory / "StructuredLog.obj";
    if (reusable_file(cached_log_object)) {
        objects.push_back(cached_log_object);
    } else {
        sources.push_back(
            runtime_include / "diagnostics" / "StructuredLog.cpp");
        objects.emplace_back(options.output + ".native-pe.log.obj");
        transaction.track(objects.back());
    }

    const std::filesystem::path cached_kernel32_import =
        support_directory / "kernel32.lib";
    const std::filesystem::path cached_sdl3_import =
        support_directory / "sdl3.lib";
    const bool reuse_kernel32_import =
        reusable_file(cached_kernel32_import);
    const bool reuse_sdl3_import =
        reusable_file(cached_sdl3_import);
    const std::filesystem::path kernel32_def =
        std::filesystem::path(options.output + ".kernel32.def");
    const std::filesystem::path kernel32_import =
        reuse_kernel32_import
            ? cached_kernel32_import
            : std::filesystem::path(options.output + ".kernel32.lib");
    transaction.track(kernel32_def);
    if (!reuse_kernel32_import) transaction.track(kernel32_import);
    if (!reuse_kernel32_import) {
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
                      "GetFileSize\nGetLastError\nMoveFileExA\nDeleteFileA\n";
        def_output << "WriteFile\n";
        def_output << "CreateDirectoryA\n";
        def_output << "GetLocalTime\nGetTimeZoneInformation\n";
        def_output << "GetCommandLineA\n";
        def_output << "FlushFileBuffers\nGetFileSizeEx\n";
        def_output << "lstrcmpiA\nlstrcpyA\nlstrcpynA\nlstrlenA\n";
        def_output << "ExitProcess\nVirtualAlloc\nVirtualFree\n";
        def_output.close();
    }
    std::string tool_error;
    if (!reuse_kernel32_import && !run_posix_tool(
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
        reuse_sdl3_import
            ? cached_sdl3_import
            : std::filesystem::path(options.output + ".sdl3.lib");
    transaction.track(sdl3_def);
    if (!reuse_sdl3_import) transaction.track(sdl3_import);
    if (!reuse_sdl3_import) {
        std::ofstream def_output(sdl3_def, std::ios::trunc);
        if (!def_output) {
            throw std::runtime_error("cannot create SDL3 import definition");
        }
        def_output << "LIBRARY SDL3.dll\nEXPORTS\n";
        def_output << "SDL_SetLogOutputFunction\n";
        def_output << "SDL_Init\nSDL_SetHint\nSDL_CreateWindowAndRenderer\n";
        def_output << "SDL_CreateWindow\nSDL_CreateRenderer\nSDL_SetRenderVSync\n";
        def_output << "SDL_GetRendererName\n";
        def_output << "SDL_CreateTexture\nSDL_UpdateTexture\n";
        def_output << "SDL_RenderClear\nSDL_RenderTexture\n";
        def_output << "SDL_GetRenderOutputSize\n";
        def_output << "SDL_RenderPresent\nSDL_PollEvent\n";
        def_output << "SDL_GetGamepads\nSDL_GetKeyboardState\nSDL_OpenGamepad\n";
        def_output << "SDL_CloseGamepad\nSDL_GetGamepadButton\n";
        def_output << "SDL_GetGamepadAxis\nSDL_RumbleGamepad\nSDL_free\n";
        def_output << "SDL_Delay\nSDL_GetTicks\nSDL_SetWindowTitle\n";
        def_output << "SDL_Quit\nSDL_DestroyTexture\n";
        def_output << "SDL_DestroyRenderer\nSDL_DestroyWindow\n";
        def_output << "SDL_OpenAudioDeviceStream\n";
        def_output << "SDL_PutAudioStreamData\n";
        def_output << "SDL_GetAudioStreamQueued\n";
        def_output << "SDL_ResumeAudioStreamDevice\n";
        def_output << "SDL_GetError\n";
        def_output.close();
    }
    tool_error.clear();
    if (!reuse_sdl3_import && !run_posix_tool(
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
    std::vector<std::string> compile_errors(sources.size());
    std::vector<unsigned char> compile_results(sources.size(), 0u);
    std::atomic<std::size_t> next_source{0u};
    std::atomic<std::size_t> compiled_sources{0u};
    const unsigned hardware_threads =
        std::thread::hardware_concurrency();
    std::size_t requested_workers = 8u;
    if (const char* configured = std::getenv("ANYPS1_RELINK_JOBS")) {
        char* end = nullptr;
        const unsigned long parsed = std::strtoul(configured, &end, 10);
        if (end != configured && end != nullptr && *end == '\0' &&
            parsed >= 1u && parsed <= 64u) {
            requested_workers = static_cast<std::size_t>(parsed);
        }
    }
    const std::size_t worker_count =
        std::min<std::size_t>(
            sources.size(),
            static_cast<std::size_t>(
                hardware_threads == 0u ? 4u :
                std::min<std::size_t>(hardware_threads, requested_workers)));
    std::vector<std::thread> workers;
    workers.reserve(worker_count);
    for (std::size_t worker = 0; worker < worker_count; ++worker) {
        workers.emplace_back([&]() {
            for (;;) {
                const std::size_t index =
                    next_source.fetch_add(1u);
                if (index >= sources.size()) return;
                if (objects[index] == cached_objects[index] &&
                    reusable_file(objects[index])) {
                    compile_results[index] = 1u;
                    ++compiled_sources;
                    continue;
                }
                compile_results[index] =
                    run_posix_tool(
                        "clang++",
                        {
                            "--target=x86_64-pc-windows-msvc",
                            "-std=c++17",
                            "-fno-builtin",
                            "-I",
                            runtime_include.string(),
                            "-c",
                            "-O2",
                            "-o",
                            objects[index].string(),
                            sources[index].string(),
                        },
                        compile_errors[index])
                        ? 1u
                        : 0u;
                if (compile_results[index] != 0u) {
                    const std::size_t completed =
                        ++compiled_sources;
                    if (completed == 1u ||
                        completed == sources.size() ||
                        completed % 16u == 0u) {
                        std::fprintf(
                            stderr,
                            "[relink] compiled PE chunks %zu/%zu\n",
                            completed,
                            sources.size());
                    }
                }
            }
        });
    }
    for (std::thread& worker : workers) worker.join();
    for (std::size_t index = 0; index < sources.size(); ++index) {
        if (compile_results[index] == 0u) {
            throw std::runtime_error(
                "native Windows lowering Clang compilation failed" +
                    (compile_errors[index].empty()
                         ? std::string{}
                         : std::string(": ") + compile_errors[index]));
        }
        if (objects[index] != cached_objects[index]) {
            std::error_code cache_error;
            std::filesystem::copy_file(
                objects[index],
                cached_objects[index],
                std::filesystem::copy_options::overwrite_existing,
                cache_error);
            if (cache_error) {
                throw std::runtime_error(
                    "cannot persist native PE object cache: " +
                    cache_error.message());
            }
        }
    }
    std::vector<std::string> posix_link_arguments{
        "/nologo",
        "/NODEFAULTLIB",
        "/SUBSYSTEM:CONSOLE",
        "/ENTRY:" + ir.entry_symbol,
        "/BASE:0x140000000",
        "/TIMESTAMP:0",
        "/OUT:" + transaction.staged().string(),
    };
    if (std::getenv("ANYPS1_KEEP_ASSEMBLY") != nullptr &&
        std::getenv("ANYPS1_KEEP_ASSEMBLY")[0] != '\0') {
        posix_link_arguments.push_back(
            "/MAP:" + options.output + ".map");
    }
    for (const std::filesystem::path& object : objects) {
        posix_link_arguments.push_back(object.string());
    }
    posix_link_arguments.push_back(kernel32_import.string());
    posix_link_arguments.push_back(sdl3_import.string());
    tool_error.clear();
    if (!run_posix_tool("lld-link", posix_link_arguments, tool_error)) {
        throw std::runtime_error(
            "native Windows lowering LLD link failed" +
                (tool_error.empty()
                     ? std::string{}
                     : std::string(": ") + tool_error));
    }
    std::vector<std::filesystem::path> sdl_dll_candidates;
    if (!selected_sdl_dll.empty()) {
        sdl_dll_candidates.push_back(selected_sdl_dll);
    }
    if (!selected_sdl_directory.empty()) {
        sdl_dll_candidates.push_back(
            selected_sdl_directory / "SDL3.dll");
    }
    bool staged_sdl_dll = false;
    for (const std::filesystem::path& candidate : sdl_dll_candidates) {
        if (!std::filesystem::is_regular_file(candidate)) continue;
        std::error_code copy_error;
        std::filesystem::copy_file(
            candidate,
            transaction.staged_dll(),
            std::filesystem::copy_options::overwrite_existing,
            copy_error);
        if (copy_error) {
            throw std::runtime_error(
                "cannot copy SDL3.dll beside native Windows executable: " +
                copy_error.message());
        }
        staged_sdl_dll = true;
        break;
    }
    if ((!selected_sdl_dll.empty() || !selected_sdl_directory.empty()) &&
        !staged_sdl_dll) {
        throw std::runtime_error(
            "configured SDL3 Windows runtime is unavailable");
    }
    std::string publish_error;
    if (!transaction.publish(staged_sdl_dll, publish_error)) {
        throw std::runtime_error(publish_error);
    }
    const char* keep_environment = std::getenv("ANYPS1_KEEP_ASSEMBLY");
    const std::string keep_value =
        keep_environment == nullptr ? "" : keep_environment;
    if (keep_value.empty()) {
        for (const std::filesystem::path& source_path : sources) {
            if (source_path ==
                runtime_include / "diagnostics" / "StructuredLog.cpp") {
                continue;
            }
            remove_temporary_file(source_path);
        }
        for (const std::filesystem::path& object_path : objects) {
            if (object_path == cached_log_object) continue;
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
