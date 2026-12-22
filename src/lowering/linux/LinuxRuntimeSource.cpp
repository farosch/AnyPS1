#include "lowering/linux/LinuxRuntimeSource.h"
#include "lowering/NativeLoweringCommon.h"
#include "diagnostics/DiagnosticReport.h"
#include "host/BiosTableRuntime.h"
#include "host/NativeHostRuntime.h"
#include "lowering/MipsLowerer.h"
#include "lowering/NativeLoweringIr.h"
#include "lowering/MipsLoweringSupport.h"
#include "lowering/UnsupportedInstructions.h"

#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <ostream>
#include <set>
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

void emit_unsupported_stub(std::ostream& source, std::uint32_t instruction)
{
    const UnsupportedInstruction unsupported =
        classify_unsupported_instruction(instruction);
    source << "jmp " << instruction_family_source_name(unsupported.name) << "\n";
}

void emit_schedule_load(std::ostream& source, std::uint32_t rt)
{
    source << "movl %edx, pending_load_value(%rip)\n";
    source << "movb $" << rt << ", pending_load_register(%rip)\n";
    source << "movb $1, pending_load_valid(%rip)\n";
}

}

void emit_linux_runtime_prelude(
    std::ostream& source,
    const MipsExecutablePlan& plan,
    const std::filesystem::path& payload)
{
    const std::uint32_t file_size = plan.file_size;
    const std::uint32_t load_address = plan.load_address;
    const std::uint32_t initial_pc = plan.initial_pc;
    const std::uint32_t initial_gp = plan.initial_gp;
    const std::uint32_t initial_sp = plan.initial_sp;
    const std::uint32_t payload_ram_offset = plan.payload_ram_offset;
    const std::set<std::uint32_t>& leaders = plan.leaders;
    const std::uint32_t unsupported_count = plan.unsupported_count;
    const std::uint32_t reachable_count = plan.reachable_count;
    const std::uint32_t supported_count = plan.supported_count;
    const std::uint32_t embedded_data_count = plan.embedded_data_count;
    const std::uint32_t unknown_region_count = plan.unknown_region_count;
    const std::uint32_t first_unsupported_address = plan.first_unsupported_address;
    const std::uint32_t first_unsupported_word = plan.first_unsupported_word;
    const std::string& first_unsupported_name = plan.first_unsupported_name;
    const std::uint32_t call_edges = plan.call_edges;
    const std::uint32_t unresolved_indirect_transfers = plan.unresolved_indirect_transfers;
    const std::set<std::string>& unsupported_family_names = plan.unsupported_family_names;
    const std::set<std::uint32_t>& emittable_leaders = plan.emittable_leaders;
    const bool native_host_loop_required = plan.native_host_loop_required;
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
#ifdef ANYPS1_DEBUG_BUILD
    const std::string mode = "json";
#else
    const std::string mode = "summary";
#endif
    DiagnosticReport report{
        TargetPlatform::Linux,
        plan,
        {},
        plan.native_host_loop_required,
    };
    std::string formatted_report =
        format_diagnostic_report(report, mode);
#ifdef ANYPS1_DEBUG_BUILD
    formatted_report =
        "ANYPS1_DEBUG_REPORT=" + formatted_report + "\n";
#endif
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
    source << "native_call_expected_ra:\n.skip 8192\n";
    source << "bios_stub_memory:\n.skip 65536\n";
    source << "bios_dispatch_function:\n.skip 4\n";
    source << "bios_dispatch_vector:\n.skip 4\n";
    source << "bios_event_callback_resume_pc:\n.skip 32\n";
    source << "bios_event_callback_saved_regs:\n.skip 1088\n";
    source << "bios_event_callback_depth:\n.skip 4\n";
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
    for (const auto& [disc, manifest] : plan.disc_manifests) {
        source << "disc_manifest_" << disc << ":.asciz \""
               << escape_assembly_string(manifest) << "\"\n";
    }
    source << ".text\n.globl _start\n_start:\n";
    source << "movq (%rsp), %rdi\n";
    source << "leaq 8(%rsp), %rsi\n";
    source << "call anyps1_log_configure\n";
    source << "testl %eax, %eax\n";
    source << "jne log_configured\n";
    source << "call anyps1_log_configuration_failed\n";
    source << "mov $2, %edi\nmov $60, %eax\nsyscall\n";
    source << "log_configured:\n";
    for (const auto& [disc, manifest] : plan.disc_manifests) {
        source << "movl $" << disc << ", %edi\n";
        source << "leaq disc_manifest_" << disc << "(%rip), %rsi\n";
        source << "movl $" << manifest.size() << ", %edx\n";
        source << "call anyps1_host_loop_install_disc_manifest\n";
        source << "testl %eax, %eax\n";
        source << "jne host_runtime_exit\n";
    }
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
    source << "call anyps1_host_loop_install_fault_diagnostics\n";
    source << "testl %eax, %eax\njne host_runtime_exit\n";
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
    source << "overflow_exit:\n";
    source << "movl $12, %edi\n";
    source << "movl current_guest_pc(%rip), %esi\n";
    source << "movl $0, %edx\n";
    source << "movl $0, %ecx\n";
    source << "movl native_call_depth(%rip), %r8d\n";
    source << "call anyps1_host_loop_trace_runtime_gap\n";
    source << "mov $12, %edi\nmov $60, %eax\nsyscall\n";
    source << "divide_zero_exit:\n";
    source << "movl $11, %edi\n";
    source << "movl current_guest_pc(%rip), %esi\n";
    source << "movl $0, %edx\n";
    source << "movl $0, %ecx\n";
    source << "movl native_call_depth(%rip), %r8d\n";
    source << "call anyps1_host_loop_trace_runtime_gap\n";
    source << "mov $11, %edi\nmov $60, %eax\nsyscall\n";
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
    source << "movl trace_source_pc(%rip), %edi\n";
    source << "movl trace_target_register(%rip), %esi\n";
    source << "movl trace_target_value(%rip), %edx\n";
    source << "leaq regs(%rip), %rcx\n";
    source << "leaq ram(%rip), %r8\n";
    source << "movl trace_stack_depth(%rip), %r9d\n";
    source << "call anyps1_host_loop_trace_indirect_call\n";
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
    source << "mov %rsi, %rdi\n";
    source << "mov %rdx, %rsi\n";
    source << "call anyps1_log_embedded_report\n";
    source << "ret\n";
    source << ".extern anyps1_gte_execute\n";
    source << ".extern anyps1_gte_read_data\n";
    source << ".extern anyps1_gte_write_data\n";
    source << ".extern anyps1_gte_read_control\n";
    source << ".extern anyps1_gte_write_control\n";
    source << ".extern anyps1_host_loop_enter_cpu_exception\n";
    source << ".extern anyps1_host_loop_trace_bios_call\n";
    source << ".extern anyps1_host_loop_trace_bios_result\n";
    source << "bios_event_callback_continue:\n";
    source << "call anyps1_host_loop_take_pending_bios_event_callback\n";
    source << "testl %eax, %eax\n";
    source << "jnz bios_event_callback_dispatch\n";
    source << "cmpl $0, bios_event_callback_depth(%rip)\n";
    source << "je host_runtime_exit\n";
    source << "decl bios_event_callback_depth(%rip)\n";
    source << "movl bios_event_callback_depth(%rip), %r8d\n";
    source << "movq %r8, %r9\n";
    source << "imulq $136, %r9\n";
    source << "leaq regs(%rip), %rdi\n";
    source << "leaq bios_event_callback_saved_regs(%rip), %rsi\n";
    source << "addq %r9, %rsi\n";
    source << "mov $34, %ecx\n";
    source << "rep movsl\n";
    source << "leaq bios_event_callback_resume_pc(%rip), %rsi\n";
    source << "movl (%rsi,%r8,4), %eax\n";
    source << "jmp indirect_jump\n";
    source << "bios_event_callback_dispatch:\n";
    source << "movl $0xfffffffc, 124(%r12)\n";
    source << "jmp indirect_jump\n";
    source << "indirect_jump:\n";
    source << "cmpl $0xfffffffc, %eax\n";
    source << "je bios_event_callback_continue\n";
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
    source << "movb $0, pending_load_valid(%rip)\n";
    source << "movb $0, previous_load_valid(%rip)\n";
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
    source << "movl 4(%rbx), %edi\n";
    source << "movl 116(%r12), %esi\n";
    source << "pushq %r10\n";
    source << "call anyps1_host_loop_select_interrupt_stack\n";
    source << "popq %r10\n";
    source << "interrupt_stack_selected:\n";
    source << "movl %eax, 116(%r12)\n";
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
    source << "pushq %r10\n";
    source << "movl $2, %edi\n";
    source << "movl irq_buffer(%rip), %esi\n";
    source << "movl 124(%r12), %edx\n";
    source << "movl 116(%r12), %ecx\n";
    source << "movl 112(%r12), %r8d\n";
    source << "call anyps1_host_loop_trace_irq_hook\n";
    source << "popq %r10\n";
    source << "incl irq_active(%rip)\n";
    source << "movl $0, native_call_depth(%rip)\n";
    source << "movl $1, 8(%r12)\n";
    source << "incl irq_count(%rip)\n";
    source << "movl irq_count(%rip), %edi\n";
    source << "pushq %r10\n";
    source << "call anyps1_host_loop_trace_irq_entry\n";
    source << "popq %r10\n";
    source << "movl cop0+48(%rip), %eax\n";
    source << "movl %eax, %edx\n";
    source << "andl $-64, %edx\n";
    source << "shll $2, %eax\n";
    source << "andl $60, %eax\n";
    source << "orl %edx, %eax\n";
    source << "movl %eax, cop0+48(%rip)\n";
    source << "movl bios_event_callback_depth(%rip), %r11d\n";
    source << "cmpl $8, %r11d\n";
    source << "jae host_runtime_exit\n";
    source << "leaq bios_event_callback_resume_pc(%rip), %rdi\n";
    source << "movl 124(%r12), %eax\n";
    source << "movl %eax, (%rdi,%r11,4)\n";
    source << "movq %r11, %r9\n";
    source << "imulq $136, %r9\n";
    source << "leaq bios_event_callback_saved_regs(%rip), %rdi\n";
    source << "addq %r9, %rdi\n";
    source << "leaq regs(%rip), %rsi\n";
    source << "mov $34, %ecx\n";
    source << "rep movsl\n";
    source << "incl bios_event_callback_depth(%rip)\n";
    source << "addq $8, %rsp\n";
    source << "movq %rsp, irq_saved_rsp(,%r10,8)\n";
    source << "movl $0xfffffffc, 124(%r12)\n";
    source << "movl $0xfffffffc, %eax\n";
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
    source << "cmpl $0x800000, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "andl $0x1FFFFF, %eax\n";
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
    source << "cmpl $0x800000, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "andl $0x1FFFFF, %eax\n";
    source << "cmpl $0x200000-48, %eax\n";
    source << "ja memory_fault_exit\n";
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
    source << "cmpl $0x800000, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "cmpl $0x800000, %edx\n";
    source << "jae memory_fault_exit\n";
    source << "andl $0x1FFFFF, %eax\n";
    source << "andl $0x1FFFFF, %edx\n";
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
    source << "cmpl $0x800000, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "andl $0x1FFFFF, %eax\n";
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
    source << "cmpl $0x800000, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "andl $0x1FFFFF, %eax\n";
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
    source << "cmpl $0x800000, %eax\n";
    source << "jae memory_fault_exit\n";
    source << "andl $0x1FFFFF, %eax\n";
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
    source << "cmpl $0x800000, %edx\n";
    source << "jae memory_fault_exit\n";
    source << "andl $0x1FFFFF, %edx\n";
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
    source << "cmpl $0x800000, %r8d\n";
    source << "jae memory_fault_exit\n";
    source << "cmpl $0x800000, %r9d\n";
    source << "jae memory_fault_exit\n";
    source << "andl $0x1FFFFF, %r8d\n";
    source << "andl $0x1FFFFF, %r9d\n";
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
    source << "cmpl $0x800000, %ebx\n";
    source << "jae unsupported_jump_exit\n";
    source << "andl $0x1FFFFF, %ebx\n";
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

}

