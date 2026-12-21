#include "MipsLowerer.h"

#include "lowering/linux/MipsLinuxLowerer.h"
#include "lowering/windows/MipsWindowsLowerer.h"
#include "relinker/Relinker.h"
#include "format/PsExe.h"
#include "lowering/MipsLoweringSupport.h"
#include "lowering/PayloadRegion.h"
#include "lowering/UnsupportedInstructions.h"
#include "host/HostServices.h"
#include "host/BiosTableRuntime.h"

#include <algorithm>
#include <memory>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <queue>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace anyps1 {

namespace {

std::uint32_t read_u32(const std::vector<unsigned char>& data,
                       std::size_t offset)
{
    if (offset + 4u > data.size()) return 0u;
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1u]) << 8u) |
           (static_cast<std::uint32_t>(data[offset + 2u]) << 16u) |
           (static_cast<std::uint32_t>(data[offset + 3u]) << 24u);
}

bool is_bios_table_target(std::uint32_t target)
{
    if (target == 0xA0u || target == 0xB0u || target == 0xC0u) {
        return true;
    }
    const std::uint32_t high = target & 0xFF000000u;
    const std::uint32_t low = target & 0x00FFFFFFu;
    return (high == 0xA0000000u || high == 0xB0000000u ||
            high == 0xC0000000u) &&
           (low <= 0xFFu ||
            (low >= BiosTableRuntime::bios_stub_vector_offset &&
             low < BiosTableRuntime::bios_stub_vector_offset + 0x400u &&
             (low & 3u) == 0u));
}

std::uint32_t canonical_mips_code_address(std::uint32_t target)
{
    const std::uint32_t physical = target & 0x1FFFFFFFu;
    if (physical >= 0x100u &&
        physical < 0x00200000u &&
        !is_bios_table_target(target)) {
        return 0x80000000u | physical;
    }
    return target;
}

void write_u32(std::vector<unsigned char>& data,
               std::size_t offset,
               std::uint32_t value)
{
    data[offset] = static_cast<unsigned char>(value);
    data[offset + 1u] = static_cast<unsigned char>(value >> 8u);
    data[offset + 2u] = static_cast<unsigned char>(value >> 16u);
    data[offset + 3u] = static_cast<unsigned char>(value >> 24u);
}

std::string lower_ascii(std::string value)
{
    for (char& character : value) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return value;
}

std::set<std::string> guest_file_names(
    const std::vector<unsigned char>& data,
    std::uint32_t file_size)
{
    std::set<std::string> names;
    const std::string payload(
        reinterpret_cast<const char*>(data.data() + PSX_HEADER_SIZE),
        file_size);
    const std::string lowered_payload = lower_ascii(payload);
    for (const char* prefix : {"sim:", "cdrom:"}) {
        std::size_t position = 0u;
        while ((position = lowered_payload.find(prefix, position)) !=
               std::string::npos) {
            const std::size_t end =
                payload.find('\0', position);
            if (end != std::string::npos) {
                std::string name = payload.substr(position, end - position);
                const std::size_t version = name.find(';');
                if (version != std::string::npos) name.resize(version);
                const std::size_t slash = name.find_last_of("\\/");
                if (slash != std::string::npos) name.erase(0u, slash + 1u);
                if (!name.empty()) names.insert(lower_ascii(name));
            }
            position += 1u;
        }
    }
    std::size_t segment = 0u;
    while (segment < payload.size()) {
        const std::size_t end = payload.find('\0', segment);
        if (end == std::string::npos || end - segment > 128u) {
            segment = end == std::string::npos
                ? payload.size()
                : end + 1u;
            continue;
        }
        std::string name = payload.substr(segment, end - segment);
        const std::size_t version = name.find(';');
        if (version != std::string::npos) name.resize(version);
        const std::size_t slash = name.find_last_of("\\/");
        if (slash != std::string::npos) name.erase(0u, slash + 1u);
        const std::string lowered = lower_ascii(name);
        const bool external_overlay =
            (lowered.size() > 4u &&
             (lowered.compare(lowered.size() - 4u, 4u, ".exe") == 0 ||
              lowered.compare(lowered.size() - 4u, 4u, ".bin") == 0)) ||
            (lowered.size() > 2u &&
             lowered.compare(lowered.size() - 2u, 2u, ".x") == 0);
        if (external_overlay &&
            std::all_of(
                lowered.begin(), lowered.end(),
                [](unsigned char character) {
                    return character >= 0x20u && character <= 0x7eu;
                })) {
            names.insert(lowered);
        }
        segment = end + 1u;
    }
    return names;
}

std::set<std::uint32_t> indirect_ram_pointer_slots(
    const std::vector<unsigned char>& data,
    std::uint32_t file_size)
{
    std::set<std::uint32_t> slots;
    const std::uint32_t words = file_size / 4u;
    for (std::uint32_t index = 0u; index + 1u < words; ++index) {
        const std::uint32_t lui =
            read_u32(data, PSX_HEADER_SIZE + index * 4u);
        const std::uint32_t next =
            read_u32(data, PSX_HEADER_SIZE + (index + 1u) * 4u);
        if ((lui >> 26u) != 0x0fu ||
            (next >> 26u) != 0x23u) {
            continue;
        }
        const std::uint32_t lui_register = (lui >> 16u) & 31u;
        if (lui_register != ((next >> 16u) & 31u) ||
            lui_register != ((next >> 21u) & 31u)) {
            continue;
        }
        const std::uint32_t address =
            (lui & 0xffffu) << 16u |
            static_cast<std::int16_t>(next & 0xffffu);
        bool followed_by_call = false;
        for (std::uint32_t lookahead = 2u;
             lookahead <= 8u && index + lookahead < words;
             ++lookahead) {
            const std::uint32_t instruction =
                read_u32(
                    data,
                    PSX_HEADER_SIZE + (index + lookahead) * 4u);
            if ((instruction >> 26u) != 0u) continue;
            const std::uint32_t special = instruction & 0x3fu;
            if ((special == 0x08u || special == 0x09u) &&
                ((instruction >> 21u) & 31u) == lui_register) {
                followed_by_call = true;
                break;
            }
        }
        if ((address & 0xFF000000u) == 0x80000000u &&
            (address & 3u) == 0u &&
            followed_by_call) {
            slots.insert(address);
        }
    }
    return slots;
}

