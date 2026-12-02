#include "MipsLinuxLowerer.h"
#include "MipsLowerer.h"
#include "executable/ElfWriter.h"
#include "relinker/Relinker.h"
#include "format/PsExe.h"
#include "UnsupportedInstructions.h"
#include "PayloadRegion.h"
#include "memory/MemoryMap.h"
#include "host/HostServices.h"
#include "host/NativeHostAbi.h"
#include "MipsLoweringSupport.h"
#include "NativeLoweringIr.h"
#include "diagnostics/DiagnosticReport.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>


namespace anyps1 {

namespace {

std::string hex32(std::uint32_t value)
{
    char output[11];
    std::snprintf(output, sizeof(output), "0x%08X",
                 static_cast<unsigned>(value));
    return output;
}

std::string escape_assembly_string(const std::string& value)
{
    std::string escaped;
    for (char character : value) {
        if (character == '\n') escaped += "\\n";
        else if (character == '\\') escaped += "\\\\";
        else if (character == '"') escaped += "\\\"";
        else escaped += character;
    }
    return escaped;
}

std::uint32_t watched_ram_address()
{
    const char* value = std::getenv("ANYPS1_TRACE_RAM_ADDRESS");
    if (value == nullptr || value[0] == '\0') return 0u;
    char* end = nullptr;
    const auto parsed = std::strtoull(value, &end, 0);
    const std::uint32_t address = end != value && *end == '\0'
        ? static_cast<std::uint32_t>(parsed & 0x1FFFFFFFu)
        : 0u;
    return address;
}

bool is_leader_line(const std::string& line)
{
    if (line.size() < 3u ||
        line[0] != 'p') return false;
    if (line.find(':') != line.size() - 1u) return false;
    for (std::size_t index = 1u; index + 1u < line.size(); ++index) {
        const char character = line[index];
        if (!((character >= '0' && character <= '9') ||
              (character >= 'a' && character <= 'f') ||
              (character >= 'A' && character <= 'F'))) {
            return false;
        }
    }
    return true;
}

bool is_shared_runtime_symbol(const std::string& line)
{
    static const char* symbols[] = {
        "regs:", "ram:", "scratchpad:", "cop0:", "cop3_data:",
        "mmio_state:", "gte_data:", "gte_ctrl:", "fregs:", "fpcsr:",
        "pending_load_valid:", "pending_load_register:",
        "pending_load_value:", "previous_load_valid:",
        "previous_load_register:", "previous_load_value:",
        "host_frame_counter:", "native_call_depth:",
        "current_guest_pc:",
        "trace_source_pc:", "trace_target_register:",
        "trace_target_value:", "trace_stack_depth:",
        "irq_buffer:", "irq_active:", "irq_count:",
        "irq_saved_pc:", "irq_dispatch_pc:", "irq_saved_regs:", "irq_saved_hi:",
        "irq_saved_lo:", "irq_saved_status:", "irq_saved_rsp:",
        "irq_dispatch_status:", "irq_last_status:",
        "irq_saved_pending_load_valid:", "irq_saved_pending_load_register:",
        "irq_saved_pending_load_value:", "irq_saved_previous_load_valid:",
        "irq_saved_previous_load_register:", "irq_saved_previous_load_value:",
        "irq_saved_call_depth:",
        "overflow_exit:", "divide_zero_exit:", "memory_fault_exit:",
        "mmio_exit:", "unsupported_jump_exit:",
        "unsupported_bios_exit:", "unsupported_instruction_exit:",
        "host_runtime_exit:", "host_shutdown_exit:",
        "indirect_jump:", "print_diag:",
        "dispatch_pending_irq:", "dispatch_pending_irq_done:",
        "bios_irq_return:", "bios_irq_reset:", "bios_irq_hook:",
        "bios_copy_memory:", "bios_zero_memory:", "bios_fill_memory:",
        "bios_random:", "bios_srand:",
        "bios_strlen:",
        "bios_copy_string:", "bios_compare_strings:",
        "bios_compare_strings_unbounded:",
        "bios_save_regs:",
        "bios_b0_dynamic:", "bios_a0_dynamic:", "bios_c0_dynamic:",
        "bios_dynamic_return:", "bios_dynamic_preserve_return:",
        "load_exec_state:",
        "native_completion_exit:"
    };
    for (const char* symbol : symbols) {
        if (line == symbol) return true;
    }
    if (line.find("bios_b0_jalr_") == 0u ||
        line.find("bios_a0_jalr_") == 0u ||
        line.find("bios_c0_jalr_") == 0u ||
        line.find("bios_jalr_return_") == 0u ||
        line.find("bios_jalr_preserve_return_") == 0u ||
        line.find("jalr_dispatch_") == 0u) {
        if (!line.empty() && line.back() == ':') return true;
    }
    if (line.size() > 12u &&
        line.compare(0u, 11u, "unsupported") == 0 &&
        line.back() == ':') {
        return true;
    }
    if (line.size() > 2u && line.front() == 'p' &&
        line.back() == ':' &&
        is_leader_line(line)) {
        return true;
    }
    return false;
}

void replace_unresolved_leader_targets(
    std::string& line,
    const std::set<std::string>& leader_labels)
{
    const std::string::size_type stub_position =
        line.find("unsupported_");
    if (stub_position != std::string::npos &&
        line.back() != ':' &&
        line.find("_stub", stub_position) != std::string::npos) {
        const std::string::size_type stub_end =
            line.find_first_of(" \t\r\n:", stub_position);
        if (stub_end != std::string::npos) {
            line.replace(
                stub_position,
                stub_end - stub_position,
                "unsupported_instruction_exit");
        } else {
            line.replace(
                stub_position,
                line.size() - stub_position,
                "unsupported_instruction_exit");
        }
    }
    for (std::size_t position = 0;
         position < line.size();
         ) {
        if (line[position] != 'p') {
            ++position;
            continue;
        }
        if (position + 9u > line.size()) break;
        bool hexadecimal = true;
        for (std::size_t index = position + 1u;
             index < position + 9u;
             ++index) {
            const char character = line[index];
            if (!((character >= '0' && character <= '9') ||
                  (character >= 'a' && character <= 'f') ||
                  (character >= 'A' && character <= 'F'))) {
                hexadecimal = false;
                break;
            }
        }
        if (!hexadecimal) {
            ++position;
            continue;
        }
        const std::string label =
            line.substr(position, 9u);
        if (leader_labels.find(label) == leader_labels.end()) {
            line.replace(position, 9u,
                         "unsupported_jump_exit");
            position += 22u;
        } else {
            position += 9u;
        }
    }
}

void split_leader_assembly(
    const std::filesystem::path& assembly,
    const std::filesystem::path& output,
    std::vector<std::filesystem::path>& chunk_assemblies)
{
    std::ifstream input(assembly);
    if (!input) {
        throw std::runtime_error(
            "cannot open Linux lowering assembly for chunking");
    }
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(input, line)) lines.push_back(line);

    std::size_t leader_start = lines.size();
    std::size_t leader_end = lines.size();
    for (std::size_t index = 0; index < lines.size(); ++index) {
        if (is_leader_line(lines[index])) {
            leader_start = index;
            break;
        }
    }
    for (std::size_t index = leader_start;
         index < lines.size();
         ++index) {
        if (lines[index].find("leaq diag_completed") !=
            std::string::npos) {
            leader_end = index;
            break;
        }
    }
    std::set<std::string> leader_labels;
    std::set<std::string> unsupported_stub_names;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        if (is_leader_line(lines[index])) {
            leader_labels.insert(lines[index].substr(
                0u, lines[index].size() - 1u));
        }
    }
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const std::string::size_type jmp_position =
            lines[index].find("jmp unsupported_");
        if (jmp_position != std::string::npos) {
            std::string stub =
                lines[index].substr(jmp_position + 4u);
            const std::string::size_type stub_end =
                stub.find_first_of(" \t");
            if (stub_end != std::string::npos) {
                stub.resize(stub_end);
            }
            if (!stub.empty()) {
                if (!is_shared_runtime_symbol(stub + ":")) {
                    unsupported_stub_names.insert(stub);
                }
            }
        }
        replace_unresolved_leader_targets(
            lines[index], leader_labels);
    }
    if (leader_start == lines.size() ||
        leader_end == lines.size()) {
        return;
    }

    std::ofstream base(assembly, std::ios::trunc);
    if (!base) {
        throw std::runtime_error(
            "cannot rewrite Linux lowering assembly chunk");
    }
    for (std::size_t index = 0; index < leader_start; ++index) {
        if (is_shared_runtime_symbol(lines[index])) {
            base << ".globl " << lines[index].substr(
                0u, lines[index].size() - 1u) << "\n";
        }
        base << lines[index] << "\n";
    }
    for (std::size_t index = leader_start; index < leader_end; ++index) {
        if (lines[index].size() > 12u &&
            lines[index].compare(0u, 11u, "unsupported") == 0 &&
            lines[index].back() == ':') {
            base << ".globl " << lines[index].substr(
                0u, lines[index].size() - 1u) << "\n";
            base << lines[index] << "\n";
            if (index + 1u < leader_end) {
                base << lines[index + 1u] << "\n";
            }
        }
    }
    for (std::size_t index = leader_end; index < lines.size(); ++index) {
        if (index == leader_end) {
            base << ".globl native_completion_exit\n";
            base << "native_completion_exit:\n";
        }
        base << lines[index] << "\n";
    }
    base.close();

    std::size_t leader_count = 0;
    std::vector<std::string> chunk_lines;
    std::size_t chunk_index = 0;
    std::string last_leader_address;
    for (std::size_t index = leader_start; index < leader_end;) {
        if (!is_leader_line(lines[index])) {
            ++index;
            continue;
        }
        if (!chunk_lines.empty() &&
            leader_count >= 512u) {
            if (!last_leader_address.empty()) {
                if (index < leader_end && is_leader_line(lines[index])) {
                    const std::string next_address =
                        lines[index].substr(0u, lines[index].size() - 1u);
                    chunk_lines.push_back(
                        "jmp " + next_address);
                } else {
                    chunk_lines.push_back(
                        "jmp native_completion_exit");
                }
            }
            const std::filesystem::path chunk =
                std::filesystem::path(
                    output.string() + ".chunk." +
                    std::to_string(chunk_index++) + ".s");
            std::ofstream chunk_output(chunk, std::ios::trunc);
            if (!chunk_output) {
                throw std::runtime_error(
                    "cannot create Linux lowering assembly chunk");
            }
            chunk_output << ".text\n";
            chunk_output << ".globl native_completion_exit\n";
            for (const std::string& chunk_line : chunk_lines) {
                chunk_output << chunk_line << "\n";
            }
            chunk_output.close();
            chunk_assemblies.push_back(chunk);
            chunk_lines.clear();
            leader_count = 0u;
        }
        const std::size_t block_start = index;
        std::size_t block_end = index + 1u;
        while (block_end < leader_end &&
               !is_leader_line(lines[block_end])) {
            ++block_end;
        }
        chunk_lines.push_back(".globl " + lines[index].substr(
            0u, lines[index].size() - 1u));
        for (std::size_t block_index = block_start;
             block_index < block_end;
             ++block_index) {
            if (lines[block_index].back() == ':' &&
                is_shared_runtime_symbol(lines[block_index])) {
                const std::string symbol =
                    lines[block_index].substr(
                        0u, lines[block_index].size() - 1u);
                chunk_lines.push_back(".globl " + symbol);
            }
            chunk_lines.push_back(lines[block_index]);
        }
        last_leader_address =
            lines[block_start].substr(
                0u, lines[block_start].size() - 1u);
        ++leader_count;
        index = block_end;
    }
    if (!chunk_lines.empty()) {
        chunk_lines.push_back("jmp native_completion_exit");
        const std::filesystem::path chunk =
            std::filesystem::path(
                output.string() + ".chunk." +
                std::to_string(chunk_index) + ".s");
        std::ofstream chunk_output(chunk, std::ios::trunc);
        if (!chunk_output) {
            throw std::runtime_error(
                "cannot create Linux lowering assembly chunk");
        }
        chunk_output << ".text\n";
        chunk_output << ".globl native_completion_exit\n";
        for (const std::string& chunk_line : chunk_lines) {
            chunk_output << chunk_line << "\n";
        }
        chunk_output.close();
        chunk_assemblies.push_back(chunk);
    }
}

}

