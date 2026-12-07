#include "lowering/windows/MipsWindowsLowerer.h"
#include "lowering/windows/WindowsRuntimeSource.h"
#include "lowering/MipsLowerer.h"
#include "executable/PeWriter.h"
#include "lowering/NativeLoweringIr.h"
#include "relinker/Relinker.h"
#include "diagnostics/DiagnosticReport.h"

#include <cstdint>
#include <algorithm>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace anyps1 {

void MipsWindowsLowerer::lower(
    const RelinkOptions& options,
    const std::vector<unsigned char>& data)
{
    const MipsExecutablePlan plan = build_mips_executable_plan(options, data);
    NativeLoweringIr lowering_ir =
        build_native_lowering_ir(TargetPlatform::Windows, plan, data);

    if (plan.leader_chunks.size() > 512u) {
        throw std::runtime_error(
            "unsupported native Windows lowering: executable requires "
            "more than 512 emission chunks");
    }
    const std::uint32_t file_size = plan.file_size;
    const std::uint32_t load_address = plan.load_address;
    const std::uint32_t initial_pc = plan.initial_pc;
    const std::uint32_t initial_gp = plan.initial_gp;
    const std::uint32_t unsupported_count = plan.unsupported_count;
    const std::uint32_t first_address = plan.first_unsupported_address;
    const std::uint32_t first_word = plan.first_unsupported_word;
    const std::string& first_name = plan.first_unsupported_name;

    std::ostringstream diagnostics;
    diagnostics
        << "AnyPS1 native executable diagnostics\n"
        << "target=windows\n"
        << "load_address=0x" << std::hex << load_address << "\n"
        << "entry_point=0x" << std::hex << initial_pc << "\n"
        << "initial_gp=0x" << std::hex << initial_gp << "\n"
        << "payload_size=" << std::dec << file_size << "\n"
        << "reachable_words=" << plan.reachable_count << "\n"
        << "supported_reachable_words=" << plan.supported_count << "\n"
        << "unsupported_instructions=" << unsupported_count << "\n";
    if (unsupported_count != 0) {
        diagnostics
            << "first_unsupported_gap=0x" << std::hex << first_address
            << " instruction=0x" << std::hex << first_word
            << " name=" << first_name << "\n";
    } else {
        diagnostics << "first_unsupported_gap=none\n";
    }
    if (unsupported_count == 0) {
        if (plan.native_host_loop_required) {
            diagnostics
                << "next_runtime_blocker=PS1 MMIO/host-device state progression\n";
        } else if (plan.supported_count != 0) {
            diagnostics
                << "next_runtime_blocker=Windows MIPS execution loop completion\n";
        }
    }
#ifdef ANYPS1_DEBUG_BUILD
    const std::string mode = "json";
#else
    const std::string mode = "summary";
#endif
    DiagnosticReport report{
        TargetPlatform::Windows,
        plan,
        {},
        plan.native_host_loop_required,
    };
    diagnostics << "\n";
#ifdef ANYPS1_DEBUG_BUILD
    diagnostics << "ANYPS1_DEBUG_REPORT=";
#endif
    diagnostics << format_diagnostic_report(report, mode) << "\n";
    for (const std::string& diagnostic : plan.diagnostics) {
        diagnostics << diagnostic << "\n";
    }
    for (const MipsExecutableOverlay& overlay : plan.overlays) {
        diagnostics << "guest_overlay=0x" << std::hex
                    << overlay.load_address << " size="
                    << std::dec << overlay.data.size()
                    << " source=" << overlay.source_path << "\n";
    }
    const std::uint32_t exit_status =
        unsupported_count != 0 ? 16 : 17;
    lowering_ir.exit_status = exit_status;
    std::ostringstream source;
    emit_windows_runtime_source(source, plan, lowering_ir, data, diagnostics.str());

    lowering_ir.entry_symbol = "main";
    lowering_ir.chunks.push_back(source.str());
    for (std::size_t chunk_index = 0;
         chunk_index < plan.leader_chunks.size();
         ++chunk_index) {
        std::ostringstream chunk;
        chunk << "#include <stddef.h>\n";
        chunk << "#include <stdint.h>\n";
        chunk << "#ifdef _WIN32\n";
        chunk << "extern \"C\" __declspec(dllimport) void __stdcall ExitProcess(unsigned int);\n";
        chunk << "extern void native_exit(unsigned int);\n";
        chunk << "#endif\n";
        chunk << "extern uint32_t regs[32];\n";
        chunk << "extern uint32_t ram[524288];\n";
        chunk << "extern uint32_t scratchpad[256];\n";
        chunk << "extern uint32_t hi_value;\n";
        chunk << "extern uint32_t lo_value;\n";
        chunk << "extern uint32_t pc;\n";
        chunk << "extern uint32_t next_pc;\n";
        chunk << "extern uint32_t pending_target;\n";
        chunk << "extern uint32_t delay_remaining;\n";
        chunk << "extern uint32_t trace_source_pc;\n";
        chunk << "extern uint32_t trace_target_register;\n";
        chunk << "extern uint32_t trace_target_value;\n";
        chunk << "extern uint32_t trace_stack_depth;\n";
        chunk << "extern \"C\" void write_windows_trace(const char*,uint32_t);\n";
        chunk << "extern int service_instruction_cycle_native(void);\n";
        chunk << "extern int host_gpu_gp0_write(uint32_t);\n";
        chunk << "void native_exit(unsigned int code);\n";
        chunk << "extern \"C\" void native_execute_ir(uint32_t kind,uint32_t address,uint32_t word,uint32_t rs,uint32_t rt,uint32_t rd,uint32_t shamt,uint32_t immediate,uint32_t target,uint32_t size_value,uint32_t special);\n";
        chunk << "extern \"C\" bool native_chunk_" << chunk_index << "(void){\n";
        chunk << "switch(pc){\n";
        std::set<std::uint32_t> emitted_addresses;
        for (std::uint32_t address : plan.leader_chunks[chunk_index]) {
            chunk << "case 0x" << std::hex << std::setfill('0')
                  << std::setw(8) << address << std::dec << "u:\n";
            std::uint32_t block_end = 0xFFFFFFFFu;
            const auto next_leader = plan.leaders.upper_bound(address);
            if (next_leader != plan.leaders.end()) {
                block_end = *next_leader;
            }
            std::uint32_t increment_word = 0u;
            std::uint32_t compare_word = 0u;
            std::uint32_t branch_word = 0u;
            if (read_mips_planned_word(
                    plan, data, address, increment_word) &&
                read_mips_planned_word(
                    plan, data, address + 4u, compare_word) &&
                read_mips_planned_word(
                    plan, data, address + 8u, branch_word)) {
                const std::uint32_t increment_opcode = increment_word >> 26;
                const std::uint32_t increment_rt = (increment_word >> 16) & 31u;
                const std::uint32_t increment_rs = (increment_word >> 21) & 31u;
                const std::uint32_t increment_immediate =
                    increment_word & 0xFFFFu;
                const std::uint32_t compare_opcode = compare_word >> 26;
                const std::uint32_t compare_rd = (compare_word >> 11) & 31u;
                const std::uint32_t compare_rt = (compare_word >> 16) & 31u;
                const std::uint32_t branch_opcode = branch_word >> 26;
                const std::uint32_t branch_rs = (branch_word >> 21) & 31u;
                const std::uint32_t branch_rt = (branch_word >> 16) & 31u;
                if (increment_opcode == 0x09u &&
                    increment_rt == increment_rs &&
                    increment_immediate == 4u &&
                    compare_opcode == 0u &&
                    compare_word == 0x0043082Bu &&
                    branch_opcode == 0x05u &&
                    branch_rs == compare_rd &&
                    branch_rt == 0u) {
                    chunk << "{uint32_t ea=regs[" << increment_rs
                          << "]&0x1FFFFFFFu;uint32_t end=regs["
                          << compare_rt << "]&0x1FFFFFFFu;"
                          << "while(ea<end&&ea<0x00200000u){ea+=4u;}"
                          << "regs[" << increment_rs << "]=(regs["
                          << increment_rs << "]&0xF0000000u)|end;"
                          << "regs[" << compare_rd << "] = 0u;"
                          << "next_pc=0x" << std::hex
                          << (address + 16u) << std::dec << "u;"
                          << "return true;}\n";
                    continue;
                }
            }
            for (std::uint32_t block_address = address;
                 block_address < block_end;
                 block_address += 4u) {
                if (!emitted_addresses.insert(block_address).second) continue;
                std::vector<std::pair<std::uint32_t, MipsInstructionIr>>
                    raw_variants;
                for (const MipsExecutableOverlay& overlay : plan.overlays) {
                    if (!overlay.raw_relocated ||
                        block_address < overlay.load_address ||
                        block_address + 4u >
                            overlay.load_address + overlay.data.size()) {
                        continue;
                    }
                    const std::uint32_t raw_offset =
                        block_address - overlay.load_address;
                    const std::uint32_t raw_word =
                        static_cast<std::uint32_t>(
                            overlay.data[raw_offset]) |
                        (static_cast<std::uint32_t>(
                            overlay.data[raw_offset + 1u]) << 8u) |
                        (static_cast<std::uint32_t>(
                            overlay.data[raw_offset + 2u]) << 16u) |
                        (static_cast<std::uint32_t>(
                            overlay.data[raw_offset + 3u]) << 24u);
                    const MipsInstructionIr raw_instruction =
                        build_mips_instruction_ir(block_address, raw_word);
                    if (!raw_instruction.supported ||
                        std::any_of(
                            raw_variants.begin(), raw_variants.end(),
                            [raw_word](const auto& variant) {
                                return variant.first == raw_word;
                            })) {
                        continue;
                    }
                    raw_variants.emplace_back(raw_word, raw_instruction);
                }
                if (!raw_variants.empty()) {
                    chunk << "{uint32_t runtime_word=ram[(0x"
                          << std::hex << (block_address & 0x1FFFFCu)
                          << std::dec << "u)>>2u];\n";
                    for (const auto& variant : raw_variants) {
                        chunk << "if(runtime_word==0x" << std::hex
                              << variant.first << std::dec << "u){\n";
                        chunk << "next_pc=0x" << std::hex << block_address
                              << std::dec << "u+4u;\n";
                        emit_windows_instruction_ir(
                            chunk, variant.second);
                        chunk << "if(service_instruction_cycle_native())"
                              << "native_exit(17u);\n";
                        chunk << "if(delay_remaining==1u)return true;\n";
                        chunk << "return true;}\n";
                    }
                    chunk << "write_windows_trace("
                          << "\"unsupported_raw_overlay_pc=\",0x"
                          << std::hex << block_address << std::dec
                          << "u);write_windows_trace("
                          << "\"unsupported_raw_overlay_word=\",runtime_word);"
                          << "native_exit(16u);return true;}\n";
                    continue;
                }
                std::uint32_t word = 0u;
                if (!read_mips_planned_word(
                        plan, data, block_address, word)) {
                    break;
                }
                const MipsInstructionIr* planned_instruction =
                    find_native_instruction(lowering_ir, block_address);
                const MipsInstructionIr instruction_ir =
                    planned_instruction == nullptr
                        ? build_mips_instruction_ir(block_address, word)
                        : *planned_instruction;
                if (block_address != address) {
                    chunk << "case 0x" << std::hex << std::setfill('0')
                          << std::setw(8) << block_address << std::dec
                          << "u:\n";
                }
                std::uint32_t prior_compare_word = 0u;
                std::uint32_t prior_branch_word = 0u;
                if (read_mips_planned_word(
                        plan, data, block_address - 8u, prior_compare_word) &&
                    read_mips_planned_word(
                        plan, data, block_address - 4u, prior_branch_word)) {
                    const std::uint32_t compare_opcode =
                        prior_compare_word >> 26;
                    const std::uint32_t compare_rd =
                        (prior_compare_word >> 11) & 31u;
                    const std::uint32_t branch_opcode =
                        prior_branch_word >> 26;
                    const std::uint32_t branch_rs =
                        (prior_branch_word >> 21) & 31u;
                    const std::uint32_t branch_rt =
                        (prior_branch_word >> 16) & 31u;
                    const std::uint32_t branch_imm =
                        prior_branch_word & 0xFFFFu;
                    if (word == 0u &&
                        compare_opcode == 0u &&
                        prior_compare_word == 0x0043082Bu &&
                        branch_opcode == 0x05u &&
                        branch_rs == compare_rd &&
                        branch_rt == 0u) {
                        const std::int32_t signed_imm =
                            static_cast<std::int32_t>(
                                static_cast<std::int16_t>(branch_imm));
                        const std::uint32_t target =
                            static_cast<std::uint32_t>(
                                static_cast<std::int64_t>(
                                    block_address - 4u) + 4 +
                                static_cast<std::int64_t>(signed_imm) * 4);
                        chunk << "{if(regs[" << compare_rd
                              << "]!=0u)next_pc=0x" << std::hex
                              << target << std::dec << "u;"
                              << "else next_pc=0x" << std::hex
                              << (block_address + 4u) << std::dec
                              << "u;return true;}\n";
                        continue;
                    }
                }
                if (!instruction_ir.supported) {
                    chunk << "write_windows_trace("
                          << "\"unsupported_chunk_pc=\",0x"
                          << std::hex << block_address << std::dec
                          << "u);write_windows_trace("
                          << "\"unsupported_chunk_word=\",0x"
                          << std::hex << word << std::dec
                          << "u);write_windows_trace("
                          << "\"unsupported_chunk_source_pc=\",trace_source_pc);"
                          << "write_windows_trace("
                          << "\"unsupported_chunk_target_register=\","
                          << "trace_target_register);"
                          << "write_windows_trace("
                          << "\"unsupported_chunk_target_value=\","
                          << "trace_target_value);"
                          << "write_windows_trace("
                          << "\"unsupported_chunk_stack_depth=\","
                          << "trace_stack_depth);"
                          << "native_exit(16u);return true;\n";
                    break;
                }
                chunk << "next_pc=0x" << std::hex << block_address
                      << std::dec << "u+4u;\n";
                emit_windows_instruction_ir(chunk, instruction_ir);
                chunk << "if(service_instruction_cycle_native())"
                      << "native_exit(17u);\n";
                chunk << "if(delay_remaining==1u)return true;\n";
                if (mips_ends_native_block(instruction_ir)) {
                    chunk << "break;\n";
                }
            }
            chunk << "return true;\n";
        }
        chunk << "default:return false;\n";
        chunk << "}\n";
        chunk << "return true;\n}\n";
        lowering_ir.chunks.push_back(chunk.str());
    }
    lowering_ir.diagnostics = diagnostics.str();
    write_pe_ir(options, lowering_ir);
}

}