std::vector<std::uint32_t> discover_post_return_targets(
    const std::vector<unsigned char>& data,
    std::uint32_t load_address,
    std::uint32_t file_size)
{
    std::vector<std::uint32_t> targets;
    const std::uint32_t words = file_size / 4u;
    for (std::uint32_t index = 0u; index + 2u < words; ++index) {
        const std::uint32_t instruction =
            read_u32(data, PSX_HEADER_SIZE + index * 4u);
        if ((instruction >> 26u) != 0u ||
            (instruction & 0x3fu) != 0x08u ||
            ((instruction >> 21u) & 31u) != 31u) {
            continue;
        }
        const std::uint32_t delay =
            read_u32(data, PSX_HEADER_SIZE + (index + 1u) * 4u);
        const std::uint32_t target_address =
            load_address + (index + 2u) * 4u;
        const std::uint32_t target =
            read_u32(data, PSX_HEADER_SIZE + (index + 2u) * 4u);
        if (delay != 0u ||
            !build_mips_instruction_ir(target_address, target).supported ||
            classify_payload_region(
                target_address, target, true) !=
                PayloadRegionKind::Instruction) {
            continue;
        }
        targets.push_back(target_address);
    }
    return targets;
}

std::vector<MipsExecutableOverlay> discover_guest_overlays(
    const RelinkOptions& options,
    const std::vector<unsigned char>& data,
    std::uint32_t file_size,
    std::vector<std::string>& diagnostics)
{
    std::vector<MipsExecutableOverlay> overlays;
    const std::set<std::string> names =
        guest_file_names(data, file_size);
    const std::set<std::uint32_t> bases =
        indirect_ram_pointer_slots(data, file_size);
    if (names.empty() || options.input.empty()) {
        return overlays;
    }
    std::filesystem::path root(options.input);
    if (!std::filesystem::is_directory(root)) root = root.parent_path();
    std::error_code error;
    std::filesystem::recursive_directory_iterator iterator(root, error);
    const std::filesystem::recursive_directory_iterator end;
    if (error) {
        diagnostics.push_back(
            "overlay_discovery_failed=" + root.string() + ": " +
            error.message());
        return overlays;
    }
    for (; iterator != end; iterator.increment(error)) {
        if (error) {
            diagnostics.push_back(
                "overlay_discovery_iteration_failed=" +
                root.string() + ": " + error.message());
            error.clear();
            continue;
        }
        const auto& entry = *iterator;
        std::error_code file_error;
        const bool regular_file = entry.is_regular_file(file_error);
        if (file_error) {
            diagnostics.push_back(
                "overlay_candidate_stat_failed=" +
                entry.path().string() + ": " + file_error.message());
            continue;
        }
        if (!regular_file) continue;
        const std::string filename =
            lower_ascii(entry.path().filename().string());
        if (names.find(filename) == names.end()) {
            continue;
        }
        const std::uintmax_t size = entry.file_size(file_error);
        if (file_error) {
            diagnostics.push_back(
                "overlay_size_failed=" + entry.path().string() + ": " +
                file_error.message());
            continue;
        }
        if (size < 16u || size % 4u != 0u ||
            size > 0x00200000u + PSX_HEADER_SIZE) {
            diagnostics.push_back(
                "overlay_rejected=" + entry.path().string() +
                " reason=invalid-size");
            continue;
        }
        std::ifstream stream(entry.path(), std::ios::binary);
        if (!stream) {
            diagnostics.push_back(
                "overlay_open_failed=" + entry.path().string());
            continue;
        }
        std::vector<unsigned char> overlay_data(
            static_cast<std::size_t>(size));
        stream.read(
            reinterpret_cast<char*>(overlay_data.data()),
            static_cast<std::streamsize>(overlay_data.size()));
        if (stream.gcount() !=
            static_cast<std::streamsize>(overlay_data.size())) {
            diagnostics.push_back(
                "overlay_read_failed=" + entry.path().string());
            continue;
        }
        const std::uint32_t entry_point = read_u32(overlay_data, 0u);
        const bool psx_executable =
            overlay_data.size() >= PSX_HEADER_SIZE &&
            std::memcmp(
                overlay_data.data(), "PS-X EXE", 8u) == 0;
        if (psx_executable) {
            const std::uint32_t psx_entry =
                read_u32(overlay_data, 0x10u);
            const std::uint32_t psx_gp =
                read_u32(overlay_data, 0x14u);
            const std::uint32_t psx_load =
                read_u32(overlay_data, 0x18u);
            const std::uint32_t payload_size =
                read_u32(overlay_data, 0x1Cu);
            const std::uint32_t psx_sp =
                read_u32(overlay_data, 0x30u) +
                read_u32(overlay_data, 0x34u);
            const std::uint64_t physical_load =
                psx_load & 0x1FFFFFFFu;
            if (payload_size == 0u ||
                payload_size % 4u != 0u ||
                payload_size >
                    overlay_data.size() - PSX_HEADER_SIZE ||
                physical_load + payload_size > 0x00200000u ||
                psx_entry < psx_load ||
                psx_entry >= psx_load + payload_size ||
                (psx_entry & 3u) != 0u) {
                diagnostics.push_back(
                    "overlay_rejected=" + entry.path().string() +
                    " reason=invalid-psx-executable");
                continue;
            }
            std::vector<unsigned char> payload(
                overlay_data.begin() + PSX_HEADER_SIZE,
                overlay_data.begin() + PSX_HEADER_SIZE +
                    payload_size);
            overlays.push_back(
                {psx_load, psx_entry, psx_gp, psx_sp,
                 {psx_entry}, false, std::move(payload),
                 entry.path().string(), {}});
            continue;
        }
        std::uint32_t selected_base = 0u;
        for (std::uint32_t base : bases) {
            const std::uint32_t physical_base = base & 0x1FFFFFFFu;
            if (entry_point < base ||
                entry_point >= base + overlay_data.size() ||
                (entry_point & 3u) != 0u ||
                physical_base + overlay_data.size() > 0x00200000u) {
                continue;
            }
            if (base > selected_base) selected_base = base;
        }
        if (selected_base != 0u) {
            overlays.push_back(
                {selected_base, entry_point, 0u, 0u,
                 {entry_point}, false, std::move(overlay_data),
                 entry.path().string(), {}});
        } else {
            diagnostics.push_back(
                "overlay_ignored=" + entry.path().string() +
                " reason=no-matching-indirect-entry");
        }
    }
    return overlays;
}

