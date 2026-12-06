#pragma once

#include <cstdint>
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>
#include <filesystem>
#include <utility>
#include <vector>
namespace anyps1 {
enum class TargetPlatform { Linux, Windows };
enum class TargetArchitecture { X64, ELF32, ARM64 };
enum class RelinkDiagnosticStage {
    Options,
    InputDiscovery,
    InputRead,
    Planning,
    Cache,
    Lowering,
    Packaging,
};
const char* relink_diagnostic_stage_name(RelinkDiagnosticStage stage);

class RelinkDiagnosticError : public std::runtime_error {
public:
    using Context = std::vector<std::pair<std::string, std::string>>;

    RelinkDiagnosticError(
        std::string code,
        RelinkDiagnosticStage stage,
        std::string message,
        Context context = {});

    const std::string& code() const noexcept;
    RelinkDiagnosticStage stage() const noexcept;
    const Context& context() const noexcept;
    const std::vector<std::string>& causes() const noexcept;
    void add_cause(std::string cause);
    void add_context(std::string name, std::string value);

private:
    std::string code_;
    RelinkDiagnosticStage stage_;
    Context context_;
    std::vector<std::string> causes_;
};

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
std::string format_relink_diagnostic_json(
    const RelinkDiagnosticError& error,
    const RelinkOptions& options,
    bool include_paths = true);
}
