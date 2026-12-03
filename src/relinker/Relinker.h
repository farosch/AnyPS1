#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <filesystem>
#include <vector>
namespace anyps1 {
enum class TargetPlatform { Linux, Windows };
enum class TargetArchitecture { X64, ELF32, ARM64 };
struct RelinkOptions {
    std::string input;
    std::string output;
    std::string cache_directory;
    std::optional<TargetPlatform> target;
    TargetArchitecture architecture = TargetArchitecture::X64;
};
struct RelinkDisc {
    std::uint32_t number = 0;
    std::filesystem::path root;
    std::filesystem::path boot_executable;
};
struct RelinkProject {
    std::filesystem::path root;
    std::uint32_t boot_disc = 1;
    std::vector<RelinkDisc> discs;
};
bool relink(RelinkOptions& options);
RelinkProject inspect_relink_project(const std::filesystem::path& input);
std::filesystem::path resolve_relink_input(const std::string& input);
std::string format_project_compatibility_report(
    const std::filesystem::path& input,
    TargetPlatform target);
}