std::vector<MipsExecutableOverlay> discover_relocated_guest_overlays(
    const RelinkOptions& options,
    const std::vector<unsigned char>& data,
    std::uint32_t file_size,
    std::vector<std::string>& diagnostics)
{
    std::vector<MipsExecutableOverlay> overlays;
    const std::set<std::string> names =
        guest_file_names(data, file_size);
    if (options.input.empty()) {
        return overlays;
    }
    std::filesystem::path root(options.input);
    if (!std::filesystem::is_directory(root)) root = root.parent_path();
    for (std::filesystem::recursive_directory_iterator iterator(
             root, std::filesystem::directory_options::none),
         end;
         iterator != end;
         ++iterator) {
        const auto& entry = *iterator;
        std::error_code error;
        if (!entry.is_regular_file(error) || error) continue;
        const std::string filename =
            lower_ascii(entry.path().filename().string());
        const bool referenced =
            names.find(filename) != names.end();
        const std::string extension =
            entry.path().extension().string();
        const std::string lowered_extension =
            lower_ascii(extension);
        if (!referenced &&
            (entry.path().parent_path().filename() == "media" ||
             lowered_extension == ".str")) {
            continue;
        }
        const std::uintmax_t file_length = entry.file_size(error);
        if (error || file_length <= 0x00200000u ||
            file_length > 0x40000000u) {
            continue;
        }
        std::ifstream stream(entry.path(), std::ios::binary);
        if (!stream) continue;
        std::vector<unsigned char> container(
            static_cast<std::size_t>(file_length));
        stream.read(
            reinterpret_cast<char*>(container.data()),
            static_cast<std::streamsize>(container.size()));
        if (stream.gcount() !=
            static_cast<std::streamsize>(container.size())) {
            continue;
        }
        for (std::uint64_t header_offset = 0u;
             header_offset + 512u <= file_length;
             header_offset += 2048u) {
            const std::size_t header_index =
                static_cast<std::size_t>(header_offset);
            const std::uint32_t count =
                read_u32(container, header_index);
            if (count < 4u || count > 256u) continue;
            bool has_label = false;
            std::size_t label = 4u;
            for (; label < 28u; ++label) {
                const unsigned char value =
                    container[header_index + label];
                if (value == 0u) break;
                if (value < 0x20u || value > 0x7Eu) break;
                has_label = true;
            }
            if (!has_label || label == 4u || label == 28u) continue;
            std::vector<std::uint32_t> entry_points;
            for (std::uint32_t index = 0u;
                 index < count &&
                     header_offset + 28u + (index + 1u) * 4u <= file_length;
                 ++index) {
                const std::uint32_t address =
                    read_u32(
                        container,
                        header_index + 28u + index * 4u);
                if ((address & 3u) != 0u ||
                    address < 0x80010000u ||
                    address >= 0x80200000u) {
                    break;
                }
                if (std::find(
                        entry_points.begin(), entry_points.end(), address) ==
                    entry_points.end()) {
                    entry_points.push_back(address);
                }
            }
            if (entry_points.size() < 4u) continue;
            const std::uint32_t first_entry = entry_points.front();
            std::uint32_t load_address = entry_points.front();
            for (std::uint32_t address : entry_points) {
                if (address < load_address) load_address = address;
            }
            load_address &= 0xFFFF0000u;
            std::uint32_t highest_entry = load_address;
            for (std::uint32_t address : entry_points) {
                if (address > highest_entry) highest_entry = address;
            }
            const std::uint32_t overlay_size =
                (highest_entry - load_address + 0x1FFFu) & ~0xFFFu;
            if (overlay_size == 0u ||
                overlay_size > 0x00200000u) {
                continue;
            }
            constexpr std::uint64_t search_size = 0x20000u;
            const std::uint64_t search_begin =
                header_offset + 28u +
                static_cast<std::uint64_t>(count) * 4u;
            const std::uint64_t search_end =
                std::min<std::uint64_t>(
                    file_length, search_begin + search_size);
            std::uint64_t best_offset = 0u;
            std::size_t best_score = 0u;
            for (std::uint64_t relative = 0u;
                 search_begin + relative + 16u <= search_end;
                 relative += 4u) {
                const std::uint64_t candidate =
                    search_begin + relative;
                const std::int64_t map = static_cast<std::int64_t>(
                    first_entry) - static_cast<std::int64_t>(candidate);
                std::size_t score = 0u;
                std::size_t boundaries = 0u;
                for (std::uint32_t address : entry_points) {
                    const std::int64_t offset =
                        static_cast<std::int64_t>(address) - map;
                    if (offset < static_cast<std::int64_t>(search_begin) ||
                        offset + 16 >
                            static_cast<std::int64_t>(search_end)) {
                        continue;
                    }
                    const std::size_t local =
                        static_cast<std::size_t>(offset);
                    bool valid = true;
                    for (std::size_t word = 0u; word < 4u; ++word) {
                        const std::uint32_t raw_word =
                            read_u32(container, local + word * 4u);
                        if (word == 0u && raw_word == 0u) {
                            valid = false;
                            break;
                        }
                        const MipsInstructionIr instruction =
                            build_mips_instruction_ir(
                                address + static_cast<std::uint32_t>(
                                    word * 4u),
                                raw_word);
                        if (!instruction.supported) {
                            valid = false;
                            break;
                        }
                    }
                    if (valid) {
                        ++score;
                        if (local >= 8u) {
                            const std::uint32_t previous =
                                read_u32(container, static_cast<std::size_t>(
                                    offset - 8));
                            const std::uint32_t delay =
                                read_u32(container, static_cast<std::size_t>(
                                    offset - 4));
                            if ((previous >> 26u) == 0u &&
                                (previous & 63u) == 8u &&
                                delay == 0u) {
                                ++boundaries;
                            }
                        }
                    }
                }
                const std::size_t weighted_score =
                    score * 1024u + boundaries;
                if (weighted_score > best_score) {
                    best_score = weighted_score;
                    best_offset = candidate;
                }
            }
            if (best_score / 1024u <
                entry_points.size() * 3u / 4u) {
                continue;
            }
            const std::int64_t mapping = static_cast<std::int64_t>(
                first_entry) - static_cast<std::int64_t>(best_offset);
            const std::int64_t file_start =
                static_cast<std::int64_t>(load_address) - mapping;
            if (file_start < 0 ||
                static_cast<std::uint64_t>(file_start) + overlay_size >
                    file_length) {
                continue;
            }
            std::vector<unsigned char> overlay_data(overlay_size, 0u);
            std::copy_n(
                container.begin() + static_cast<std::size_t>(file_start),
                overlay_data.size(),
                overlay_data.begin());
            overlays.push_back(
                {load_address, entry_points.front(), 0u, 0u,
                 entry_points, true, std::move(overlay_data),
                 entry.path().string(), {}});
            diagnostics.push_back(
                "raw_overlay_discovered=" + entry.path().string() +
                " load=0x" + std::to_string(load_address));
        }
    }
    return overlays;
}

}