void emit_linux_instruction_body(
    std::ostream& source,
    const MipsExecutablePlan& plan,
    const NativeLoweringIr& lowering_ir,
    std::uint32_t address,
    std::uint32_t instruction,
    const std::vector<WatchedRamRange>& trace_ram_ranges)
{
    const std::uint32_t file_size = plan.file_size;
    const std::uint32_t load_address = plan.load_address;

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
        const bool in_delay_slot =
            plan.delay_slots.find(address) != plan.delay_slots.end();
        const auto emit_overflow_result =
            [&](const std::string& destination) {
                const std::string normal =
                    "arithmetic_normal_" +
                    std::to_string(address);
                const std::string done =
                    "arithmetic_done_" +
                    std::to_string(address);
                source << "jno " << normal << "\n";
                source << "pushq %rax\n";
                source << "leaq cop0(%rip), %rdi\n";
                source << "leaq ram(%rip), %rsi\n";
                source << "movl $" << address << ", %edx\n";
                source << "movl $" << (in_delay_slot ? 1u : 0u)
                       << ", %ecx\n";
                source << "movl $12, %r8d\n";
                source << "call anyps1_host_loop_enter_cpu_exception\n";
                source << "cmpl $0xfffffffc, %eax\n";
                source << "jne 1f\n";
                source << "movl $" << (address + 4u) << ", %eax\n";
                source << "1: addq $8, %rsp\n";
                source << "cmpl $" << (address + 4u) << ", %eax\n";
                source << "je " << normal << "\n";
                source << "jmp indirect_jump\n";
                source << normal << ":\n";
                source << "movl %eax, " << destination << "\n";
                source << done << ":\n";
            };
        const auto emit_watch_condition =
            [&](const std::string& trace_done) {
                for (std::size_t index = 0u;
                     index < trace_ram_ranges.size();
                     ++index) {
                    const std::string next =
                        trace_done + "_" + std::to_string(index);
                    source << "cmpl $0x" << std::hex
                           << trace_ram_ranges[index].first << std::dec
                           << ", %ecx\n";
                    source << "jb " << next << "\n";
                    source << "cmpl $0x" << std::hex
                           << trace_ram_ranges[index].last << std::dec
                           << ", %ecx\n";
                    source << "jbe 2f\n";
                    source << next << ":\n";
                }
                source << "jmp " << trace_done << "\n2:\n";
            };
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
                source << "movl " << rs * 4 << "(%r12), %eax\naddl " << rt * 4 << "(%r12), %eax\n";
                emit_overflow_result(std::to_string(rd * 4) + "(%r12)");
            } else if (special == 0x21) {
                source << "movl " << rs * 4 << "(%r12), %eax\naddl " << rt * 4 << "(%r12), %eax\nmovl %eax, " << rd * 4 << "(%r12)\n";
            } else if (special == 0x22) {
                source << "movl " << rs * 4 << "(%r12), %eax\nsubl " << rt * 4 << "(%r12), %eax\n";
                emit_overflow_result(std::to_string(rd * 4) + "(%r12)");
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
                const std::string divide_nonzero =
                    "divide_nonzero_" + std::to_string(address);
                const std::string divide_done =
                    "divide_done_" + std::to_string(address);
                source << "movl " << rs * 4 << "(%r12), %eax\n";
                source << "movl " << rt * 4 << "(%r12), %ecx\n";
                source << "testl %ecx, %ecx\n";
                source << "jne " << divide_nonzero << "\n";
                source << "movl %eax, %edx\n";
                if (special == 0x1A) {
                    source << "testl %eax, %eax\n";
                    source << "jns 1f\n";
                    source << "movl $1, %eax\n";
                    source << "jmp " << divide_done << "\n";
                    source << "1: movl $-1, %eax\n";
                } else {
                    source << "movl $-1, %eax\n";
                }
                source << "jmp " << divide_done << "\n";
                source << divide_nonzero << ":\n";
                if (special == 0x1A) {
                    source << "cmpl $-1, %ecx\n";
                    source << "jne 2f\n";
                    source << "cmpl $0x80000000, %eax\n";
                    source << "jne 2f\n";
                    source << "xorl %edx, %edx\n";
                    source << "jmp " << divide_done << "\n";
                    source << "2: cltd\nidivl %ecx\n";
                } else {
                    source << "xorl %edx, %edx\ndivl %ecx\n";
                }
                source << divide_done << ":\n";
                source << "movl %eax, 128(%r12)\n";
                source << "movl %edx, 132(%r12)\n";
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
                if (((instruction >> 6u) & 0xFFFFFu) == 0u) {
                    source << "movl $" << address + 4u << ", %eax\n";
                    source << "jmp indirect_jump\n";
                } else {
                    source << "movl $0x0D, %edi\n";
                    source << "movl $" << address << ", %esi\n";
                    source << "call anyps1_host_loop_trace_termination\n";
                    source << "mov $17, %edi\nmov $60, %eax\nsyscall\n";
                }
            } else {
                emit_unsupported_stub(source, instruction);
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
                    emit_unsupported_stub(source, instruction);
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
                    source << "movl cop0+48(%rip), %edx\n"
                           << "movl %edx, %eax\n"
                           << "shrl $2, %eax\n"
                           << "andl $15, %eax\n"
                           << "andl $~15, %edx\n"
                           << "orl %edx, %eax\n"
                           << "movl %eax, cop0+48(%rip)\n";
                } else if (special == 0x01 || special == 0x02 ||
                           special == 0x06 || special == 0x08) {
                    source << "nop\n";
                } else {
                    emit_unsupported_stub(source, instruction);
                }
            } else {
                emit_unsupported_stub(source, instruction);
            }
        } else if (opcode == 0x12) {
            const std::uint32_t cop2_rs = rs;
            const std::uint32_t cop2_reg = rd;
            if (cop2_rs == 0) {
                source << "leaq gte_data(%rip), %rdi\n";
                source << "movl $" << cop2_reg << ", %esi\n";
                source << "call anyps1_gte_read_data\n";
                source << "movl %eax, " << rt * 4 << "(%r12)\n";
            } else if (cop2_rs == 2) {
                source << "leaq gte_ctrl(%rip), %rdi\n";
                source << "movl $" << cop2_reg << ", %esi\n";
                source << "call anyps1_gte_read_control\n";
                source << "movl %eax, " << rt * 4 << "(%r12)\n";
            } else if (cop2_rs == 4) {
                source << "leaq gte_data(%rip), %rdi\n";
                source << "movl $" << cop2_reg << ", %esi\n";
                source << "movl " << rt * 4 << "(%r12), %edx\n";
                source << "call anyps1_gte_write_data\n";
            } else if (cop2_rs == 6) {
                source << "leaq gte_ctrl(%rip), %rdi\n";
                source << "movl $" << cop2_reg << ", %esi\n";
                source << "movl " << rt * 4 << "(%r12), %edx\n";
                source << "call anyps1_gte_write_control\n";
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
                    emit_unsupported_stub(source, instruction);
                }
            } else {
                emit_unsupported_stub(source, instruction);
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
                        emit_unsupported_stub(source, instruction);
                        return;
                    }
                    source << "movzbl %dl, %edx\n";
                    source << "orl %edx, %eax\n";
                    source << "movl %eax, fpcsr(%rip)\n";
                } else {
                    emit_unsupported_stub(source, instruction);
                }
            } else {
                emit_unsupported_stub(source, instruction);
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
                emit_unsupported_stub(source, instruction);
            }
        } else if (opcode == 0x0F) {
            source << "movl $" << (immediate << 16) << ", " << rt * 4 << "(%r12)\n";
        } else if (opcode == 0x08) {
            source << "movl " << rs * 4 << "(%r12), %eax\naddl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\n";
            emit_overflow_result(std::to_string(rt * 4) + "(%r12)");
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
            source << "cmpl $" << BiosTableRuntime::bios_stub_address
                   << ", %ecx\n";
            source << "jb normal_load_" << std::hex << address << std::dec
                   << "\n";
            source << "cmpl $" << (BiosTableRuntime::bios_stub_address +
                                     BiosTableRuntime::bios_stub_size -
                                     access_size)
                   << ", %ecx\n";
            source << "ja normal_load_" << std::hex << address << std::dec
                   << "\n";
            source << "subl $" << BiosTableRuntime::bios_stub_address
                   << ", %ecx\n";
            source << "leaq bios_stub_memory(%rip), %rbx\n";
            source << "jmp scratch_load_" << std::hex << address << std::dec
                   << "\n";
            source << "normal_load_" << std::hex << address << std::dec
                   << ":\n";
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
            source << "cmpl $0x1FFE0130, %ecx\n";
            source << "jne mmio_load_normal_" << std::hex << address << std::dec << "\n";
            source << "movl $0x1FFE0130, %edi\n";
            source << "call anyps1_host_loop_mmio_read\n";
            source << "movl %eax, pending_load_value(%rip)\n";
            source << "movb $" << rt << ", pending_load_register(%rip)\n";
            source << "movb $1, pending_load_valid(%rip)\n";
            source << "jmp mmio_load_done_" << std::hex << address << std::dec << "\n";
            source << "mmio_load_normal_" << std::hex << address << std::dec << ":\n";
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
            emit_schedule_load(source, rt);
            source << "jmp mmio_load_done_" << std::hex << address << std::dec << "\n";
            source << "ram_load_" << std::hex << address << std::dec << ": \n";
            source << "cmpl $0x800000, %ecx\n";
            source << "jae memory_fault_exit\n";
            source << "andl $0x1FFFFF, %ecx\n";
            source << "cmpl $" << (0x200001u - access_size) << ", %ecx\n";
            source << "jae memory_fault_exit\n";
            source << "leaq ram(%rip), %rbx\n";
            source << "scratch_load_" << std::hex << address << std::dec << ": \n";
            if (access_size != 1u) {
                source << "testl $" << (access_size - 1u) << ", %ecx\n";
                source << "jne memory_fault_exit\n";
            }
            if (opcode == 0x20) source << "movsbl (%rbx,%rcx), %edx\n";
            else if (opcode == 0x21) source << "movswl (%rbx,%rcx), %edx\n";
            else if (opcode == 0x23) source << "movl (%rbx,%rcx), %edx\n";
            else if (opcode == 0x24) source << "movzbl (%rbx,%rcx), %edx\n";
            else source << "movzwl (%rbx,%rcx), %edx\n";
            if (!trace_ram_ranges.empty()) {
                emit_watch_condition(
                    "ram_load_trace_done_" +
                    ([address] {
                        std::ostringstream label;
                        label << std::hex << address;
                        return label.str();
                    })());
                source << "pushq %rdx\n";
                source << "movl $" << address << ", %edi\n";
                source << "movl %ecx, %esi\n";
                source << "movl %edx, %edx\n";
                source << "call anyps1_host_loop_trace_ram_load\n";
                source << "popq %rdx\n";
                source << "ram_load_trace_done_" << std::hex << address
                       << std::dec << ":\n";
            }
            emit_schedule_load(source, rt);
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
            source << "cmpl $" << BiosTableRuntime::bios_stub_address
                   << ", %ecx\n";
            source << "jb normal_store_" << std::hex << address << std::dec
                   << "\n";
            source << "cmpl $" << (BiosTableRuntime::bios_stub_address +
                                     BiosTableRuntime::bios_stub_size -
                                     access_size)
                   << ", %ecx\n";
            source << "ja normal_store_" << std::hex << address << std::dec
                   << "\n";
            source << "subl $" << BiosTableRuntime::bios_stub_address
                   << ", %ecx\n";
            source << "leaq bios_stub_memory(%rip), %rbx\n";
            source << "jmp scratch_store_" << std::hex << address << std::dec
                   << "\n";
            source << "normal_store_" << std::hex << address << std::dec
                   << ":\n";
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
            source << "cmpl $0x1FFE0130, %ecx\n";
            source << "jne mmio_store_normal_" << std::hex << address << std::dec << "\n";
            source << "movl $0x1FFE0130, %edi\n";
            source << "movl " << rt * 4 << "(%r12), %esi\n";
            if (access_size == 1u) source << "andl $0xff, %esi\n";
            else if (access_size == 2u) source << "andl $0xffff, %esi\n";
            source << "leaq ram(%rip), %rdx\n";
            source << "call anyps1_host_loop_mmio_write\n";
            source << "testl %eax, %eax\n";
            source << "jne host_runtime_exit\n";
            source << "jmp mmio_store_done_" << std::hex << address << std::dec << "\n";
            source << "mmio_store_normal_" << std::hex << address << std::dec << ":\n";
            source << "cmpl $0x1F802000, %ecx\n";
            source << "jae mmio_exit\n";
            source << "cmpl $" << (0x1F802001u - access_size) << ", %ecx\n";
            source << "jae mmio_exit\n";
            source << "movl %ecx, %r14d\n";
            source << "movl $" << address << ", %edi\n";
            source << "movl %ecx, %esi\n";
            source << "movl " << rt * 4 << "(%r12), %edx\n";
            if (access_size == 1u) source << "andl $0xff, %edx\n";
            else if (access_size == 2u) source << "andl $0xffff, %edx\n";
            source << "movl 124(%r12), %ecx\n";
            source << "call anyps1_host_loop_trace_mmio_store\n";
            source << "movl %r14d, %ecx\n";
            source << "movl %ecx, %edi\n";
            source << "movl " << rt * 4 << "(%r12), %esi\n";
            if (access_size == 1u) source << "andl $0xff, %esi\n";
            else if (access_size == 2u) source << "andl $0xffff, %esi\n";
            source << "leaq ram(%rip), %rdx\n";
            source << "leaq scratchpad(%rip), %rcx\n";
            source << "call anyps1_host_loop_mmio_write_scratchpad\n";
            source << "cmpl $0, %eax\n";
            source << "jne host_runtime_exit\n";
            source << "cmpl $0x1F801070, %r14d\n";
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
            if (access_size != 1u) {
                source << "testl $" << (access_size - 1u) << ", %ecx\n";
                source << "jne memory_fault_exit\n";
            }
            if (!trace_ram_ranges.empty()) {
                emit_watch_condition(
                    "ram_trace_done_" +
                    ([address] {
                        std::ostringstream label;
                        label << std::hex << address;
                        return label.str();
                    })());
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
            source << "testl $3, %ecx\n";
            source << "jne memory_fault_exit\n";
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
                source << "pushq %rax\n";
                source << "leaq gte_data(%rip), %rdi\n";
                source << "movl $" << rt << ", %esi\n";
                source << "popq %rdx\n";
                source << "call anyps1_gte_write_data\n";
            } else {
                source << "pushq %rcx\n";
                source << "leaq gte_data(%rip), %rdi\n";
                source << "movl $" << rt << ", %esi\n";
                source << "call anyps1_gte_read_data\n";
                source << "popq %rcx\n";
                source << "movl %eax, (%rbx,%rcx)\n";
            }
        } else if (opcode == 0x31 || opcode == 0x39) {
            source << "movl " << rs * 4 << "(%r12), %eax\n";
            source << "addl $" << static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) << ", %eax\n";
            source << "movl %eax, %ecx\n";
            source << "andl $0x1FFFFFFF, %ecx\n";
            source << "testl $3, %ecx\n";
            source << "jne memory_fault_exit\n";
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
            source << "testl $3, %eax\n";
            source << "jne memory_fault_exit\n";
            source << "cmpl $0x800000, %eax\n";
            source << "jb cop_word_ram_" << std::hex << address << std::dec << "\n";
            source << "cmpl $0x1F800000, %eax\n";
            source << "jb mmio_exit\n";
            source << "cmpl $0x1F800400, %eax\n";
            source << "jae mmio_exit\n";
            source << "subl $0x1F800000, %eax\n";
            source << "leaq scratchpad(%rip), %rbx\n";
            source << "jmp cop_word_ready_" << std::hex << address << std::dec << "\n";
            source << "cop_word_ram_" << std::hex << address << std::dec << ": \n";
            source << "andl $0x1FFFFF, %eax\n";
            source << "leaq ram(%rip), %rbx\n";
            source << "cop_word_ready_" << std::hex << address << std::dec << ": \n";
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
            const MipsInstructionIr* next_instruction =
                find_native_instruction(lowering_ir, address + 4u);
            const bool paired_unaligned_load =
                next_instruction != nullptr &&
                (next_instruction->opcode == 0x22u ||
                 next_instruction->opcode == 0x26u) &&
                next_instruction->rt == rt;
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
            if (paired_unaligned_load) {
                source << "movl %edx, " << rt * 4 << "(%r12)\n";
            } else {
                emit_schedule_load(source, rt);
            }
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
            emit_unsupported_stub(source, instruction);
        } else {
            emit_unsupported_stub(source, instruction);
        }
}

}

