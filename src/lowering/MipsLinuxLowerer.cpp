#include "MipsLinuxLowerer.h"
#include "LinuxAssemblyOutput.h"
#include "LinuxRuntimeSource.h"
#include "NativeLoweringCommon.h"
#include "MipsLowerer.h"
#include "executable/ElfWriter.h"
#include "relinker/Relinker.h"
#include "format/PsExe.h"
#include "PayloadRegion.h"
#include "memory/MemoryMap.h"
#include "host/BiosServices.h"
#include "host/BiosTableRuntime.h"
#include "host/HostServices.h"
#include "host/NativeHostAbi.h"
#include "host/NativeRuntimeCore.h"
#include "MipsLoweringSupport.h"
#include "NativeLoweringIr.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace anyps1 {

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
    const std::set<std::uint32_t>& leaders = plan.leaders;
    const std::set<std::uint32_t>& delay_slots = plan.delay_slots;
    const std::set<std::uint32_t>& emittable_leaders =
        plan.emittable_leaders;
    const bool native_host_loop_required = plan.native_host_loop_required;
    const std::vector<WatchedRamRange> trace_ram_ranges =
        watched_ram_ranges();

    const std::filesystem::path assembly = std::filesystem::path(options.output + ".native.s");
    const std::filesystem::path payload = std::filesystem::path(options.output + ".native.bin");
    {
        std::ofstream output(payload, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(data.data() + 2048),
            static_cast<std::streamsize>(file_size));
        if (!output) throw std::runtime_error("cannot write native lowering payload");
    }

    std::ofstream source(assembly, std::ios::trunc);
    emit_linux_runtime_prelude(source, plan, payload);

    std::set<std::uint32_t> emitted_addresses;
    std::uint32_t emitted_instruction_serial = 0;
    auto emit_normal = [&](std::uint32_t address, std::uint32_t instruction) {
        const int written_register =
            mips_written_register(
                build_mips_instruction_ir(address, instruction));
        const std::string serial = std::to_string(emitted_instruction_serial++);
        source << "movzbl pending_load_valid(%rip), %eax\n";
        source << "movb %al, previous_load_valid(%rip)\n";
        source << "movzbl pending_load_register(%rip), %eax\n";
        source << "movb %al, previous_load_register(%rip)\n";
        source << "movl pending_load_value(%rip), %eax\n";
        source << "movl %eax, previous_load_value(%rip)\n";
        source << "movb $0, pending_load_valid(%rip)\n";
        emit_linux_instruction_body(
            source, plan, lowering_ir, address, instruction,
            trace_ram_ranges);
        source << "cmpb $0, previous_load_valid(%rip)\n";
        const std::string no_commit =
            "previous_load_skip_" + serial;
        source << "je " << no_commit << "\n";
        if (written_register >= 0) {
            source << "cmpb $" << written_register
                   << ", previous_load_register(%rip)\n";
            source << "je " << no_commit << "\n";
        }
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
            emit_linux_instruction_body(
                source, plan, lowering_ir, address, instruction,
                trace_ram_ranges);
            source << "movl $0, 0(%r12)\n";
        };
    std::set<std::uint32_t> emitted_delay_slots;
    bool emitted_dynamic_bios_labels = false;
    auto emit_native_call = [&](std::uint32_t target) {
        source << "subq $16, %rsp\n";
        source << "movl 116(%r12), %eax\n";
        source << "movl %eax, 0(%rsp)\n";
        source << "call p" << std::hex << target << std::dec << "\n";
        source << "movl 0(%rsp), %eax\n";
        source << "movl %eax, 116(%r12)\n";
        source << "addq $16, %rsp\n";
    };
    auto emit_guest_call =
        [&](std::uint32_t pc, std::uint32_t target,
            std::uint32_t return_address) {
            source << "subq $16, %rsp\n";
            source << "movl %r14d, 0(%rsp)\n";
            source << "movl $" << pc << ", %edi\n";
            source << "movl $" << target << ", %esi\n";
            source << "movl $" << return_address << ", %edx\n";
            source << "call anyps1_host_loop_trace_guest_call\n";
            source << "movl 0(%rsp), %r14d\n";
            source << "addq $16, %rsp\n";
        };
    auto emit_guest_return =
        [&](std::uint32_t pc) {
            source << "subq $16, %rsp\n";
            source << "movl %r14d, 0(%rsp)\n";
            source << "movl $" << pc << ", %edi\n";
            source << "movl %r14d, %esi\n";
            source << "call anyps1_host_loop_trace_guest_return\n";
            source << "movl 0(%rsp), %r14d\n";
            source << "addq $16, %rsp\n";
        };
    auto emit_label_jump = [&](std::uint32_t target) {
        if (emittable_leaders.find(target) != emittable_leaders.end()) {
            source << "jmp p" << std::hex << target << std::dec << "\n";
        } else {
            source << "movl $0, trace_target_register(%rip)\n";
            source << "movl $" << target
                   << ", trace_target_value(%rip)\n";
            source << "movl irq_active(%rip), %eax\n";
            source << "shll $8, %eax\n";
            source << "addl native_call_depth(%rip), %eax\n";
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
            source << "cmpl $" << NativeRuntimeCadence::host_slice_cycles
                   << ", host_frame_counter(%rip)\n";
            source << "jb host_frame_tick_done_" << std::hex << address << std::dec << "\n";
            source << "movl $0, host_frame_counter(%rip)\n";
            source << "movl $" << NativeRuntimeCadence::host_slice_cycles
                   << ", %edi\n";
            source << "call anyps1_host_loop_tick\n";
            source << "testl %eax, %eax\n";
            source << "jne host_shutdown_exit\n";
            source << "leaq ram(%rip), %rdi\n";
            source << "call anyps1_host_loop_pad_update\n";
            source << "testl %eax, %eax\n";
            source << "jne host_runtime_exit\n";
            source << "movl $" << address << ", %edi\n";
            source << "leaq regs(%rip), %rsi\n";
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
                mips_is_control_transfer(ir);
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
        if (jr || jalr) {
            source << "cmpb $0, pending_load_valid(%rip)\n";
            const std::string pending_load_done =
                "jalr_load_commit_done_" + std::to_string(address);
            source << "je " << pending_load_done << "\n";
            source << "movzbl pending_load_register(%rip), %eax\n";
            source << "movl pending_load_value(%rip), %edx\n";
            source << "movl %edx, (%r12,%rax,4)\n";
            source << "movb $0, pending_load_valid(%rip)\n";
            source << pending_load_done << ":\n";
            source << "movl " << rs * 4 << "(%r12), %r14d\n";
            source << "movl 124(%r12), %r13d\n";
        }
        if (mips_has_delay_slot(ir)) {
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
            if (opcode == 1 && (rt & 16u)) {
                emit_guest_call(
                    address, branch_target, address + 8u);
            }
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
                    const std::uint32_t low =
                        jump_target & 0x00FFFFFFu;
                    if (low >= BiosTableRuntime::bios_stub_vector_offset) {
                        source << "movl $"
                               << ((low -
                                    BiosTableRuntime::bios_stub_vector_offset) /
                                   4u)
                               << ", %eax\n";
                    } else {
                        source << "movl 36(%r12), %eax\n";
                    }
                    source << "movl %eax, bios_dispatch_function(%rip)\n";
                    source << "movl %eax, %esi\n";
                    source << "movl $"
                           << ((jump_target & 0xFF000000u) == 0xB0000000u
                                   ? 0xB0u
                                   : 0xC0u)
                           << ", %edi\n";
                    source << "leaq regs(%rip), %rdx\n";
                    source << "call anyps1_host_loop_trace_bios_call\n";
                    source << "movl bios_dispatch_function(%rip), %eax\n";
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
                        const std::uint32_t c0_function =
                            (jump_target & 0x00FFFFFFu) >=
                                    BiosTableRuntime::bios_stub_vector_offset
                                ? ((jump_target & 0x00FFFFFFu) -
                                   BiosTableRuntime::bios_stub_vector_offset) /
                                      4u
                                : 0u;
                        const bool known_c0_function =
                            (jump_target & 0x00FFFFFFu) >=
                            BiosTableRuntime::bios_stub_vector_offset;
                        if (build_ps1_bios_execution_plan(
                                0xC0u, c0_function).effect ==
                            Ps1BiosEffect::InitializeMemory) {
                            source << "leaq ram(%rip), %rdi\n";
                            source << "call "
                                      "anyps1_host_loop_bios_sys_init_memory\n";
                            source << "movl %eax, 8(%r12)\n";
                            source << "jmp 3f\n";
                        } else if (!known_c0_function) {
                            source << "cmpl $0x08, %eax\n";
                            source << "jne 2f\n";
                            source << "leaq ram(%rip), %rdi\n";
                            source << "call "
                                      "anyps1_host_loop_bios_sys_init_memory\n";
                            source << "movl %eax, 8(%r12)\n";
                            source << "jmp 3f\n2:\n";
                        }
                        source << "movl $0, 8(%r12)\n3:\n";
                    }
                    source << "movl $"
                           << ((jump_target & 0xFF000000u) == 0xB0000000u
                                   ? 0xB0u
                                   : 0xC0u)
                           << ", %edi\n";
                    source << "movl bios_dispatch_function(%rip), %esi\n";
                    source << "movl 8(%r12), %edx\n";
                    source << "call anyps1_host_loop_trace_bios_result\n";
                    emit_label_jump(address + 8);
                } else if (emittable_leaders.find(jump_target) !=
                           emittable_leaders.end()) {
                    emit_guest_call(
                        address, jump_target, address + 8u);
                    source << "movl irq_active(%rip), %eax\n";
                    source << "shll $8, %eax\n";
                    source << "addl native_call_depth(%rip), %eax\n";
                    source << "movl $" << address + 8
                           << ", native_call_expected_ra(,%rax,4)\n";
                    source << "incl native_call_depth(%rip)\n";
                    emit_native_call(jump_target);
                } else if (leaders.find(jump_target) != leaders.end()) {
                    emit_guest_call(
                        address, jump_target, address + 8u);
                    source << "movl irq_active(%rip), %eax\n";
                    source << "shll $8, %eax\n";
                    source << "addl native_call_depth(%rip), %eax\n";
                    source << "movl $" << address + 8
                           << ", native_call_expected_ra(,%rax,4)\n";
                    source << "incl native_call_depth(%rip)\n";
                    emit_native_call(jump_target);
                } else {
                    std::uint32_t target_instruction = 0u;
                    if (read_mips_planned_word(
                            plan, data, jump_target, target_instruction) &&
                        build_mips_instruction_ir(
                            jump_target, target_instruction).supported) {
                        emit_guest_call(
                            address, jump_target, address + 8u);
                        source << "movl irq_active(%rip), %eax\n";
                        source << "shll $8, %eax\n";
                        source << "addl native_call_depth(%rip), %eax\n";
                        source << "movl $" << address + 8
                               << ", native_call_expected_ra(,%rax,4)\n";
                        source << "incl native_call_depth(%rip)\n";
                        emit_native_call(jump_target);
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
                source << "movl %r14d, %eax\n";
                source << "movl %eax, trace_target_value(%rip)\n";
                emit_guest_return(address);
                source << "movl native_call_depth(%rip), %eax\n";
                source << "movl %eax, trace_stack_depth(%rip)\n";
                source << "cmpl $0, native_call_depth(%rip)\n";
                source << "je jr_ra_dispatch_" << std::hex << address
                       << std::dec << "\n";
                source << "movl irq_active(%rip), %eax\n";
                source << "shll $8, %eax\n";
                source << "addl native_call_depth(%rip), %eax\n";
                source << "decl %eax\n";
                source << "movl native_call_expected_ra(,%rax,4), %eax\n";
                source << "cmpl %eax, trace_target_value(%rip)\n";
                source << "jne jr_ra_dispatch_" << std::hex << address
                       << std::dec << "\n";
                source << "decl native_call_depth(%rip)\n";
                source << "ret\n";
                source << "jr_ra_dispatch_" << std::hex << address
                       << std::dec << ":\n";
                source << "movl trace_target_value(%rip), %eax\n";
                source << "jmp indirect_jump\n";
            } else {
                source << "movl $" << address << ", trace_source_pc(%rip)\n";
                source << "movl $" << rs << ", trace_target_register(%rip)\n";
                source << "movl %r14d, %eax\n";
                source << "movl %eax, trace_target_value(%rip)\n";
                source << "movl irq_active(%rip), %eax\n";
                source << "shll $8, %eax\n";
                source << "addl native_call_depth(%rip), %eax\n";
                source << "movl %eax, trace_stack_depth(%rip)\n";
                source << "movl %r14d, %eax\n";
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
                source << "movl %r14d, %eax\n";
                source << "movl 36(%r12), %edx\n";
                source << "movl %edx, bios_dispatch_function(%rip)\n";
                const std::string stub_suffix =
                    std::to_string(address);
                for (std::uint32_t vector : {0xA0u, 0xB0u, 0xC0u}) {
                    const std::string not_stub =
                        "bios_stub_not_" + std::to_string(vector) +
                        "_" + stub_suffix;
                    const char* destination =
                        vector == 0xA0u ? "bios_a0_dynamic" :
                        vector == 0xB0u ? "bios_b0_dynamic" :
                                           "bios_c0_dynamic";
                    source << "cmpl $0x" << std::hex
                           << ((vector << 24u) |
                               BiosTableRuntime::bios_stub_vector_offset)
                           << std::dec << ", %eax\n";
                    source << "jb " << not_stub << "\n";
                    source << "cmpl $0x" << std::hex
                           << ((vector << 24u) |
                               (BiosTableRuntime::bios_stub_vector_offset +
                                0x400u))
                           << std::dec << ", %eax\n";
                    source << "jae " << not_stub << "\n";
                    source << "movl %eax, %edx\n";
                    source << "andl $3, %edx\n";
                    source << "jne " << not_stub << "\n";
                    source << "subl $0x" << std::hex
                           << ((vector << 24u) |
                               BiosTableRuntime::bios_stub_vector_offset)
                           << std::dec << ", %eax\n";
                    source << "shrl $2, %eax\n";
                    source << "movl %eax, bios_dispatch_function(%rip)\n";
                    source << "movl $" << vector << ", %edi\n";
                    source << "movl %eax, %esi\n";
                    source << "call anyps1_host_loop_trace_bios_stub\n";
                    source << "jmp " << destination << "\n";
                    source << not_stub << ":\n";
                }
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
                source << "movl $0xB0, bios_dispatch_vector(%rip)\n";
                source << "movl $0xB0, %edi\n";
                source << "movl bios_dispatch_function(%rip), %esi\n";
                source << "leaq regs(%rip), %rdx\n";
                source << "call anyps1_host_loop_trace_bios_call\n";
                emit_ps1_bios_dispatch(
                    source,
                    0xB0u,
                    [](std::ofstream& output, std::uint32_t) {
                        output << "movl bios_dispatch_function(%rip), %ecx\n";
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
                        } else if (function == 0x4Au ||
                                   function == 0x4Bu ||
                                   function == 0x4Cu ||
                                   function == 0x4Du ||
                                   function == 0x4Eu ||
                                   function == 0x4Fu ||
                                   function == 0x50u ||
                                   function == 0x5Cu ||
                                   function == 0x5Du) {
                            output << "jne 75f\n";
                            output << "movl $" << function << ", %edi\n";
                            output << "movq %r12, %rsi\n";
                            output << "leaq ram(%rip), %rdx\n";
                            output << "call anyps1_host_loop_memory_card_bios\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n75:\n";
                        } else if (function >= 0x07u && function <= 0x0du) {
                            output << "jne 74f\n";
                            output << "movl $" << function << ", %edi\n";
                            output << "movl 16(%r12), %esi\n";
                            output << "movl 20(%r12), %edx\n";
                            output << "movl 24(%r12), %ecx\n";
                            output << "movl 28(%r12), %r8d\n";
                            output << "call anyps1_host_loop_bios_event\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n74:\n";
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
                source << "movl $0xA0, bios_dispatch_vector(%rip)\n";
                source << "movl $0xA0, %edi\n";
                source << "movl bios_dispatch_function(%rip), %esi\n";
                source << "leaq regs(%rip), %rdx\n";
                source << "call anyps1_host_loop_trace_bios_call\n";
                emit_ps1_bios_dispatch(
                    source,
                    0xA0u,
                    [](std::ofstream& output, std::uint32_t) {
                        output << "movl bios_dispatch_function(%rip), %ecx\n";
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
                        } else if (function == 0x39u) {
                            output << "jne 15f\n";
                            output << "leaq ram(%rip), %rdi\n";
                            output << "movl 16(%r12), %esi\n";
                            output << "movl 20(%r12), %edx\n";
                            output << "call anyps1_host_loop_bios_init_heap\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "cmp $-1, %eax\n";
                            output << "je host_runtime_exit\n";
                            output << "jmp bios_dynamic_preserve_return\n15:\n";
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
                source << "movl $0xC0, bios_dispatch_vector(%rip)\n";
                source << "movl $0xC0, %edi\n";
                source << "movl bios_dispatch_function(%rip), %esi\n";
                source << "leaq regs(%rip), %rdx\n";
                source << "call anyps1_host_loop_trace_bios_call\n";
                emit_ps1_bios_dispatch(
                    source,
                    0xC0u,
                    [](std::ofstream& output, std::uint32_t) {
                        output << "movl bios_dispatch_function(%rip), %ecx\n";
                    },
                    [](std::ofstream& output,
                       std::uint32_t,
                       std::uint32_t function) {
                        output << "cmpl $0x" << std::hex << function
                               << std::dec << ", %ecx\n";
                        if (build_ps1_bios_execution_plan(
                                0xC0u, function).effect ==
                            Ps1BiosEffect::InitializeMemory) {
                            output << "jne 1f\n";
                            output << "leaq ram(%rip), %rdi\n";
                            output << "call anyps1_host_loop_bios_sys_init_memory\n";
                            output << "movl %eax, 8(%r12)\n";
                            output << "jmp bios_dynamic_preserve_return\n1:\n";
                        } else {
                            output << "movl $0, 8(%r12)\n";
                            output << "je bios_dynamic_return\n";
                        }
                    },
                    [](std::ofstream& output, std::uint32_t) {
                        output << "jmp unsupported_bios_exit\n";
                    });
                source << "bios_dynamic_preserve_return:\n";
                source << "movl bios_dispatch_vector(%rip), %edi\n";
                source << "movl bios_dispatch_function(%rip), %esi\n";
                source << "movl 8(%r12), %edx\n";
                source << "call anyps1_host_loop_trace_bios_result\n";
                source << "movl %r13d, %eax\n";
                source << "movl $31, trace_target_register(%rip)\n";
                source << "movl %eax, trace_target_value(%rip)\n";
                source << "movl %eax, %r14d\n";
                emit_guest_return(address);
                source << "movl trace_target_value(%rip), %eax\n";
                source << "cmpl $0, native_call_depth(%rip)\n";
                source << "je bios_dynamic_preserve_indirect\n";
                source << "movl irq_active(%rip), %ecx\n";
                source << "shll $8, %ecx\n";
                source << "addl native_call_depth(%rip), %ecx\n";
                source << "decl %ecx\n";
                source << "cmpl native_call_expected_ra(,%rcx,4), %eax\n";
                source << "jne bios_dynamic_preserve_indirect\n";
                source << "decl native_call_depth(%rip)\n";
                source << "ret\n";
                source << "bios_dynamic_preserve_indirect:\n";
                source << "jmp indirect_jump\n";
                source << "bios_dynamic_return:\n";
                source << "movl $0, 8(%r12)\n";
                source << "movl bios_dispatch_vector(%rip), %edi\n";
                source << "movl bios_dispatch_function(%rip), %esi\n";
                source << "xorl %edx, %edx\n";
                source << "call anyps1_host_loop_trace_bios_result\n";
                source << "movl %r13d, %eax\n";
                source << "movl $31, trace_target_register(%rip)\n";
                source << "movl %eax, trace_target_value(%rip)\n";
                source << "movl %eax, %r14d\n";
                emit_guest_return(address);
                source << "movl trace_target_value(%rip), %eax\n";
                source << "cmpl $0, native_call_depth(%rip)\n";
                source << "je bios_dynamic_indirect\n";
                source << "movl irq_active(%rip), %ecx\n";
                source << "shll $8, %ecx\n";
                source << "addl native_call_depth(%rip), %ecx\n";
                source << "decl %ecx\n";
                source << "cmpl native_call_expected_ra(,%rcx,4), %eax\n";
                source << "jne bios_dynamic_indirect\n";
                source << "decl native_call_depth(%rip)\n";
                source << "ret\n";
                source << "bios_dynamic_indirect:\n";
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
            if (rd == 31u) {
                source << "movl $" << address + 8u << ", %r13d\n";
            }
            source << "movl %r14d, %eax\n";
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
            source << "movl %r14d, %eax\n";
            source << "movl $" << address + 8 << ", " << rd * 4 << "(%r12)\n";
            source << "movl 36(%r12), %edx\n";
            source << "movl %edx, bios_dispatch_function(%rip)\n";
            for (std::uint32_t vector : {0xA0u, 0xB0u, 0xC0u}) {
                const std::string not_stub =
                    "bios_stub_not_" + std::to_string(vector) + suffix.str();
                const std::string destination =
                    vector == 0xA0u ? a0_label :
                    vector == 0xB0u ? b0_label :
                                      c0_label;
                source << "cmpl $0x" << std::hex
                       << ((vector << 24u) |
                           BiosTableRuntime::bios_stub_vector_offset)
                       << std::dec << ", %eax\n";
                source << "jb " << not_stub << "\n";
                source << "cmpl $0x" << std::hex
                       << ((vector << 24u) |
                           (BiosTableRuntime::bios_stub_vector_offset +
                            0x400u))
                       << std::dec << ", %eax\n";
                source << "jae " << not_stub << "\n";
                source << "movl %eax, %edx\n";
                source << "andl $3, %edx\n";
                source << "jne " << not_stub << "\n";
                source << "subl $0x" << std::hex
                       << ((vector << 24u) |
                           BiosTableRuntime::bios_stub_vector_offset)
                       << std::dec << ", %eax\n";
                source << "shrl $2, %eax\n";
                source << "movl %eax, bios_dispatch_function(%rip)\n";
                source << "movl $" << vector << ", %edi\n";
                source << "movl %eax, %esi\n";
                source << "call anyps1_host_loop_trace_bios_stub\n";
                source << "jmp " << destination << "\n";
                source << not_stub << ":\n";
            }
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
            source << "movl $0xB0, bios_dispatch_vector(%rip)\n";
            source << "movl $0xB0, %edi\n";
            source << "movl bios_dispatch_function(%rip), %esi\n";
            source << "leaq regs(%rip), %rdx\n";
            source << "call anyps1_host_loop_trace_bios_call\n";
            emit_ps1_bios_dispatch(
                source,
                0xB0u,
                [](std::ofstream& output, std::uint32_t) {
                    output << "movl bios_dispatch_function(%rip), %ecx\n";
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
                    } else if (function == 0x4Au ||
                               function == 0x4Bu ||
                               function == 0x4Cu ||
                               function == 0x4Du ||
                               function == 0x4Eu ||
                               function == 0x4Fu ||
                               function == 0x50u ||
                               function == 0x5Cu ||
                               function == 0x5Du) {
                        output << "jne 68f\n";
                        output << "movl $" << function << ", %edi\n";
                        output << "movq %r12, %rsi\n";
                        output << "leaq ram(%rip), %rdx\n";
                        output << "call anyps1_host_loop_memory_card_bios\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label
                               << "\n68:\n";
                    } else if (function >= 0x07u &&
                               function <= 0x0du) {
                        output << "jne 66f\n";
                        output << "movl $" << function << ", %edi\n";
                        output << "movl 16(%r12), %esi\n";
                        output << "movl 20(%r12), %edx\n";
                        output << "movl 24(%r12), %ecx\n";
                        output << "movl 28(%r12), %r8d\n";
                        output << "call anyps1_host_loop_bios_event\n";
                        output << "movl %eax, 8(%r12)\n";
                        if (function == 0x07u) {
                            output << "movl 16(%r12), %edi\n";
                            output << "movl 20(%r12), %esi\n";
                            output << "call "
                                      "anyps1_host_loop_take_bios_event_callback\n";
                            output << "testl %eax, %eax\n";
                            output << "jz 67f\n";
                            output << "movl 124(%r12), %edx\n";
                            output << "movl %edx, "
                                      "bios_event_callback_resume_pc(%rip)\n";
                            output << "leaq "
                                      "bios_event_callback_saved_regs(%rip), "
                                      "%rdi\n";
                            output << "leaq regs(%rip), %rsi\n";
                            output << "mov $34, %ecx\n";
                            output << "rep movsl\n";
                            output << "movl $0xfffffffc, 124(%r12)\n";
                            output << "jmp indirect_jump\n";
                            output << "67:\n";
                        }
                        output << "jmp " << preserve_return_label
                               << "\n66:\n";
                    } else {
                        output << "je " << return_label << "\n";
                    }
                },
                [](std::ofstream& output, std::uint32_t) {
                    output << "jmp unsupported_bios_exit\n";
                });
            source << a0_label << ":\n";
            source << "movl $0xA0, bios_dispatch_vector(%rip)\n";
            source << "movl $0xA0, %edi\n";
            source << "movl bios_dispatch_function(%rip), %esi\n";
            source << "leaq regs(%rip), %rdx\n";
            source << "call anyps1_host_loop_trace_bios_call\n";
            emit_ps1_bios_dispatch(
                source,
                0xA0u,
                [](std::ofstream& output, std::uint32_t) {
                    output << "movl bios_dispatch_function(%rip), %ecx\n";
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
                    } else if (function == 0x39u) {
                        output << "jne 39f\n";
                        output << "leaq ram(%rip), %rdi\n";
                        output << "movl 16(%r12), %esi\n";
                        output << "movl 20(%r12), %edx\n";
                        output << "call anyps1_host_loop_bios_init_heap\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "cmp $-1, %eax\n";
                        output << "je host_runtime_exit\n";
                        output << "jmp " << preserve_return_label << "\n39:\n";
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
            source << "movl $0xC0, bios_dispatch_vector(%rip)\n";
            source << "movl $0xC0, %edi\n";
            source << "movl bios_dispatch_function(%rip), %esi\n";
            source << "leaq regs(%rip), %rdx\n";
            source << "call anyps1_host_loop_trace_bios_call\n";
            emit_ps1_bios_dispatch(
                source,
                0xC0u,
                [](std::ofstream& output, std::uint32_t) {
                    output << "movl bios_dispatch_function(%rip), %ecx\n";
                },
                [&return_label, &preserve_return_label](
                    std::ofstream& output,
                    std::uint32_t,
                    std::uint32_t function) {
                    output << "cmpl $0x" << std::hex << function
                           << std::dec << ", %ecx\n";
                    if (build_ps1_bios_execution_plan(
                            0xC0u, function).effect ==
                        Ps1BiosEffect::InitializeMemory) {
                        output << "jne 1f\n";
                        output << "leaq ram(%rip), %rdi\n";
                        output << "call anyps1_host_loop_bios_sys_init_memory\n";
                        output << "movl %eax, 8(%r12)\n";
                        output << "jmp " << preserve_return_label << "\n1:\n";
                    } else {
                        output << "je " << return_label << "\n";
                    }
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
            source << "movl irq_active(%rip), %ecx\n";
            source << "shll $8, %ecx\n";
            source << "addl native_call_depth(%rip), %ecx\n";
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
                emit_guest_call(
                    address, resolved_target, address + 8u);
                source << "movl irq_active(%rip), %eax\n";
                source << "shll $8, %eax\n";
                source << "addl native_call_depth(%rip), %eax\n";
                source << "movl $" << address + 8
                       << ", native_call_expected_ra(,%rax,4)\n";
                source << "incl native_call_depth(%rip)\n";
                emit_native_call(resolved_target);
                emit_label_jump(address + 8);
            } else {
                source << "movl irq_active(%rip), %ecx\n";
                source << "shll $8, %ecx\n";
                source << "addl native_call_depth(%rip), %ecx\n";
                source << "movl $" << address + 8
                       << ", native_call_expected_ra(,%rcx,4)\n";
                source << "incl native_call_depth(%rip)\n";
                source << "subq $16, %rsp\n";
                source << "movl 116(%r12), %ecx\n";
                source << "movl %ecx, 0(%rsp)\n";
                source << "movl %eax, 4(%rsp)\n";
                source << "movl $" << address << ", %edi\n";
                source << "movl $" << rs << ", %esi\n";
                source << "movl %eax, %edx\n";
                source << "leaq regs(%rip), %rcx\n";
                source << "leaq ram(%rip), %r8\n";
                source << "movl native_call_depth(%rip), %r9d\n";
                source << "call anyps1_host_loop_trace_indirect_call\n";
                source << "movl 4(%rsp), %eax\n";
                source << "call indirect_jump\n";
                source << "movl 0(%rsp), %eax\n";
                source << "movl %eax, 116(%r12)\n";
                source << "addq $16, %rsp\n";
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
    split_linux_leader_assembly(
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