std::unique_ptr<MipsLowerer> create_mips_lowerer(TargetPlatform target)
{
    if (target == TargetPlatform::Linux) {
        return std::make_unique<MipsLinuxLowerer>();
    }
    if (target == TargetPlatform::Windows) {
        return std::make_unique<MipsWindowsLowerer>();
    }
    throw std::invalid_argument("unsupported native MIPS target platform");
}

static MipsExecutablePlan build_mips_executable_plan_impl(
    const RelinkOptions& options,
    const std::vector<unsigned char>& data,
    bool discover_overlays)
{
    MipsExecutablePlan plan;
    const std::filesystem::path executable_path(options.input);
    const std::filesystem::path executable_root =
        std::filesystem::is_directory(executable_path)
            ? executable_path
            : executable_path.parent_path();
    const auto load_disc_manifest =
        [&](std::uint32_t number, const std::filesystem::path& path) {
            std::ifstream input(path);
            if (!input) return;
            std::ostringstream output;
            output << input.rdbuf();
            const std::string text = output.str();
            if (text.find("\"AnyPS1 extracted disc\"") !=
                std::string::npos) {
                plan.disc_manifests.emplace(number, text);
            }
        };
    std::filesystem::path package_root = executable_root;
    std::filesystem::path direct_manifest;
    for (std::filesystem::path candidate = executable_root;
         !candidate.empty();
         candidate = candidate.parent_path()) {
        const std::filesystem::path candidate_manifest =
            candidate / "manifest.json";
        if (std::filesystem::is_regular_file(candidate_manifest)) {
            direct_manifest = candidate_manifest;
            package_root =
                candidate.filename().string().rfind("disc", 0u) == 0u
                    ? candidate.parent_path()
                    : candidate;
            break;
        }
        if (candidate.has_parent_path() &&
            candidate.parent_path() == candidate) {
            break;
        }
    }
    if (!direct_manifest.empty()) {
        load_disc_manifest(1u, direct_manifest);
    }
    if (std::filesystem::is_directory(package_root / "game.anyps1")) {
        package_root /= "game.anyps1";
    }
    std::error_code package_error;
    const std::filesystem::directory_iterator package_end;
    std::filesystem::directory_iterator package_iterator(
        package_root, package_error);
    for (; !package_error && package_iterator != package_end;
         package_iterator.increment(package_error)) {
        const auto& entry = *package_iterator;
        if (!entry.is_directory(package_error)) {
            if (package_error) break;
            continue;
        }
        const std::string name = entry.path().filename().string();
        if (name.size() < 5u || name.rfind("disc", 0u) != 0u) continue;
        char* end = nullptr;
        const unsigned long number =
            std::strtoul(name.c_str() + 4u, &end, 10);
        if (end == name.c_str() + 4u || *end != '\0' || number == 0u) {
            continue;
        }
        load_disc_manifest(
            static_cast<std::uint32_t>(number),
            entry.path() / "manifest.json");
    }
    plan.file_size = read_psx32(data, 0x1C);
    plan.load_address = read_psx32(data, 0x18);
    plan.initial_pc = read_psx32(data, 0x10);
    plan.initial_gp = read_psx32(data, 0x14);
    const std::uint32_t initial_sp_base = read_psx32(data, 0x30);
    const std::uint32_t initial_sp_offset = read_psx32(data, 0x34);
    plan.initial_sp =
        initial_sp_base == 0 && initial_sp_offset == 0
            ? 0x801FF000u
            : initial_sp_base + initial_sp_offset;
    if (plan.file_size == 0 || plan.file_size % 4 != 0) {
        throw std::runtime_error(
            "unsupported native lowering: executable size is not a MIPS word sequence");
    }
    const std::uint64_t payload_end =
        static_cast<std::uint64_t>(plan.load_address) +
        plan.file_size;
    if (plan.initial_pc < plan.load_address ||
        static_cast<std::uint64_t>(plan.initial_pc) >= payload_end) {
        throw std::runtime_error(
            "unsupported native lowering: entry point outside executable payload");
    }
    plan.payload_ram_offset = plan.load_address & 0x1FFFFFu;
    if (plan.payload_ram_offset > 0x200000u ||
        plan.file_size > 0x200000u - plan.payload_ram_offset) {
        throw std::runtime_error(
            "unsupported native lowering: executable payload exceeds PS1 RAM");
    }

    std::set<std::uint32_t> processed;
    std::queue<std::uint32_t> work;
    plan.leaders.insert(plan.initial_pc);
    work.push(plan.initial_pc);
    for (std::uint32_t target : discover_payload_pointer_targets(
             data, plan.load_address, plan.file_size)) {
        plan.leaders.insert(target);
        if (target >= plan.load_address &&
            target < plan.load_address + plan.file_size &&
            (target & 3u) == 0u) {
            plan.emittable_leaders.insert(target);
        }
        work.push(target);
    }
    while (!work.empty()) {
        const std::uint32_t address = work.front();
        work.pop();
        if (!processed.insert(address).second) continue;
        if (address < plan.load_address ||
            address >= plan.load_address + plan.file_size ||
            (address & 3u) != 0) {
            continue;
        }
        const std::uint32_t offset = address - plan.load_address;
        if (offset + 4 > plan.file_size) continue;
        const std::uint32_t instruction =
            read_psx32(data, PSX_HEADER_SIZE + offset);
        const MipsInstructionIr ir =
            build_mips_instruction_ir(address, instruction);
        if (classify_payload_region(address, instruction, true) ==
            PayloadRegionKind::Unknown) {
            continue;
        }
        if (ir.kind == MipsInstructionKind::Load ||
            ir.kind == MipsInstructionKind::Store ||
            ir.kind == MipsInstructionKind::CoprocessorLoad ||
            ir.kind == MipsInstructionKind::CoprocessorStore) {
            plan.native_host_loop_required = true;
        }
        const bool branch = ir.kind == MipsInstructionKind::Branch;
        const bool jump = ir.kind == MipsInstructionKind::Jump;
        const bool jr = ir.kind == MipsInstructionKind::Jr;
        const bool jalr = ir.kind == MipsInstructionKind::Jalr;
        const bool stop = ir.kind == MipsInstructionKind::System;

        if (branch) {
            const std::uint32_t target = ir.target;
            plan.leaders.insert(target);
            if (target >= plan.load_address &&
                target < plan.load_address + plan.file_size &&
                (target & 3u) == 0u) {
                plan.emittable_leaders.insert(target);
            }
            plan.leaders.insert(address + 8u);
            work.push(target);
            work.push(address + 8u);
        } else if (jump) {
            const std::uint32_t target = ir.target;
            if (ir.opcode == 0x03u) {
                ++plan.call_edges;
                if (target < plan.load_address ||
                    target >= plan.load_address + plan.file_size) {
                    ++plan.unresolved_indirect_transfers;
                }
            }
            if (is_bios_table_target(target)) {
                plan.leaders.insert(address + 8u);
                work.push(address + 8u);
            } else {
                plan.leaders.insert(target);
                if (target >= plan.load_address &&
                    target < plan.load_address + plan.file_size &&
                    (target & 3u) == 0u) {
                    plan.emittable_leaders.insert(target);
                }
                work.push(target);
                if (target >= plan.load_address &&
                    target < plan.load_address + plan.file_size &&
                    (target & 3u) == 0u) {
                    const std::uint32_t target_offset = target - plan.load_address;
                    if (target_offset + 4u <= plan.file_size) {
                        const std::uint32_t target_instruction =
                            read_psx32(data, PSX_HEADER_SIZE + target_offset);
                        if (build_mips_instruction_ir(
                                target, target_instruction).supported) {
                            plan.emittable_leaders.insert(target);
                        }
                    }
                }
            }
            if (ir.opcode == 0x03u) {
                plan.leaders.insert(address + 8u);
                work.push(address + 8u);
            }
        } else if (!jr && !jalr && !stop &&
                   plan.delay_slots.find(address) ==
                       plan.delay_slots.end()) {
            plan.leaders.insert(address + 4u);
            work.push(address + 4u);
        }

        if (jr || jalr) {
            if (jalr) {
                ++plan.call_edges;
                plan.leaders.insert(address + 8u);
                work.push(address + 8u);
            }
            const std::uint32_t raw_resolved_target =
                resolve_static_indirect_target(
                    data, plan.load_address, plan.file_size, address, ir.rs);
            const std::uint32_t resolved_target =
                canonical_mips_code_address(raw_resolved_target);
            if (resolved_target >= plan.load_address &&
                resolved_target < plan.load_address + plan.file_size &&
                (resolved_target & 3u) == 0u) {
                plan.leaders.insert(resolved_target);
                plan.emittable_leaders.insert(resolved_target);
                work.push(resolved_target);
            } else {
                if (is_bios_table_target(resolved_target)) {
                    plan.leaders.insert(address + 8u);
                    work.push(address + 8u);
                }
                const std::uint32_t return_target =
                    resolve_static_indirect_target(
                        data, plan.load_address, plan.file_size,
                        address, 31u);
                if (return_target >= plan.load_address &&
                    return_target < plan.load_address + plan.file_size &&
                    (return_target & 3u) == 0u) {
                    plan.leaders.insert(return_target);
                    work.push(return_target);
                } else {
                    const std::vector<std::uint32_t> table_targets =
                        discover_indirect_table_targets(
                            data, plan.load_address, plan.file_size,
                            address, ir.rs);
                    if (table_targets.empty()) {
                        ++plan.unresolved_indirect_transfers;
                    } else {
                        for (std::uint32_t target : table_targets) {
                            plan.leaders.insert(target);
                            if (target >= plan.load_address &&
                                target < plan.load_address + plan.file_size &&
                                (target & 3u) == 0u) {
                                plan.emittable_leaders.insert(target);
                            }
                            work.push(target);
                        }
                    }
                }
            }
        }
        if (branch || jump || jr || jalr) {
            const std::uint32_t delay_address = address + 4u;
            if (delay_address >= plan.load_address &&
                delay_address < plan.load_address + plan.file_size) {
                plan.delay_slots.insert(delay_address);
                plan.leaders.insert(delay_address);
                work.push(delay_address);
            }
        }
    }

    std::set<std::uint32_t> boundary_addresses;
    for (std::uint32_t address : plan.leaders) {
        const auto next_leader = plan.leaders.upper_bound(address);
        if (next_leader != plan.leaders.end()) {
            const std::uint32_t block_end = *next_leader;
            if (block_end >= plan.load_address &&
                block_end < plan.load_address + plan.file_size &&
                (block_end & 3u) == 0u) {
                boundary_addresses.insert(block_end);
            }
        }
    }
    for (std::uint32_t address : boundary_addresses) {
        const std::uint32_t offset = address - plan.load_address;
        if (offset + 4u > plan.file_size) continue;
        const std::uint32_t instruction =
            read_psx32(data, PSX_HEADER_SIZE + offset);
        if (build_mips_instruction_ir(address, instruction).supported) {
            plan.leaders.insert(address);
            plan.emittable_leaders.insert(address);
        }
    }

    for (std::uint32_t address : plan.leaders) {
        if (address < plan.load_address ||
            address >= plan.load_address + plan.file_size) continue;
        const std::uint32_t offset = address - plan.load_address;
        if (offset + 4u > plan.file_size) continue;
        const std::uint32_t instruction =
            read_psx32(data, PSX_HEADER_SIZE + offset);
        const MipsInstructionIr ir =
            build_mips_instruction_ir(address, instruction);
        const PayloadRegionKind region =
            classify_payload_region(address, instruction, true);
        if (region == PayloadRegionKind::EmbeddedData) {
            ++plan.embedded_data_count;
            continue;
        }
        if (region == PayloadRegionKind::Instruction ||
            ir.supported ||
            ir.kind == MipsInstructionKind::Cop0 ||
            ir.kind == MipsInstructionKind::Cop1 ||
            ir.kind == MipsInstructionKind::Cop2 ||
            ir.kind == MipsInstructionKind::Cop3 ||
            ir.kind == MipsInstructionKind::CoprocessorLoad ||
            ir.kind == MipsInstructionKind::CoprocessorStore ||
            ir.kind == MipsInstructionKind::Unsupported) {
            plan.emittable_leaders.insert(address);
        }
        if (region == PayloadRegionKind::Unknown) {
            ++plan.unknown_region_count;
            continue;
        }
        ++plan.reachable_count;
        if (ir.supported) {
            ++plan.supported_count;
        } else {
            ++plan.unsupported_count;
            const UnsupportedInstruction unsupported =
                classify_unsupported_instruction(instruction);
            plan.unsupported_family_names.insert(unsupported.name);
            if (plan.first_unsupported_address == 0u) {
                plan.first_unsupported_address = address;
                plan.first_unsupported_word = instruction;
                plan.first_unsupported_name = unsupported.name;
            }
        }
    }
    for (std::uint32_t target : discover_post_return_targets(
             data, plan.load_address, plan.file_size)) {
        plan.leaders.insert(target);
        plan.emittable_leaders.insert(target);
    }

    std::queue<std::uint32_t> emittable_work;
    std::set<std::uint32_t> emittable_processed;
    for (std::uint32_t address : plan.emittable_leaders) {
        emittable_work.push(address);
    }
    const auto enqueue_emittable = [&](std::uint32_t address) {
        if (!plan.emittable_leaders.insert(address).second) return;
        plan.leaders.insert(address);
        emittable_work.push(address);
    };
    while (!emittable_work.empty()) {
            const std::uint32_t address = emittable_work.front();
            emittable_work.pop();
            if (!emittable_processed.insert(address).second) continue;
            std::uint32_t current_instruction = 0u;
            if (address >= plan.load_address &&
                address + 4u <= plan.load_address + plan.file_size) {
                current_instruction = read_psx32(
                    data,
                    PSX_HEADER_SIZE + address - plan.load_address);
                const MipsInstructionIr current_ir =
                    build_mips_instruction_ir(
                        address, current_instruction);
                if (current_ir.kind == MipsInstructionKind::Branch) {
                    for (const std::uint32_t target :
                         {current_ir.target, address + 4u, address + 8u}) {
                        if (target < plan.load_address ||
                            target >= plan.load_address + plan.file_size) {
                            continue;
                        }
                        const std::uint32_t target_instruction =
                            read_psx32(
                                data,
                                PSX_HEADER_SIZE +
                                target - plan.load_address);
                        if (classify_payload_region(
                                target, target_instruction, true) ==
                                PayloadRegionKind::Instruction &&
                            build_mips_instruction_ir(
                                target, target_instruction).supported) {
                            enqueue_emittable(target);
                        }
                    }
                }
                const bool is_call =
                    (current_ir.kind == MipsInstructionKind::Jump &&
                     current_ir.opcode == 0x03u) ||
                    current_ir.kind == MipsInstructionKind::Jalr;
                const std::uint32_t continuation = address + 8u;
                if (is_call &&
                    continuation >= plan.load_address &&
                    continuation < plan.load_address + plan.file_size) {
                    const std::uint32_t continuation_instruction =
                        read_psx32(
                            data,
                            PSX_HEADER_SIZE +
                            continuation - plan.load_address);
                    const PayloadRegionKind continuation_region =
                        classify_payload_region(
                            continuation,
                            continuation_instruction,
                            true);
                    if (continuation_region ==
                            PayloadRegionKind::Instruction &&
                        build_mips_instruction_ir(
                            continuation, continuation_instruction).supported) {
                        enqueue_emittable(continuation);
                    }
                }
            }
            if (plan.delay_slots.find(address) !=
                plan.delay_slots.end()) {
                continue;
            }
            const std::uint32_t next = address + 4u;
            if (next >= plan.load_address + plan.file_size) continue;
            const std::uint32_t offset = next - plan.load_address;
            if (offset + 4u > plan.file_size) continue;
            const std::uint32_t instruction =
                read_psx32(data, PSX_HEADER_SIZE + offset);
            const MipsInstructionIr ir =
                build_mips_instruction_ir(next, instruction);
            const PayloadRegionKind region =
                classify_payload_region(next, instruction, true);
            if (ir.supported &&
                region == PayloadRegionKind::Instruction &&
                ((ir.kind == MipsInstructionKind::Jump &&
                  ir.opcode == 0x03u) ||
                 ir.kind == MipsInstructionKind::Jalr)) {
                const std::uint32_t continuation = next + 8u;
                if (continuation >= plan.load_address &&
                    continuation < plan.load_address + plan.file_size) {
                    const std::uint32_t continuation_instruction =
                        read_psx32(
                            data,
                            PSX_HEADER_SIZE +
                            continuation - plan.load_address);
                    if (classify_payload_region(
                            continuation,
                            continuation_instruction,
                            true) ==
                            PayloadRegionKind::Instruction &&
                        build_mips_instruction_ir(
                            continuation,
                            continuation_instruction).supported) {
                        enqueue_emittable(continuation);
                    }
                }
            }
            if (!ir.supported ||
                region == PayloadRegionKind::EmbeddedData) {
                continue;
            }
            enqueue_emittable(next);
            if (ir.kind == MipsInstructionKind::Branch ||
                ir.kind == MipsInstructionKind::Jump ||
                ir.kind == MipsInstructionKind::Jr ||
                ir.kind == MipsInstructionKind::Jalr ||
                ir.kind == MipsInstructionKind::System) {
                continue;
            }
    }
    for (const auto& slot :
         discover_payload_pointer_slots(
             data, plan.load_address, plan.file_size)) {
        plan.ram_pointer_initializers[slot.first] = slot.second;
    }
    for (std::uint32_t address : plan.leaders) {
        if (address < plan.load_address ||
            address >= plan.load_address + plan.file_size ||
            (address & 3u) != 0u) {
            continue;
        }
        const std::uint32_t offset = address - plan.load_address;
        if (offset + 4u > plan.file_size) continue;
        const std::uint32_t instruction =
            read_psx32(data, PSX_HEADER_SIZE + offset);
        const PayloadRegionKind region =
            classify_payload_region(address, instruction, true);
        if (region == PayloadRegionKind::Instruction &&
            build_mips_instruction_ir(address, instruction).supported) {
            plan.emittable_leaders.insert(address);
        }
    }
    if (discover_overlays) {
        auto discovered = discover_guest_overlays(
            options, data, plan.file_size, plan.diagnostics);
        auto relocated = discover_relocated_guest_overlays(
            options, data, plan.file_size, plan.diagnostics);
        discovered.insert(
            discovered.end(),
            std::make_move_iterator(relocated.begin()),
            std::make_move_iterator(relocated.end()));
        for (MipsExecutableOverlay overlay : discovered) {
            if (overlay.raw_relocated) {
                constexpr std::uint32_t window_words = 16u;
                const std::uint32_t word_count =
                    static_cast<std::uint32_t>(
                        overlay.data.size() / 4u);
                for (std::uint32_t word = 0u;
                     word + window_words <= word_count;
                     ++word) {
                    std::uint32_t supported = 0u;
                    for (std::uint32_t index = 0u;
                         index < window_words;
                         ++index) {
                        const std::uint32_t offset =
                            (word + index) * 4u;
                        const MipsInstructionIr instruction =
                            build_mips_instruction_ir(
                                overlay.load_address + offset,
                                read_u32(overlay.data, offset));
                        if (instruction.supported) ++supported;
                    }
                    if (supported < 14u) continue;
                    const std::uint32_t offset = word * 4u;
                    const std::uint32_t address =
                        overlay.load_address + offset;
                    const MipsInstructionIr instruction =
                        build_mips_instruction_ir(
                            address, read_u32(overlay.data, offset));
                    if (!instruction.supported) continue;
                    overlay.cfg.leaders.insert(address);
                    overlay.cfg.emittable_leaders.insert(address);
                    plan.leaders.insert(address);
                    plan.emittable_leaders.insert(address);
                }
                overlay.cfg.reachable_count =
                    static_cast<std::uint32_t>(
                        overlay.cfg.emittable_leaders.size());
                overlay.cfg.supported_count =
                    overlay.cfg.reachable_count;
                plan.overlays.push_back(std::move(overlay));
                plan.native_host_loop_required = true;
                continue;
            }
            std::vector<unsigned char> synthetic(
                PSX_HEADER_SIZE + overlay.data.size(), 0u);
            synthetic[0] = 'P';
            synthetic[1] = 'S';
            synthetic[2] = '-';
            synthetic[3] = 'X';
            synthetic[4] = ' ';
            synthetic[5] = 'E';
            synthetic[6] = 'X';
            synthetic[7] = 'E';
            write_u32(synthetic, 0x10u, overlay.entry_point);
            write_u32(synthetic, 0x14u, overlay.initial_gp);
            write_u32(synthetic, 0x18u, overlay.load_address);
            write_u32(
                synthetic,
                0x1Cu,
                static_cast<std::uint32_t>(overlay.data.size()));
            write_u32(synthetic, 0x30u, overlay.initial_sp);
            std::copy(
                overlay.data.begin(),
                overlay.data.end(),
                synthetic.begin() + PSX_HEADER_SIZE);
            const MipsExecutablePlan overlay_plan =
                build_mips_executable_plan_impl(
                    options, synthetic, false);
            overlay.cfg.unsupported_count =
                overlay_plan.unsupported_count;
            overlay.cfg.reachable_count =
                overlay_plan.reachable_count;
            overlay.cfg.supported_count =
                overlay_plan.supported_count;
            overlay.cfg.embedded_data_count =
                overlay_plan.embedded_data_count;
            overlay.cfg.unknown_region_count =
                overlay_plan.unknown_region_count;
            overlay.cfg.call_edges = overlay_plan.call_edges;
            overlay.cfg.unresolved_indirect_transfers =
                overlay_plan.unresolved_indirect_transfers;
            overlay.cfg.leaders = overlay_plan.leaders;
            overlay.cfg.delay_slots = overlay_plan.delay_slots;
            overlay.cfg.emittable_leaders =
                overlay_plan.emittable_leaders;
            plan.overlays.push_back(std::move(overlay));
            plan.diagnostics.insert(
                plan.diagnostics.end(),
                overlay_plan.diagnostics.begin(),
                overlay_plan.diagnostics.end());
            plan.leaders.insert(
                overlay_plan.leaders.begin(),
                overlay_plan.leaders.end());
            plan.emittable_leaders.insert(
                overlay_plan.emittable_leaders.begin(),
                overlay_plan.emittable_leaders.end());
            plan.delay_slots.insert(
                overlay_plan.delay_slots.begin(),
                overlay_plan.delay_slots.end());
            plan.unsupported_family_names.insert(
                overlay_plan.unsupported_family_names.begin(),
                overlay_plan.unsupported_family_names.end());
            plan.reachable_count += overlay_plan.reachable_count;
            plan.supported_count += overlay_plan.supported_count;
            plan.unsupported_count += overlay_plan.unsupported_count;
            plan.embedded_data_count +=
                overlay_plan.embedded_data_count;
            plan.unknown_region_count +=
                overlay_plan.unknown_region_count;
            plan.call_edges += overlay_plan.call_edges;
            plan.unresolved_indirect_transfers +=
                overlay_plan.unresolved_indirect_transfers;
            plan.native_host_loop_required =
                plan.native_host_loop_required ||
                overlay_plan.native_host_loop_required;
            if (plan.first_unsupported_address == 0u &&
                overlay_plan.first_unsupported_address != 0u) {
                plan.first_unsupported_address =
                    overlay_plan.first_unsupported_address;
                plan.first_unsupported_word =
                    overlay_plan.first_unsupported_word;
                plan.first_unsupported_name =
                    overlay_plan.first_unsupported_name;
            }
        }
    }
    for (std::uint32_t address : plan.emittable_leaders) {
        const std::uint32_t bucket =
            address >> 8u;
        plan.leader_dispatch[bucket].push_back(address);
    }
    constexpr std::size_t EMISSION_CHUNK_SIZE = 512u;
    plan.leader_chunks.reserve(
        (plan.emittable_leaders.size() + EMISSION_CHUNK_SIZE - 1u) /
        EMISSION_CHUNK_SIZE);
    std::vector<std::uint32_t> chunk;
    chunk.reserve(EMISSION_CHUNK_SIZE);
    for (std::uint32_t address : plan.emittable_leaders) {
        chunk.push_back(address);
        if (chunk.size() == EMISSION_CHUNK_SIZE) {
            plan.leader_chunks.push_back(chunk);
            chunk.clear();
        }
    }
    if (!chunk.empty()) {
        plan.leader_chunks.push_back(chunk);
    }
    return plan;
}

