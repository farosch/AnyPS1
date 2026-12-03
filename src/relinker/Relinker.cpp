#include "Relinker.h"
#include "format/PsExe.h"
#include "executable/PeWriter.h"
#include "lowering/MipsLowerer.h"
#include "diagnostics/DiagnosticReport.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <iomanip>
#include <chrono>
#include <array>
#include <stdexcept>
#include <vector>

namespace anyps1 {

namespace {
std::string json_escape(const std::string& value)
{
    std::ostringstream output;
    output << '"';
    for (const unsigned char character : value) {
        if (character == '"' || character == '\\') {
            output << '\\' << static_cast<char>(character);
        } else if (character < 0x20u) {
            output << "\\u" << std::hex << std::setw(4)
                   << std::setfill('0') << static_cast<unsigned>(character)
                   << std::dec;
        } else {
            output << static_cast<char>(character);
        }
    }
    output << '"';
    return output.str();
}

void hash_byte(std::uint64_t& hash, std::uint8_t byte)
{
    hash ^= byte;
    hash *= 1099511628211ULL;
}

void hash_number(std::uint64_t& hash, std::uint64_t value)
{
    for (unsigned index = 0u; index < 8u; ++index) {
        hash_byte(hash, static_cast<std::uint8_t>(value));
        value >>= 8u;
    }
}

void hash_bytes(
    std::uint64_t& hash,
    const std::vector<unsigned char>& data)
{
    hash_number(hash, data.size());
    for (const unsigned char byte : data) {
        hash_byte(hash, byte);
    }
}

void hash_file(std::uint64_t& hash, const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error(
            "cannot read cache identity file: " + path.string());
    }
    std::vector<unsigned char> bytes{
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()};
    hash_bytes(hash, bytes);
}

std::filesystem::path relinker_cache_directory(
    const RelinkOptions& options)
{
    if (!options.cache_directory.empty()) {
        return options.cache_directory;
    }
    const char* configured = std::getenv("ANYPS1_CACHE_DIR");
    if (configured != nullptr && configured[0] != '\0') {
        return configured;
    }
    return std::filesystem::temp_directory_path() / "anyps1-cache";
}

std::string relink_cache_key(
    const RelinkOptions& options,
    const std::vector<unsigned char>& data,
    const MipsExecutablePlan& plan)
{
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char byte :
         std::string("anyps1-relink-cache-v1")) {
        hash_byte(hash, byte);
    }
    hash_number(hash, static_cast<std::uint64_t>(*options.target));
    hash_number(hash, static_cast<std::uint64_t>(options.architecture));
    std::error_code error;
    const std::filesystem::path executable =
        std::filesystem::canonical("/proc/self/exe", error);
    if (error || !std::filesystem::is_regular_file(executable, error) ||
        error) {
        throw std::runtime_error(
            "cannot identify relinker binary for deterministic cache");
    }
    hash_file(hash, executable);
    hash_bytes(hash, data);
    for (const MipsExecutableOverlay& overlay : plan.overlays) {
        hash_number(hash, overlay.load_address);
        hash_number(hash, overlay.entry_point);
        hash_number(hash, overlay.raw_relocated ? 1u : 0u);
        hash_bytes(hash, overlay.data);
        hash_number(hash, overlay.entry_points.size());
        for (const std::uint32_t entry : overlay.entry_points) {
            hash_number(hash, entry);
        }
    }
    std::ostringstream key;
    key << std::hex << std::setw(16) << std::setfill('0') << hash;
    return key.str();
}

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

std::uint32_t manifest_boot_disc(const std::filesystem::path& root)
{
    std::ifstream manifest(root / "manifest.json");
    if (!manifest) return 1u;
    std::ostringstream text;
    text << manifest.rdbuf();
    const std::string contents = text.str();
    const std::string key = "\"boot_disc\"";
    const auto position = contents.find(key);
    if (position == std::string::npos) return 1u;
    const auto colon = contents.find(':', position + key.size());
    if (colon == std::string::npos) return 1u;
    const std::uint64_t value =
        std::strtoull(contents.c_str() + colon + 1u, nullptr, 10);
    return value > 0u && value <=
        std::numeric_limits<std::uint32_t>::max()
        ? static_cast<std::uint32_t>(value)
        : 1u;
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
        const RelinkProject project = inspect_relink_project(path);
        for (const RelinkDisc& disc : project.discs) {
            if (disc.number == project.boot_disc) {
                return disc.boot_executable;
            }
        }
        throw std::runtime_error(
            "game manifest boot disc has no executable");
    }
    throw std::runtime_error(
        "input extracted game path does not exist: " + input);
}