void MipsLinuxLowerer::lower(
    const RelinkOptions& options,
    const std::vector<unsigned char>& data
)
{
    const MipsExecutablePlan plan = build_mips_executable_plan(options, data);
    const NativeLoweringIr lowering_ir =
        build_native_lowering_ir(TargetPlatform::Linux, plan, data);
    const std::uint32_t file_size = plan.file_size;
    const std::uint32_t load_address = plan.load_address;
    const std::uint32_t initial_pc = plan.initial_pc;
    const std::uint32_t initial_gp = plan.initial_gp;
    const std::uint32_t initial_sp = plan.initial_sp;
    const std::uint32_t payload_ram_offset = plan.payload_ram_offset;
    const std::set<std::uint32_t>& leaders = plan.leaders;
    const std::set<std::uint32_t>& delay_slots = plan.delay_slots;
    const std::uint32_t& unsupported_count = plan.unsupported_count;
    const std::uint32_t& reachable_count = plan.reachable_count;
    const std::uint32_t& supported_count = plan.supported_count;
    const std::uint32_t& embedded_data_count = plan.embedded_data_count;
    const std::uint32_t& unknown_region_count = plan.unknown_region_count;
    const std::uint32_t& first_unsupported_address = plan.first_unsupported_address;
    const std::uint32_t& first_unsupported_word = plan.first_unsupported_word;
    const std::string& first_unsupported_name = plan.first_unsupported_name;
    const std::uint32_t& call_edges = plan.call_edges;
    const std::uint32_t& unresolved_indirect_transfers =
        plan.unresolved_indirect_transfers;
    const std::set<std::string>& unsupported_family_names =
        plan.unsupported_family_names;
    const std::set<std::uint32_t>& emittable_leaders =
        plan.emittable_leaders;
    const bool native_host_loop_required = plan.native_host_loop_required;
    const std::uint32_t trace_ram_address = watched_ram_address();

    const std::filesystem::path assembly = std::filesystem::path(options.output + ".native.s");
    const std::filesystem::path payload = std::filesystem::path(options.output + ".native.bin");
    {
        std::ofstream output(payload, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(data.data() + 2048),
            static_cast<std::streamsize>(file_size));
        if (!output) throw std::runtime_error("cannot write native lowering payload");
    }

    std::ofstream source(assembly, std::ios::trunc);
    const std::string banner = "AnyPS1 native executable diagnostics\n";
    const std::string target = "target=linux\n";
    const std::string load = "load_address=" + hex32(load_address) + "\n";
    const std::string entry = "entry_point=" + hex32(initial_pc) + "\n";
    const std::string gp = "initial_gp=" + hex32(initial_gp) + "\n";
    const std::string sp = "initial_sp=" + hex32(initial_sp) + "\n";
    const std::string payload_size = "payload_size=" + std::to_string(file_size) + "\n";
    const std::string lowered = "lowered_words=" + std::to_string(leaders.size()) + "\n";
    const std::uint32_t payload_words = file_size / 4u;
    const std::uint32_t coverage_percent =
        payload_words == 0
            ? 0u
            : static_cast<std::uint32_t>(
                  leaders.size() * 100u / payload_words);
    const std::string coverage =
        "lowered_coverage_percent=" + std::to_string(coverage_percent) + "\n";
    const std::string edges =
        "call_edges=" + std::to_string(call_edges) + "\n";
    const std::string unresolved =
        "unresolved_indirect_transfers=" +
        std::to_string(unresolved_indirect_transfers) + "\n";
    const std::string reachable =
        "reachable_words=" + std::to_string(reachable_count) + "\n";
    const std::string supported =
        "supported_reachable_words=" + std::to_string(supported_count) + "\n";
    const std::string embedded =
        "embedded_data_words=" + std::to_string(embedded_data_count) + "\n";
    const std::string unknown =
        "unknown_region_words=" + std::to_string(unknown_region_count) + "\n";
    const std::string executable_range =
        "executable_range=" + hex32(load_address) + "-" +
        hex32(static_cast<std::uint32_t>(load_address + file_size)) + "\n";
    const std::string ram_range =
        "ram_range=0x00000000-0x00200000\n";
    const std::string scratchpad_range =
        "scratchpad_range=0x1F800000-0x1F800400\n";
    const std::string unsupported =
        "unsupported_instructions=" + std::to_string(unsupported_count) + "\n";
    const std::string first_gap =
        first_unsupported_address == 0
            ? "first_unsupported_gap=none\n"
            : "first_unsupported_gap=" + hex32(first_unsupported_address) +
              " instruction=" + hex32(first_unsupported_word) +
              " name=" + first_unsupported_name + "\n";
    const HostLoopPlan host_loop = plan_native_host_loop();
    const std::string host_loop_diag =
        "host_loop input=" + std::to_string(host_loop.input_polling) +
        " window=" + std::to_string(host_loop.window_events) +
        " audio=" + std::to_string(host_loop.audio) +
        " framebuffer=" + std::to_string(host_loop.framebuffer) +
        " vulkan=" + std::to_string(host_loop.vulkan) +
        " memory_card=" + std::to_string(host_loop.memory_card) +
        " disc=" + std::to_string(host_loop.disc) + "\n";
    const std::string mode = get_diagnostic_mode();
    DiagnosticReport report{
        TargetPlatform::Linux,
        plan,
        {},
        plan.native_host_loop_required,
    };
    std::string formatted_report =
        format_diagnostic_report(report, mode);
    for (const std::string& diagnostic : plan.diagnostics) {
        formatted_report += diagnostic + "\n";
    }
    const std::string completed = "native lowering complete\n";
    const std::string host_title = "AnyPS1";
    source << ".text\n.section .bss\n.p2align 4\n";
    source << "regs:\n.skip 136\nram:\n.skip 2097152\nscratchpad:\n.skip 1024\n";
    source << "cop0:\n.skip 128\n";
    source << "cop3_data:\n.skip 128\n";
    source << "mmio_state:\n.skip 8192\n";
    source << "gte_data:\n.skip 128\ngte_ctrl:\n.skip 128\n";
    source << "fregs:\n.skip 256\nfpcsr:\n.skip 4\n";
    source << "pending_load_valid:\n.skip 1\npending_load_register:\n.skip 1\n";
    source << "pending_load_value:\n.skip 4\n";
    source << "previous_load_valid:\n.skip 1\nprevious_load_register:\n.skip 1\n";
    source << "previous_load_value:\n.skip 4\n";
    source << "host_frame_counter:\n.skip 4\n";
    source << "native_call_depth:\n.skip 4\n";
    source << "current_guest_pc:\n.skip 4\n";
    source << "trace_source_pc:\n.skip 4\n";
    source << "trace_target_register:\n.skip 4\n";
    source << "trace_target_value:\n.skip 4\n";
    source << "trace_stack_depth:\n.skip 4\n";
    source << "load_exec_state:\n.skip 12\n";
    source << "bios_random_seed:\n.skip 4\n";
    source << "irq_buffer:\n.skip 4\nirq_active:\n.skip 4\nirq_count:\n.skip 4\n";
    source << "irq_saved_pc:\n.skip 32\n";
    source << "irq_dispatch_pc:\n.skip 4\n";
    source << "irq_saved_regs:\n.skip 1088\n";
    source << "irq_saved_hi:\n.skip 32\nirq_saved_lo:\n.skip 32\nirq_saved_status:\n.skip 32\n";
    source << ".p2align 3\nirq_saved_rsp:\n.skip 64\n";
    source << "irq_saved_pending_load_valid:\n.skip 8\n";
    source << "irq_saved_pending_load_register:\n.skip 8\n";
    source << "irq_saved_pending_load_value:\n.skip 32\n";
    source << "irq_saved_previous_load_valid:\n.skip 8\n";
    source << "irq_saved_previous_load_register:\n.skip 8\n";
    source << "irq_saved_previous_load_value:\n.skip 32\n";
    source << "irq_saved_call_depth:\n.skip 32\n";
    source << "irq_context:\n.skip 48\n";
    source << "irq_dispatch_status:\n.skip 4\nirq_last_status:\n.skip 4\n";
    source << ".section .rodata\n";
    source << "diag_banner:.asciz \"" << escape_assembly_string(banner) << "\"\n";
    source << "diag_target:.asciz \"" << escape_assembly_string(target) << "\"\n";
    source << "diag_load:.asciz \"" << escape_assembly_string(load) << "\"\n";
    source << "diag_entry:.asciz \"" << escape_assembly_string(entry) << "\"\n";
    source << "diag_gp:.asciz \"" << escape_assembly_string(gp) << "\"\n";
    source << "diag_sp:.asciz \"" << escape_assembly_string(sp) << "\"\n";
    source << "diag_payload:.asciz \"" << escape_assembly_string(payload_size) << "\"\n";
    source << "diag_lowered:.asciz \"" << escape_assembly_string(lowered) << "\"\n";
    source << "diag_coverage:.asciz \"" << escape_assembly_string(coverage) << "\"\n";
    source << "diag_edges:.asciz \"" << escape_assembly_string(edges) << "\"\n";
    source << "diag_unresolved:.asciz \"" << escape_assembly_string(unresolved) << "\"\n";
    source << "diag_reachable:.asciz \"" << escape_assembly_string(reachable) << "\"\n";
    source << "diag_supported:.asciz \"" << escape_assembly_string(supported) << "\"\n";
    source << "diag_embedded:.asciz \"" << escape_assembly_string(embedded) << "\"\n";
    source << "diag_unknown:.asciz \"" << escape_assembly_string(unknown) << "\"\n";
    source << "diag_executable_range:.asciz \"" << escape_assembly_string(executable_range) << "\"\n";
    source << "diag_ram_range:.asciz \"" << escape_assembly_string(ram_range) << "\"\n";
    source << "diag_scratchpad_range:.asciz \"" << escape_assembly_string(scratchpad_range) << "\"\n";
    source << "diag_unsupported:.asciz \"" << escape_assembly_string(unsupported) << "\"\n";
    source << "diag_first_gap:.asciz \"" << escape_assembly_string(first_gap) << "\"\n";
    source << "diag_host_loop:.asciz \"" << escape_assembly_string(host_loop_diag) << "\"\n";
    source << "diag_report:.asciz \"" << escape_assembly_string(formatted_report) << "\"\n";
    source << "diag_completed:.asciz \"" << escape_assembly_string(completed) << "\"\n";
    source << "diag_host_title:.asciz \"" << escape_assembly_string(host_title) << "\"\n";
    source << ".text\n.globl _start\n_start:\n";
    source << "leaq diag_banner(%rip), %rsi\nmov $" << banner.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_target(%rip), %rsi\nmov $" << target.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_load(%rip), %rsi\nmov $" << load.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_entry(%rip), %rsi\nmov $" << entry.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_gp(%rip), %rsi\nmov $" << gp.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_sp(%rip), %rsi\nmov $" << sp.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_payload(%rip), %rsi\nmov $" << payload_size.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_lowered(%rip), %rsi\nmov $" << lowered.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_coverage(%rip), %rsi\nmov $" << coverage.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_edges(%rip), %rsi\nmov $" << edges.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_unresolved(%rip), %rsi\nmov $" << unresolved.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_reachable(%rip), %rsi\nmov $" << reachable.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_supported(%rip), %rsi\nmov $" << supported.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_embedded(%rip), %rsi\nmov $" << embedded.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_unknown(%rip), %rsi\nmov $" << unknown.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_executable_range(%rip), %rsi\nmov $" << executable_range.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_ram_range(%rip), %rsi\nmov $" << ram_range.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_scratchpad_range(%rip), %rsi\nmov $" << scratchpad_range.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_unsupported(%rip), %rsi\nmov $" << unsupported.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_first_gap(%rip), %rsi\nmov $" << first_gap.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_host_loop(%rip), %rsi\nmov $" << host_loop_diag.size() << ", %rdx\ncall print_diag\n";
    source << "leaq diag_report(%rip), %rsi\nmov $" << formatted_report.size() << ", %rdx\ncall print_diag\n";
    source << "leaq ram(%rip), %rdi\n";
    source << "add $" << payload_ram_offset << ", %rdi\n";
    source << "leaq payload(%rip), %rsi\n";
    source << "mov $" << file_size << ", %ecx\n";
    source << "rep movsb\n";
    for (const auto& initializer : plan.ram_pointer_initializers) {
        source << "movl $0x" << std::hex << initializer.second
               << std::dec << ", ram+" << std::dec
               << initializer.first << "\n";
    }
    source << "leaq regs(%rip), %r12\n";
    source << "movl $0, 0(%r12)\n";
    source << "movl $1, bios_random_seed(%rip)\n";
    source << "movl $0x" << std::hex << initial_sp << std::dec << ", 116(%r12)\n";
    source << "movl $0x" << std::hex << initial_gp << std::dec << ", 112(%r12)\n";
    source << "movl $0x401, cop0+48(%rip)\n";
    if (native_host_loop_required) {
        source << "leaq diag_host_title(%rip), %rdi\n";
        source << "call anyps1_host_loop_init\n";
        source << "testl %eax, %eax\n";
        source << "jne host_runtime_exit\n";
        source << "movl $0, host_frame_counter(%rip)\n";
    }
    if (emittable_leaders.find(initial_pc) != emittable_leaders.end()) {
        source << "jmp p" << std::hex << initial_pc << std::dec << "\n";
    } else {
        source << "jmp unsupported_instruction_exit\n";
    }
    source << ".section .rodata\npayload:\n.incbin \"" << payload.string() << "\"\n";
    source << ".text\n";
    source << "overflow_exit:\nmov $12, %edi\nmov $60, %eax\nsyscall\n";
    source << "divide_zero_exit:\nmov $11, %edi\nmov $60, %eax\nsyscall\n";
    source << "memory_fault_exit:\n";
    source << "movl $13, %edi\n";
    source << "movl current_guest_pc(%rip), %esi\n";
    source << "movl $0, %edx\n";
    source << "movl trace_target_value(%rip), %ecx\n";
    source << "movl trace_stack_depth(%rip), %r8d\n";
    source << "call anyps1_host_loop_trace_runtime_gap\n";
    source << "mov $13, %edi\nmov $60, %eax\nsyscall\n";
    source << "mmio_exit:\n";
    source << "movl $14, %edi\n";
    source << "movl current_guest_pc(%rip), %esi\n";
    source << "movl trace_target_register(%rip), %edx\n";
    source << "movl trace_target_value(%rip), %ecx\n";
    source << "movl native_call_depth(%rip), %r8d\n";
    source << "call anyps1_host_loop_trace_runtime_gap\n";
    source << "mov $14, %edi\nmov $60, %eax\nsyscall\n";
    source << "unsupported_jump_exit:\n";
    source << "movl $15, %edi\n";
    source << "movl current_guest_pc(%rip), %esi\n";
    source << "movl trace_target_register(%rip), %edx\n";
    source << "movl trace_target_value(%rip), %ecx\n";
    source << "movl trace_stack_depth(%rip), %r8d\n";
    source << "call anyps1_host_loop_trace_runtime_gap\n";
    source << "mov $15, %edi\nmov $60, %eax\nsyscall\n";
    source << "unsupported_bios_exit:\n";
    source << "movl $17, %edi\n";
    source << "movl trace_source_pc(%rip), %esi\n";
    source << "movl trace_target_value(%rip), %edx\n";
    source << "movl 36(%r12), %ecx\n";
    source << "call anyps1_host_loop_trace_bios_gap\n";
    source << "mov $17, %edi\nmov $60, %eax\nsyscall\n";
    source << "unsupported_instruction_exit:\n";
    source << "leaq diag_first_gap(%rip), %rsi\n";
    source << "mov $" << first_gap.size() << ", %rdx\n";
    source << "call print_diag\n";
    source << "leaq diag_host_loop(%rip), %rsi\n";
    source << "mov $" << host_loop_diag.size() << ", %rdx\n";
    source << "call print_diag\n";
    source << "mov $16, %edi\nmov $60, %eax\nsyscall\n";
    source << "host_runtime_exit:\n";
    source << "call anyps1_host_loop_shutdown\n";
    source << "mov $18, %edi\nmov $60, %eax\nsyscall\n";
    source << "host_shutdown_exit:\n";
    source << "call anyps1_host_loop_shutdown\n";
    source << "xor %edi, %edi\nmov $60, %eax\nsyscall\n";
    for (const std::string& family : unsupported_family_names) {
        source << instruction_family_source_name(family)
               << ":\njmp unsupported_instruction_exit\n";
    }
    source << ".text\n";
    source << "print_diag:\n";
    source << "mov $1, %edi\n";
    source << "mov $1, %eax\n";
    source << "syscall\n";
    source << "ret\n";
    source << ".extern anyps1_gte_execute\n";
    source << "indirect_jump:\n";
    source << "cmpl $0x100, %eax\n";
    source << "jb indirect_jump_table\n";
    source << "cmpl $0x200000, %eax\n";
    source << "jae indirect_jump_table\n";
    source << "orl $0x80000000, %eax\n";
    source << "indirect_jump_table:\n";
    for (std::uint32_t indirect_target : emittable_leaders) {
        source << "cmpl $" << indirect_target << ", %eax\n";
        source << "je p" << std::hex << indirect_target << std::dec << "\n";
    }
    source << "movl $0, trace_target_register(%rip)\n";
    source << "movl %eax, trace_target_value(%rip)\n";
    source << "movl native_call_depth(%rip), %ecx\n";
    source << "movl %ecx, trace_stack_depth(%rip)\n";
    source << "jmp unsupported_jump_exit\n";
    source << "dispatch_pending_irq:\n";
    source << "movl $0x1F801070, %edi\n";
    source << "call anyps1_host_loop_mmio_read\n";
    source << "movl %eax, %esi\n";
    source << "movl %eax, irq_dispatch_status(%rip)\n";
    source << "movl $0x1F801074, %edi\n";
    source << "call anyps1_host_loop_mmio_read\n";
    source << "movl %eax, %edx\n";
    source << "movl irq_active(%rip), %edi\n";
    source << "movl irq_dispatch_status(%rip), %esi\n";
    source << "testl %edi, %edi\n";
    source << "jz dispatch_pending_irq_plan\n";
    source << "movl irq_last_status(%rip), %eax\n";
    source << "notl %eax\nandl %eax, %esi\n";
    source << "movl irq_dispatch_status(%rip), %eax\n";
    source << "movl %eax, irq_last_status(%rip)\n";
    source << "dispatch_pending_irq_plan:\n";
    source << "movl cop0+48(%rip), %ecx\n";
    source << "movl irq_buffer(%rip), %r8d\n";
    source << "xorl %r9d, %r9d\n";
    source << "call anyps1_host_loop_plan_interrupt_dispatch\n";
    source << "testl %eax, %eax\n";
    source << "jz dispatch_pending_irq_done\n";
    source << "cmpl $2, %eax\n";
    source << "je unsupported_jump_exit\n";
    source << "cmpl $3, %eax\n";
    source << "je unsupported_jump_exit\n";
    source << "movl irq_active(%rip), %r10d\n";
    source << "leaq irq_saved_regs(%rip), %rdi\n";
    source << "movl %r10d, %eax\nimull $136, %eax\n";
    source << "addq %rax, %rdi\n";
    source << "leaq regs(%rip), %rsi\n";
    source << "mov $32, %ecx\n";
    source << "rep movsl\n";
    source << "movl 128(%r12), %eax\n";
    source << "movl %eax, irq_saved_hi(,%r10,4)\n";
    source << "movl 132(%r12), %eax\n";
    source << "movl %eax, irq_saved_lo(,%r10,4)\n";
    source << "movl irq_dispatch_pc(%rip), %eax\n";
    source << "movl %eax, irq_saved_pc(,%r10,4)\n";
    source << "movl cop0+48(%rip), %eax\n";
    source << "movl %eax, irq_saved_status(,%r10,4)\n";
    source << "movzbl pending_load_valid(%rip), %eax\n";
    source << "movb %al, irq_saved_pending_load_valid(%r10)\n";
    source << "movzbl pending_load_register(%rip), %eax\n";
    source << "movb %al, irq_saved_pending_load_register(%r10)\n";
    source << "movl pending_load_value(%rip), %eax\n";
    source << "movl %eax, irq_saved_pending_load_value(,%r10,4)\n";
    source << "movzbl previous_load_valid(%rip), %eax\n";
    source << "movb %al, irq_saved_previous_load_valid(%r10)\n";
    source << "movzbl previous_load_register(%rip), %eax\n";
    source << "movb %al, irq_saved_previous_load_register(%r10)\n";
    source << "movl previous_load_value(%rip), %eax\n";
    source << "movl %eax, irq_saved_previous_load_value(,%r10,4)\n";
    source << "movl native_call_depth(%rip), %eax\n";
    source << "movl %eax, irq_saved_call_depth(,%r10,4)\n";
    source << "pushq %r10\n";
    source << "movl $3, %edi\n";
    source << "movl irq_buffer(%rip), %esi\n";
    source << "movl 124(%r12), %edx\n";
    source << "movl 116(%r12), %ecx\n";
    source << "movl 112(%r12), %r8d\n";
    source << "call anyps1_host_loop_trace_irq_hook\n";
    source << "popq %r10\n";
    source << "movl irq_dispatch_status(%rip), %eax\n";
    source << "movl %eax, irq_last_status(%rip)\n";
    source << "leaq irq_context(%rip), %rbx\n";
    source << "movl 0(%rbx), %ecx\n";
    source << "movl %ecx, 124(%r12)\n";
    source << "pushq %r10\n";
    source << "movl $2, %edi\n";
    source << "movl irq_buffer(%rip), %esi\n";
    source << "movl %ecx, %edx\n";
    source << "movl 4(%rbx), %ecx\n";
    source << "movl 8(%rbx), %r8d\n";
    source << "call anyps1_host_loop_trace_irq_hook\n";
    source << "popq %r10\n";
    source << "movl 4(%rbx), %ecx\n";
    source << "movl %ecx, 116(%r12)\n";
    source << "movl 8(%rbx), %ecx\n";
    source << "movl %ecx, 120(%r12)\n";
    source << "movl 12(%rbx), %ecx\n";
    source << "movl %ecx, 64(%r12)\n";
    source << "movl 16(%rbx), %ecx\n";
    source << "movl %ecx, 68(%r12)\n";
    source << "movl 20(%rbx), %ecx\n";
    source << "movl %ecx, 72(%r12)\n";
    source << "movl 24(%rbx), %ecx\n";
    source << "movl %ecx, 76(%r12)\n";
    source << "movl 28(%rbx), %ecx\n";
    source << "movl %ecx, 80(%r12)\n";
    source << "movl 32(%rbx), %ecx\n";
    source << "movl %ecx, 84(%r12)\n";
    source << "movl 36(%rbx), %ecx\n";
    source << "movl %ecx, 88(%r12)\n";
    source << "movl 40(%rbx), %ecx\n";
    source << "movl %ecx, 92(%r12)\n";
    source << "movl 44(%rbx), %ecx\n";
    source << "movl %ecx, 112(%r12)\n";
    source << "incl irq_active(%rip)\n";
    source << "movl $0, native_call_depth(%rip)\n";
    source << "movl $1, 8(%r12)\n";
    source << "incl irq_count(%rip)\n";
    source << "movl irq_count(%rip), %edi\n";
    source << "call anyps1_host_loop_trace_irq_entry\n";
    source << "andl $-2, cop0+48(%rip)\n";
    source << "movl 124(%r12), %eax\n";
    source << "addq $8, %rsp\n";
    source << "movq %rsp, irq_saved_rsp(,%r10,8)\n";
    source << "jmp indirect_jump\n";
    source << "dispatch_pending_irq_done:\n";
    source << "ret\n";
    source << "bios_irq_return:\n";
    source << "cmpl $0, irq_active(%rip)\n";
    source << "jne bios_irq_return_saved\n";
    source << "movl 124(%r12), %eax\n";
    source << "jmp indirect_jump\n";
    source << "bios_irq_return_saved:\n";
    source << "movl irq_active(%rip), %r10d\n";
    source << "decl %r10d\n";
    source << "movl %r10d, %eax\nimull $136, %eax\n";
    for (std::uint32_t index = 0u; index < 32u; ++index) {
        source << "movl irq_saved_regs+" << index * 4u
               << "(%rax), %edx\nmovl %edx, "
               << index * 4u << "(%r12)\n";
    }
    source << "movl irq_saved_hi(,%r10,4), %eax\nmovl %eax, 128(%r12)\n";
    source << "movl irq_saved_lo(,%r10,4), %eax\nmovl %eax, 132(%r12)\n";
    source << "movl irq_saved_status(,%r10,4), %eax\nmovl %eax, cop0+48(%rip)\n";
    source << "movzbl irq_saved_pending_load_valid(%r10), %eax\n";
    source << "movb %al, pending_load_valid(%rip)\n";
    source << "movzbl irq_saved_pending_load_register(%r10), %eax\n";
    source << "movb %al, pending_load_register(%rip)\n";
    source << "movl irq_saved_pending_load_value(,%r10,4), %eax\n";
    source << "movl %eax, pending_load_value(%rip)\n";
    source << "movzbl irq_saved_previous_load_valid(%r10), %eax\n";
    source << "movb %al, previous_load_valid(%rip)\n";
    source << "movzbl irq_saved_previous_load_register(%r10), %eax\n";
    source << "movb %al, previous_load_register(%rip)\n";
    source << "movl irq_saved_previous_load_value(,%r10,4), %eax\n";
    source << "movl %eax, previous_load_value(%rip)\n";
    source << "movl irq_saved_call_depth(,%r10,4), %eax\n";
    source << "movl %eax, native_call_depth(%rip)\n";
    source << "movl %r10d, irq_active(%rip)\n";
    source << "testl %r10d, %r10d\n";
    source << "jnz bios_irq_return_restore\n";
    source << "movl $0, irq_last_status(%rip)\n";
    source << "bios_irq_return_restore:\n";
    source << "movq irq_saved_rsp(,%r10,8), %rsp\n";
    source << "movl irq_saved_pc(,%r10,4), %eax\n";
    source << "jmp indirect_jump\n";
    source << "ret\n";
    source << "bios_irq_reset:\n";
    source << "movl $0, irq_buffer(%rip)\n";
    source << "movl $0, irq_active(%rip)\n";
    source << "movl $0, native_call_depth(%rip)\n";
    source << "movl $0, 8(%r12)\n";
    source << "ret\n";
    source << "bios_irq_hook:\n";
    source << "movl 16(%r12), %eax\n";
    source << "movl %eax, irq_buffer(%rip)\n";
    source << "movl %eax, %esi\n";
    source << "andl $0x1FFFFFFF, %eax\n";
    source << "shrl $2, %eax\n";
    source << "leaq ram(%rip), %rdx\n";
    source << "movl (%rdx,%rax,4), %edx\n";
    source << "movl 116(%r12), %ecx\n";
    source << "movl 112(%r12), %r8d\n";
    source << "movl $1, %edi\n";
    source << "call anyps1_host_loop_trace_irq_hook\n";
    source << "leaq irq_context(%rip), %rdi\n";
    source << "movl irq_buffer(%rip), %eax\n";
    source << "andl $0x1FFFFFFF, %eax\n";
    source << "leaq ram(%rip), %rsi\n";
    source << "addq %rax, %rsi\n";
    source << "mov $12, %ecx\n";
    source << "rep movsl\n";
    source << "movl $0, 8(%r12)\n";
    source << "ret\n";
    source << "bios_copy_memory:\n";
    source << "movl 16(%r12), %eax\n";
    source << "movl %eax, 8(%r12)\n";
    source << "andl $0x1FFFFFFF, %eax\n";
    source << "movl 20(%r12), %edx\n";
    source << "andl $0x1FFFFFFF, %edx\n";
    source << "movl 24(%r12), %ecx\n";
    source << "cmpl $0x200000, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "cmpl $0x200000, %edx\n";
    source << "jae memory_fault_exit\n";
    source << "cmpl $0x200000, %ecx\n";
    source << "ja memory_fault_exit\n";
    source << "movl $0x200000, %r8d\n";
    source << "subl %ecx, %r8d\n";
    source << "cmpl %r8d, %eax\n";
    source << "ja memory_fault_exit\n";
    source << "cmpl %r8d, %edx\n";
    source << "ja memory_fault_exit\n";
    source << "testl %ecx, %ecx\n";
    source << "jz bios_copy_memory_done\n";
    source << "leaq ram(%rip), %r8\n";
    source << "addq %rax, %r8\n";
    source << "leaq ram(%rip), %r9\n";
    source << "addq %rdx, %r9\n";
    source << "cmpl %edx, %eax\n";
    source << "jbe bios_copy_memory_forward\n";
    source << "movl %edx, %r10d\n";
    source << "addl %ecx, %r10d\n";
    source << "cmpl %r10d, %eax\n";
    source << "jae bios_copy_memory_forward\n";
    source << "decl %ecx\n";
    source << "bios_copy_memory_backward:\n";
    source << "movb (%r9,%rcx), %dl\n";
    source << "movb %dl, (%r8,%rcx)\n";
    source << "decl %ecx\n";
    source << "jns bios_copy_memory_backward\n";
    source << "jmp bios_copy_memory_done\n";
    source << "bios_copy_memory_forward:\n";
    source << "xorl %r10d, %r10d\n";
    source << "bios_copy_memory_forward_loop:\n";
    source << "movb (%r9,%r10), %dl\n";
    source << "movb %dl, (%r8,%r10)\n";
    source << "incl %r10d\n";
    source << "cmpl %ecx, %r10d\n";
    source << "jb bios_copy_memory_forward_loop\n";
    source << "bios_copy_memory_done:\n";
    source << "ret\n";
    source << "bios_zero_memory:\n";
    source << "movl 16(%r12), %eax\n";
    source << "movl %eax, 8(%r12)\n";
    source << "andl $0x1FFFFFFF, %eax\n";
    source << "movl 20(%r12), %ecx\n";
    source << "cmpl $0x200000, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "movl $0x200000, %edx\n";
    source << "subl %eax, %edx\n";
    source << "cmpl %edx, %ecx\n";
    source << "ja memory_fault_exit\n";
    source << "leaq ram(%rip), %rdi\n";
    source << "addq %rax, %rdi\n";
    source << "xorl %eax, %eax\n";
    source << "rep stosb\n";
    source << "ret\n";
    source << "bios_fill_memory:\n";
    source << "movl 16(%r12), %eax\n";
    source << "movl %eax, 8(%r12)\n";
    source << "andl $0x1FFFFFFF, %eax\n";
    source << "movl 24(%r12), %ecx\n";
    source << "cmpl $0x200000, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "movl $0x200000, %edx\n";
    source << "subl %eax, %edx\n";
    source << "cmpl %edx, %ecx\n";
    source << "ja memory_fault_exit\n";
    source << "leaq ram(%rip), %rdi\n";
    source << "addq %rax, %rdi\n";
    source << "movb 20(%r12), %al\n";
    source << "rep stosb\n";
    source << "ret\n";
    source << "bios_random:\n";
    source << "movl bios_random_seed(%rip), %eax\n";
    source << "imull $0x41C64E6D, %eax, %eax\n";
    source << "addl $0x3039, %eax\n";
    source << "movl %eax, bios_random_seed(%rip)\n";
    source << "shrl $16, %eax\n";
    source << "andl $0x7FFF, %eax\n";
    source << "movl %eax, 8(%r12)\n";
    source << "ret\n";
    source << "bios_srand:\n";
    source << "movl 16(%r12), %eax\n";
    source << "movl %eax, bios_random_seed(%rip)\n";
    source << "movl $0, 8(%r12)\n";
    source << "ret\n";
    source << "bios_strlen:\n";
    source << "movl 16(%r12), %eax\n";
    source << "andl $0x1FFFFFFF, %eax\n";
    source << "cmpl $0x200000, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "leaq ram(%rip), %rdi\n";
    source << "addq %rax, %rdi\n";
    source << "movl $0x200000, %edx\n";
    source << "subl %eax, %edx\n";
    source << "xorl %eax, %eax\n";
    source << "bios_strlen_loop:\n";
    source << "cmpl %edx, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "cmpb $0, (%rdi,%rax)\n";
    source << "je bios_strlen_done\n";
    source << "incl %eax\n";
    source << "jmp bios_strlen_loop\n";
    source << "bios_strlen_done:\n";
    source << "movl %eax, 8(%r12)\n";
    source << "ret\n";
    source << "bios_copy_string:\n";
    source << "movl 20(%r12), %edx\n";
    source << "andl $0x1FFFFFFF, %edx\n";
    source << "cmpl $0x200000, %edx\n";
    source << "jae memory_fault_exit\n";
    source << "leaq ram(%rip), %r9\n";
    source << "addq %rdx, %r9\n";
    source << "movl $0, %r10d\n";
    source << "bios_copy_string_scan:\n";
    source << "movb (%r9,%r10), %al\n";
    source << "incl %r10d\n";
    source << "testb %al, %al\n";
    source << "jz bios_copy_string_found\n";
    source << "movl %edx, %eax\n";
    source << "addl %r10d, %eax\n";
    source << "cmpl $0x200000, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "jmp bios_copy_string_scan\n";
    source << "bios_copy_string_found:\n";
    source << "movl 24(%r12), %r11d\n";
    source << "movl %r10d, 24(%r12)\n";
    source << "call bios_copy_memory\n";
    source << "movl %r11d, 24(%r12)\n";
    source << "ret\n";
    source << "bios_compare_strings:\n";
    source << "movl 24(%r12), %ecx\n";
    source << "jmp bios_compare_strings_bounded\n";
    source << "bios_compare_strings_unbounded:\n";
    source << "movl $0x200000, %ecx\n";
    source << "bios_compare_strings_bounded:\n";
    source << "movl 16(%r12), %r8d\n";
    source << "andl $0x1FFFFFFF, %r8d\n";
    source << "movl 20(%r12), %r9d\n";
    source << "andl $0x1FFFFFFF, %r9d\n";
    source << "movl $0, 8(%r12)\n";
    source << "testl %ecx, %ecx\n";
    source << "jz bios_compare_strings_done\n";
    source << "leaq ram(%rip), %r10\n";
    source << "leaq ram(%rip), %r11\n";
    source << "addq %r8, %r10\n";
    source << "addq %r9, %r11\n";
    source << "bios_compare_strings_loop:\n";
    source << "cmpl $0x200000, %r8d\n";
    source << "jae memory_fault_exit\n";
    source << "cmpl $0x200000, %r9d\n";
    source << "jae memory_fault_exit\n";
    source << "movzbl (%r10), %eax\n";
    source << "movzbl (%r11), %edx\n";
    source << "subl %edx, %eax\n";
    source << "jnz bios_compare_strings_result\n";
    source << "testl %edx, %edx\n";
    source << "jz bios_compare_strings_done\n";
    source << "incl %r8d\n";
    source << "incl %r9d\n";
    source << "incq %r10\n";
    source << "incq %r11\n";
    source << "decl %ecx\n";
    source << "jnz bios_compare_strings_loop\n";
    source << "jmp bios_compare_strings_done\n";
    source << "bios_compare_strings_result:\n";
    source << "movl %eax, 8(%r12)\n";
    source << "bios_compare_strings_done:\n";
    source << "ret\n";
    source << "bios_save_regs:\n";
    source << "movl 16(%r12), %eax\n";
    source << "movl %eax, %ebx\n";
    source << "andl $0x1FFFFFFF, %ebx\n";
    source << "testl $3, %ebx\n";
    source << "jne unsupported_jump_exit\n";
    source << "cmpl $2097152-48, %ebx\n";
    source << "ja unsupported_jump_exit\n";
    source << "leaq ram(%rip), %rdi\n";
    source << "addq %rbx, %rdi\n";
    source << "movl 124(%r12), %eax\nmovl %eax, 0(%rdi)\n";
    source << "movl 116(%r12), %eax\nmovl %eax, 4(%rdi)\n";
    source << "movl 120(%r12), %eax\nmovl %eax, 8(%rdi)\n";
    source << "movl 64(%r12), %eax\nmovl %eax, 12(%rdi)\n";
    source << "movl 68(%r12), %eax\nmovl %eax, 16(%rdi)\n";
    source << "movl 72(%r12), %eax\nmovl %eax, 20(%rdi)\n";
    source << "movl 76(%r12), %eax\nmovl %eax, 24(%rdi)\n";
    source << "movl 80(%r12), %eax\nmovl %eax, 28(%rdi)\n";
    source << "movl 84(%r12), %eax\nmovl %eax, 32(%rdi)\n";
    source << "movl 88(%r12), %eax\nmovl %eax, 36(%rdi)\n";
    source << "movl 92(%r12), %eax\nmovl %eax, 40(%rdi)\n";
    source << "movl 112(%r12), %eax\nmovl %eax, 44(%rdi)\n";
    source << "movl $0, %edi\n";
    source << "movl 16(%r12), %esi\n";
    source << "movl 124(%r12), %edx\n";
    source << "movl 116(%r12), %ecx\n";
    source << "movl 112(%r12), %r8d\n";
    source << "call anyps1_host_loop_trace_irq_hook\n";
    source << "movl $0, 8(%r12)\n";
    source << "movl 124(%r12), %eax\n";
    source << "jmp indirect_jump\n";
    auto emit_unsupported_stub = [&](std::uint32_t instruction) {
        const UnsupportedInstruction unsupported =
            classify_unsupported_instruction(instruction);
        source << "jmp "
               << instruction_family_source_name(unsupported.name)
               << "\n";
    };

    auto emit_schedule_load = [&](std::uint32_t rt) {
        source << "movl %edx, pending_load_value(%rip)\n";
        source << "movb $" << rt << ", pending_load_register(%rip)\n";
        source << "movb $1, pending_load_valid(%rip)\n";
    };

    auto emit_normal_body = [&](std::uint32_t address, std::uint32_t instruction) {
        const MipsInstructionIr* planned_instruction =
            find_native_instruction(lowering_ir, address);
        const MipsInstructionIr parsed_instruction =
            planned_instruction == nullptr
                ? build_mips_instruction_ir(address, instruction)
                : *planned_instruction;
        const MipsInstructionIr& ir = parsed_instruction;
        if (ir.kind == MipsInstructionKind::Nop) return;
        const std::uint32_t opcode = instruction >> 26;
        const std::uint32_t rs = (instruction >> 21) & 31u;
        const std::uint32_t rt = (instruction >> 16) & 31u;
        const std::uint32_t rd = (instruction >> 11) & 31u;
        const std::uint32_t shamt = (instruction >> 6) & 31u;
        const std::uint32_t immediate = instruction & 0xFFFFu;
        const std::uint32_t special = instruction & 63u;
        if (opcode == 0) {
            if (instruction == 0) return;
            if (special == 0x00) {
                source << "movl " << rt * 4 << "(%r12), %eax\nshll $" << shamt << ", %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x02) {
                source << "movl " << rt * 4 << "(%r12), %eax\nshrl $" << shamt << ", %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x03) {
                source << "movl " << rt * 4 << "(%r12), %eax\nsarl $" << shamt << ", %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x04) {
                source << "movl " << rs * 4 << "(%r12), %ecx\nmovl " << rt * 4 << "(%r12), %eax\nshll %cl, %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x06) {
                source << "movl " << rs * 4 << "(%r12), %ecx\nmovl " << rt * 4 << "(%r12), %eax\nshrl %cl, %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x07) {
                source << "movl " << rs * 4 << "(%r12), %ecx\nmovl " << rt * 4 << "(%r12), %eax\nsarl %cl, %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x20) {
                source << "movl " << rs * 4 << "(%r12), %eax\naddl " << rt * 4 << "(%r12), %eax\njo overflow_exit\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x21) {
                source << "movl " << rs * 4 << "(%r12), %eax\naddl " << rt * 4 << "(%r12), %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x22) {
                source << "movl " << rs * 4 << "(%r12), %eax\nsubl " << rt * 4 << "(%r12), %eax\njo overflow_exit\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x23) {
                source << "movl " << rs * 4 << "(%r12), %eax\nsubl " << rt * 4 << "(%r12), %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x24) {
                source << "movl " << rs * 4 << "(%r12), %eax\nandl " << rt * 4 << "(%r12), %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x25) {
                source << "movl " << rs * 4 << "(%r12), %eax\norl " << rt * 4 << "(%r12), %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x26) {
                source << "movl " << rs * 4 << "(%r12), %eax\nxorl " << rt * 4 << "(%r12), %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x27) {
                source << "movl " << rs * 4 << "(%r12), %eax\norl " << rt * 4 << "(%r12), %eax\nnotl %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x2A) {
                source << "movl " << rs * 4 << "(%r12), %eax\ncmpl " << rt * 4 << "(%r12), %eax\nsetl %al\nmovzbl %al, %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x2B) {
                source << "movl " << rs * 4 << "(%r12), %eax\ncmpl " << rt * 4 << "(%r12), %eax\nsetb %al\nmovzbl %al, %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x18) {
                source << "movl " << rs * 4 << "(%r12), %eax\nmovl " << rt * 4 << "(%r12), %ecx\ncltd\nimull %ecx\nmovl %eax, 128(%r12)\nmovl %edx, 132(%r12)\n";
            } else if (special == 0x19) {
                source << "movl " << rs * 4 << "(%r12), %eax\nmovl " << rt * 4 << "(%r12), %ecx\nxorl %edx, %edx\nmull %ecx\nmovl %eax, 128(%r12)\nmovl %edx, 132(%r12)\n";
            } else if (special == 0x1A || special == 0x1B) {
                source << "movl " << rs * 4 << "(%r12), %eax\nmovl " << rt * 4 << "(%r12), %ecx\ntestl %ecx, %ecx\nje divide_zero_exit\n";
                if (special == 0x1B) source << "xorl %edx, %edx\ndivl %ecx\n";
                else source << "cltd\nidivl %ecx\n";
                source << "movl %eax, 128(%r12)\nmovl %edx, 132(%r12)\n";
            } else if (special == 0x10) {
                source << "movl 132(%r12), %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x11) {
                source << "movl " << rs * 4 << "(%r12), %eax\nmovl %eax, 132(%r12)\n";
            } else if (special == 0x12) {
                source << "movl 128(%r12), %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x13) {
                source << "movl " << rs * 4 << "(%r12), %eax\nmovl %eax, 128(%r12)\n";
            } else if (special == 0x08 || special == 0x09) {
                if (special == 0x08) {
                    source << "movl " << rs * 4 << "(%r12), %eax\n";
                } else {
                    source << "movl $" << address << ", trace_source_pc(%rip)\n";
                    source << "movl $" << rs << ", trace_target_register(%rip)\n";
                    source << "movl " << rs * 4 << "(%r12), %eax\n";
                    source << "movl %eax, trace_target_value(%rip)\n";
                    source << "movl native_call_depth(%rip), %eax\n";
                    source << "movl %eax, trace_stack_depth(%rip)\n";
                    source << "movl " << rs * 4 << "(%r12), %eax\n";
                    source << "movl $" << address + 8 << ", " << rd * 4 << "(%r12)\n";
                }
                source << "movl " << rs * 4 << "(%r12), %eax\n";
                source << "cmpl $" << load_address << ", %eax\n";
                source << "jb unsupported_jump_exit\n";
                source << "movl %eax, %edx\n";
                source << "subl $" << load_address << ", %edx\n";
                source << "cmpl $" << file_size << ", %edx\n";
                source << "jae unsupported_jump_exit\n";
            } else if (special == 0x0C) {
                source << "cmpl $0, 16(%r12)\n";
                source << "jne .Lsyscall_nonexit_" << std::hex << address
                       << std::dec << "\n";
                source << "movl $0x0C, %edi\n";
                source << "movl $" << address << ", %esi\n";
                source << "call anyps1_host_loop_trace_termination\n";
                source << "xor %edi, %edi\nmov $60, %eax\nsyscall\n";
                source << ".Lsyscall_nonexit_" << std::hex << address
                       << std::dec << ":\n";
                source << "cmpl $1, 16(%r12)\n";
                source << "jne .Lsyscall_exit_critical_" << std::hex << address
                       << std::dec << "\n";
                source << "movl cop0+48(%rip), %eax\n";
                source << "andl $0x401, %eax\n";
                source << "cmpl $0x401, %eax\n";
                source << "sete %al\nmovzbl %al, %eax\nmovl %eax, 8(%r12)\n";
                source << "andl $-1026, cop0+48(%rip)\n";
                source << "jmp .Lsyscall_done_" << std::hex << address
                       << std::dec << "\n";
                source << ".Lsyscall_exit_critical_" << std::hex << address
                       << std::dec << ":\n";
                source << "cmpl $2, 16(%r12)\n";
                source << "jne .Lsyscall_unsupported_" << std::hex << address
                       << std::dec << "\n";
                source << "orl $0x401, cop0+48(%rip)\n";
                source << "jmp .Lsyscall_done_" << std::hex << address
                       << std::dec << "\n";
                source << ".Lsyscall_unsupported_" << std::hex << address
                       << std::dec << ":\n";
                source << "movl $0x0C, %edi\n";
                source << "movl $" << address << ", %esi\n";
                source << "call anyps1_host_loop_trace_termination\n";
                source << "mov $17, %edi\nmov $60, %eax\nsyscall\n";
                source << ".Lsyscall_done_" << std::hex << address
                       << std::dec << ":\n";
            } else if (special == 0x0D) {
                source << "movl $0x0D, %edi\n";
                source << "movl $" << address << ", %esi\n";
                source << "call anyps1_host_loop_trace_termination\n";
                source << "mov $17, %edi\nmov $60, %eax\nsyscall\n";
            } else {
                emit_unsupported_stub(instruction);
            }
        } else if (opcode == 0x10) {
            const std::uint32_t cop0_register = rd;
            if (rs == 8 || rs == 12) {
                if (rt <= 3) {
                    source << "movl cop0+48(%rip), %eax\n";
                    source << "testl $1, %eax\n";
                    if ((rt & 1u) == 0u) {
                        source << "je p" << std::hex << ir.target << std::dec << "\n";
                    } else {
                        source << "jne p" << std::hex << ir.target << std::dec << "\n";
                    }
                } else {
                    emit_unsupported_stub(instruction);
                }
            } else if (rs == 0) {
                source << "movl cop0+" << cop0_register * 4 << "(%rip), %eax\n";
                source << "movl %eax, " << rt * 4 << "(%r12)\n";
            } else if (rs == 2) {
                source << "movl cop0+" << cop0_register * 4 << "(%rip), %eax\n";
                source << "movl %eax, " << rt * 4 << "(%r12)\n";
            } else if (rs == 4) {
                source << "movl " << rt * 4 << "(%r12), %eax\n"
                       << "movl %eax, cop0+" << cop0_register * 4 << "(%rip)\n";
            } else if (rs == 6) {
                source << "movl " << rt * 4 << "(%r12), %eax\n"
                       << "movl %eax, cop0+" << cop0_register * 4 << "(%rip)\n";
            } else if (rs == 16) {
                if (special == 0x10) {
                    source << "movl cop0+48(%rip), %eax\n"
                           << "andl $~3, %eax\n"
                           << "movl %eax, cop0+48(%rip)\n";
                } else if (special == 0x01 || special == 0x02 ||
                           special == 0x06 || special == 0x08) {
                    source << "nop\n";
                } else {
                    emit_unsupported_stub(instruction);
                }
            } else {
                emit_unsupported_stub(instruction);
            }
        } else if (opcode == 0x12) {
            const std::uint32_t cop2_rs = rs;
            const std::uint32_t cop2_reg = rd;
            if (cop2_rs == 0) {
                source << "movl gte_data+" << cop2_reg * 4 << "(%rip), %eax\n";
                source << "movl %eax, " << rt * 4 << "(%r12)\n";
            } else if (cop2_rs == 2) {
                source << "movl gte_ctrl+" << cop2_reg * 4 << "(%rip), %eax\n";
                source << "movl %eax, " << rt * 4 << "(%r12)\n";
            } else if (cop2_rs == 4) {
                source << "movl " << rt * 4 << "(%r12), %eax\n";
                source << "movl %eax, gte_data+" << cop2_reg * 4 << "(%rip)\n";
            } else if (cop2_rs == 6) {
                source << "movl " << rt * 4 << "(%r12), %eax\n";
                source << "movl %eax, gte_ctrl+" << cop2_reg * 4 << "(%rip)\n";
            } else if (cop2_rs >= 16) {
                source << "movl $" << instruction << ", %edi\n";
                source << "leaq gte_data(%rip), %rsi\n";
                source << "leaq gte_ctrl(%rip), %rdx\n";
                source << "call anyps1_gte_execute\n";
                source << "testl %eax, %eax\n";
                source << "je unsupported_instruction_exit\n";
            } else if (cop2_rs == 16) {
                switch (instruction) {
                case 0x48C0C000u: // NCLIP
                    source << "movl gte_data+0(%rip), %eax\n";
                    source << "movl gte_data+20(%rip), %ecx\n";
                    source << "imull %ecx\n";
                    source << "movl %eax, %esi\n";
                    source << "movl gte_data+4(%rip), %eax\n";
                    source << "movl gte_data+16(%rip), %ecx\n";
                    source << "imull %ecx\n";
                    source << "subl %eax, %esi\n";
                    source << "movl %esi, gte_data+12(%rip)\n";
                    break;
                case 0x48C0C800u: // OP
                    source << "movl gte_data+0(%rip), %eax\n";
                    source << "movl gte_data+4(%rip), %ecx\n";
                    source << "addl %ecx, %eax\n";
                    source << "movl %eax, gte_data+36(%rip)\n";
                    source << "movl gte_data+8(%rip), %eax\n";
                    source << "movl %eax, gte_data+40(%rip)\n";
                    source << "xorl %eax, %eax\n";
                    source << "movl %eax, gte_data+44(%rip)\n";
                    break;
                case 0x48C8D000u: // DPCS
                    source << "movl gte_data+16(%rip), %eax\n";
                    source << "movl gte_data+20(%rip), %ecx\n";
                    source << "movl gte_data+24(%rip), %edx\n";
                    source << "movl %eax, gte_data+36(%rip)\n";
                    source << "movl %ecx, gte_data+40(%rip)\n";
                    source << "movl %edx, gte_data+44(%rip)\n";
                    break;
                case 0x48C8D800u: // INTPL
                    source << "movl gte_data+16(%rip), %eax\n";
                    source << "addl gte_data+36(%rip), %eax\n";
                    source << "movl %eax, gte_data+36(%rip)\n";
                    source << "movl gte_data+20(%rip), %eax\n";
                    source << "addl gte_data+40(%rip), %eax\n";
                    source << "movl %eax, gte_data+40(%rip)\n";
                    source << "movl gte_data+24(%rip), %eax\n";
                    source << "addl gte_data+44(%rip), %eax\n";
                    source << "movl %eax, gte_data+44(%rip)\n";
                    break;
                case 0x48C8E000u: // MVMVA
                    source << "movl gte_data+0(%rip), %eax\n";
                    source << "movl gte_data+4(%rip), %ecx\n";
                    source << "movl gte_data+8(%rip), %edx\n";
                    source << "sarl $12, %eax\n";
                    source << "sarl $12, %ecx\n";
                    source << "sarl $12, %edx\n";
                    source << "addl %ecx, %eax\n";
                    source << "addl %edx, %eax\n";
                    source << "shll $12, %eax\n";
                    source << "movl %eax, gte_data+36(%rip)\n";
                    source << "movl %eax, gte_data+40(%rip)\n";
                    source << "movl %eax, gte_data+44(%rip)\n";
                    break;
                case 0x48C8E800u: // SQR
                    source << "movl gte_data+0(%rip), %eax\n";
                    source << "imull %eax\n";
                    source << "movl %eax, gte_data+36(%rip)\n";
                    source << "movl gte_data+4(%rip), %eax\n";
                    source << "imull %eax\n";
                    source << "movl %eax, gte_data+40(%rip)\n";
                    source << "movl gte_data+8(%rip), %eax\n";
                    source << "imull %eax\n";
                    source << "movl %eax, gte_data+44(%rip)\n";
                    break;
                case 0x48C8F000u: // RTV0
                    source << "movl gte_data+0(%rip), %eax\n";
                    source << "movl gte_data+4(%rip), %ecx\n";
                    source << "movl gte_data+8(%rip), %edx\n";
                    source << "sarl $12, %eax\n";
                    source << "sarl $12, %ecx\n";
                    source << "sarl $12, %edx\n";
                    source << "addl gte_ctrl+48(%rip), %eax\n";
                    source << "addl gte_ctrl+52(%rip), %ecx\n";
                    source << "addl gte_ctrl+56(%rip), %edx\n";
                    source << "shll $12, %eax\n";
                    source << "shll $12, %ecx\n";
                    source << "shll $12, %edx\n";
                    source << "movl %eax, gte_data+36(%rip)\n";
                    source << "movl %ecx, gte_data+40(%rip)\n";
                    source << "movl %edx, gte_data+44(%rip)\n";
                    break;
                default:
                    emit_unsupported_stub(instruction);
                }
            } else {
                emit_unsupported_stub(instruction);
            }
        } else if (opcode == 0x11) {
            const std::uint32_t cop1_rs = rs;
            const std::uint32_t cop1_fd = rd;
            if (cop1_rs == 0) {
                source << "movl fregs+" << cop1_fd * 4 << "(%rip), %eax\n";
                source << "movl %eax, " << rt * 4 << "(%r12)\n";
            } else if (cop1_rs == 2) {
                source << "movl fpcsr(%rip), %eax\n";
                source << "movl %eax, " << rt * 4 << "(%r12)\n";
            } else if (cop1_rs == 4) {
                source << "movl " << rt * 4 << "(%r12), %eax\n";
                source << "movl %eax, fregs+" << cop1_fd * 4 << "(%rip)\n";
            } else if (cop1_rs == 6) {
                source << "movl " << rt * 4 << "(%r12), %eax\n";
                source << "movl %eax, fpcsr(%rip)\n";
            } else if (cop1_rs == 16) {
                const std::uint32_t ft = rt;
                const std::uint32_t fs = rd;
                const std::uint32_t fd = shamt;
                if (special == 0) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "addss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 1) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "subss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 2) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "mulss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 3) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "divss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 4) {
                    source << "sqrtss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 5) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "andl $0x7FFFFFFF, %eax\n";
                    source << "movd %xmm0, %eax\n";
                    source << "andl $0x7FFFFFFF, %eax\n";
                    source << "movd %eax, %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 6) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 7) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "movd %xmm0, %eax\n";
                    source << "xorl $0x80000000, %eax\n";
                    source << "movd %eax, %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 12) {
                    source << "roundss $0, fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "cvttss2si %xmm0, %eax\n";
                    source << "movl %eax, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 13) {
                    source << "cvttss2si fregs+" << fs * 4 << "(%rip), %eax\n";
                    source << "movl %eax, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 14) {
                    source << "roundss $2, fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "cvttss2si %xmm0, %eax\n";
                    source << "movl %eax, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 15) {
                    source << "roundss $1, fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "cvttss2si %xmm0, %eax\n";
                    source << "movl %eax, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 5) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "andl $0x7FFFFFFF, %eax\n";
                    source << "movd %xmm0, %eax\n";
                    source << "andl $0x7FFFFFFF, %eax\n";
                    source << "movd %eax, %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 6) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 7) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "movd %xmm0, %eax\n";
                    source << "xorl $0x80000000, %eax\n";
                    source << "movd %eax, %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 12) {
                    source << "roundss $0, fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "cvttss2si %xmm0, %eax\n";
                    source << "movl %eax, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 13) {
                    source << "cvttss2si fregs+" << fs * 4 << "(%rip), %eax\n";
                    source << "movl %eax, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 14) {
                    source << "roundss $2, fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "cvttss2si %xmm0, %eax\n";
                    source << "movl %eax, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 15) {
                    source << "roundss $1, fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "cvttss2si %xmm0, %eax\n";
                    source << "movl %eax, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 0x20) {
                    source << "cvttss2si fregs+" << fs * 4 << "(%rip), %eax\n";
                    source << "movl %eax, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 0x24) {
                    source << "movl fregs+" << fs * 4 << "(%rip), %eax\n";
                    source << "cvtsi2ss %eax, %xmm0\n";
                    source << "movss %xmm0, fregs+" << fd * 4 << "(%rip)\n";
                } else if (special == 0x30) {
                    source << "movl fpcsr(%rip), %eax\n";
                    source << "andl $~1, %eax\n";
                    source << "movl %eax, fpcsr(%rip)\n";
                } else if (special == 0x31) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "comiss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movl fpcsr(%rip), %eax\n";
                    source << "andl $~1, %eax\n";
                    source << "setp %dl\n";
                    source << "movzbl %dl, %edx\n";
                    source << "orl %edx, %eax\n";
                    source << "movl %eax, fpcsr(%rip)\n";
                } else if (special == 0x32) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "comiss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movl fpcsr(%rip), %eax\n";
                    source << "andl $~1, %eax\n";
                    source << "setz %dl\n";
                    source << "movzbl %dl, %edx\n";
                    source << "orl %edx, %eax\n";
                    source << "movl %eax, fpcsr(%rip)\n";
                } else if (special == 0x33) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "comiss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movl fpcsr(%rip), %eax\n";
                    source << "andl $~1, %eax\n";
                    source << "setz %dl\n";
                    source << "setp %cl\n";
                    source << "movzbl %dl, %edx\n";
                    source << "movzbl %cl, %ecx\n";
                    source << "orl %ecx, %edx\n";
                    source << "orl %edx, %eax\n";
                    source << "movl %eax, fpcsr(%rip)\n";
                } else if (special == 0x34) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "comiss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movl fpcsr(%rip), %eax\n";
                    source << "andl $~1, %eax\n";
                    source << "setb %dl\n";
                    source << "movzbl %dl, %edx\n";
                    source << "orl %edx, %eax\n";
                    source << "movl %eax, fpcsr(%rip)\n";
                } else if (special == 0x36) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "comiss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movl fpcsr(%rip), %eax\n";
                    source << "andl $~1, %eax\n";
                    source << "setbe %dl\n";
                    source << "movzbl %dl, %edx\n";
                    source << "orl %edx, %eax\n";
                    source << "movl %eax, fpcsr(%rip)\n";
                } else if (special == 0x35) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "ucomiss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movl fpcsr(%rip), %eax\n";
                    source << "andl $~1, %eax\n";
                    source << "sete %dl\n";
                    source << "movzbl %dl, %edx\n";
                    source << "orl %edx, %eax\n";
                    source << "movl %eax, fpcsr(%rip)\n";
                } else if (special == 0x37) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "ucomiss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movl fpcsr(%rip), %eax\n";
                    source << "andl $~1, %eax\n";
                    source << "setbe %dl\n";
                    source << "movzbl %dl, %edx\n";
                    source << "orl %edx, %eax\n";
                    source << "movl %eax, fpcsr(%rip)\n";
                } else if (special >= 0x38) {
                    source << "movss fregs+" << fs * 4 << "(%rip), %xmm0\n";
                    source << "ucomiss fregs+" << ft * 4 << "(%rip), %xmm0\n";
                    source << "movl fpcsr(%rip), %eax\n";
                    source << "andl $~1, %eax\n";
                    if (special == 0x38) {
                        source << "seto %dl\n";
                    } else if (special == 0x39) {
                        source << "setne %dl\n";
                    } else if (special == 0x3A) {
                        source << "sete %dl\n";
                    } else if (special == 0x3B) {
                        source << "setne %dl\n";
                    } else if (special == 0x3C) {
                        source << "setl %dl\n";
                    } else if (special == 0x3D) {
                        source << "setge %dl\n";
                    } else if (special == 0x3E) {
                        source << "setle %dl\n";
                    } else if (special == 0x3F) {
                        source << "setg %dl\n";
                    } else {
                        source << "movzbl %dl, %edx\n";
                        source << "movl %eax, fpcsr(%rip)\n";
                        emit_unsupported_stub(instruction);
                        return;
                    }
                    source << "movzbl %dl, %edx\n";
                    source << "orl %edx, %eax\n";
                    source << "movl %eax, fpcsr(%rip)\n";
                } else {
                    emit_unsupported_stub(instruction);
                }
            } else {
                emit_unsupported_stub(instruction);
            }
        } else if (opcode == 0x13) {
            const std::uint32_t cop3_register = rd;
            if (rs == 0) {
                source << "movl cop3_data+" << cop3_register * 4 << "(%rip), %eax\n";
                source << "movl %eax, " << rt * 4 << "(%r12)\n";
            } else if (rs == 2) {
                source << "movl cop3_data+" << cop3_register * 4 << "(%rip), %eax\n";
                source << "movl %eax, " << rt * 4 << "(%r12)\n";
            } else if (rs == 4) {
                source << "movl " << rt * 4 << "(%r12), %eax\n";
                source << "movl %eax, cop3_data+" << cop3_register * 4 << "(%rip)\n";
            } else if (rs == 6) {
                source << "movl " << rt * 4 << "(%r12), %eax\n";
                source << "movl %eax, cop3_data+" << cop3_register * 4 << "(%rip)\n";
            } else {
                emit_unsupported_stub(instruction);
            }
        } else if (opcode == 0x0F) {
            source << "movl $" << (immediate << 16) << ", " << rt * 4 << "(%r12)\n";
        } else if (opcode == 0x08) {
            source << "movl " << rs * 4 << "(%r12), %eax\naddl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\njo overflow_exit\nmovl %eax, " << rt * 4 << "(%r12)\n";
        } else if (opcode == 0x09) {
            source << "movl " << rs * 4 << "(%r12), %eax\naddl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\nmovl %eax, " << rt * 4 << "(%r12)\n";
        } else if (opcode == 0x0C) {
            source << "movl " << rs * 4 << "(%r12), %eax\nandl $" << immediate << ", %eax\nmovl %eax, " << rt * 4 << "(%r12)\n";
        } else if (opcode == 0x0D) {
            source << "movl " << rs * 4 << "(%r12), %eax\norl $" << immediate << ", %eax\nmovl %eax, " << rt * 4 << "(%r12)\n";
        } else if (opcode == 0x0E) {
            source << "movl " << rs * 4 << "(%r12), %eax\nxorl $" << immediate << ", %eax\nmovl %eax, " << rt * 4 << "(%r12)\n";
        } else if (opcode == 0x0A) {
            source << "movl " << rs * 4 << "(%r12), %eax\ncmpl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\nsetl %al\nmovzbl %al, %eax\nmovl %eax, " << rt * 4 << "(%r12)\n";
        } else if (opcode == 0x0B) {
            source << "movl " << rs * 4 << "(%r12), %eax\ncmpl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\nsetb %al\nmovzbl %al, %eax\nmovl %eax, " << rt * 4 << "(%r12)\n";
        } else if (opcode == 0x14 || opcode == 0x15 ||
                   opcode == 0x16 || opcode == 0x17) {
            source << "movl " << rs * 4 << "(%r12), %eax\n";
            if (opcode == 0x14 || opcode == 0x15) {
                source << "cmpl " << rt * 4 << "(%r12), %eax\n";
                source << (opcode == 0x14 ? "je " : "jne ");
            } else {
                source << "testl %eax, %eax\n";
                source << (opcode == 0x16 ? "jle " : "jg ");
            }
            const std::int32_t displacement =
                static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) * 4;
            const std::uint32_t target =
                static_cast<std::uint32_t>(
                    static_cast<std::int64_t>(address) + 4 + displacement);
            source << "p" << std::hex << target << std::dec << "\n";
        } else if (opcode == 0x2F) {
            // Host cache operations are folded into native memory protection/state.
        } else if (opcode == 0x20 || opcode == 0x21 || opcode == 0x23 || opcode == 0x24 || opcode == 0x25) {
            const std::uint32_t access_size =
                opcode == 0x20 || opcode == 0x24 ? 1u :
                opcode == 0x21 || opcode == 0x25 ? 2u : 4u;
            source << "movl " << rs * 4 << "(%r12), %eax\n";
            source << "addl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\n";
            source << "movl %eax, %ecx\n";
            source << "andl $0x1FFFFFFF, %ecx\n";
            source << "movl $" << address << ", trace_source_pc(%rip)\n";
            source << "movl %ecx, trace_target_value(%rip)\n";
            source << "cmpl $0x1F800000, %ecx\n";
            source << "jb ram_load_" << std::hex << address << std::dec << "\n";
            source << "cmpl $0x1F800400, %ecx\n";
            source << "jae mmio_load_" << std::hex << address << std::dec << "\n";
            source << "subl $0x1F800000, %ecx\n";
            source << "cmpl $" << (0x401u - access_size) << ", %ecx\n";
            source << "jae memory_fault_exit\n";
            source << "leaq scratchpad(%rip), %rbx\n";
            source << "jmp scratch_load_" << std::hex << address << std::dec << "\n";
            source << "mmio_load_" << std::hex << address << std::dec << ": \n";
            source << "cmpl $0x1FC00000, %ecx\n";
            source << "jb mmio_load_done_" << std::hex << address << std::dec << "_rom_check\n";
            source << "cmpl $0x20000000, %ecx\n";
            source << "jae mmio_load_done_" << std::hex << address << std::dec << "_rom_check\n";
            source << "movl $0, %edx\n";
            source << "movb $" << rt << ", pending_load_register(%rip)\n";
            source << "movb $1, pending_load_valid(%rip)\n";
            source << "jmp mmio_load_done_" << std::hex << address << std::dec << "\n";
            source << "mmio_load_done_" << std::hex << address << std::dec << "_rom_check:\n";
            source << "cmpl $0x1F802000, %ecx\n";
            source << "jae mmio_exit\n";
            source << "cmpl $" << (0x1F802001u - access_size) << ", %ecx\n";
            source << "jae mmio_exit\n";
            source << "subl $0x1F800000, %ecx\n";
            source << "movl %ecx, %edi\n";
            source << "addl $0x1F800000, %edi\n";
            source << "call anyps1_host_loop_mmio_read\n";
            source << "movl %eax, %edx\n";
            source << "movl %edx, pending_load_value(%rip)\n";
            source << "movb $" << rt << ", pending_load_register(%rip)\n";
            source << "movb $1, pending_load_valid(%rip)\n";
            source << "jmp mmio_load_done_" << std::hex << address << std::dec << "\n";
            source << "leaq mmio_state(%rip), %rbx\n";
            source << "andl $0x1FFF, %ecx\n";
            source << "mmio_load_controller_" << std::hex << address << std::dec << ": \n";
            source << "cmpl $0x1040, %ecx\n";
            source << "jb mmio_load_default_" << std::hex << address << std::dec << "\n";
            source << "cmpl $0x1080, %ecx\n";
            source << "jae mmio_load_spu_" << std::hex << address << std::dec << "\n";
            source << "call anyps1_host_loop_controller_state\n";
            source << "movl %eax, %edx\n";
            source << "movl %edx, pending_load_value(%rip)\n";
            source << "movb $" << rt << ", pending_load_register(%rip)\n";
            source << "movb $1, pending_load_valid(%rip)\n";
            source << "jmp mmio_load_done_" << std::hex << address << std::dec << "\n";
            source << "mmio_load_spu_" << std::hex << address << std::dec << ": \n";
            source << "cmpl $0x1C00, %ecx\n";
            source << "jb mmio_load_default_" << std::hex << address << std::dec << "\n";
            source << "cmpl $0x1D80, %ecx\n";
            source << "jae mmio_load_default_" << std::hex << address << std::dec << "\n";
            source << "movl %ecx, %edi\n";
            source << "addl $0x1F800000, %edi\n";
            source << "call anyps1_host_loop_spu_read\n";
            source << "movl %eax, %edx\n";
            source << "movl %edx, pending_load_value(%rip)\n";
            source << "movb $" << rt << ", pending_load_register(%rip)\n";
            source << "movb $1, pending_load_valid(%rip)\n";
            source << "jmp mmio_load_done_" << std::hex << address << std::dec << "\n";
            source << "mmio_load_default_" << std::hex << address << std::dec << ": \n";
            if (opcode == 0x20) source << "movsbl (%rbx,%rcx), %edx\n";
            else if (opcode == 0x21) source << "movswl (%rbx,%rcx), %edx\n";
            else if (opcode == 0x23) source << "movl (%rbx,%rcx), %edx\n";
            else if (opcode == 0x24) source << "movzbl (%rbx,%rcx), %edx\n";
            else source << "movzwl (%rbx,%rcx), %edx\n";
            emit_schedule_load(rt);
            source << "jmp mmio_load_done_" << std::hex << address << std::dec << "\n";
            source << "ram_load_" << std::hex << address << std::dec << ": \n";
            source << "cmpl $0x800000, %ecx\n";
            source << "jae memory_fault_exit\n";
            source << "andl $0x1FFFFF, %ecx\n";
            source << "cmpl $" << (0x200001u - access_size) << ", %ecx\n";
            source << "jae memory_fault_exit\n";
            source << "leaq ram(%rip), %rbx\n";
            source << "scratch_load_" << std::hex << address << std::dec << ": \n";
            if (opcode == 0x20) source << "movsbl (%rbx,%rcx), %edx\n";
            else if (opcode == 0x21) source << "movswl (%rbx,%rcx), %edx\n";
            else if (opcode == 0x23) source << "movl (%rbx,%rcx), %edx\n";
            else if (opcode == 0x24) source << "movzbl (%rbx,%rcx), %edx\n";
            else source << "movzwl (%rbx,%rcx), %edx\n";
            if (trace_ram_address != 0u) {
                source << "cmpl $0x" << std::hex << trace_ram_address
                       << std::dec << ", %ecx\n";
                source << "jne ram_load_trace_done_" << std::hex << address
                       << std::dec << "\n";
                source << "pushq %rdx\n";
                source << "movl $" << address << ", %edi\n";
                source << "movl %ecx, %esi\n";
                source << "movl %edx, %edx\n";
                source << "call anyps1_host_loop_trace_ram_load\n";
                source << "popq %rdx\n";
                source << "ram_load_trace_done_" << std::hex << address
                       << std::dec << ":\n";
            }
            emit_schedule_load(rt);
            source << "mmio_load_done_" << std::hex << address << std::dec << ": \n";
        } else if (opcode == 0x28 || opcode == 0x29 || opcode == 0x2B) {
            const std::uint32_t access_size =
                opcode == 0x28 ? 1u : opcode == 0x29 ? 2u : 4u;
            source << "movl " << rs * 4 << "(%r12), %eax\n";
            source << "addl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\n";
            source << "movl %eax, %ecx\n";
            source << "andl $0x1FFFFFFF, %ecx\n";
            source << "movl $" << address << ", trace_source_pc(%rip)\n";
            source << "movl %ecx, trace_target_value(%rip)\n";
            source << "cmpl $0x1F800000, %ecx\n";
            source << "jb ram_store_" << std::hex << address << std::dec << "\n";
            source << "cmpl $0x1F800400, %ecx\n";
            source << "jae mmio_store_" << std::hex << address << std::dec << "\n";
            source << "subl $0x1F800000, %ecx\n";
            source << "cmpl $" << (0x401u - access_size) << ", %ecx\n";
            source << "jae memory_fault_exit\n";
            source << "leaq scratchpad(%rip), %rbx\n";
            source << "jmp scratch_store_" << std::hex << address << std::dec << "\n";
            source << "mmio_store_" << std::hex << address << std::dec << ": \n";
            source << "cmpl $0x1F802000, %ecx\n";
            source << "jae mmio_exit\n";
            source << "cmpl $" << (0x1F802001u - access_size) << ", %ecx\n";
            source << "jae mmio_exit\n";
            source << "movl %ecx, %r15d\n";
            source << "movl $" << address << ", %edi\n";
            source << "movl %ecx, %esi\n";
            source << "movl " << rt * 4 << "(%r12), %edx\n";
            if (access_size == 1u) source << "andl $0xff, %edx\n";
            else if (access_size == 2u) source << "andl $0xffff, %edx\n";
            source << "movl 124(%r12), %ecx\n";
            source << "call anyps1_host_loop_trace_mmio_store\n";
            source << "movl %r15d, %ecx\n";
            source << "movl %ecx, %edi\n";
            source << "movl " << rt * 4 << "(%r12), %esi\n";
            if (access_size == 1u) source << "andl $0xff, %esi\n";
            else if (access_size == 2u) source << "andl $0xffff, %esi\n";
            source << "leaq ram(%rip), %rdx\n";
            source << "call anyps1_host_loop_mmio_write\n";
            source << "cmpl $0, %eax\n";
            source << "jne host_runtime_exit\n";
            source << "cmpl $0x1F801070, %r15d\n";
            source << "jne mmio_store_done_" << std::hex << address << std::dec << "\n";
            source << "movl " << rt * 4 << "(%r12), %eax\n";
            if (access_size == 1u) source << "andl $0xff, %eax\n";
            else if (access_size == 2u) source << "andl $0xffff, %eax\n";
            source << "andl %eax, irq_last_status(%rip)\n";
            source << "jmp mmio_store_done_" << std::hex << address << std::dec << "\n";
            source << "ram_store_" << std::hex << address << std::dec << ": \n";
            source << "cmpl $0x800000, %ecx\n";
            source << "jae memory_fault_exit\n";
            source << "andl $0x1FFFFF, %ecx\n";
            source << "cmpl $" << (0x200001u - access_size) << ", %ecx\n";
            source << "jae memory_fault_exit\n";
            source << "leaq ram(%rip), %rbx\n";
            source << "scratch_store_" << std::hex << address << std::dec << ": \n";
            if (trace_ram_address != 0u) {
                source << "cmpl $0x" << std::hex << trace_ram_address
                       << std::dec << ", %ecx\n";
                source << "jne ram_trace_done_" << std::hex << address
                       << std::dec << "\n";
                source << "movl $" << address << ", %edi\n";
                source << "movl %ecx, %esi\n";
                source << "movl " << rt * 4 << "(%r12), %edx\n";
                source << "pushq %rcx\n";
                source << "call anyps1_host_loop_trace_ram_store\n";
                source << "popq %rcx\n";
                source << "ram_trace_done_" << std::hex << address
                       << std::dec << ": \n";
            }
            source << "movl " << rt * 4 << "(%r12), %edx\n";
            if (opcode == 0x28) source << "movb %dl, (%rbx,%rcx)\n";
            else if (opcode == 0x29) source << "movw %dx, (%rbx,%rcx)\n";
            else source << "movl %edx, (%rbx,%rcx)\n";
            source << "mmio_store_done_" << std::hex << address << std::dec << ": \n";
        } else if (opcode == 0x32 || opcode == 0x3A) {
            source << "movl " << rs * 4 << "(%r12), %eax\n";
            source << "addl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\n";
            source << "movl %eax, %ecx\n";
            source << "andl $0x1FFFFFFF, %ecx\n";
            source << "cmpl $0x1F800000, %ecx\n";
            source << "jb gte_ram_" << std::hex << address << std::dec << "\n";
            source << "cmpl $0x1F800400, %ecx\n";
            source << "jae mmio_exit\n";
            source << "subl $0x1F800000, %ecx\n";
            source << "leaq scratchpad(%rip), %rbx\n";
            source << "jmp gte_finish_" << std::hex << address << std::dec << "\n";
            source << "gte_ram_" << std::hex << address << std::dec << ": \n";
            source << "cmpl $0x800000, %ecx\n";
            source << "jae memory_fault_exit\n";
            source << "andl $0x1FFFFF, %ecx\n";
            source << "leaq ram(%rip), %rbx\n";
            source << "gte_finish_" << std::hex << address << std::dec << ": \n";
            if (opcode == 0x32) {
                source << "movl (%rbx,%rcx), %eax\n";
                source << "movl %eax, gte_data+" << rt * 4 << "(%rip)\n";
            } else {
                source << "movl gte_data+" << rt * 4 << "(%rip), %eax\n";
                source << "movl %eax, (%rbx,%rcx)\n";
            }
        } else if (opcode == 0x31 || opcode == 0x39) {
            source << "movl " << rs * 4 << "(%r12), %eax\n";
            source << "addl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\n";
            source << "movl %eax, %ecx\n";
            source << "andl $0x1FFFFFFF, %ecx\n";
            source << "cmpl $0x1F800000, %ecx\n";
            source << "jb cop1_ram_" << std::hex << address << std::dec << "\n";
            source << "cmpl $0x1F800400, %ecx\n";
            source << "jae mmio_exit\n";
            source << "subl $0x1F800000, %ecx\n";
            source << "leaq scratchpad(%rip), %rbx\n";
            source << "jmp cop1_finish_" << std::hex << address << std::dec << "\n";
            source << "cop1_ram_" << std::hex << address << std::dec << ": \n";
            source << "cmpl $0x800000, %ecx\n";
            source << "jae memory_fault_exit\n";
            source << "andl $0x1FFFFF, %ecx\n";
            source << "leaq ram(%rip), %rbx\n";
            source << "cop1_finish_" << std::hex << address << std::dec << ": \n";
            if (opcode == 0x31) {
                source << "movss (%rbx,%rcx), %xmm0\n";
                source << "movss %xmm0, fregs+" << rt * 4 << "(%rip)\n";
            } else {
                source << "movss fregs+" << rt * 4 << "(%rip), %xmm0\n";
                source << "movss %xmm0, (%rbx,%rcx)\n";
            }
        } else if (opcode == 0x30 || opcode == 0x33 ||
                   opcode == 0x38 || opcode == 0x3B ||
                   opcode == 0x35 || opcode == 0x36 ||
                   opcode == 0x37 || opcode == 0x3D ||
                   opcode == 0x3E || opcode == 0x3F) {
            source << "movl " << rs * 4 << "(%r12), %eax\n";
            source << "addl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\n";
            source << "andl $0x1FFFFFFF, %eax\n";
            source << "leaq ram(%rip), %rbx\n";
            source << "cmpl $0x200000, %eax\n";
            source << "jae mmio_exit\n";
            if (opcode == 0x30) {
                source << "movl (%rbx,%rax), %eax\n";
                source << "movl %eax, cop0+" << rt * 4 << "(%rip)\n";
            } else if (opcode == 0x35) {
                source << "movq (%rbx,%rax), %xmm0\n";
                source << "movq %xmm0, fregs+" << rt * 4 << "(%rip)\n";
            } else if (opcode == 0x36) {
                source << "movq (%rbx,%rax), %xmm0\n";
                source << "movq %xmm0, gte_data+" << rt * 4 << "(%rip)\n";
            } else if (opcode == 0x37) {
                source << "movq (%rbx,%rax), %xmm0\n";
                source << "movq %xmm0, cop3_data+" << rt * 4 << "(%rip)\n";
            } else if (opcode == 0x33) {
                source << "movl (%rbx,%rax), %eax\n";
                source << "movl %eax, cop3_data+" << rt * 4 << "(%rip)\n";
            } else if (opcode == 0x38) {
                source << "movl cop0+" << rt * 4 << "(%rip), %edx\n";
                source << "movl %edx, (%rbx,%rax)\n";
            } else if (opcode == 0x3B) {
                source << "movl cop3_data+" << rt * 4 << "(%rip), %edx\n";
                source << "movl %edx, (%rbx,%rax)\n";
            } else if (opcode == 0x3D) {
                source << "movq fregs+" << rt * 4 << "(%rip), %xmm0\n";
                source << "movq %xmm0, (%rbx,%rax)\n";
            } else if (opcode == 0x3E) {
                source << "movq gte_data+" << rt * 4 << "(%rip), %xmm0\n";
                source << "movq %xmm0, (%rbx,%rax)\n";
            } else if (opcode == 0x3F) {
                source << "movq cop3_data+" << rt * 4 << "(%rip), %xmm0\n";
                source << "movq %xmm0, (%rbx,%rax)\n";
            } else {
                source << "movl gte_data+" << rt * 4 << "(%rip), %edx\n";
                source << "movl %edx, (%rbx,%rax)\n";
                source << "movl gte_data+" << ((rt + 1u) & 31u) * 4 << "(%rip), %edx\n";
                source << "movl %edx, 4(%rbx,%rax)\n";
            }
        } else if (opcode == 0x22 || opcode == 0x26) {
            // Little-endian PS1 LWL/LWR: merge a word-aligned load
            // according to the effective address alignment.
            source << "movl " << rs * 4 << "(%r12), %eax\n";
            source << "addl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\n";
            source << "movl %eax, %ecx\n";
            source << "andl $0x1FFFFFFF, %ecx\n";
            source << "movl %ecx, %edx\n";
            source << "andl $3, %edx\n";
            source << "andl $~3, %ecx\n";
            source << "movl %ecx, %edi\n";
            source << "cmpl $0x1F800000, %ecx\n";
            source << "jb unaligned_ram_" << std::hex << address << std::dec << "\n";
            source << "cmpl $0x1F800400, %ecx\n";
            source << "jae mmio_exit\n";
            source << "subl $0x1F800000, %edi\n";
            source << "leaq scratchpad(%rip), %rbx\n";
            source << "jmp unaligned_loaded_" << std::hex << address << std::dec << "\n";
            source << "unaligned_ram_" << std::hex << address << std::dec << ": \n";
            source << "cmpl $0x800000, %edi\n";
            source << "jae memory_fault_exit\n";
            source << "andl $0x1FFFFF, %edi\n";
            source << "leaq ram(%rip), %rbx\n";
            source << "unaligned_loaded_" << std::hex << address << std::dec << ": \n";
            source << "movl " << rt * 4 << "(%r12), %esi\n";
            source << "movl (%rbx,%rdi), %eax\n";
            if (opcode == 0x22) {
                source << "cmpl $0, %edx\n";
                source << "je lwl0_" << std::hex << address << std::dec << "\n";
                source << "cmpl $1, %edx\n";
                source << "je lwl1_" << std::hex << address << std::dec << "\n";
                source << "cmpl $2, %edx\n";
                source << "je lwl2_" << std::hex << address << std::dec << "\n";
                source << "movl %eax, %esi\n";
                source << "jmp lwl_done_" << std::hex << address << std::dec << "\n";
                source << "lwl0_" << std::hex << address << std::dec << ": \n";
                source << "shll $24, %eax\n";
                source << "andl $0x00FFFFFF, %esi\n";
                source << "orl %eax, %esi\n";
                source << "jmp lwl_done_" << std::hex << address << std::dec << "\n";
                source << "lwl1_" << std::hex << address << std::dec << ": \n";
                source << "shll $16, %eax\n";
                source << "andl $0x0000FFFF, %esi\n";
                source << "orl %eax, %esi\n";
                source << "jmp lwl_done_" << std::hex << address << std::dec << "\n";
                source << "lwl2_" << std::hex << address << std::dec << ": \n";
                source << "shll $8, %eax\n";
                source << "andl $0x000000FF, %esi\n";
                source << "orl %eax, %esi\n";
                source << "lwl_done_" << std::hex << address << std::dec << ": \n";
            } else {
                source << "cmpl $0, %edx\n";
                source << "je lwr0_" << std::hex << address << std::dec << "\n";
                source << "cmpl $1, %edx\n";
                source << "je lwr1_" << std::hex << address << std::dec << "\n";
                source << "cmpl $2, %edx\n";
                source << "je lwr2_" << std::hex << address << std::dec << "\n";
                source << "shrl $24, %eax\n";
                source << "andl $0xFFFFFF00, %esi\n";
                source << "orl %eax, %esi\n";
                source << "jmp lwr_done_" << std::hex << address << std::dec << "\n";
                source << "lwr0_" << std::hex << address << std::dec << ": \n";
                source << "movl %eax, %esi\n";
                source << "jmp lwr_done_" << std::hex << address << std::dec << "\n";
                source << "lwr1_" << std::hex << address << std::dec << ": \n";
                source << "shrl $8, %eax\n";
                source << "andl $0xFF000000, %esi\n";
                source << "orl %eax, %esi\n";
                source << "jmp lwr_done_" << std::hex << address << std::dec << "\n";
                source << "lwr2_" << std::hex << address << std::dec << ": \n";
                source << "shrl $16, %eax\n";
                source << "andl $0xFFFF0000, %esi\n";
                source << "orl %eax, %esi\n";
                source << "lwr_done_" << std::hex << address << std::dec << ": \n";
            }
            source << "movl %esi, %edx\n";
            emit_schedule_load(rt);
        } else if (opcode == 0x2A || opcode == 0x2E) {
            // Little-endian PS1 SWL/SWR: merge a register into a
            // word-aligned store according to the effective address.
            source << "movl " << rs * 4 << "(%r12), %eax\n";
            source << "addl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\n";
            source << "movl %eax, %ecx\n";
            source << "andl $0x1FFFFFFF, %ecx\n";
            source << "movl %ecx, %edx\n";
            source << "andl $3, %edx\n";
            source << "andl $~3, %ecx\n";
            source << "movl %ecx, %edi\n";
            source << "cmpl $0x1F800000, %ecx\n";
            source << "jb unaligned_store_ram_" << std::hex << address << std::dec << "\n";
            source << "cmpl $0x1F800400, %ecx\n";
            source << "jae mmio_exit\n";
            source << "subl $0x1F800000, %edi\n";
            source << "leaq scratchpad(%rip), %rbx\n";
            source << "jmp unaligned_store_loaded_" << std::hex << address << std::dec << "\n";
            source << "unaligned_store_ram_" << std::hex << address << std::dec << ": \n";
            source << "cmpl $0x800000, %edi\n";
            source << "jae memory_fault_exit\n";
            source << "andl $0x1FFFFF, %edi\n";
            source << "leaq ram(%rip), %rbx\n";
            source << "unaligned_store_loaded_" << std::hex << address << std::dec << ": \n";
            source << "movl " << rt * 4 << "(%r12), %esi\n";
            source << "movl (%rbx,%rdi), %eax\n";
            if (opcode == 0x2A) {
                source << "cmpl $0, %edx\n";
                source << "je swl0_" << std::hex << address << std::dec << "\n";
                source << "cmpl $1, %edx\n";
                source << "je swl1_" << std::hex << address << std::dec << "\n";
                source << "cmpl $2, %edx\n";
                source << "je swl2_" << std::hex << address << std::dec << "\n";
                source << "movl %esi, %eax\n";
                source << "jmp swl_done_" << std::hex << address << std::dec << "\n";
                source << "swl0_" << std::hex << address << std::dec << ": \n";
                source << "andl $0xFFFFFF00, %eax\n";
                source << "movl %esi, %ecx\n";
                source << "shrl $24, %ecx\n";
                source << "orl %ecx, %eax\n";
                source << "jmp swl_done_" << std::hex << address << std::dec << "\n";
                source << "swl1_" << std::hex << address << std::dec << ": \n";
                source << "andl $0xFFFF0000, %eax\n";
                source << "movl %esi, %ecx\n";
                source << "shrl $16, %ecx\n";
                source << "orl %ecx, %eax\n";
                source << "jmp swl_done_" << std::hex << address << std::dec << "\n";
                source << "swl2_" << std::hex << address << std::dec << ": \n";
                source << "andl $0xFF000000, %eax\n";
                source << "movl %esi, %ecx\n";
                source << "shrl $8, %ecx\n";
                source << "orl %ecx, %eax\n";
                source << "swl_done_" << std::hex << address << std::dec << ": \n";
            } else {
                source << "cmpl $0, %edx\n";
                source << "je swr0_" << std::hex << address << std::dec << "\n";
                source << "cmpl $1, %edx\n";
                source << "je swr1_" << std::hex << address << std::dec << "\n";
                source << "cmpl $2, %edx\n";
                source << "je swr2_" << std::hex << address << std::dec << "\n";
                source << "andl $0x00FFFFFF, %eax\n";
                source << "movl %esi, %ecx\n";
                source << "shll $24, %ecx\n";
                source << "orl %ecx, %eax\n";
                source << "jmp swr_done_" << std::hex << address << std::dec << "\n";
                source << "swr0_" << std::hex << address << std::dec << ": \n";
                source << "movl %esi, %eax\n";
                source << "jmp swr_done_" << std::hex << address << std::dec << "\n";
                source << "swr1_" << std::hex << address << std::dec << ": \n";
                source << "andl $0x000000FF, %eax\n";
                source << "movl %esi, %ecx\n";
                source << "shll $8, %ecx\n";
                source << "orl %ecx, %eax\n";
                source << "jmp swr_done_" << std::hex << address << std::dec << "\n";
                source << "swr2_" << std::hex << address << std::dec << ": \n";
                source << "andl $0x0000FFFF, %eax\n";
                source << "movl %esi, %ecx\n";
                source << "shll $16, %ecx\n";
                source << "orl %ecx, %eax\n";
                source << "swr_done_" << std::hex << address << std::dec << ": \n";
            }
            source << "movl %eax, (%rbx,%rdi)\n";
        } else if ((opcode >= 0x30 && opcode <= 0x33) ||
                   (opcode >= 0x38 && opcode <= 0x3B)) {
            emit_unsupported_stub(instruction);
        } else {
            emit_unsupported_stub(instruction);
        }
    };

    std::set<std::uint32_t> emitted_addresses;
    std::uint32_t emitted_instruction_serial = 0;
    auto emit_normal = [&](std::uint32_t address, std::uint32_t instruction) {
        const std::string serial = std::to_string(emitted_instruction_serial++);
        source << "movzbl pending_load_valid(%rip), %eax\n";
        source << "movb %al, previous_load_valid(%rip)\n";
        source << "movzbl pending_load_register(%rip), %eax\n";
        source << "movb %al, previous_load_register(%rip)\n";
        source << "movl pending_load_value(%rip), %eax\n";
        source << "movl %eax, previous_load_value(%rip)\n";
        source << "movb $0, pending_load_valid(%rip)\n";
        emit_normal_body(address, instruction);
        source << "cmpb $0, previous_load_valid(%rip)\n";
        const std::string no_commit =
            "previous_load_skip_" + serial;
        source << "je " << no_commit << "\n";
        source << "movzbl previous_load_register(%rip), %eax\n";
        source << "shll $2, %eax\n";
        source << "movl previous_load_value(%rip), %edx\n";
        source << "movl %edx, (%r12,%rax)\n";
        source << no_commit << ":\n";
        source << "movl $0, 0(%r12)\n";
    };
    auto emit_delay_slot =
        [&](std::uint32_t address, std::uint32_t instruction) {
            source << "cmpb $0, pending_load_valid(%rip)\n";
            source << "je delay_load_commit_done_" << std::hex << address
                   << std::dec << "\n";
            source << "movzbl pending_load_register(%rip), %eax\n";
            source << "shll $2, %eax\n";
            source << "movl pending_load_value(%rip), %edx\n";
            source << "movl %edx, (%r12,%rax)\n";
            source << "delay_load_commit_done_" << std::hex << address
                   << std::dec << ":\n";
            source << "movb $0, pending_load_valid(%rip)\n";
            source << "movb $0, previous_load_valid(%rip)\n";
            emit_normal_body(address, instruction);
            source << "movl $0, 0(%r12)\n";
        };
    std::set<std::uint32_t> emitted_delay_slots;
    bool emitted_dynamic_bios_labels = false;
    auto emit_label_jump = [&](std::uint32_t target) {
        if (emittable_leaders.find(target) != emittable_leaders.end()) {
            source << "jmp p" << std::hex << target << std::dec << "\n";
        } else {
            source << "movl $0, trace_target_register(%rip)\n";
            source << "movl $" << target
                   << ", trace_target_value(%rip)\n";
            source << "movl native_call_depth(%rip), %eax\n";
            source << "movl %eax, trace_stack_depth(%rip)\n";
            source << "jmp unsupported_jump_exit\n";
        }
    };
    for (std::uint32_t address : leaders) {
        if (emittable_leaders.find(address) == emittable_leaders.end()) continue;
        std::uint32_t instruction = 0u;
        if (!read_mips_planned_word(
                plan, data, address, instruction)) {
            continue;
        }
        const std::uint32_t opcode = instruction >> 26;
        const std::uint32_t rs = (instruction >> 21) & 31u;
        const std::uint32_t rt = (instruction >> 16) & 31u;
        const std::uint32_t rd = (instruction >> 11) & 31u;
        const std::uint32_t immediate = instruction & 0xFFFFu;
        source << "p" << std::hex << address << std::dec << ":\n";
        source << "movl $" << address << ", current_guest_pc(%rip)\n";
        if (native_host_loop_required) {
            source << "incl host_frame_counter(%rip)\n";
            source << "cmpl $1024, host_frame_counter(%rip)\n";
            source << "jb host_frame_tick_done_" << std::hex << address << std::dec << "\n";
            source << "movl $0, host_frame_counter(%rip)\n";
            source << "movl $1024, %edi\n";
            source << "call anyps1_host_loop_tick\n";
            source << "testl %eax, %eax\n";
            source << "jne host_shutdown_exit\n";
            source << "leaq ram(%rip), %rdi\n";
            source << "call anyps1_host_loop_pad_update\n";
            source << "testl %eax, %eax\n";
            source << "jne host_runtime_exit\n";
            source << "movl $" << address << ", %edi\n";
            source << "call anyps1_host_loop_trace_guest_pc\n";
            source << "call anyps1_host_loop_trace_dma_state\n";
            source << "call anyps1_host_loop_trace_audio_state\n";
            source << "call anyps1_host_loop_trace_gpu_state\n";
            source << "movl $" << address << ", irq_dispatch_pc(%rip)\n";
            source << "call dispatch_pending_irq\n";
            source << "host_frame_tick_done_" << std::hex << address << std::dec << ":\n";
        }

        if (delay_slots.find(address) != delay_slots.end() &&
            emitted_delay_slots.find(address) == emitted_delay_slots.end()) {
            const MipsInstructionIr ir =
                build_mips_instruction_ir(address, instruction);
            const bool address_is_control =
                ir.kind == MipsInstructionKind::Branch ||
                ir.kind == MipsInstructionKind::Jump ||
                ir.kind == MipsInstructionKind::Jr ||
                ir.kind == MipsInstructionKind::Jalr;
            if (!address_is_control) {
                emit_normal(address, instruction);
                emitted_addresses.insert(address);
            }
            emitted_delay_slots.insert(address);
            if (!address_is_control) {
                emit_label_jump(address + 4);
                continue;
            }
        }
        const MipsInstructionIr ir =
            build_mips_instruction_ir(address, instruction);
        const bool branch = ir.kind == MipsInstructionKind::Branch;
        const bool jump = ir.kind == MipsInstructionKind::Jump;
        const bool jr = ir.kind == MipsInstructionKind::Jr;
        const bool jalr = ir.kind == MipsInstructionKind::Jalr;
        if (branch) {
            const char* condition;
            if (opcode >= 0x10 && opcode <= 0x12) {
                if (opcode == 0x10) source << "testl $1, cop0+48(%rip)\n";
                if (opcode == 0x11) source << "testl $1, fpcsr(%rip)\n";
                if (opcode == 0x12) source << "testl $0x80000000, gte_data+124(%rip)\n";
                condition = (rt & 1u) ? "nz" : "z";
            } else if (opcode == 0x04u || opcode == 0x05u ||
                       opcode == 0x14u || opcode == 0x15u) {
                source << "movl " << rs * 4 << "(%r12), %eax\ncmpl "
                       << rt * 4 << "(%r12), %eax\n";
                condition = (opcode & 1u) ? "ne" : "e";
            } else {
                source << "cmpl $0, " << rs * 4 << "(%r12)\n";
                if (opcode == 1) condition = (rt & 1u) ? "ge" : "l";
                else condition = (opcode & 1u) ? "g" : "le";
            }
            // The slot can change either operand or call host code; keep the
            // decision in a callee-saved native register.
            source << "set" << condition << " %r15b\n";
            source << "cmpb $0, pending_load_valid(%rip)\nje 1f\n";
            source << "movzbl pending_load_register(%rip), %eax\n";
            source << "movl pending_load_value(%rip), %edx\nmovl %edx, (%r12,%rax,4)\n";
            source << "movl $0, 0(%r12)\nmovb $0, pending_load_valid(%rip)\n1:\n";
            if (opcode == 1 && (rt & 16u))
                source << "movl $" << address + 8 << ", 124(%r12)\n";
            if ((opcode >= 0x14 && opcode <= 0x17) ||
                ((opcode == 1 || (opcode >= 0x10 && opcode <= 0x12)) && (rt & 2u))) {
                source << "testb %r15b, %r15b\njnz 1f\n";
                emit_label_jump(address + 8);
                source << "1:\n";
            }
        }
        if (branch || jump || jr || jalr) {
            const std::uint32_t delay_address = address + 4;
            std::uint32_t delay_instruction = 0u;
            if (read_mips_planned_word(
                    plan, data, delay_address, delay_instruction)) {
                if (emitted_addresses.insert(delay_address).second) {
                    emit_delay_slot(delay_address, delay_instruction);
                }
                emitted_delay_slots.insert(delay_address);
            }
        }
        if (branch) {
            const std::int32_t displacement =
                static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) * 4;
            const std::uint32_t branch_target =
                static_cast<std::uint32_t>(static_cast<std::int64_t>(address) + 4 + displacement);
            source << "testb %r15b, %r15b\njz 1f\n";
            emit_label_jump(branch_target);
            source << "1:\n";
            emit_label_jump(address + 8);
        } else if (jump) {
            const std::uint32_t jump_target =
                ((address + 4) & 0xF0000000u) | ((instruction & 0x03FFFFFFu) << 2);
            if (opcode == 0x03) {
                source << "movl $" << address + 8 << ", " << 31 * 4 << "(%r12)\n";
                const Ps1FileCallPlan file_call =
                    map_ps1_file_call(jump_target);
                if (file_call.kind != Ps1FileCallKind::Unsupported) {
                    if (file_call.kind == Ps1FileCallKind::Open) {
                        source << "movl 16(%r12), %eax\n";
                        source << "andl $0x1FFFFFFF, %eax\n";
                        source << "cmpl $0x200000, %eax\n";
                        source << "jae memory_fault_exit\n";
                        source << "leaq ram(%rip), %rdi\n";
                        source << "addq %rax, %rdi\n";
                        source << "movl 20(%r12), %esi\n";
                        source << "movl 24(%r12), %edx\n";
                        source << "mov $" << file_call.linux_syscall << ", %eax\n";
                        source << "syscall\n";
                        source << "movl %eax, 8(%r12)\n";
                    } else if (file_call.kind == Ps1FileCallKind::Read) {
                        source << "movl 16(%r12), %edi\n";
                        source << "movl 20(%r12), %eax\n";
                        source << "andl $0x1FFFFFFF, %eax\n";
                        source << "cmpl $0x200000, %eax\n";
                        source << "jae memory_fault_exit\n";
                        source << "movl 24(%r12), %ecx\n";
                        source << "addl %ecx, %eax\n";
                        source << "jb memory_fault_exit\n";
                        source << "cmpl $0x200000, %eax\n";
                        source << "ja memory_fault_exit\n";
                        source << "movl 20(%r12), %eax\n";
                        source << "leaq ram(%rip), %rbx\n";
                        source << "addq %rax, %rbx\n";
                        source << "movq %rbx, %rsi\n";
                        source << "movl 24(%r12), %edx\n";
                        source << "mov $" << file_call.linux_syscall << ", %eax\n";
                        source << "syscall\n";
                        source << "movl %eax, 8(%r12)\n";
                    } else if (file_call.kind == Ps1FileCallKind::Write) {
                        source << "movl 16(%r12), %edi\n";
                        source << "movl 20(%r12), %eax\n";
                        source << "andl $0x1FFFFFFF, %eax\n";
                        source << "cmpl $0x200000, %eax\n";
                        source << "jae memory_fault_exit\n";
                        source << "movl 24(%r12), %ecx\n";
                        source << "addl %ecx, %eax\n";
                        source << "jb memory_fault_exit\n";
                        source << "cmpl $0x200000, %eax\n";
                        source << "ja memory_fault_exit\n";
                        source << "movl 20(%r12), %eax\n";
                        source << "leaq ram(%rip), %rbx\n";
                        source << "addq %rax, %rbx\n";
                        source << "movq %rbx, %rsi\n";
                        source << "movl 24(%r12), %edx\n";
                        source << "mov $" << file_call.linux_syscall << ", %eax\n";
                        source << "syscall\n";
                        source << "movl %eax, 8(%r12)\n";
                    } else if (file_call.kind == Ps1FileCallKind::Seek) {
                        source << "movl 16(%r12), %edi\n";
                        source << "movl 20(%r12), %esi\n";
                        source << "movl 24(%r12), %edx\n";
                        source << "mov $" << file_call.linux_syscall << ", %eax\n";
                        source << "syscall\n";
                        source << "movl %eax, 8(%r12)\n";
                    } else if (file_call.kind == Ps1FileCallKind::Close) {
                        source << "movl 16(%r12), %edi\n";
                        source << "mov $" << file_call.linux_syscall << ", %eax\n";
                        source << "syscall\n";
                        source << "movl %eax, 8(%r12)\n";
                    }
                } else if (((jump_target & 0xFF000000u) == 0xB0000000u ||
                            (jump_target & 0xFF000000u) == 0xC0000000u)) {
                    source << "movl 36(%r12), %eax\n";
                    if ((jump_target & 0xFF000000u) == 0xB0000000u) {
                        emit_ps1_bios_dispatch(
                            source,
                            0xB0u,
                            [](std::ofstream&, std::uint32_t) {},
                            [](std::ofstream& output,
                               std::uint32_t,
                               std::uint32_t function) {
                                output << "cmpl $0x" << std::hex << function
                                       << std::dec << ", %eax\nje 1f\n";
                            },
                            [](std::ofstream& output, std::uint32_t) {
                                output << "jne unsupported_bios_exit\n";
                            });
                    } else {
                        emit_ps1_bios_dispatch(
                            source,
                            0xC0u,
                            [](std::ofstream&, std::uint32_t) {},
                            [](std::ofstream& output,
                               std::uint32_t,
                               std::uint32_t function) {
                                output << "cmpl $0x" << std::hex << function
                                       << std::dec << ", %eax\nje 1f\n";
                            },
                            [](std::ofstream& output, std::uint32_t) {
                                output << "jne unsupported_bios_exit\n";
                            });
                    }
                    source << "1:\n";
                    if ((jump_target & 0xFF000000u) == 0xB0000000u) {
                        source << "cmpl $0x56, %eax\n";
                        source << "jne 2f\n";
                        source << "movl $0xC0, %edi\n";
                        source << "leaq ram(%rip), %rsi\n";
                        source << "call anyps1_host_loop_bios_table\n";
                        source << "movl %eax, 8(%r12)\n";
                        source << "jmp 3f\n2:\n";
                        source << "cmpl $0x57, %eax\n";
                        source << "jne 4f\n";
                        source << "movl $0xB0, %edi\n";
                        source << "leaq ram(%rip), %rsi\n";
                        source << "call anyps1_host_loop_bios_table\n";
                        source << "movl %eax, 8(%r12)\n";
                        source << "jmp 3f\n4:\n";
                        source << "movl $0, 8(%r12)\n3:\n";
                    } else {
                        source << "movl $0, 8(%r12)\n";
                    }
                    emit_label_jump(address + 8);
                } else if (emittable_leaders.find(jump_target) !=
                           emittable_leaders.end()) {
                    source << "incl native_call_depth(%rip)\n";
                    source << "call p" << std::hex << jump_target << std::dec << "\n";
                } else if (leaders.find(jump_target) != leaders.end()) {
                    source << "incl native_call_depth(%rip)\n";
                    source << "call p" << std::hex << jump_target << std::dec << "\n";
                } else {
                    std::uint32_t target_instruction = 0u;
                    if (read_mips_planned_word(
                            plan, data, jump_target, target_instruction) &&
                        build_mips_instruction_ir(
                            jump_target, target_instruction).supported) {
                        source << "incl native_call_depth(%rip)\n";
                        source << "call p" << std::hex << jump_target << std::dec << "\n";
                    } else {
                        source << "movl $" << address
                               << ", trace_source_pc(%rip)\n";
                        source << "movl $0, trace_target_register(%rip)\n";
                        source << "movl $" << jump_target
                               << ", trace_target_value(%rip)\n";
                        source << "jmp unsupported_jump_exit\n";
                    }
                }
            } else {
                if (emittable_leaders.find(jump_target) !=
                    emittable_leaders.end()) {
                    source << "jmp p" << std::hex << jump_target << std::dec << "\n";
                } else {
                    source << "movl $" << address
                           << ", trace_source_pc(%rip)\n";
                    source << "movl $0, trace_target_register(%rip)\n";
                    source << "movl $" << jump_target
                           << ", trace_target_value(%rip)\n";
                    source << "jmp unsupported_jump_exit\n";
                }
            }
        } else if (jr) {
            if (rs == 31) {
                source << "movl $" << address << ", trace_source_pc(%rip)\n";
                source << "movl $31, trace_target_register(%rip)\n";
                source << "movl 124(%r12), %eax\n";
                source << "movl %eax, trace_target_value(%rip)\n";
                source << "movl native_call_depth(%rip), %eax\n";
                source << "movl %eax, trace_stack_depth(%rip)\n";
                source << "cmpl $0, native_call_depth(%rip)\n";
                source << "je jr_ra_dispatch_" << std::hex << address
                       << std::dec << "\n";
                source << "decl native_call_depth(%rip)\n";
                source << "ret\n";
                source << "jr_ra_dispatch_" << std::hex << address
                       << std::dec << ":\n";
                source << "jmp indirect_jump\n";
            } else {
                source << "movl $" << address << ", trace_source_pc(%rip)\n";
                source << "movl $" << rs << ", trace_target_register(%rip)\n";
                source << "movl " << rs * 4 << "(%r12), %eax\n";
                source << "movl %eax, trace_target_value(%rip)\n";
                source << "movl native_call_depth(%rip), %eax\n";
                source << "movl %eax, trace_stack_depth(%rip)\n";
                source << "movl " << rs * 4 << "(%r12), %eax\n";
                source << "pushq %rax\n";
                std::uint32_t delay_instruction = 0u;
                if (read_mips_planned_word(
                        plan, data, address + 4u, delay_instruction)) {
                    if (emitted_addresses.insert(address + 4u).second) {
                        source << ".globl p" << std::hex << address + 4u
                               << std::dec << "\n";
                        source << "p" << std::hex << address + 4u
                               << std::dec << ": \n";
                        emit_delay_slot(address + 4u, delay_instruction);
                    }
                }
                source << "popq %rax\n";
                source << "cmpl $0xB0, %eax\n";
                source << "je bios_b0_dynamic\n";
                source << "cmpl $0xB0000000, %eax\n";
                source << "je bios_b0_dynamic\n";
                source << "cmpl $0xC0, %eax\n";
                source << "je bios_c0_dynamic\n";
                source << "cmpl $0xC0000000, %eax\n";
                source << "je bios_c0_dynamic\n";
                source << "cmpl $0xA0, %eax\n";
                source << "je bios_a0_dynamic\n";
                source << "cmpl $0xA0000000, %eax\n";
                source << "je bios_a0_dynamic\n";
                source << "cmpl $0xA0000000, %eax\n";
                source << "jb indirect_jump\n";
                source << "cmpl $0xC0000000, %eax\n";
                source << "jae indirect_jump\n";
                source << "movl %eax, %edx\n";
                source << "andl $0x1FFFFFFF, %edx\n";
                source << "cmpl $0x200000, %edx\n";
                source << "jae indirect_jump\n";
                source << "orl $0x80000000, %edx\n";
                source << "movl %edx, %eax\n";
                source << "jmp indirect_jump\n";
                if (!emitted_dynamic_bios_labels) {
                    emitted_dynamic_bios_labels = true;
                source << "bios_b0_dynamic:\n";
                emit_ps1_bios_dispatch(
                    source,
                    0xB0u,
                    [](std::ofstream& output, std::uint32_t) {
                        output << "movl 36(%r12), %ecx\n";
                    },
                    [](std::ofstream& output,
                       std::uint32_t,
                       std::uint32_t function) {
                        output << "cmpl $0x" << std::hex << function
                               << std::dec << ", %ecx\n";
                        if (function == 0x17u) {
                            output << "je bios_irq_return\n";
                        } else if (function == 0x18u) {
                            output << "je bios_irq_reset\n";
                        } else if (function == 0x19u) {
                            output << "je bios_irq_hook\n";
                        } else if (function == 0x12u) {
                            output << "jne 70f\n";
                            output << "movl 16(%r12), %edi\n";
                            output << "movl 20(%r12), %esi\n";
                            output << "movl 24(%r12), %edx\n";
                            output << "movl 28(%r12), %ecx\n";
                            output << "call anyps1_host_loop_pad_init\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n70:\n";
                        } else if (function == 0x13u) {
                            output << "jne 71f\n";
                            output << "call anyps1_host_loop_pad_start\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n71:\n";
                        } else if (function == 0x14u) {
                            output << "jne 72f\n";
                            output << "call anyps1_host_loop_pad_stop\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n72:\n";
                        } else if (function == 0x56u ||
                                   function == 0x57u) {
                            output << "jne 73f\n";
                            output << "movl $0x"
                                   << std::hex
                                   << (function == 0x56u ? 0xC0u : 0xB0u)
                                   << std::dec << ", %edi\n";
                            output << "leaq ram(%rip), %rsi\n";
                            output << "call anyps1_host_loop_bios_table\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n73:\n";
                        } else if (function == 0x32u) {
                            output << "jne 2f\n";
                            output << "leaq ram(%rip), %rdi\n";
                            output << "movl 16(%r12), %esi\n";
                            output << "xorl %edx, %edx\n";
                            output << "call anyps1_host_loop_guest_file_open\n";
                            output << "cmpl $-2, %eax\n";
                            output << "jne 20f\n";
                            output << "movl $-1, %eax\n";
                            output << "20:\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n2:\n";
                        } else if (function == 0x33u) {
                            output << "jne 3f\n";
                            output << "movl 16(%r12), %edi\n";
                            output << "movslq 20(%r12), %rsi\n";
                            output << "movl 24(%r12), %edx\n";
                            output << "call anyps1_host_loop_guest_file_seek\n";
                            output << "cmpl $-2, %eax\n";
                            output << "jne 30f\n";
                            output << "movl $-1, %eax\n";
                            output << "30:\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n3:\n";
                        } else if (function == 0x34u) {
                            output << "jne 4f\n";
                            output << "movl 16(%r12), %edi\n";
                            output << "leaq ram(%rip), %rsi\n";
                            output << "movl 20(%r12), %edx\n";
                            output << "movl 24(%r12), %ecx\n";
                            output << "call anyps1_host_loop_guest_file_read\n";
                            output << "cmpl $-2, %eax\n";
                            output << "jne 40f\n";
                            output << "movl $-1, %eax\n";
                            output << "40:\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n4:\n";
                        } else if (function == 0x35u) {
                            output << "jne 5f\n";
                            output << "movl 16(%r12), %edi\n";
                            output << "leaq ram(%rip), %rsi\n";
                            output << "movl 20(%r12), %edx\n";
                            output << "movl 24(%r12), %ecx\n";
                            output << "call anyps1_host_loop_guest_file_write\n";
                            output << "cmpl $-2, %eax\n";
                            output << "jne 50f\n";
                            output << "movl $-1, %eax\n";
                            output << "50:\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n5:\n";
                        } else if (function == 0x36u) {
                            output << "jne 6f\n";
                            output << "movl 16(%r12), %edi\n";
                            output << "call anyps1_host_loop_guest_file_close\n";
                            output << "cmpl $-2, %eax\n";
                            output << "jne 60f\n";
                            output << "movl $-1, %eax\n";
                            output << "60:\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n6:\n";
                        } else if (function >= 0x07u && function <= 0x0du) {
                            output << "movl $1, 8(%r12)\n";
                            output << "je bios_dynamic_return\n";
                        } else if (function == 0x37u ||
                                   (function >= 0x40u && function <= 0x43u) ||
                                   (function >= 0x12u && function <= 0x16u)) {
                            output << "movl $0, 8(%r12)\n";
                            output << "je bios_dynamic_return\n";
                        } else {
                            output << "je bios_dynamic_return\n";
                        }
                    },
                    [](std::ofstream& output, std::uint32_t) {
                        output << "jmp unsupported_bios_exit\n";
                    });
                source << "bios_a0_dynamic:\n";
                emit_ps1_bios_dispatch(
                    source,
                    0xA0u,
                    [](std::ofstream& output, std::uint32_t) {
                        output << "movl 36(%r12), %ecx\n";
                    },
                    [](std::ofstream& output,
                       std::uint32_t,
                       std::uint32_t function) {
                        output << "cmpl $0x" << std::hex << function
                               << std::dec << ", %ecx\n";
                        output << (function == 0x00u
                                       ? "jne 10f\n"
                                       : function == 0x01u
                                       ? "jne 11f\n"
                                       : function == 0x02u
                                       ? "jne 12f\n"
                                       : function == 0x03u
                                       ? "jne 13f\n"
                                       : function == 0x04u
                                       ? "jne 14f\n"
                                       : function == 0x13u
                                       ? "je bios_save_regs\n"
                                       : function == 0x72u
                                       ? "jne 1f\n"
                                       : function == 0x49u
                                       ? "jne 2f\n"
                                       : function == 0x17u
                                       ? "jne 6f\n"
                                       : function == 0x2Bu
                                       ? "jne 35f\n"
                                       : function == 0x2Fu
                                       ? "jne 36f\n"
                                       : function == 0x30u
                                       ? "jne 37f\n"
                                       : function == 0x2Au
                                       ? "jne 3f\n"
                                       : function == 0x28u
                                       ? "jne 7f\n"
                                       : function == 0x43u
                                       ? "jne 9f\n"
                                       : function == 0x51u
                                       ? "jne 8f\n"
                                       : function == 0x1Bu
                                       ? "jne 38f\n"
                                       : function == 0x18u
                                       ? "jne 5f\n"
                                       : function == 0x19u
                                       ? "jne 4f\n"
                                       : "je bios_dynamic_return\n");
                        if (function == 0x00u) {
                            output << "leaq ram(%rip), %rdi\n";
                            output << "movl 16(%r12), %esi\n";
                            output << "movl 20(%r12), %edx\n";
                            output << "andl $1, %edx\n";
                            output << "call anyps1_host_loop_guest_file_open\n";
                            output << "cmpl $-2, %eax\njne 100f\n";
                            output << "movl $-1, %eax\n100:\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n10:\n";
                        } else if (function == 0x01u) {
                            output << "movl 16(%r12), %edi\n";
                            output << "movslq 20(%r12), %rsi\n";
                            output << "movl 24(%r12), %edx\n";
                            output << "call anyps1_host_loop_guest_file_seek\n";
                            output << "cmpl $-2, %eax\njne 110f\n";
                            output << "movl $-1, %eax\n110:\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n11:\n";
                        } else if (function == 0x02u) {
                            output << "movl 16(%r12), %edi\n";
                            output << "leaq ram(%rip), %rsi\n";
                            output << "movl 20(%r12), %edx\n";
                            output << "movl 24(%r12), %ecx\n";
                            output << "call anyps1_host_loop_guest_file_read\n";
                            output << "cmpl $-2, %eax\njne 120f\n";
                            output << "movl $-1, %eax\n120:\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n12:\n";
                        } else if (function == 0x03u) {
                            output << "movl 16(%r12), %edi\n";
                            output << "leaq ram(%rip), %rsi\n";
                            output << "movl 20(%r12), %edx\n";
                            output << "movl 24(%r12), %ecx\n";
                            output << "call anyps1_host_loop_guest_file_write\n";
                            output << "cmpl $-2, %eax\njne 130f\n";
                            output << "movl $-1, %eax\n130:\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n13:\n";
                        } else if (function == 0x04u) {
                            output << "movl 16(%r12), %edi\n";
                            output << "call anyps1_host_loop_guest_file_close\n";
                            output << "cmpl $-2, %eax\njne 140f\n";
                            output << "movl $-1, %eax\n140:\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n14:\n";
                        } else if (function == 0x72u) {
                            output << "call anyps1_host_loop_remove_cd\n";
                            output << "movl $0, 8(%r12)\n";
                            output << "jmp bios_dynamic_return\n1:\n";
                        } else if (function == 0x49u) {
                            output << "movl $0x1F801810, %edi\n";
                            output << "movl 16(%r12), %esi\n";
                            output << "call anyps1_host_loop_gpu_write\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n2:\n";
                        } else if (function == 0x17u) {
                            output << "call bios_compare_strings_unbounded\n";
                            output << "jmp bios_dynamic_preserve_return\n6:\n";
                        } else if (function == 0x2Au) {
                            output << "jne 3f\n";
                            output << "call bios_copy_memory\n";
                            output << "jmp bios_dynamic_preserve_return\n3:\n";
                        } else if (function == 0x2Bu) {
                            output << "call bios_fill_memory\n";
                            output << "jmp bios_dynamic_preserve_return\n35:\n";
                        } else if (function == 0x2Fu) {
                            output << "call bios_random\n";
                            output << "jmp bios_dynamic_preserve_return\n36:\n";
                        } else if (function == 0x30u) {
                            output << "call bios_srand\n";
                            output << "jmp bios_dynamic_preserve_return\n37:\n";
                        } else if (function == 0x1Bu) {
                            output << "call bios_strlen\n";
                            output << "jmp bios_dynamic_preserve_return\n38:\n";
                        } else if (function == 0x28u) {
                            output << "call bios_zero_memory\n";
                            output << "jmp bios_dynamic_preserve_return\n7:\n";
                        } else if (function == 0x43u) {
                            output << "movl 16(%r12), %eax\n";
                            output << "andl $0x1FFFFFFF, %eax\n";
                            output << "cmpl $0x1ffffd8, %eax\n";
                            output << "ja unsupported_bios_exit\n";
                            output << "leaq ram(%rip), %rdi\n";
                            output << "addq %rax, %rdi\n";
                            output << "movl 20(%r12), %r8d\n";
                            output << "movl 24(%r12), %r9d\n";
                            output << "movl 4(%rdi), %edx\n";
                            output << "movl %edx, 112(%r12)\n";
                            output << "movl 32(%rdi), %edx\n";
                            output << "movl %edx, 116(%r12)\n";
                            output << "movl 36(%rdi), %edx\n";
                            output << "movl %edx, 120(%r12)\n";
                            output << "movl %r8d, 16(%r12)\n";
                            output << "movl %r9d, 20(%r12)\n";
                            output << "movl (%rdi), %eax\n";
                            output << "jmp indirect_jump\n9:\n";
                        } else if (function == 0x51u) {
                            output << "leaq ram(%rip), %rdi\n";
                            output << "movl 16(%r12), %esi\n";
                            output << "movl 20(%r12), %edx\n";
                            output << "movl 24(%r12), %ecx\n";
                            output << "leaq load_exec_state(%rip), %r8\n";
                            output << "call anyps1_host_loop_load_guest_executable\n";
                            output << "testl %eax, %eax\n";
                            output << "jne unsupported_bios_exit\n";
                            output << "movl 4+load_exec_state(%rip), %eax\n";
                            output << "movl %eax, 112(%r12)\n";
                            output << "movl 8+load_exec_state(%rip), %eax\n";
                            output << "movl %eax, 116(%r12)\n";
                            output << "movl load_exec_state(%rip), %eax\n";
                            output << "jmp indirect_jump\n8:\n";
                        } else if (function == 0x18u) {
                            output << "call bios_compare_strings\n";
                            output << "jmp bios_dynamic_preserve_return\n5:\n";
                        } else if (function == 0x19u) {
                            output << "jne 4f\n";
                            output << "call bios_copy_string\n";
                            output << "jmp bios_dynamic_preserve_return\n4:\n";
                        }
                    },
                    [](std::ofstream& output, std::uint32_t) {
                        output << "jmp bios_dynamic_return\n";
                    });
                source << "bios_c0_dynamic:\n";
                emit_ps1_bios_dispatch(
                    source,
                    0xC0u,
                    [](std::ofstream& output, std::uint32_t) {
                        output << "movl 36(%r12), %ecx\n";
                    },
                    [](std::ofstream& output,
                       std::uint32_t,
                       std::uint32_t function) {
                        output << "cmpl $0x" << std::hex << function
                               << std::dec << ", %ecx\n";
                        if (function == 0x0Au) output << "nop\n";
                        output << "movl $0, 8(%r12)\n";
                        output << "je bios_dynamic_return\n";
                    },
                    [](std::ofstream& output, std::uint32_t) {
                        output << "jmp unsupported_bios_exit\n";
                    });
                source << "bios_dynamic_preserve_return:\n";
                source << "movl 124(%r12), %eax\n";
                source << "movl $31, trace_target_register(%rip)\n";
                source << "movl %eax, trace_target_value(%rip)\n";
                source << "jmp indirect_jump\n";
                source << "bios_dynamic_return:\n";
                source << "movl $0, 8(%r12)\n";
                source << "movl 124(%r12), %eax\n";
                source << "movl $31, trace_target_register(%rip)\n";
                source << "movl %eax, trace_target_value(%rip)\n";
                source << "jmp indirect_jump\n";
                }
            }
        } else if (jalr) {
            std::ostringstream suffix;
            suffix << "_" << std::hex << address;
            const std::string b0_label = "bios_b0_jalr" + suffix.str();
            const std::string c0_label = "bios_c0_jalr" + suffix.str();
            const std::string a0_label = "bios_a0_jalr" + suffix.str();
            const std::string return_label = "bios_jalr_return" + suffix.str();
            const std::string preserve_return_label =
                "bios_jalr_preserve_return" + suffix.str();
            const std::string dispatch_label = "jalr_dispatch" + suffix.str();
            source << "movl " << rs * 4 << "(%r12), %eax\n";
            source << "pushq %rax\n";
            std::uint32_t delay_instruction = 0u;
            if (read_mips_planned_word(
                    plan, data, address + 4u, delay_instruction)) {
                if (emitted_addresses.insert(address + 4u).second) {
                    source << ".globl p" << std::hex << address + 4u
                           << std::dec << "\n";
                    source << "p" << std::hex << address + 4u
                           << std::dec << ": \n";
                    emit_delay_slot(address + 4u, delay_instruction);
                }
            }
            source << "popq %rax\n";
            source << "movl $" << address + 8 << ", " << rd * 4 << "(%r12)\n";
            source << "cmpl $0xB0, %eax\n";
            source << "je " << b0_label << "\n";
            source << "cmpl $0xB0000000, %eax\n";
            source << "je " << b0_label << "\n";
            source << "cmpl $0xC0, %eax\n";
            source << "je " << c0_label << "\n";
            source << "cmpl $0xC0000000, %eax\n";
            source << "je " << c0_label << "\n";
            source << "cmpl $0xA0, %eax\n";
            source << "je " << a0_label << "\n";
            source << "cmpl $0xA0000000, %eax\n";
            source << "je " << a0_label << "\n";
            source << "cmpl $0xA0000000, %eax\n";
            source << "jb " << dispatch_label << "\n";
            source << "cmpl $0xC0000000, %eax\n";
            source << "jae " << dispatch_label << "\n";
            source << "movl %eax, %edx\n";
            source << "andl $0x1FFFFFFF, %edx\n";
            source << "cmpl $0x200000, %edx\n";
            source << "jae " << dispatch_label << "\n";
            source << "orl $0x80000000, %edx\n";
            source << "movl %edx, %eax\n";
            source << "jmp " << dispatch_label << "\n";
            source << b0_label << ":\n";
            emit_ps1_bios_dispatch(
                source,
                0xB0u,
                [](std::ofstream& output, std::uint32_t) {
                    output << "movl 36(%r12), %ecx\n";
                },
                [&return_label, &preserve_return_label](
                    std::ofstream& output,
                    std::uint32_t,
                    std::uint32_t function) {
                    output << "cmpl $0x" << std::hex << function
                           << std::dec << ", %ecx\n";
                    if (function == 0x17u) {
                        output << "je bios_irq_return\n";
                    } else if (function == 0x18u) {
                        output << "je bios_irq_reset\n";
                    } else if (function == 0x19u) {
                        output << "je bios_irq_hook\n";
                    } else if (function == 0x12u) {
                        output << "jne 62f\n";
                        output << "movl 16(%r12), %edi\n";
                        output << "movl 20(%r12), %esi\n";
                        output << "movl 24(%r12), %edx\n";
                        output << "movl 28(%r12), %ecx\n";
                        output << "call anyps1_host_loop_pad_init\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label
                               << "\n62:\n";
                    } else if (function == 0x13u) {
                        output << "jne 63f\n";
                        output << "call anyps1_host_loop_pad_start\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label
                               << "\n63:\n";
                    } else if (function == 0x14u) {
                        output << "jne 64f\n";
                        output << "call anyps1_host_loop_pad_stop\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label
                               << "\n64:\n";
                    } else if (function == 0x56u ||
                               function == 0x57u) {
                        output << "jne 65f\n";
                        output << "movl $0x"
                               << std::hex
                               << (function == 0x56u ? 0xC0u : 0xB0u)
                               << std::dec << ", %edi\n";
                        output << "leaq ram(%rip), %rsi\n";
                        output << "call anyps1_host_loop_bios_table\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label
                               << "\n65:\n";
                    } else if (function == 0x32u) {
                        output << "jne 12f\n";
                        output << "leaq ram(%rip), %rdi\n";
                        output << "movl 16(%r12), %esi\n";
                        output << "xorl %edx, %edx\n";
                        output << "call anyps1_host_loop_guest_file_open\n";
                        output << "cmpl $-2, %eax\n";
                        output << "jne 22f\n";
                        output << "movl $-1, %eax\n22:\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n12:\n";
                    } else if (function == 0x33u) {
                        output << "jne 13f\n";
                        output << "movl 16(%r12), %edi\n";
                        output << "movslq 20(%r12), %rsi\n";
                        output << "movl 24(%r12), %edx\n";
                        output << "call anyps1_host_loop_guest_file_seek\n";
                        output << "cmpl $-2, %eax\n";
                        output << "jne 23f\n";
                        output << "movl $-1, %eax\n23:\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n13:\n";
                    } else if (function == 0x34u) {
                        output << "jne 14f\n";
                        output << "movl 16(%r12), %edi\n";
                        output << "leaq ram(%rip), %rsi\n";
                        output << "movl 20(%r12), %edx\n";
                        output << "movl 24(%r12), %ecx\n";
                        output << "call anyps1_host_loop_guest_file_read\n";
                        output << "cmpl $-2, %eax\n";
                        output << "jne 24f\n";
                        output << "movl $-1, %eax\n24:\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n14:\n";
                    } else if (function == 0x35u) {
                        output << "jne 15f\n";
                        output << "movl 16(%r12), %edi\n";
                        output << "leaq ram(%rip), %rsi\n";
                        output << "movl 20(%r12), %edx\n";
                        output << "movl 24(%r12), %ecx\n";
                        output << "call anyps1_host_loop_guest_file_write\n";
                        output << "cmpl $-2, %eax\n";
                        output << "jne 25f\n";
                        output << "movl $-1, %eax\n25:\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n15:\n";
                    } else if (function == 0x36u) {
                        output << "jne 16f\n";
                        output << "movl 16(%r12), %edi\n";
                        output << "call anyps1_host_loop_guest_file_close\n";
                        output << "cmpl $-2, %eax\n";
                        output << "jne 26f\n";
                        output << "movl $-1, %eax\n26:\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n16:\n";
                    } else {
                        output << "je " << return_label << "\n";
                    }
                },
                [](std::ofstream& output, std::uint32_t) {
                    output << "jmp unsupported_bios_exit\n";
                });
            source << a0_label << ":\n";
            emit_ps1_bios_dispatch(
                source,
                0xA0u,
                [](std::ofstream& output, std::uint32_t) {
                    output << "movl 36(%r12), %ecx\n";
                },
                [&return_label, &preserve_return_label](
                    std::ofstream& output,
                    std::uint32_t,
                    std::uint32_t function) {
                    output << "cmpl $0x" << std::hex << function
                           << std::dec << ", %ecx\n";
                    if (function == 0x00u) {
                        output << "jne 20f\n";
                        output << "leaq ram(%rip), %rdi\n";
                        output << "movl 16(%r12), %esi\n";
                        output << "movl 20(%r12), %edx\n";
                        output << "andl $1, %edx\n";
                        output << "call anyps1_host_loop_guest_file_open\n";
                        output << "cmpl $-2, %eax\njne 27f\n";
                        output << "movl $-1, %eax\n27:\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n20:\n";
                    } else if (function == 0x01u) {
                        output << "jne 21f\n";
                        output << "movl 16(%r12), %edi\n";
                        output << "movslq 20(%r12), %rsi\n";
                        output << "movl 24(%r12), %edx\n";
                        output << "call anyps1_host_loop_guest_file_seek\n";
                        output << "cmpl $-2, %eax\njne 28f\n";
                        output << "movl $-1, %eax\n28:\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n21:\n";
                    } else if (function == 0x02u) {
                        output << "jne 29f\n";
                        output << "movl 16(%r12), %edi\n";
                        output << "leaq ram(%rip), %rsi\n";
                        output << "movl 20(%r12), %edx\n";
                        output << "movl 24(%r12), %ecx\n";
                        output << "call anyps1_host_loop_guest_file_read\n";
                        output << "cmpl $-2, %eax\njne 30f\n";
                        output << "movl $-1, %eax\n30:\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n29:\n";
                    } else if (function == 0x03u) {
                        output << "jne 31f\n";
                        output << "movl 16(%r12), %edi\n";
                        output << "leaq ram(%rip), %rsi\n";
                        output << "movl 20(%r12), %edx\n";
                        output << "movl 24(%r12), %ecx\n";
                        output << "call anyps1_host_loop_guest_file_write\n";
                        output << "cmpl $-2, %eax\njne 32f\n";
                        output << "movl $-1, %eax\n32:\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n31:\n";
                    } else if (function == 0x04u) {
                        output << "jne 33f\n";
                        output << "movl 16(%r12), %edi\n";
                        output << "call anyps1_host_loop_guest_file_close\n";
                        output << "cmpl $-2, %eax\njne 34f\n";
                        output << "movl $-1, %eax\n34:\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n33:\n";
                    } else if (function == 0x13u) {
                        output << "je bios_save_regs\n";
                    } else if (function == 0x72u) {
                        output << "jne 1f\n";
                        output << "call anyps1_host_loop_remove_cd\n";
                        output << "movl $0, 8(%r12)\n";
                        output << "jmp " << return_label << "\n1:\n";
                    } else if (function == 0x49u) {
                        output << "jne 2f\n";
                        output << "movl $0x1F801810, %edi\n";
                        output << "movl 16(%r12), %esi\n";
                        output << "call anyps1_host_loop_gpu_write\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n2:\n";
                    } else if (function == 0x17u) {
                        output << "jne 6f\n";
                        output << "call bios_compare_strings_unbounded\n";
                        output << "jmp " << preserve_return_label << "\n6:\n";
                    } else if (function == 0x2Au) {
                        output << "jne 3f\n";
                        output << "call bios_copy_memory\n";
                        output << "jmp " << preserve_return_label << "\n3:\n";
                    } else if (function == 0x2Bu) {
                        output << "jne 35f\n";
                        output << "call bios_fill_memory\n";
                        output << "jmp " << preserve_return_label << "\n35:\n";
                    } else if (function == 0x2Fu) {
                        output << "jne 36f\n";
                        output << "call bios_random\n";
                        output << "jmp " << preserve_return_label << "\n36:\n";
                    } else if (function == 0x30u) {
                        output << "jne 37f\n";
                        output << "call bios_srand\n";
                        output << "jmp " << preserve_return_label << "\n37:\n";
                    } else if (function == 0x28u) {
                        output << "jne 7f\n";
                        output << "call bios_zero_memory\n";
                        output << "jmp " << preserve_return_label << "\n7:\n";
                    } else if (function == 0x43u) {
                        output << "jne 9f\n";
                        output << "movl 16(%r12), %eax\n";
                        output << "andl $0x1FFFFFFF, %eax\n";
                        output << "cmpl $0x1ffffd8, %eax\n";
                        output << "ja unsupported_bios_exit\n";
                        output << "leaq ram(%rip), %rdi\n";
                        output << "addq %rax, %rdi\n";
                        output << "movl 20(%r12), %r8d\n";
                        output << "movl 24(%r12), %r9d\n";
                        output << "movl 4(%rdi), %edx\n";
                        output << "movl %edx, 112(%r12)\n";
                        output << "movl 32(%rdi), %edx\n";
                        output << "movl %edx, 116(%r12)\n";
                        output << "movl 36(%rdi), %edx\n";
                        output << "movl %edx, 120(%r12)\n";
                        output << "movl %r8d, 16(%r12)\n";
                        output << "movl %r9d, 20(%r12)\n";
                        output << "movl (%rdi), %eax\n";
                        output << "jmp indirect_jump\n9:\n";
                    } else if (function == 0x51u) {
                        output << "jne 8f\n";
                        output << "leaq ram(%rip), %rdi\n";
                        output << "movl 16(%r12), %esi\n";
                        output << "movl 20(%r12), %edx\n";
                        output << "movl 24(%r12), %ecx\n";
                        output << "leaq load_exec_state(%rip), %r8\n";
                        output << "call anyps1_host_loop_load_guest_executable\n";
                        output << "testl %eax, %eax\n";
                        output << "jne unsupported_bios_exit\n";
                        output << "movl 4+load_exec_state(%rip), %eax\n";
                        output << "movl %eax, 112(%r12)\n";
                        output << "movl 8+load_exec_state(%rip), %eax\n";
                        output << "movl %eax, 116(%r12)\n";
                        output << "movl load_exec_state(%rip), %eax\n";
                        output << "jmp indirect_jump\n8:\n";
                    } else if (function == 0x18u) {
                        output << "jne 5f\n";
                        output << "call bios_compare_strings\n";
                        output << "jmp " << preserve_return_label << "\n5:\n";
                    } else if (function == 0x19u) {
                        output << "jne 4f\n";
                        output << "call bios_copy_string\n";
                        output << "jmp " << preserve_return_label << "\n4:\n";
                    } else {
                        output << "je " << return_label << "\n";
                    }
                },
                [](std::ofstream& output, std::uint32_t) {
                    output << "jmp unsupported_bios_exit\n";
                });
            source << c0_label << ":\n";
            emit_ps1_bios_dispatch(
                source,
                0xC0u,
                [](std::ofstream& output, std::uint32_t) {
                    output << "movl 36(%r12), %ecx\n";
                },
                [&return_label](std::ofstream& output,
                                std::uint32_t,
                                std::uint32_t function) {
                    output << "cmpl $0x" << std::hex << function
                           << std::dec << ", %ecx\nje "
                           << return_label << "\n";
                },
                [](std::ofstream& output, std::uint32_t) {
                    output << "jmp unsupported_bios_exit\n";
                });
            source << preserve_return_label << ":\n";
            emit_label_jump(address + 8);
            source << return_label << ":\n";
            source << "movl $0, 8(%r12)\n";
            emit_label_jump(address + 8);
            source << dispatch_label << ":\n";
            source << "movl $" << address << ", trace_source_pc(%rip)\n";
            source << "movl $" << rs << ", trace_target_register(%rip)\n";
            source << "movl %eax, trace_target_value(%rip)\n";
            source << "movl native_call_depth(%rip), %ecx\n";
            source << "movl %ecx, trace_stack_depth(%rip)\n";
            const std::uint32_t resolved_target =
                resolve_static_indirect_target(
                    data,
                    load_address,
                    file_size,
                    address,
                    rs);
            if (emittable_leaders.find(resolved_target) !=
                emittable_leaders.end()) {
                source << "incl native_call_depth(%rip)\n";
                source << "call p" << std::hex << resolved_target << std::dec << "\n";
                emit_label_jump(address + 8);
            } else {
                source << "incl native_call_depth(%rip)\n";
                source << "call indirect_jump\n";
                emit_label_jump(address + 8);
            }
        } else {
            if (emitted_addresses.insert(address).second) {
                emit_normal(address, instruction);
            }
        }
    }

    source << "leaq diag_completed(%rip), %rsi\n";
    source << "mov $25, %rdx\n";
    source << "call print_diag\n";
    source << "xor %edi, %edi\nmov $60, %eax\nsyscall\n";
    if (!source) throw std::runtime_error("cannot create native lowering assembly");

    source.flush();
    source.close();
    std::vector<std::filesystem::path> assembly_chunks;
    split_leader_assembly(
        assembly,
        std::filesystem::path(options.output),
        assembly_chunks);
    assembly_chunks.insert(assembly_chunks.begin(), assembly);
    ElfWriter::write(assembly_chunks, options.output);
    bool keep_assembly = false;
    keep_assembly = std::getenv("ANYPS1_KEEP_ASSEMBLY") != nullptr;
    if (!keep_assembly) {
        for (std::size_t index = 1u;
             index < assembly_chunks.size();
             ++index) {
            std::filesystem::remove(assembly_chunks[index]);
        }
    }
    std::filesystem::remove(payload);
}

}