MipsExecutablePlan build_mips_executable_plan(
    const RelinkOptions& options,
    const std::vector<unsigned char>& data)
{
    return build_mips_executable_plan_impl(options, data, true);
}

bool read_mips_planned_word(
    const MipsExecutablePlan& plan,
    const std::vector<unsigned char>& primary_data,
    std::uint32_t address,
    std::uint32_t& word)
{
    std::uint32_t primary_word = 0u;
    const bool in_primary =
        address >= plan.load_address &&
        address + 4u <= plan.load_address + plan.file_size;
    if (in_primary) {
        primary_word = read_psx32(
            primary_data,
            PSX_HEADER_SIZE + address - plan.load_address);
        if (build_mips_instruction_ir(address, primary_word).supported) {
            word = primary_word;
            return true;
        }
    }
    for (const MipsExecutableOverlay& overlay : plan.overlays) {
        if (overlay.cfg.emittable_leaders.find(address) !=
                overlay.cfg.emittable_leaders.end() &&
            address >= overlay.load_address &&
            address + 4u <=
                overlay.load_address + overlay.data.size()) {
            const std::uint32_t overlay_word =
                read_u32(overlay.data, address - overlay.load_address);
            if (build_mips_instruction_ir(
                    address, overlay_word).supported) {
                word = overlay_word;
                return true;
            }
        }
    }
    if (in_primary) {
        word = primary_word;
        return true;
    }
    for (const MipsExecutableOverlay& overlay : plan.overlays) {
        if (address >= overlay.load_address &&
            address + 4u <=
                overlay.load_address + overlay.data.size()) {
            word = read_u32(
                overlay.data, address - overlay.load_address);
            return true;
        }
    }
    return false;
}

}
