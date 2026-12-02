#include "Relinker.h"
#include "format/PsExe.h"
#include "executable/PeWriter.h"
#include "lowering/MipsLowerer.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <array>
#include <stdexcept>
#include <vector>

namespace anyps1 {

namespace {
void trim(std::string& value)
{
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) { value.clear(); return; }
    const auto last = value.find_last_not_of(" \t\r\n");
    value = value.substr(first, last - first + 1);
}

std::string system_cnf_boot(const std::filesystem::path& system_cnf)
{
    std::ifstream input(system_cnf);
    std::string line;
    while (std::getline(input, line)) {
        trim(line);
        if (line.rfind("BOOT", 0) != 0) continue;
        const auto separator = line.find('=');
        if (separator == std::string::npos) continue;
        std::string boot = line.substr(separator + 1);
        trim(boot);
        if (boot.size() >= 7 && boot.compare(0, 7, "cdrom:\\") == 0) {
            boot = boot.substr(7);
        }
        const auto version = boot.find(';');
        if (version != std::string::npos) boot.erase(version);
        return boot;
    }
    return {};
}

bool is_psx_exe(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    std::array<unsigned char, 8> magic{};
    input.read(reinterpret_cast<char*>(magic.data()), magic.size());
    return input.gcount() == static_cast<std::streamsize>(magic.size()) &&
        std::memcmp(magic.data(), "PS-X EXE", magic.size()) == 0;
}

std::filesystem::path find_extracted_boot(
    const std::filesystem::path& root)
{
    std::vector<std::filesystem::path> system_cnf_files;
    if (std::filesystem::is_regular_file(root / "SYSTEM.CNF")) {
        system_cnf_files.push_back(root / "SYSTEM.CNF");
    }
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(root)) {
        if (entry.is_regular_file() &&
            entry.path().filename() == "SYSTEM.CNF") {
            system_cnf_files.push_back(entry.path());
        }
    }
    for (const auto& system_cnf : system_cnf_files) {
        const std::string boot = system_cnf_boot(system_cnf);
        if (boot.empty()) continue;
        std::filesystem::path candidate = system_cnf.parent_path() / boot;
        if (std::filesystem::is_regular_file(candidate)) return candidate;
        candidate = system_cnf.parent_path() /
            boot.substr(boot.find_last_of("\\/") + 1);
        if (std::filesystem::is_regular_file(candidate)) return candidate;
    }
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(root)) {
        if (entry.is_regular_file() && is_psx_exe(entry.path())) {
            return entry.path();
        }
    }
    throw std::runtime_error("extracted game has no boot PS-X EXE");
}

void create_output_parent(const std::string& output)
{
    const std::filesystem::path output_path(output);
    const std::filesystem::path parent = output_path.parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent);
}

std::filesystem::path find_extraction_package(
    const std::filesystem::path& input)
{
    std::filesystem::path current =
        std::filesystem::is_directory(input) ? input : input.parent_path();
    for (;;) {
        if (std::filesystem::is_regular_file(current / "manifest.json") &&
            std::filesystem::is_directory(current / "disc1")) {
            return current;
        }
        if (current.empty() || !current.has_parent_path() ||
            current == current.parent_path()) {
            return {};
        }
        current = current.parent_path();
    }
}

void link_or_copy_file(
    const std::filesystem::path& source,
    const std::filesystem::path& destination)
{
    std::error_code error;
    std::filesystem::create_directories(destination.parent_path(), error);
    if (error) {
        throw std::runtime_error(
            "cannot create packaged game directory: " + error.message());
    }
    std::filesystem::create_hard_link(source, destination, error);
    if (!error) return;
    error.clear();
    std::filesystem::copy_file(
        source,
        destination,
        std::filesystem::copy_options::overwrite_existing,
        error);
    if (error) {
        throw std::runtime_error(
            "cannot stage packaged game file: " + error.message());
    }
}

void stage_extraction_package(
    const std::filesystem::path& original_input,
    const std::filesystem::path& resolved_output)
{
    const std::filesystem::path package =
        find_extraction_package(original_input);
    if (package.empty()) return;
    const std::filesystem::path output_root = resolved_output.parent_path();
    std::error_code error;
    if (std::filesystem::equivalent(package, output_root, error) && !error) {
        return;
    }
    const std::filesystem::path destination = output_root / "game.anyps1";
    std::vector<std::filesystem::path> package_files;
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(package)) {
        if (!entry.is_regular_file()) continue;
        if (!output_root.lexically_relative(package).empty() &&
            entry.path().lexically_relative(output_root).empty() == false) {
            continue;
        }
        package_files.push_back(entry.path());
    }
    std::filesystem::remove_all(destination, error);
    if (error) {
        throw std::runtime_error(
            "cannot replace packaged game directory: " + error.message());
    }
    for (const auto& path : package_files) {
        const std::filesystem::path relative =
            std::filesystem::relative(path, package);
        link_or_copy_file(path, destination / relative);
    }
}
}

std::filesystem::path resolve_relink_input(const std::string& input)
{
    const std::filesystem::path path(input);
    if (std::filesystem::is_regular_file(path)) return path;
    if (std::filesystem::is_directory(path)) {
        return find_extracted_boot(path);
    }
    throw std::runtime_error(
        "input extracted game path does not exist: " + input);
}

bool relink(RelinkOptions& options)
{
    if (options.input.empty()) throw std::invalid_argument("input path is empty");
    if (!options.target.has_value()) {
        throw std::invalid_argument("target platform must be set explicitly");
    }
    if (options.architecture != TargetArchitecture::X64) {
        throw std::invalid_argument(
            "native architecture lowering is not implemented for this target");
    }
    RelinkOptions resolved = options;
    const std::filesystem::path input_path(options.input);
    resolved.input = resolve_relink_input(options.input).string();
    if (resolved.output.empty()) {
        std::filesystem::path output_root = std::filesystem::is_directory(input_path) ? input_path : input_path.parent_path();
        if (output_root.empty()) output_root = ".";
        resolved.output = (output_root / (*options.target == TargetPlatform::Windows ? "game.exe" : "game.elf")).string();
    }
    options.output = resolved.output;
    create_output_parent(resolved.output);

    std::ifstream input(resolved.input, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open input PS-X EXE: " + resolved.input);
    const std::vector<unsigned char> data{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (data.size() < PSX_HEADER_SIZE) throw std::runtime_error("PS-X EXE is shorter than its header");
    if (data.size() < 8 || std::memcmp(data.data(), "PS-X EXE", 8) != 0) throw std::runtime_error("input is not a PS-X EXE");

    const std::uint32_t load_address = read_psx32(data, 0x18);
    const std::uint32_t file_size = read_psx32(data, 0x1C);
    const std::uint32_t initial_pc = read_psx32(data, 0x10);
    const std::uint64_t code_end = static_cast<std::uint64_t>(PSX_HEADER_SIZE) + file_size;
    if (code_end > data.size()) throw std::runtime_error("PS-X EXE declared size exceeds available input");
    if (load_address < 0x80000000 || load_address >= 0x80200000) throw std::runtime_error("PS-X EXE load address is outside PS1 KSEG0");
    if (initial_pc != 0 && (initial_pc < load_address || initial_pc >= load_address + file_size)) throw std::runtime_error("PS-X EXE entry point is outside the executable image");

    create_mips_lowerer(*resolved.target)->lower(resolved, data);
    stage_extraction_package(input_path, resolved.output);
    return true;
}

}
