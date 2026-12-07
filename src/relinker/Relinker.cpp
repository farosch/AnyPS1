#include "Relinker.h"
#include "format/PsExe.h"
#include "executable/PeWriter.h"
#include "lowering/MipsLowerer.h"
#include "host/HostStorage.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <chrono>
#include <array>
#include <stdexcept>
#include <string_view>
#include <typeinfo>
#include <vector>

#ifndef ANYPS1_VERSION
#define ANYPS1_VERSION "unknown"
#endif

namespace anyps1 {

const char* relink_diagnostic_stage_name(RelinkDiagnosticStage stage)
{
    switch (stage) {
    case RelinkDiagnosticStage::Options: return "options";
    case RelinkDiagnosticStage::InputDiscovery: return "input-discovery";
    case RelinkDiagnosticStage::InputRead: return "input-read";
    case RelinkDiagnosticStage::Planning: return "planning";
    case RelinkDiagnosticStage::Cache: return "cache";
    case RelinkDiagnosticStage::Lowering: return "lowering";
    case RelinkDiagnosticStage::Packaging: return "packaging";
    }
    return "unknown";
}

RelinkDiagnosticError::RelinkDiagnosticError(
    std::string code,
    RelinkDiagnosticStage stage,
    std::string message,
    Context context)
    : std::runtime_error(std::move(message)),
      code_(std::move(code)),
      stage_(stage),
      context_(std::move(context))
{
}

const std::string& RelinkDiagnosticError::code() const noexcept
{
    return code_;
}

RelinkDiagnosticStage RelinkDiagnosticError::stage() const noexcept
{
    return stage_;
}

const RelinkDiagnosticError::Context&
RelinkDiagnosticError::context() const noexcept
{
    return context_;
}

const std::vector<std::string>&
RelinkDiagnosticError::causes() const noexcept
{
    return causes_;
}

void RelinkDiagnosticError::add_cause(std::string cause)
{
    if (!cause.empty()) causes_.push_back(std::move(cause));
}

void RelinkDiagnosticError::add_context(
    std::string name,
    std::string value)
{
    for (const auto& field : context_) {
        if (field.first == name) return;
    }
    context_.emplace_back(std::move(name), std::move(value));
}

namespace {
std::string relink_error_code(
    RelinkDiagnosticStage stage,
    const std::string& message)
{
    if (message == "input path is empty") return "input-empty";
    if (message == "target platform must be set explicitly") {
        return "target-missing";
    }
    if (message.find("architecture lowering is not implemented") !=
        std::string::npos) {
        return "architecture-unsupported";
    }
    if (message.find("does not exist") != std::string::npos ||
        message.find("no boot PS-X EXE") != std::string::npos) {
        return "input-not-found";
    }
    if (message.find("boot disc") != std::string::npos) {
        return "boot-disc-missing";
    }
    if (message.find("cannot open input") != std::string::npos) {
        return "input-open-failed";
    }
    if (message.find("shorter than its header") != std::string::npos) {
        return "input-header-truncated";
    }
    if (message.find("not a PS-X EXE") != std::string::npos) {
        return "input-magic-invalid";
    }
    if (message.find("declared size exceeds") != std::string::npos) {
        return "input-size-invalid";
    }
    if (message.find("load address") != std::string::npos) {
        return "input-load-address-invalid";
    }
    if (message.find("entry point") != std::string::npos) {
        return "input-entry-point-invalid";
    }
    if (message.find("cache") != std::string::npos) {
        return "cache-operation-failed";
    }
    if (message.find("packaged game") != std::string::npos ||
        message.find("extraction package") != std::string::npos) {
        return "package-stage-failed";
    }
    return std::string("relink-") +
        relink_diagnostic_stage_name(stage) + "-failed";
}

void append_exception_causes(
    RelinkDiagnosticError& diagnostic,
    const std::exception& error)
{
    diagnostic.add_cause(
        std::string(typeid(error).name()) + ": " + error.what());
    try {
        std::rethrow_if_nested(error);
    } catch (const std::exception& nested) {
        append_exception_causes(diagnostic, nested);
    } catch (...) {
        diagnostic.add_cause("non-standard nested exception");
    }
}

std::string target_name(const RelinkOptions& options)
{
    if (!options.target.has_value()) return "unset";
    return *options.target == TargetPlatform::Windows ? "windows" : "linux";
}

std::string architecture_name(TargetArchitecture architecture)
{
    switch (architecture) {
    case TargetArchitecture::X64: return "x64";
    case TargetArchitecture::ELF32: return "elf32";
    case TargetArchitecture::ARM64: return "arm64";
    }
    return "unknown";
}

std::string json_escape(std::string_view value)
{
    std::ostringstream output;
    for (const unsigned char character : value) {
        switch (character) {
        case '"': output << "\\\""; break;
        case '\\': output << "\\\\"; break;
        case '\b': output << "\\b"; break;
        case '\f': output << "\\f"; break;
        case '\n': output << "\\n"; break;
        case '\r': output << "\\r"; break;
        case '\t': output << "\\t"; break;
        default:
            if (character < 0x20u) {
                output << "\\u" << std::hex << std::setw(4)
                       << std::setfill('0')
                       << static_cast<unsigned>(character) << std::dec;
            } else {
                output << static_cast<char>(character);
            }
        }
    }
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

std::filesystem::path runtime_sidecar(
    const RelinkOptions& options)
{
    return std::filesystem::path(options.output).parent_path() /
        (*options.target == TargetPlatform::Windows
            ? "SDL3.dll"
            : "libSDL3.so.0");
}

std::filesystem::path cache_sidecar_path(
    const std::filesystem::path& cache_path,
    TargetPlatform target)
{
    return cache_path.string() +
        (target == TargetPlatform::Windows ? ".SDL3.dll" : ".libSDL3.so.0");
}

std::string relink_cache_key(
    const RelinkOptions& options,
    const std::vector<unsigned char>& data,
    const MipsExecutablePlan& plan)
{
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char byte :
         std::string("anyps1-relink-cache-v2")) {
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
    const std::filesystem::path build_dir = ANYPS1_BUILD_DIR;
    for (const std::string& relative : {
             "src/libanyps1_gte.a",
             "src/libanyps1_host_media.a",
             "src/libanyps1_host.a",
             "src/libanyps1_diagnostics.a",
             "src/libanyps1_platform.a",
             "src/libanyps1_input.a",
             "src/libanyps1_gpu.a",
         }) {
        const std::filesystem::path library = build_dir / relative;
        if (std::filesystem::is_regular_file(library)) {
            hash_file(hash, library);
        }
    }
    for (const std::filesystem::path& sdl_candidate : {
             build_dir / "3rdparty" / "SDL" / "libSDL3.so",
             build_dir / "3rdparty" / "SDL" / "libSDL3.so.0",
             build_dir / "3rdparty" / "SDL" / "libSDL3.so.0.5.0",
         }) {
        if (std::filesystem::is_regular_file(sdl_candidate)) {
            hash_file(hash, sdl_candidate);
            break;
        }
    }
    if (const char* configured =
            std::getenv("ANYPS1_SDL3_DLL")) {
        const std::filesystem::path dll(configured);
        if (std::filesystem::is_regular_file(dll)) hash_file(hash, dll);
    }
    if (const char* configured =
            std::getenv("ANYPS1_SDL3_DIRECTORY")) {
        const std::filesystem::path dll =
            std::filesystem::path(configured) / "SDL3.dll";
        if (std::filesystem::is_regular_file(dll)) hash_file(hash, dll);
    }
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
    hash_number(hash, plan.disc_manifests.size());
    for (const auto& [disc, manifest] : plan.disc_manifests) {
        hash_number(hash, disc);
        hash_bytes(
            hash,
            std::vector<unsigned char>(
                manifest.begin(), manifest.end()));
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
    const std::filesystem::path& root,
    bool required = true)
{
    std::error_code root_error;
    const std::filesystem::path canonical_root =
        std::filesystem::canonical(root, root_error);
    const auto contained_file =
        [&](const std::filesystem::path& candidate)
            -> std::filesystem::path {
        std::error_code error;
        const std::filesystem::path canonical =
            std::filesystem::canonical(candidate, error);
        if (error || canonical.lexically_relative(canonical_root).empty() ||
            *canonical.lexically_relative(canonical_root).begin() == ".." ||
            !std::filesystem::is_regular_file(canonical, error) ||
            error) {
            return {};
        }
        return canonical;
    };
    if (root_error) {
        throw std::runtime_error(
            "cannot canonicalize extracted package root");
    }
    std::vector<std::filesystem::path> system_cnf_files;
    if (std::filesystem::is_regular_file(root / "SYSTEM.CNF")) {
        const std::filesystem::path resolved =
            contained_file(root / "SYSTEM.CNF");
        if (!resolved.empty()) system_cnf_files.push_back(resolved);
    }
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(root)) {
        if (entry.is_regular_file() &&
            entry.path().filename() == "SYSTEM.CNF") {
            const std::filesystem::path resolved =
                contained_file(entry.path());
            if (!resolved.empty()) system_cnf_files.push_back(resolved);
        }
    }
    for (const auto& system_cnf : system_cnf_files) {
        const std::string boot = system_cnf_boot(system_cnf);
        if (boot.empty()) continue;
        std::filesystem::path candidate = system_cnf.parent_path() / boot;
        const std::filesystem::path direct_resolved =
            contained_file(candidate);
        if (!direct_resolved.empty()) return direct_resolved;
        candidate = system_cnf.parent_path() /
            boot.substr(boot.find_last_of("\\/") + 1);
        const std::filesystem::path basename_resolved =
            contained_file(candidate);
        if (!basename_resolved.empty()) return basename_resolved;
    }
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(root)) {
        if (entry.is_regular_file() && is_psx_exe(entry.path())) {
            const std::filesystem::path resolved =
                contained_file(entry.path());
            if (!resolved.empty()) return resolved;
        }
    }
    if (required) {
        throw std::runtime_error("extracted game has no boot PS-X EXE");
    }
    return {};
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
    project.boot_disc = manifest_boot_disc(project.root);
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
                find_extracted_boot(
                    root, number == project.boot_disc),
            });
        }
    }
    if (std::filesystem::is_regular_file(project.root / "manifest.json")) {
        for (const RelinkDisc& disc : project.discs) {
            const std::filesystem::path manifest =
                disc.root / "manifest.json";
            std::string disc_error;
            DiscPackageRuntime package;
            if (!std::filesystem::is_regular_file(manifest) ||
                !package.open_disc(manifest.string(), true, disc_error)) {
                throw RelinkDiagnosticError(
                    "disc-package-invalid",
                    RelinkDiagnosticStage::InputDiscovery,
                    disc_error.empty()
                        ? "extracted disc manifest is missing"
                        : disc_error,
                    {
                        {"disc", std::to_string(disc.number)},
                        {"manifest", manifest.string()},
                    });
            }
        }
    }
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