RelinkProject inspect_relink_project(const std::filesystem::path& input)
{
    RelinkProject project;
    project.root = std::filesystem::is_directory(input)
        ? input
        : input.parent_path();
    std::vector<std::pair<std::uint32_t, std::filesystem::path>> roots;
    for (const auto& entry :
         std::filesystem::directory_iterator(project.root)) {
        if (!entry.is_directory()) continue;
        const std::string name = entry.path().filename().string();
        if (name.size() < 5u || name.compare(0u, 4u, "disc") != 0) continue;
        char* end = nullptr;
        const unsigned long number =
            std::strtoul(name.c_str() + 4u, &end, 10);
        if (end == name.c_str() + 4u || *end != '\0' ||
            number == 0u ||
            number > std::numeric_limits<std::uint32_t>::max()) {
            continue;
        }
        roots.emplace_back(static_cast<std::uint32_t>(number), entry.path());
    }
    std::sort(roots.begin(), roots.end());
    if (roots.empty()) {
        project.discs.push_back({
            1u,
            project.root,
            find_extracted_boot(project.root),
        });
    } else {
        for (const auto& [number, root] : roots) {
            project.discs.push_back({
                number,
                root,
                find_extracted_boot(root),
            });
        }
    }
    project.boot_disc = manifest_boot_disc(project.root);
    if (project.discs.empty() ||
        std::none_of(
            project.discs.begin(),
            project.discs.end(),
            [&project](const RelinkDisc& disc) {
                return disc.number == project.boot_disc;
            })) {
        throw std::runtime_error(
            "game project boot disc is not present");
    }
    return project;
}

std::string format_project_compatibility_report(
    const std::filesystem::path& input,
    TargetPlatform target)
{
    const RelinkProject project = inspect_relink_project(input);
    std::ostringstream json;
    json << "{\"schemaVersion\":1,"
         << "\"bootDisc\":" << project.boot_disc << ",\"discs\":[";
    bool first = true;
    for (const RelinkDisc& disc : project.discs) {
        if (!first) json << ',';
        first = false;
        json << "{\"number\":" << disc.number
             << ",\"executable\":"
             << json_escape(
                    disc.boot_executable.lexically_relative(project.root)
                        .generic_string())
             << ',';
        try {
            std::ifstream input_file(
                disc.boot_executable, std::ios::binary);
            if (!input_file) {
                throw std::runtime_error("cannot open boot executable");
            }
            const std::vector<unsigned char> data{
                std::istreambuf_iterator<char>(input_file),
                std::istreambuf_iterator<char>()};
            RelinkOptions options;
            options.input = disc.root.string();
            options.target = target;
            const MipsExecutablePlan plan =
                build_mips_executable_plan(options, data);
            json << "\"report\":"
                 << format_diagnostic_report(
                        {target, plan, {}, false}, "json");
        } catch (const std::exception& error) {
            json << "\"error\":" << json_escape(error.what());
        }
        json << '}';
    }
    json << "]}";
    return json.str();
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

    const bool cache_disabled =
        std::getenv("ANYPS1_DISABLE_CACHE") != nullptr;
    std::filesystem::path cache_path;
    if (!cache_disabled) {
        const MipsExecutablePlan plan =
            build_mips_executable_plan(resolved, data);
        cache_path =
            relinker_cache_directory(resolved) / relink_cache_key(
                resolved, data, plan);
        std::error_code cache_error;
        if (std::filesystem::exists(cache_path, cache_error)) {
            std::filesystem::copy_file(
                cache_path,
                resolved.output,
                std::filesystem::copy_options::overwrite_existing,
                cache_error);
            if (cache_error) {
                throw std::runtime_error(
                    "cannot restore cached native executable: " +
                    cache_error.message());
            }
            stage_extraction_package(input_path, resolved.output);
            return true;
        }
        if (cache_error) {
            throw std::runtime_error(
                "cannot inspect native relinker cache: " +
                cache_error.message());
        }
    }
    create_mips_lowerer(*resolved.target)->lower(resolved, data);
    if (!cache_disabled) {
        std::filesystem::create_directories(cache_path.parent_path());
        const std::filesystem::path temporary =
            cache_path.string() + ".tmp." +
            std::to_string(
                std::chrono::steady_clock::now()
                    .time_since_epoch()
                    .count());
        std::error_code cache_error;
        std::filesystem::copy_file(
            resolved.output, temporary, cache_error);
        if (cache_error) {
            throw std::runtime_error(
                "cannot stage native relinker cache entry: " +
                cache_error.message());
        }
        std::filesystem::rename(temporary, cache_path, cache_error);
        if (cache_error) {
            std::filesystem::remove(temporary, cache_error);
            cache_error.clear();
            if (!std::filesystem::exists(cache_path, cache_error) ||
                cache_error) {
                throw std::runtime_error(
                    "cannot publish native relinker cache entry");
            }
        }
    }
    stage_extraction_package(input_path, resolved.output);
    return true;
}

}