bool relink_impl(
    RelinkOptions& options,
    RelinkDiagnosticStage& stage)
{
    stage = RelinkDiagnosticStage::Options;
    if (options.input.empty()) throw std::invalid_argument("input path is empty");
    if (!options.target.has_value()) {
        throw std::invalid_argument("target platform must be set explicitly");
    }
    if (options.architecture != TargetArchitecture::X64) {
        throw std::invalid_argument(
            "native architecture lowering is not implemented for this target");
    }
    RelinkOptions resolved = options;
    stage = RelinkDiagnosticStage::InputDiscovery;
    const std::filesystem::path input_path(options.input);
    resolved.input = resolve_relink_input(options.input).string();
    if (resolved.output.empty()) {
        std::filesystem::path output_root = std::filesystem::is_directory(input_path) ? input_path : input_path.parent_path();
        if (output_root.empty()) output_root = ".";
        resolved.output = (output_root / (*options.target == TargetPlatform::Windows ? "game.exe" : "game.elf")).string();
    }
    options.output = resolved.output;
    create_output_parent(resolved.output);

    stage = RelinkDiagnosticStage::InputRead;
    std::ifstream input(resolved.input, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open input PS-X EXE: " + resolved.input);
    const std::vector<unsigned char> data{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (data.size() < PSX_HEADER_SIZE) {
        throw RelinkDiagnosticError(
            "input-header-truncated",
            stage,
            "PS-X EXE is shorter than its header",
            {
                {"inputSize", std::to_string(data.size())},
                {"headerSize", std::to_string(PSX_HEADER_SIZE)},
            });
    }
    if (data.size() < 8 || std::memcmp(data.data(), "PS-X EXE", 8) != 0) {
        throw RelinkDiagnosticError(
            "input-magic-invalid",
            stage,
            "input is not a PS-X EXE",
            {
                {"inputSize", std::to_string(data.size())},
                {"offset", "0"},
            });
    }

    const std::uint32_t load_address = read_psx32(data, 0x18);
    const std::uint32_t file_size = read_psx32(data, 0x1C);
    const std::uint32_t initial_pc = read_psx32(data, 0x10);
    const std::uint64_t load_end =
        static_cast<std::uint64_t>(load_address) + file_size;
    const std::uint64_t code_end = static_cast<std::uint64_t>(PSX_HEADER_SIZE) + file_size;
    if (code_end > data.size()) {
        throw RelinkDiagnosticError(
            "input-size-invalid",
            stage,
            "PS-X EXE declared size exceeds available input",
            {
                {"declaredSize", std::to_string(file_size)},
                {"availableSize", std::to_string(
                    data.size() > PSX_HEADER_SIZE
                        ? data.size() - PSX_HEADER_SIZE
                        : 0u)},
            });
    }
    if (load_address < 0x80000000 || load_address >= 0x80200000) {
        std::ostringstream address;
        address << "0x" << std::hex << std::uppercase
                << std::setw(8) << std::setfill('0') << load_address;
        throw RelinkDiagnosticError(
            "input-load-address-invalid",
            stage,
            "PS-X EXE load address is outside PS1 KSEG0",
            {{"loadAddress", address.str()}});
    }
    if (initial_pc != 0 &&
        (initial_pc < load_address ||
         static_cast<std::uint64_t>(initial_pc) >= load_end)) {
        std::ostringstream address;
        address << "0x" << std::hex << std::uppercase
                << std::setw(8) << std::setfill('0') << initial_pc;
        throw RelinkDiagnosticError(
            "input-entry-point-invalid",
            stage,
            "PS-X EXE entry point is outside the executable image",
            {{"entryPoint", address.str()}});
    }

    const bool cache_disabled =
        std::getenv("ANYPS1_DISABLE_CACHE") != nullptr ||
        (std::getenv("ANYPS1_KEEP_ASSEMBLY") != nullptr &&
         std::getenv("ANYPS1_KEEP_ASSEMBLY")[0] != '\0');
    std::filesystem::path cache_path;
    if (!cache_disabled) {
        stage = RelinkDiagnosticStage::Planning;
        const MipsExecutablePlan plan =
            build_mips_executable_plan(resolved, data);
        stage = RelinkDiagnosticStage::Cache;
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
            const std::filesystem::path cached_sidecar =
                cache_sidecar_path(cache_path, *resolved.target);
            if (std::filesystem::exists(cached_sidecar, cache_error)) {
                std::filesystem::copy_file(
                    cached_sidecar,
                    runtime_sidecar(resolved),
                    std::filesystem::copy_options::overwrite_existing,
                    cache_error);
                if (cache_error) {
                    throw std::runtime_error(
                        "cannot restore cached native runtime: " +
                        cache_error.message());
                }
            } else if (cache_error) {
                throw std::runtime_error(
                    "cannot inspect cached native runtime: " +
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
    stage = RelinkDiagnosticStage::Lowering;
    create_mips_lowerer(*resolved.target)->lower(resolved, data);
    if (!cache_disabled) {
        stage = RelinkDiagnosticStage::Cache;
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
        const std::filesystem::path sidecar = runtime_sidecar(resolved);
        const std::filesystem::path cached_sidecar =
            cache_sidecar_path(cache_path, *resolved.target);
        if (std::filesystem::is_regular_file(sidecar)) {
            cache_error.clear();
            std::filesystem::copy_file(
                sidecar,
                cached_sidecar,
                std::filesystem::copy_options::overwrite_existing,
                cache_error);
            if (cache_error) {
                throw std::runtime_error(
                    "cannot stage cached native runtime: " +
                    cache_error.message());
            }
        }
    }
    stage = RelinkDiagnosticStage::Packaging;
    stage_extraction_package(input_path, resolved.output);
    return true;
}

bool relink(RelinkOptions& options)
{
    RelinkDiagnosticStage stage = RelinkDiagnosticStage::Options;
    try {
        return relink_impl(options, stage);
    } catch (RelinkDiagnosticError& diagnostic) {
        diagnostic.add_context("input", options.input);
        diagnostic.add_context("output", options.output);
        diagnostic.add_context("target", target_name(options));
        throw;
    } catch (const std::exception& error) {
        RelinkDiagnosticError diagnostic(
            relink_error_code(stage, error.what()),
            stage,
            error.what(),
            {
                {"input", options.input},
                {"output", options.output},
                {"target", target_name(options)},
            });
        append_exception_causes(diagnostic, error);
        throw diagnostic;
    } catch (...) {
        throw RelinkDiagnosticError(
            "relink-unknown-exception",
            stage,
            "non-standard exception during relinking",
            {
                {"input", options.input},
                {"output", options.output},
                {"target", target_name(options)},
            });
    }
}

std::string format_relink_diagnostic_json(
    const RelinkDiagnosticError& error,
    const RelinkOptions& options,
    bool include_paths)
{
    std::ostringstream json;
    json << "{\"schemaVersion\":1,\"kind\":\"relink-failure\","
         << "\"tool\":\"anyps1\","
         << "\"toolVersion\":\"" << json_escape(ANYPS1_VERSION) << "\","
         << "\"code\":\"" << json_escape(error.code()) << "\","
         << "\"stage\":\""
         << json_escape(relink_diagnostic_stage_name(error.stage())) << "\","
         << "\"message\":\"" << json_escape(error.what()) << "\","
         << "\"target\":\"" << json_escape(target_name(options)) << "\","
         << "\"configuration\":{\"architecture\":\""
         << json_escape(architecture_name(options.architecture)) << "\","
         << "\"cacheDisabled\":"
         << (std::getenv("ANYPS1_DISABLE_CACHE") == nullptr
                 ? "false" : "true")
         << "},"
         << "\"context\":{";
    bool first = true;
    for (const auto& [name, value] : error.context()) {
        if ((name == "input" || name == "output") && !include_paths) {
            continue;
        }
        if (!first) json << ',';
        first = false;
        json << '"' << json_escape(name) << "\":\""
             << json_escape(value) << "\"";
    }
    json << "},\"causes\":[";
    first = true;
    for (const std::string& cause : error.causes()) {
        if (!first) json << ',';
        first = false;
        json << "\"" << json_escape(cause) << "\"";
    }
    json << "]}";
    return json.str();
}

}
